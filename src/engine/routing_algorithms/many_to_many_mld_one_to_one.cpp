#include "engine/routing_algorithms/many_to_many.hpp"
#include "engine/routing_algorithms/routing_base_mld.hpp"

#include <algorithm>
#include <boost/assert.hpp>
#include <boost/container/small_vector.hpp>
#include <cstdint>
#include <utility>
#include <vector>

namespace osrm::engine::routing_algorithms::mld
{

namespace
{
//
// Bidirectional multi-layer Dijkstra search for 1-to-1 matrices
//
template <typename MultiLevelPartition>
inline LevelID getNodeQueryLevel(const MultiLevelPartition &partition,
                                 const NodeID node,
                                 const PhantomNodeCandidates &source_candidates,
                                 const PhantomNodeCandidates &target_candidates)
{
    return std::min(getNodeQueryLevel(partition, node, source_candidates),
                    getNodeQueryLevel(partition, node, target_candidates));
}

template <bool DIRECTION>
void relaxBorderEdgesBiDir(const DataFacade<mld::Algorithm> &facade,
                           const NodeID node,
                           const EdgeWeight weight,
                           const EdgeDuration duration,
                           const EdgeDistance distance,
                           SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap &query_heap,
                           LevelID level,
                           const EdgeWeight approach)
{
    for (const auto edge : facade.GetBorderEdgeRange(level, node))
    {
        const auto &data = facade.GetEdgeData(edge);
        if ((DIRECTION == FORWARD_DIRECTION) ? facade.IsForwardEdge(edge)
                                             : facade.IsBackwardEdge(edge))
        {
            const NodeID to = facade.GetTarget(edge);
            if (facade.ExcludeNode(to))
            {
                continue;
            }

            const auto turn_id = data.turn_id;
            const auto node_id = DIRECTION == FORWARD_DIRECTION ? node : facade.GetTarget(edge);
            const auto node_weight = facade.GetNodeWeight(node_id);
            const auto node_duration = facade.GetNodeDuration(node_id);
            const auto node_distance = facade.GetNodeDistance(node_id);
            const auto turn_weight =
                node_weight + alias_cast<EdgeWeight>(facade.GetWeightPenaltyForEdgeID(turn_id));
            const auto turn_duration =
                node_duration +
                alias_cast<EdgeDuration>(facade.GetDurationPenaltyForEdgeID(turn_id));

            BOOST_ASSERT_MSG(node_weight + turn_weight > EdgeWeight{0}, "edge weight is invalid");
            const auto to_weight = weight + turn_weight;
            const auto to_duration = duration + turn_duration;
            const auto to_distance = distance + node_distance;

            // New Node discovered -> Add to Heap + Node Info Storage
            const auto toHeapNode = query_heap.GetHeapNodeIfWasInserted(to);
            if (!toHeapNode)
            {
                query_heap.Insert(to, to_weight, {node, false, to_duration, to_distance, approach});
            }
            // Found a shorter Path -> Update weight and set new parent
            else if (std::tie(to_weight, to_duration, to_distance, node) <
                     std::tie(toHeapNode->weight,
                              toHeapNode->data.duration,
                              toHeapNode->data.distance,
                              toHeapNode->data.parent))
            {
                toHeapNode->data = {node, false, to_duration, to_distance, approach};
                toHeapNode->weight = to_weight;
                query_heap.DecreaseKey(*toHeapNode);
            }
        }
    }
}

template <bool DIRECTION>
void relaxOutgoingEdgesBiDir(
    const DataFacade<mld::Algorithm> &facade,
    const typename SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap::HeapNode &heapNode,
    SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap &query_heap,
    const PhantomNodeCandidates &source_candidates,
    const PhantomNodeCandidates &target_candidates)
{
    BOOST_ASSERT(!facade.ExcludeNode(heapNode.node));

    const auto &partition = facade.GetMultiLevelPartition();

    const auto level =
        getNodeQueryLevel(partition, heapNode.node, source_candidates, target_candidates);

    // Break outgoing edges relaxation if node at the restricted level
    if (level == INVALID_LEVEL_ID)
        return;

    const auto &cells = facade.GetCellStorage();
    const auto &metric = facade.GetCellMetric();

    if (level >= 1 && !heapNode.data.from_clique_arc)
    {
        const auto &cell = cells.GetCell(metric, level, partition.GetCell(level, heapNode.node));
        if (DIRECTION == FORWARD_DIRECTION)
        { // Shortcuts in forward direction
            auto destination = cell.GetDestinationNodes().begin();
            auto shortcut_durations = cell.GetOutDuration(heapNode.node);
            auto shortcut_distances = cell.GetOutDistance(heapNode.node);
            for (auto shortcut_weight : cell.GetOutWeight(heapNode.node))
            {
                BOOST_ASSERT(destination != cell.GetDestinationNodes().end());
                BOOST_ASSERT(!shortcut_durations.empty());
                BOOST_ASSERT(!shortcut_distances.empty());
                const NodeID to = *destination;

                if (shortcut_weight != INVALID_EDGE_WEIGHT && heapNode.node != to)
                {
                    const auto to_weight = heapNode.weight + shortcut_weight;
                    const auto to_duration = heapNode.data.duration + shortcut_durations.front();
                    const auto to_distance = heapNode.data.distance + shortcut_distances.front();
                    const auto toHeapNode = query_heap.GetHeapNodeIfWasInserted(to);
                    if (!toHeapNode)
                    {
                        query_heap.Insert(to,
                                          to_weight,
                                          {heapNode.node,
                                           true,
                                           to_duration,
                                           to_distance,
                                           heapNode.data.approach});
                    }
                    else if (std::tie(to_weight, to_duration, to_distance, heapNode.node) <
                             std::tie(toHeapNode->weight,
                                      toHeapNode->data.duration,
                                      toHeapNode->data.distance,
                                      toHeapNode->data.parent))
                    {
                        toHeapNode->data = {
                            heapNode.node, true, to_duration, to_distance, heapNode.data.approach};
                        toHeapNode->weight = to_weight;
                        query_heap.DecreaseKey(*toHeapNode);
                    }
                }
                ++destination;
                shortcut_durations.advance(1);
                shortcut_distances.advance(1);
            }
            BOOST_ASSERT(shortcut_durations.empty());
            BOOST_ASSERT(shortcut_distances.empty());
        }
        else
        { // Shortcuts in backward direction
            auto source = cell.GetSourceNodes().begin();
            auto shortcut_durations = cell.GetInDuration(heapNode.node);
            auto shortcut_distances = cell.GetInDistance(heapNode.node);
            for (auto shortcut_weight : cell.GetInWeight(heapNode.node))
            {
                BOOST_ASSERT(source != cell.GetSourceNodes().end());
                BOOST_ASSERT(!shortcut_durations.empty());
                BOOST_ASSERT(!shortcut_distances.empty());
                const NodeID to = *source;

                if (shortcut_weight != INVALID_EDGE_WEIGHT && heapNode.node != to)
                {
                    const auto to_weight = heapNode.weight + shortcut_weight;
                    const auto to_duration = heapNode.data.duration + *shortcut_durations.begin();
                    const auto to_distance = heapNode.data.distance + *shortcut_distances.begin();
                    const auto toHeapNode = query_heap.GetHeapNodeIfWasInserted(to);
                    if (!toHeapNode)
                    {
                        query_heap.Insert(to,
                                          to_weight,
                                          {heapNode.node,
                                           true,
                                           to_duration,
                                           to_distance,
                                           heapNode.data.approach});
                    }
                    else if (std::tie(to_weight, to_duration, to_distance, heapNode.node) <
                             std::tie(toHeapNode->weight,
                                      toHeapNode->data.duration,
                                      toHeapNode->data.distance,
                                      toHeapNode->data.parent))
                    {
                        toHeapNode->data = {
                            heapNode.node, true, to_duration, to_distance, heapNode.data.approach};
                        toHeapNode->weight = to_weight;
                        query_heap.DecreaseKey(*toHeapNode);
                    }
                }
                ++source;
                shortcut_durations.advance(1);
                shortcut_distances.advance(1);
            }
            BOOST_ASSERT(shortcut_durations.empty());
            BOOST_ASSERT(shortcut_distances.empty());
        }
    }

    relaxBorderEdgesBiDir<DIRECTION>(facade,
                                     heapNode.node,
                                     heapNode.weight,
                                     heapNode.data.duration,
                                     heapNode.data.distance,
                                     query_heap,
                                     level,
                                     heapNode.data.approach);
}

} // namespace

std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>>
oneToOneSearch(SearchEngineData<Algorithm> &engine_working_data,
               const DataFacade<Algorithm> &facade,
               const std::vector<PhantomNodeCandidates> &candidates_list,
               const std::size_t source_index,
               const std::size_t target_index,
               const bool calculate_distance)
{
    struct SeedEntry
    {
        NodeID node;
        EdgeWeight weight;
        EdgeDuration duration;
        EdgeDistance distance;
        EdgeWeight approach;
    };
    using SeedBuffer = boost::container::small_vector<SeedEntry, 8>;

    const auto &source_candidates = candidates_list[source_index];
    const auto &target_candidates = candidates_list[target_index];

    SeedBuffer source_seeds;
    SeedBuffer target_seeds;

    for (const auto &phantom_node : source_candidates)
    {
        if (phantom_node.IsValidForwardSource())
        {
            source_seeds.push_back({phantom_node.forward_segment_id.id,
                                    phantom_node.GetForwardWeightAsSource(),
                                    phantom_node.GetForwardDurationAsSource(),
                                    phantom_node.GetForwardDistanceAsSource(),
                                    phantom_node.approach_weight});
        }
        if (phantom_node.IsValidReverseSource())
        {
            source_seeds.push_back({phantom_node.reverse_segment_id.id,
                                    phantom_node.GetReverseWeightAsSource(),
                                    phantom_node.GetReverseDurationAsSource(),
                                    phantom_node.GetReverseDistanceAsSource(),
                                    phantom_node.approach_weight});
        }
    }

    for (const auto &phantom_node : target_candidates)
    {
        if (phantom_node.IsValidForwardTarget())
        {
            target_seeds.push_back({phantom_node.forward_segment_id.id,
                                    phantom_node.GetForwardWeightAsTarget(),
                                    phantom_node.GetForwardDurationAsTarget(),
                                    phantom_node.GetForwardDistanceAsTarget(),
                                    phantom_node.approach_weight});
        }
        if (phantom_node.IsValidReverseTarget())
        {
            target_seeds.push_back({phantom_node.reverse_segment_id.id,
                                    phantom_node.GetReverseWeightAsTarget(),
                                    phantom_node.GetReverseDurationAsTarget(),
                                    phantom_node.GetReverseDistanceAsTarget(),
                                    phantom_node.approach_weight});
        }
    }

    EdgeWeight best_weight = INVALID_EDGE_WEIGHT;
    EdgeDuration best_duration = MAXIMAL_EDGE_DURATION;
    EdgeDistance best_distance = MAXIMAL_EDGE_DISTANCE;

    auto make_result = [&]()
    {
        std::vector<EdgeDuration> durations(1, best_duration);
        std::vector<EdgeDistance> distances(calculate_distance ? 1 : 0, best_distance);
        return std::make_pair(std::move(durations), std::move(distances));
    };

    if (source_seeds.empty() || target_seeds.empty())
    {
        return make_result();
    }

    const auto check_meeting = [&](const EdgeWeight fwd_weight,
                                   const EdgeDuration fwd_duration,
                                   const EdgeDistance fwd_distance,
                                   const EdgeWeight fwd_approach,
                                   const EdgeWeight rev_weight,
                                   const EdgeDuration rev_duration,
                                   const EdgeDistance rev_distance,
                                   const EdgeWeight rev_approach)
    {
        const auto path_weight_64 =
            static_cast<std::int64_t>(from_alias<std::int32_t>(fwd_weight)) +
            static_cast<std::int64_t>(from_alias<std::int32_t>(rev_weight));
        if (path_weight_64 >=
            static_cast<std::int64_t>(from_alias<std::int32_t>(INVALID_EDGE_WEIGHT)))
        {
            return false;
        }
        const auto approach_sum_64 =
            static_cast<std::int64_t>(from_alias<std::int32_t>(fwd_approach)) +
            static_cast<std::int64_t>(from_alias<std::int32_t>(rev_approach));
        if (path_weight_64 < approach_sum_64)
        {
            return false;
        }

        const auto path_weight = EdgeWeight{static_cast<std::int32_t>(path_weight_64)};
        if (path_weight > best_weight)
        {
            return true;
        }
        const auto path_duration = fwd_duration + rev_duration;
        const auto path_distance = std::max(EdgeDistance{0.0f}, fwd_distance + rev_distance);

        if (calculate_distance)
        {
            if (std::tie(path_weight, path_duration, path_distance) <
                std::tie(best_weight, best_duration, best_distance))
            {
                best_weight = path_weight;
                best_duration = path_duration;
                best_distance = path_distance;
            }
        }
        else if (std::tie(path_weight, path_duration) < std::tie(best_weight, best_duration))
        {
            best_weight = path_weight;
            best_duration = path_duration;
        }
        return true;
    };

    // Identify seeds shared by both source and target before touching TLS heaps. Overlapping seeds
    // must NOT be marked visited in either heap so that if the direct same-node pairing is rejected
    // (PR #7766: target behind source on the same edge-based node), loop detours can still re-enter
    // them.
    auto is_in_seeds = [](const SeedBuffer &seeds, const NodeID node)
    {
        return std::any_of(seeds.begin(),
                           seeds.end(),
                           [node](const SeedEntry &seed) { return seed.node == node; });
    };

    SeedBuffer non_overlapping_source_seeds;
    SeedBuffer overlapping_source_seeds;
    SeedBuffer non_overlapping_target_seeds;
    SeedBuffer overlapping_target_seeds;

    auto min_src_approach = source_seeds.front().approach;
    for (const auto &seed : source_seeds)
    {
        min_src_approach = std::min(min_src_approach, seed.approach);
        if (is_in_seeds(target_seeds, seed.node))
        {
            overlapping_source_seeds.push_back(seed);
        }
        else
        {
            non_overlapping_source_seeds.push_back(seed);
        }
    }

    auto min_tgt_approach = target_seeds.front().approach;
    for (const auto &seed : target_seeds)
    {
        min_tgt_approach = std::min(min_tgt_approach, seed.approach);
        if (is_in_seeds(source_seeds, seed.node))
        {
            overlapping_target_seeds.push_back(seed);
        }
        else
        {
            non_overlapping_target_seeds.push_back(seed);
        }
    }

    // Evaluate direct meetings for overlapping seeds before initializing/clearing heaps.
    bool all_overlapping_accepted = true;
    for (const auto &src_seed : overlapping_source_seeds)
    {
        for (const auto &tgt_seed : overlapping_target_seeds)
        {
            if (src_seed.node == tgt_seed.node)
            {
                const auto path_weight_64 =
                    static_cast<std::int64_t>(from_alias<std::int32_t>(src_seed.weight)) +
                    static_cast<std::int64_t>(from_alias<std::int32_t>(tgt_seed.weight));
                const auto approach_sum_64 =
                    static_cast<std::int64_t>(from_alias<std::int32_t>(src_seed.approach)) +
                    static_cast<std::int64_t>(from_alias<std::int32_t>(tgt_seed.approach));
                const bool rejected_downstream =
                    path_weight_64 <
                        static_cast<std::int64_t>(from_alias<std::int32_t>(INVALID_EDGE_WEIGHT)) &&
                    path_weight_64 == approach_sum_64 &&
                    isSourceDownstream(src_seed.node, source_candidates, target_candidates);
                const bool accepted = !rejected_downstream && check_meeting(src_seed.weight,
                                                                            src_seed.duration,
                                                                            src_seed.distance,
                                                                            src_seed.approach,
                                                                            tgt_seed.weight,
                                                                            tgt_seed.duration,
                                                                            tgt_seed.distance,
                                                                            tgt_seed.approach);
                all_overlapping_accepted = all_overlapping_accepted && accepted;
            }
        }
    }

    const auto min_approach_sum_64 =
        static_cast<std::int64_t>(from_alias<std::int32_t>(min_src_approach)) +
        static_cast<std::int64_t>(from_alias<std::int32_t>(min_tgt_approach));
    if (non_overlapping_source_seeds.empty() && non_overlapping_target_seeds.empty() &&
        all_overlapping_accepted && best_weight != INVALID_EDGE_WEIGHT &&
        static_cast<std::int64_t>(from_alias<std::int32_t>(best_weight)) == min_approach_sum_64)
    {
        return make_result();
    }

    engine_working_data.InitializeOrClearManyToManyBiDirectionalThreadLocalStorage(
        facade.GetNumberOfNodes(), facade.GetMaxBorderNodeID() + 1);
    auto &forward_heap = *(engine_working_data.many_to_many_heap);
    auto &reverse_heap = *(engine_working_data.many_to_many_reverse_heap);

    auto insert_or_decrease_seed = [](auto &heap, const SeedEntry &seed)
    {
        const auto to_heap_node = heap.GetHeapNodeIfWasInserted(seed.node);
        if (!to_heap_node)
        {
            heap.Insert(
                seed.node, seed.weight, {seed.node, seed.duration, seed.distance, seed.approach});
        }
        else if (std::tie(seed.weight, seed.duration, seed.distance) <
                 std::tie(to_heap_node->weight,
                          to_heap_node->data.duration,
                          to_heap_node->data.distance))
        {
            to_heap_node->data = {seed.node, seed.duration, seed.distance, seed.approach};
            to_heap_node->weight = seed.weight;
            heap.DecreaseKey(*to_heap_node);
        }
    };

    // Phase 1: Insert all non-overlapping seeds into their respective heaps first so Phase 2
    // border relaxations from overlapping seeds never collide with uninserted seeds.
    for (const auto &seed : non_overlapping_source_seeds)
    {
        insert_or_decrease_seed(forward_heap, seed);
    }

    for (const auto &seed : non_overlapping_target_seeds)
    {
        insert_or_decrease_seed(reverse_heap, seed);
    }

    // Phase 2: Expand level-0 border edges for overlapping seeds into each heap without marking
    // them visited.
    for (const auto &src_seed : overlapping_source_seeds)
    {
        relaxBorderEdgesBiDir<FORWARD_DIRECTION>(facade,
                                                 src_seed.node,
                                                 src_seed.weight,
                                                 src_seed.duration,
                                                 src_seed.distance,
                                                 forward_heap,
                                                 0,
                                                 src_seed.approach);
    }

    for (const auto &tgt_seed : overlapping_target_seeds)
    {
        relaxBorderEdgesBiDir<REVERSE_DIRECTION>(facade,
                                                 tgt_seed.node,
                                                 tgt_seed.weight,
                                                 tgt_seed.duration,
                                                 tgt_seed.distance,
                                                 reverse_heap,
                                                 0,
                                                 tgt_seed.approach);
    }

    if (forward_heap.Empty() || reverse_heap.Empty())
    {
        return make_result();
    }

    EdgeWeight forward_min = forward_heap.MinKey();
    EdgeWeight reverse_min = reverse_heap.MinKey();

    while (true)
    {
        if (best_weight != INVALID_EDGE_WEIGHT)
        {
            const auto lower_bound =
                static_cast<std::int64_t>(from_alias<std::int32_t>(forward_min)) +
                static_cast<std::int64_t>(from_alias<std::int32_t>(reverse_min));
            // Strictly greater: equal-weight lower bounds may still yield better (duration,
            // distance) tie-breaks.
            if (lower_bound > static_cast<std::int64_t>(from_alias<std::int32_t>(best_weight)))
            {
                break;
            }
        }

        if (forward_heap.Size() <= reverse_heap.Size())
        {
            const auto heapNode = forward_heap.DeleteMinGetHeapNode();
            if (const auto *rev = reverse_heap.GetHeapNodeIfWasInserted(heapNode.node))
            {
                check_meeting(heapNode.weight,
                              heapNode.data.duration,
                              heapNode.data.distance,
                              heapNode.data.approach,
                              rev->weight,
                              rev->data.duration,
                              rev->data.distance,
                              rev->data.approach);
            }
            if (!overlapping_target_seeds.empty()) [[unlikely]]
            {
                for (const auto &tgt_seed : overlapping_target_seeds)
                {
                    if (tgt_seed.node == heapNode.node)
                    {
                        check_meeting(heapNode.weight,
                                      heapNode.data.duration,
                                      heapNode.data.distance,
                                      heapNode.data.approach,
                                      tgt_seed.weight,
                                      tgt_seed.duration,
                                      tgt_seed.distance,
                                      tgt_seed.approach);
                    }
                }
            }
            relaxOutgoingEdgesBiDir<FORWARD_DIRECTION>(
                facade, heapNode, forward_heap, source_candidates, target_candidates);
            if (forward_heap.Empty())
            {
                break;
            }
            forward_min = forward_heap.MinKey();
        }
        else
        {
            const auto heapNode = reverse_heap.DeleteMinGetHeapNode();
            if (const auto *fwd = forward_heap.GetHeapNodeIfWasInserted(heapNode.node))
            {
                check_meeting(fwd->weight,
                              fwd->data.duration,
                              fwd->data.distance,
                              fwd->data.approach,
                              heapNode.weight,
                              heapNode.data.duration,
                              heapNode.data.distance,
                              heapNode.data.approach);
            }
            if (!overlapping_source_seeds.empty()) [[unlikely]]
            {
                for (const auto &src_seed : overlapping_source_seeds)
                {
                    if (src_seed.node == heapNode.node)
                    {
                        check_meeting(src_seed.weight,
                                      src_seed.duration,
                                      src_seed.distance,
                                      src_seed.approach,
                                      heapNode.weight,
                                      heapNode.data.duration,
                                      heapNode.data.distance,
                                      heapNode.data.approach);
                    }
                }
            }
            relaxOutgoingEdgesBiDir<REVERSE_DIRECTION>(
                facade, heapNode, reverse_heap, source_candidates, target_candidates);
            if (reverse_heap.Empty())
            {
                break;
            }
            reverse_min = reverse_heap.MinKey();
        }
    }

    return make_result();
}

} // namespace osrm::engine::routing_algorithms::mld
