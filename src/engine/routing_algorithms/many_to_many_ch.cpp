#include "engine/routing_algorithms/many_to_many.hpp"
#include "engine/routing_algorithms/routing_base_ch.hpp"

#include <boost/assert.hpp>

#include <ranges>
#include <vector>

namespace osrm::engine::routing_algorithms
{

namespace ch
{

using TableHeap = SearchEngineData<Algorithm>::ManyToManyQueryHeap;

template <bool DIRECTION>
void relaxOutgoingEdges(const DataFacade<Algorithm> &facade,
                        const TableHeap::HeapNode &heapNode,
                        TableHeap &query_heap)
{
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
        }
    }
}

template <bool DIRECTION, typename Visit>
void searchTable(const DataFacade<Algorithm> &facade,
                 TableHeap &query_heap,
                 std::vector<TableHeap::HeapNode> &seeds,
                 const Visit &visit)
{
    takeSeeds(query_heap, seeds);
    for (auto &seed : seeds)
    {
        seed.data.parent = SPECIAL_NODEID;
        visit(seed);
        relaxOutgoingEdges<DIRECTION>(facade, seed, query_heap);
    }

    while (!query_heap.Empty())
    {
        const auto label = query_heap.DeleteMinGetHeapNode();
        visit(label);
        if (!stallAtNode<DIRECTION>(facade, label, query_heap))
        {
            relaxOutgoingEdges<DIRECTION>(facade, label, query_heap);
        }
    }
}

void updateTable(const TableHeap::HeapNode &heapNode,
                 const std::size_t row_index,
                 const std::size_t number_of_targets,
                 const std::vector<NodeBucket> &search_space_with_buckets,
                 std::vector<EdgeWeight> &weights_table,
                 std::vector<EdgeDuration> &durations_table,
                 std::vector<EdgeDistance> &distances_table,
                 std::vector<NodeID> &middle_nodes_table,
                 const PhantomNodeCandidates &candidates,
                 const std::vector<PhantomNodeCandidates> &candidates_list,
                 const std::vector<std::size_t> &target_indices)
{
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
        const auto new_weight = heapNode.weight + target_weight;
        const auto new_duration = heapNode.data.duration + target_duration;
        const auto new_distance = heapNode.data.distance + target_distance;

        // For a direct route the target must not be behind the source.
        // Compare positions even when both offsets round to the same weight.
        if (heapNode.data.parent == SPECIAL_NODEID &&
            current_bucket.parent_node == SPECIAL_NODEID &&
            isSourceDownstream(
                heapNode.node, candidates, candidates_list[target_indices[column_index]]))
        {
            continue;
        }

        if (std::tie(new_weight, new_duration) < std::tie(current_weight, current_duration))
        {
            current_weight = new_weight;
            current_duration = new_duration;
            current_distance = new_distance;
            middle_nodes_table[row_index * number_of_targets + column_index] = heapNode.node;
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
    std::vector<ch::TableHeap::HeapNode> seeds;

    // Populate buckets with paths from all accessible nodes to destinations via backward searches
    for (std::uint32_t column_index = 0; column_index < target_indices.size(); ++column_index)
    {
        const auto index = target_indices[column_index];
        const auto &target_candidates = candidates_list[index];

        engine_working_data.InitializeOrClearManyToManyThreadLocalStorage(
            facade.GetNumberOfNodes());
        auto &query_heap = *(engine_working_data.many_to_many_heap);
        insertTargetInHeap(query_heap, target_candidates);

        const auto add_bucket = [&](const auto &label)
        {
            search_space_with_buckets.emplace_back(label.node,
                                                   label.data.parent,
                                                   column_index,
                                                   label.weight,
                                                   label.data.duration,
                                                   label.data.distance,
                                                   label.data.approach);
        };
        ch::searchTable<REVERSE_DIRECTION>(facade, query_heap, seeds, add_bucket);
    }

    // Order lookup buckets
    std::sort(search_space_with_buckets.begin(), search_space_with_buckets.end());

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

        const auto update_cells = [&](const auto &label)
        {
            ch::updateTable(label,
                            row_index,
                            number_of_targets,
                            search_space_with_buckets,
                            weights_table,
                            durations_table,
                            distances_table,
                            middle_nodes_table,
                            source_candidates,
                            candidates_list,
                            target_indices);
        };
        ch::searchTable<FORWARD_DIRECTION>(facade, query_heap, seeds, update_cells);
    }

    return std::make_pair(std::move(durations_table), std::move(distances_table));
}

namespace ch
{
std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>>
manyToManyTableSearch(SearchEngineData<Algorithm> &working,
                      const DataFacade<Algorithm> &facade,
                      const std::vector<PhantomNodeCandidates> &candidates,
                      const std::vector<std::size_t> &sources,
                      const std::vector<std::size_t> &targets,
                      bool calculate_distance)
{
#ifdef OSRM_EXPERIMENTAL_CH_DAG_RPHAST
    if (!calculate_distance)
    {
        if (auto durations = tryBatchedTable(working, facade, candidates, sources, targets))
            return {std::move(*durations), {}};
    }
#endif
    return manyToManySearch(working, facade, candidates, sources, targets, calculate_distance);
}
} // namespace ch

} // namespace osrm::engine::routing_algorithms
