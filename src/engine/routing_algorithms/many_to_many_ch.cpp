#include "engine/routing_algorithms/many_to_many.hpp"
#include "engine/routing_algorithms/routing_base_ch.hpp"

#include <boost/assert.hpp>
#include <ranges>

#include <algorithm>
#include <vector>

namespace osrm::engine::routing_algorithms
{

namespace ch
{

// The test is on weight minus approach, not on weight. A source and a target on one
// edge-based node with the target the earlier of the two need a loop to get from one to
// the other, and the graph part of the weight going negative is what says so. The walk
// into an open area is charged at both ends and is not travel, so it lifts the sum back
// above zero and hides the case. The cell then comes out short by the stretch between
// them. weight is the whole weight, walk included, which is what the cell reports;
// approach is how much of it is the walk.
inline bool addLoopWeight(const DataFacade<ch::Algorithm> &facade,
                          const NodeID node,
                          EdgeWeight &weight,
                          const EdgeWeight approach,
                          EdgeDuration &duration,
                          EdgeDistance &distance)
{ // Special case for CH when contractor creates a loop edge node->node
    BOOST_ASSERT(weight - approach <= EdgeWeight{0});

    const auto loop_weight = ch::getLoopMetric<EdgeWeight>(facade, node);
    if (std::get<0>(loop_weight) != INVALID_EDGE_WEIGHT)
    {
        const auto new_weight_with_loop = weight + std::get<0>(loop_weight);
        if (new_weight_with_loop - approach >= EdgeWeight{0})
        {
            weight = new_weight_with_loop;
            auto result = ch::getLoopMetric<EdgeDuration>(facade, node);
            duration += std::get<0>(result);
            distance += std::get<1>(result);
            return true;
        }
    }

    // No loop found or adjusted weight is negative
    return false;
}

// Keeps the best path into each seed that the seed's own label hides. A cell whose source and
// target are seeded on the same node that needs a forced step uses it, as the two seeds there
// do not make a path (see ForcedStepPath).
void keepHiddenLabel(std::vector<NodeBucket> &hidden_labels, const NodeBucket &label)
{
    const auto hidden =
        std::find_if(hidden_labels.begin(),
                     hidden_labels.end(),
                     [&](const auto &other) { return other.middle_node == label.middle_node; });
    if (hidden == hidden_labels.end())
    {
        hidden_labels.push_back(label);
    }
    else if (std::tie(label.weight, label.duration) < std::tie(hidden->weight, hidden->duration))
    {
        *hidden = label;
    }
}

template <bool DIRECTION>
void relaxOutgoingEdges(
    const DataFacade<Algorithm> &facade,
    const typename SearchEngineData<Algorithm>::ManyToManyQueryHeap::HeapNode &heapNode,
    SearchEngineData<Algorithm>::ManyToManyQueryHeap &query_heap,
    const PhantomNodeCandidates &,
    std::vector<NodeBucket> &hidden_labels)
{
    if (stallAtNode<DIRECTION>(facade, heapNode, query_heap))
    {
        return;
    }

    for (auto edge : facade.GetAdjacentEdgeRange(heapNode.node))
    {
        const auto &data = facade.GetEdgeData(edge);
        if (DIRECTION == FORWARD_DIRECTION ? data.forward : data.backward)
        {
            const NodeID to = facade.GetTarget(edge);
            const auto edge_weight = data.weight;

            const auto edge_duration = data.duration;
            const auto edge_distance = data.distance;

            BOOST_ASSERT_MSG(edge_weight > EdgeWeight{0}, "edge_weight invalid");
            const auto to_weight = heapNode.weight + edge_weight;
            const auto to_duration = heapNode.data.duration + to_alias<EdgeDuration>(edge_duration);
            const auto to_distance = heapNode.data.distance + edge_distance;

            const auto toHeapNode = query_heap.GetHeapNodeIfWasInserted(to);
            // New Node discovered -> Add to Heap + Node Info Storage
            if (!toHeapNode)
            {
                query_heap.Insert(
                    to,
                    to_weight,
                    {heapNode.node, to_duration, to_distance, heapNode.data.approach});
            }
            // Found a shorter Path -> Update weight and set new parent
            else if (std::tie(to_weight, to_duration) <
                     std::tie(toHeapNode->weight, toHeapNode->data.duration))
            {
                toHeapNode->data = {
                    heapNode.node, to_duration, to_distance, heapNode.data.approach};
                toHeapNode->weight = to_weight;
                query_heap.DecreaseKey(*toHeapNode);
            }
            // A path into a seed, which keeps its label
            else if (toHeapNode->data.parent == to)
            {
                keepHiddenLabel(hidden_labels,
                                {to,
                                 heapNode.node,
                                 0u,
                                 to_weight,
                                 to_duration,
                                 to_distance,
                                 heapNode.data.approach});
            }
        }
    }
}

void forwardRoutingStep(const DataFacade<Algorithm> &facade,
                        const std::size_t row_index,
                        const std::size_t number_of_targets,
                        SearchEngineData<Algorithm>::ManyToManyQueryHeap &query_heap,
                        const std::vector<NodeBucket> &search_space_with_buckets,
                        std::vector<EdgeWeight> &weights_table,
                        std::vector<EdgeDuration> &durations_table,
                        std::vector<EdgeDistance> &distances_table,
                        std::vector<NodeID> &middle_nodes_table,
                        const PhantomNodeCandidates &candidates,
                        const std::vector<PhantomNodeCandidates> &candidates_list,
                        const std::vector<std::size_t> &target_indices,
                        const std::vector<NodeBucket> &hidden_target_labels,
                        std::vector<NodeBucket> &hidden_labels)
{
    // Take a copy of the extracted node because otherwise could be modified later if toHeapNode is
    // the same
    const auto heapNode = query_heap.DeleteMinGetHeapNode();

    // Check if each encountered node has an entry
    const auto &bucket_list = std::equal_range(search_space_with_buckets.begin(),
                                               search_space_with_buckets.end(),
                                               heapNode.node,
                                               NodeBucket::Compare());
    for (const auto &current_bucket : std::ranges::subrange(bucket_list.first, bucket_list.second))
    {
        // Get target id from bucket entry
        const auto column_index = current_bucket.column_index;
        const auto target_weight = current_bucket.weight;
        const auto target_duration = current_bucket.duration;
        const auto target_distance = current_bucket.distance;

        auto &current_weight = weights_table[row_index * number_of_targets + column_index];

        EdgeDistance nulldistance = {0};

        auto &current_duration = durations_table[row_index * number_of_targets + column_index];
        auto &current_distance =
            distances_table.empty() ? nulldistance
                                    : distances_table[row_index * number_of_targets + column_index];

        // Check if new weight is better
        auto new_weight = heapNode.weight + target_weight;
        auto new_duration = heapNode.data.duration + target_duration;
        auto new_distance = heapNode.data.distance + target_distance;

        const auto approach = heapNode.data.approach + current_bucket.approach;

        const auto graph_weight = new_weight - approach;
        const bool force_step =
            graph_weight == EdgeWeight{0} && heapNode.data.parent == heapNode.node &&
            current_bucket.parent_node == heapNode.node &&
            isSourceDownstream(
                heapNode.node, candidates, candidates_list[target_indices[column_index]]);

        if (graph_weight < EdgeWeight{0} || force_step)
        {
            if (addLoopWeight(
                    facade, heapNode.node, new_weight, approach, new_duration, new_distance))
            {
                current_weight = std::min(current_weight, new_weight);
                current_duration = std::min(current_duration, new_duration);
                current_distance = std::min(current_distance, new_distance);
                middle_nodes_table[row_index * number_of_targets + column_index] = heapNode.node;
            }

            // The target's path that its seed hides at the node
            const auto hidden = std::equal_range(hidden_target_labels.begin(),
                                                 hidden_target_labels.end(),
                                                 heapNode.node,
                                                 NodeBucket::ColumnCompare(column_index));
            for (const auto &label : std::ranges::subrange(hidden.first, hidden.second))
            {
                const auto hidden_weight = heapNode.weight + label.weight;
                const auto hidden_duration = heapNode.data.duration + label.duration;
                if (hidden_weight - heapNode.data.approach - label.approach >= EdgeWeight{0} &&
                    std::tie(hidden_weight, hidden_duration) <
                        std::tie(current_weight, current_duration))
                {
                    current_weight = hidden_weight;
                    current_duration = hidden_duration;
                    current_distance = heapNode.data.distance + label.distance;
                    middle_nodes_table[row_index * number_of_targets + column_index] =
                        heapNode.node;
                }
            }
        }
        else if (std::tie(new_weight, new_duration) < std::tie(current_weight, current_duration))
        {
            current_weight = new_weight;
            current_duration = new_duration;
            current_distance = new_distance;
            middle_nodes_table[row_index * number_of_targets + column_index] = heapNode.node;
        }
    }

    relaxOutgoingEdges<FORWARD_DIRECTION>(facade, heapNode, query_heap, candidates, hidden_labels);
}

void backwardRoutingStep(const DataFacade<Algorithm> &facade,
                         const unsigned column_index,
                         SearchEngineData<Algorithm>::ManyToManyQueryHeap &query_heap,
                         std::vector<NodeBucket> &search_space_with_buckets,
                         const PhantomNodeCandidates &candidates,
                         std::vector<NodeBucket> &hidden_labels)
{
    // Take a copy (no ref &) of the extracted node because otherwise could be modified later if
    // toHeapNode is the same
    const auto heapNode = query_heap.DeleteMinGetHeapNode();

    // Store settled nodes in search space bucket
    search_space_with_buckets.emplace_back(heapNode.node,
                                           heapNode.data.parent,
                                           column_index,
                                           heapNode.weight,
                                           heapNode.data.duration,
                                           heapNode.data.distance,
                                           heapNode.data.approach);

    relaxOutgoingEdges<REVERSE_DIRECTION>(facade, heapNode, query_heap, candidates, hidden_labels);
}

// Adds the paths into the source's seeds that keepHiddenLabel kept to the cells that need a
// forced step at those seeds
void addHiddenSourcePaths(const SearchEngineData<Algorithm>::ManyToManyQueryHeap &query_heap,
                          const std::size_t row_index,
                          const std::size_t number_of_targets,
                          const std::vector<NodeBucket> &search_space_with_buckets,
                          const std::vector<NodeBucket> &hidden_labels,
                          const PhantomNodeCandidates &candidates,
                          const std::vector<PhantomNodeCandidates> &candidates_list,
                          const std::vector<std::size_t> &target_indices,
                          std::vector<EdgeWeight> &weights_table,
                          std::vector<EdgeDuration> &durations_table,
                          std::vector<EdgeDistance> &distances_table,
                          std::vector<NodeID> &middle_nodes_table)
{
    for (const auto &label : hidden_labels)
    {
        const auto seed_node = query_heap.GetHeapNodeIfWasInserted(label.middle_node);
        BOOST_ASSERT(seed_node != nullptr);
        const auto &seed = *seed_node;
        if (seed.data.parent != seed.node)
        {
            continue;
        }

        const auto buckets = std::equal_range(search_space_with_buckets.begin(),
                                              search_space_with_buckets.end(),
                                              label.middle_node,
                                              NodeBucket::Compare());
        for (const auto &bucket : std::ranges::subrange(buckets.first, buckets.second))
        {
            if (bucket.parent_node != bucket.middle_node)
            {
                continue;
            }

            // A cell that needs a forced step, as in forwardRoutingStep: the two seeds do not
            // make a path
            const auto graph_weight =
                seed.weight + bucket.weight - seed.data.approach - bucket.approach;
            const bool force_step =
                graph_weight < EdgeWeight{0} ||
                (graph_weight == EdgeWeight{0} &&
                 isSourceDownstream(label.middle_node,
                                    candidates,
                                    candidates_list[target_indices[bucket.column_index]]));
            if (!force_step)
            {
                continue;
            }

            const auto cell = row_index * number_of_targets + bucket.column_index;
            const auto weight = label.weight + bucket.weight;
            const auto duration = label.duration + bucket.duration;
            if (weight - label.approach - bucket.approach >= EdgeWeight{0} &&
                std::tie(weight, duration) < std::tie(weights_table[cell], durations_table[cell]))
            {
                weights_table[cell] = weight;
                durations_table[cell] = duration;
                if (!distances_table.empty())
                {
                    distances_table[cell] = label.distance + bucket.distance;
                }
                middle_nodes_table[cell] = label.middle_node;
            }
        }
    }
}

} // namespace ch

template <>
std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>>
manyToManySearch(SearchEngineData<ch::Algorithm> &engine_working_data,
                 const DataFacade<ch::Algorithm> &facade,
                 const std::vector<PhantomNodeCandidates> &candidates_list,
                 const std::vector<std::size_t> &source_indices,
                 const std::vector<std::size_t> &target_indices,
                 const bool calculate_distance)
{
    const auto number_of_sources = source_indices.size();
    const auto number_of_targets = target_indices.size();
    const auto number_of_entries = number_of_sources * number_of_targets;

    std::vector<EdgeWeight> weights_table(number_of_entries, INVALID_EDGE_WEIGHT);
    std::vector<EdgeDuration> durations_table(number_of_entries, MAXIMAL_EDGE_DURATION);
    std::vector<EdgeDistance> distances_table(calculate_distance ? number_of_entries : 0,
                                              MAXIMAL_EDGE_DISTANCE);
    std::vector<NodeID> middle_nodes_table(number_of_entries, SPECIAL_NODEID);

    std::vector<NodeBucket> search_space_with_buckets;
    std::vector<NodeBucket> hidden_target_labels;
    std::vector<NodeBucket> hidden_labels;

    // Populate buckets with paths from all accessible nodes to destinations via backward searches
    for (std::uint32_t column_index = 0; column_index < target_indices.size(); ++column_index)
    {
        const auto index = target_indices[column_index];
        const auto &target_candidates = candidates_list[index];

        engine_working_data.InitializeOrClearManyToManyThreadLocalStorage(
            facade.GetNumberOfNodes());
        auto &query_heap = *(engine_working_data.many_to_many_heap);
        insertTargetInHeap(query_heap, target_candidates);

        // Explore search space
        hidden_labels.clear();
        while (!query_heap.Empty())
        {
            backwardRoutingStep(facade,
                                column_index,
                                query_heap,
                                search_space_with_buckets,
                                target_candidates,
                                hidden_labels);
        }
        for (auto &label : hidden_labels)
        {
            label.column_index = column_index;
            hidden_target_labels.push_back(label);
        }
    }

    // Order lookup buckets
    std::sort(search_space_with_buckets.begin(), search_space_with_buckets.end());
    std::sort(hidden_target_labels.begin(), hidden_target_labels.end());

    // Find shortest paths from sources to all accessible nodes
    for (std::uint32_t row_index = 0; row_index < source_indices.size(); ++row_index)
    {
        const auto source_index = source_indices[row_index];
        const auto &source_candidates = candidates_list[source_index];

        // Clear heap and insert source nodes
        engine_working_data.InitializeOrClearManyToManyThreadLocalStorage(
            facade.GetNumberOfNodes());
        auto &query_heap = *(engine_working_data.many_to_many_heap);
        insertSourceInHeap(query_heap, source_candidates);

        // Explore search space
        hidden_labels.clear();
        while (!query_heap.Empty())
        {
            forwardRoutingStep(facade,
                               row_index,
                               number_of_targets,
                               query_heap,
                               search_space_with_buckets,
                               weights_table,
                               durations_table,
                               distances_table,
                               middle_nodes_table,
                               source_candidates,
                               candidates_list,
                               target_indices,
                               hidden_target_labels,
                               hidden_labels);
        }
        ch::addHiddenSourcePaths(query_heap,
                                 row_index,
                                 number_of_targets,
                                 search_space_with_buckets,
                                 hidden_labels,
                                 source_candidates,
                                 candidates_list,
                                 target_indices,
                                 weights_table,
                                 durations_table,
                                 distances_table,
                                 middle_nodes_table);
    }

    return std::make_pair(std::move(durations_table), std::move(distances_table));
}

} // namespace osrm::engine::routing_algorithms
