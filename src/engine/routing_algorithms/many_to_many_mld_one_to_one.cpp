#include "engine/routing_algorithms/many_to_many.hpp"
#include "engine/routing_algorithms/routing_base_mld.hpp"

#include <boost/assert.hpp>
#include <boost/container/small_vector.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

namespace osrm::engine::routing_algorithms::mld
{

std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>>
oneToOneSearch(SearchEngineData<Algorithm> &engine_working_data,
               const DataFacade<Algorithm> &facade,
               const std::vector<PhantomNodeCandidates> &candidates_list,
               const std::size_t source_index,
               const std::size_t target_index,
               const bool calculate_distance)
{
    BOOST_ASSERT(source_index < candidates_list.size());
    BOOST_ASSERT(target_index < candidates_list.size());

    struct SeedEntry
    {
        NodeID Node;
        EdgeWeight Weight;
        EdgeDuration Duration;
        EdgeDistance Distance;
        EdgeWeight Approach;
    };
    using SeedBuffer = boost::container::small_vector<SeedEntry, 8>;

    const auto &source_candidates = candidates_list[source_index];
    const auto &target_candidates = candidates_list[target_index];

    SeedBuffer source_seeds;
    SeedBuffer target_seeds;

    auto try_append_seed = [](SeedBuffer &seeds,
                              const NodeID node,
                              const EdgeWeight approach_weight,
                              const EdgeWeight weight_offset,
                              const EdgeWeight partial_weight,
                              const EdgeDuration approach_duration,
                              const EdgeDuration duration_offset,
                              const EdgeDuration partial_duration,
                              const EdgeDistance approach_distance,
                              const EdgeDistance distance_offset,
                              const EdgeDistance partial_distance,
                              const bool is_source)
    {
        if (partial_weight == INVALID_EDGE_WEIGHT || partial_duration == MAXIMAL_EDGE_DURATION ||
            approach_weight < EdgeWeight{0} || approach_weight == INVALID_EDGE_WEIGHT ||
            approach_duration == MAXIMAL_EDGE_DURATION)
        {
            return;
        }

        const auto directional_weight_64 =
            from_alias<std::int64_t>(weight_offset) + from_alias<std::int64_t>(partial_weight);
        const auto seed_weight_64 =
            is_source ? from_alias<std::int64_t>(approach_weight) - directional_weight_64
                      : from_alias<std::int64_t>(approach_weight) + directional_weight_64;
        if (!detail::isRepresentableTableWeight(seed_weight_64))
        {
            return;
        }

        const auto directional_duration_64 =
            from_alias<std::int64_t>(duration_offset) + from_alias<std::int64_t>(partial_duration);
        const auto seed_duration_64 =
            is_source ? from_alias<std::int64_t>(approach_duration) - directional_duration_64
                      : from_alias<std::int64_t>(approach_duration) + directional_duration_64;
        if (!detail::isRepresentableTableDuration(seed_duration_64))
        {
            return;
        }

        const auto directional_distance = partial_distance + distance_offset;
        const auto seed_distance = is_source ? approach_distance - directional_distance
                                             : approach_distance + directional_distance;

        seeds.push_back({node,
                         EdgeWeight{static_cast<std::int32_t>(seed_weight_64)},
                         EdgeDuration{static_cast<std::int32_t>(seed_duration_64)},
                         seed_distance,
                         approach_weight});
    };

    for (const auto &phantom_node : source_candidates)
    {
        if (phantom_node.IsValidForwardSource())
        {
            try_append_seed(source_seeds,
                            phantom_node.forward_segment_id.id,
                            phantom_node.approach_weight,
                            phantom_node.forward_weight_offset,
                            phantom_node.forward_weight,
                            phantom_node.approach_duration,
                            phantom_node.forward_duration_offset,
                            phantom_node.forward_duration,
                            phantom_node.approach_distance,
                            phantom_node.forward_distance_offset,
                            phantom_node.forward_distance,
                            true);
        }
        if (phantom_node.IsValidReverseSource())
        {
            try_append_seed(source_seeds,
                            phantom_node.reverse_segment_id.id,
                            phantom_node.approach_weight,
                            phantom_node.reverse_weight_offset,
                            phantom_node.reverse_weight,
                            phantom_node.approach_duration,
                            phantom_node.reverse_duration_offset,
                            phantom_node.reverse_duration,
                            phantom_node.approach_distance,
                            phantom_node.reverse_distance_offset,
                            phantom_node.reverse_distance,
                            true);
        }
    }

    for (const auto &phantom_node : target_candidates)
    {
        if (phantom_node.IsValidForwardTarget())
        {
            try_append_seed(target_seeds,
                            phantom_node.forward_segment_id.id,
                            phantom_node.approach_weight,
                            phantom_node.forward_weight_offset,
                            phantom_node.forward_weight,
                            phantom_node.approach_duration,
                            phantom_node.forward_duration_offset,
                            phantom_node.forward_duration,
                            phantom_node.approach_distance,
                            phantom_node.forward_distance_offset,
                            phantom_node.forward_distance,
                            false);
        }
        if (phantom_node.IsValidReverseTarget())
        {
            try_append_seed(target_seeds,
                            phantom_node.reverse_segment_id.id,
                            phantom_node.approach_weight,
                            phantom_node.reverse_weight_offset,
                            phantom_node.reverse_weight,
                            phantom_node.approach_duration,
                            phantom_node.reverse_duration_offset,
                            phantom_node.reverse_duration,
                            phantom_node.approach_distance,
                            phantom_node.reverse_distance_offset,
                            phantom_node.reverse_distance,
                            false);
        }
    }

    TableSearchResult direct_best;

    auto make_result = [&](const TableSearchResult &result)
    {
        std::vector<EdgeDuration> durations(1, result.Duration);
        std::vector<EdgeDistance> distances(calculate_distance ? 1 : 0, result.Distance);
        return std::make_pair(std::move(durations), std::move(distances));
    };

    if (source_seeds.empty() || target_seeds.empty())
    {
        return make_result(direct_best);
    }

    // Identify source seeds shared with target seeds before touching TLS heaps. Overlapping source
    // seeds must NOT be inserted into the forward heap so that rejected direct same-node pairings
    // (PR #7766: source downstream of target on the same edge-based node) can still re-enter via a
    // loop detour.
    auto is_in_seeds = [](const SeedBuffer &seeds, const NodeID node)
    {
        return std::any_of(seeds.begin(),
                           seeds.end(),
                           [node](const SeedEntry &seed) { return seed.Node == node; });
    };

    SeedBuffer non_overlapping_source_seeds;
    SeedBuffer overlapping_source_seeds;

    for (const auto &seed : source_seeds)
    {
        if (is_in_seeds(target_seeds, seed.Node))
        {
            overlapping_source_seeds.push_back(seed);
        }
        else
        {
            non_overlapping_source_seeds.push_back(seed);
        }
    }

    // Evaluate direct meetings for overlapping seeds before initializing/clearing heaps.
    bool all_overlapping_accepted = true;
    for (const auto &src_seed : overlapping_source_seeds)
    {
        for (const auto &tgt_seed : target_seeds)
        {
            if (src_seed.Node == tgt_seed.Node)
            {
                const auto path_weight_64 = from_alias<std::int64_t>(src_seed.Weight) +
                                            from_alias<std::int64_t>(tgt_seed.Weight);
                const auto approach_sum_64 = from_alias<std::int64_t>(src_seed.Approach) +
                                             from_alias<std::int64_t>(tgt_seed.Approach);
                const bool rejected_downstream =
                    detail::isRepresentableTableWeight(path_weight_64) &&
                    path_weight_64 == approach_sum_64 &&
                    isSourceDownstream(src_seed.Node, source_candidates, target_candidates);
                const bool accepted =
                    !rejected_downstream && detail::updateTableMeeting(direct_best,
                                                                       src_seed.Node,
                                                                       src_seed.Weight,
                                                                       src_seed.Duration,
                                                                       src_seed.Distance,
                                                                       src_seed.Approach,
                                                                       tgt_seed.Weight,
                                                                       tgt_seed.Duration,
                                                                       tgt_seed.Distance,
                                                                       tgt_seed.Approach);
                all_overlapping_accepted = all_overlapping_accepted && accepted;
            }
        }
    }

    if (non_overlapping_source_seeds.empty() && all_overlapping_accepted &&
        direct_best.Weight != INVALID_EDGE_WEIGHT)
    {
        BOOST_ASSERT(!overlapping_source_seeds.empty());

        auto min_src_approach = overlapping_source_seeds.front().Approach;
        for (const auto &seed : overlapping_source_seeds)
        {
            min_src_approach = std::min(min_src_approach, seed.Approach);
        }

        auto min_tgt_approach = target_seeds.front().Approach;
        bool all_target_seeds_overlapping = true;
        for (const auto &seed : target_seeds)
        {
            min_tgt_approach = std::min(min_tgt_approach, seed.Approach);
            if (!is_in_seeds(overlapping_source_seeds, seed.Node))
            {
                all_target_seeds_overlapping = false;
                break;
            }
        }

        const auto min_approach_sum_64 =
            from_alias<std::int64_t>(min_src_approach) + from_alias<std::int64_t>(min_tgt_approach);
        if (all_target_seeds_overlapping &&
            from_alias<std::int64_t>(direct_best.Weight) == min_approach_sum_64)
        {
            return make_result(direct_best);
        }
    }

    engine_working_data.InitializeOrClearManyToManyBiDirectionalThreadLocalStorage(
        facade.GetNumberOfNodes(), facade.GetMaxBorderNodeID() + 1);
    auto &forward_heap = *(engine_working_data.many_to_many_heap);
    auto &reverse_heap = *(engine_working_data.many_to_many_reverse_heap);

    // Reverse heap receives all target seeds (both overlapping and non-overlapping).
    for (const auto &seed : target_seeds)
    {
        insertOrUpdate(reverse_heap,
                       seed.Node,
                       seed.Weight,
                       {seed.Node, false, seed.Duration, seed.Distance, seed.Approach});
    }

    // Forward heap Phase 1: insert all non-overlapping source seeds before Phase 2 border
    // relaxations so forced seeds never collide with uninserted seeds.
    for (const auto &seed : non_overlapping_source_seeds)
    {
        insertOrUpdate(forward_heap,
                       seed.Node,
                       seed.Weight,
                       {seed.Node, false, seed.Duration, seed.Distance, seed.Approach});
    }

    // Forward heap Phase 2: expand level-0 border edges for overlapping (forced) source seeds
    // without inserting them into forward_heap.
    for (const auto &src_seed : overlapping_source_seeds)
    {
        detail::relaxBorderEdges<FORWARD_DIRECTION>(
            facade,
            forward_heap,
            src_seed.Node,
            src_seed.Weight,
            {src_seed.Node, false, src_seed.Duration, src_seed.Distance, src_seed.Approach},
            LevelID{0});
    }

    const PhantomEndpointCandidates endpoint_candidates{source_candidates, target_candidates};
    const std::vector<NodeID> force_step_nodes;
    const auto search_result = mld::runSearch(facade,
                                              forward_heap,
                                              reverse_heap,
                                              force_step_nodes,
                                              direct_best.Weight,
                                              endpoint_candidates);

    TableSearchResult best = direct_best;
    if (search_result)
    {
        const bool search_is_better =
            calculate_distance
                ? std::tie(
                      search_result->Weight, search_result->Duration, search_result->Distance) <
                      std::tie(direct_best.Weight, direct_best.Duration, direct_best.Distance)
                : std::tie(search_result->Weight, search_result->Duration) <
                      std::tie(direct_best.Weight, direct_best.Duration);
        if (search_is_better)
        {
            best = *search_result;
        }
    }

    return make_result(best);
}

} // namespace osrm::engine::routing_algorithms::mld
