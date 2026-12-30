#include "engine/routing_algorithms/many_to_many.hpp"
#include "engine/routing_algorithms/routing_base_mld.hpp"

#include <boost/assert.hpp>
#include <boost/container/small_vector.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace osrm::engine::routing_algorithms::mld
{
namespace
{
struct Seed
{
    NodeID Node;
    EdgeWeight Weight;
    ManyToManyMultiLayerDijkstraHeapData Data;
    bool Overlaps = false;
};

struct Seeds
{
    boost::container::small_vector<Seed, 8> Entries;
    EdgeWeight MinApproach = INVALID_EDGE_WEIGHT;
};

Seeds makeSeeds(const PhantomNodeCandidates &candidates, const bool source)
{
    Seeds seeds;
    for (const auto &phantom : candidates)
    {
        if (phantom.approach_weight < EdgeWeight{0} ||
            phantom.approach_weight == INVALID_EDGE_WEIGHT ||
            phantom.approach_duration == MAXIMAL_EDGE_DURATION)
            continue;

        // Widen before adding offsets. The approach is charged in both directions.
        const auto append = [&](const NodeID node,
                                EdgeWeight weight,
                                EdgeWeight weight_offset,
                                EdgeDuration duration,
                                EdgeDuration duration_offset,
                                EdgeDistance distance)
        {
            if (weight == INVALID_EDGE_WEIGHT || duration == MAXIMAL_EDGE_DURATION)
                return;
            const auto signed_cost = [source](auto approach, auto offset, auto partial)
            {
                const auto cost =
                    from_alias<std::int64_t>(offset) + from_alias<std::int64_t>(partial);
                return from_alias<std::int64_t>(approach) + (source ? -cost : cost);
            };
            const auto seed_weight = signed_cost(phantom.approach_weight, weight_offset, weight);
            const auto seed_duration =
                signed_cost(phantom.approach_duration, duration_offset, duration);
            if (!detail::isRepresentableTableWeight(seed_weight) ||
                !detail::isRepresentableTableDuration(seed_duration))
                return;
            const auto length = source ? phantom.approach_distance - distance
                                       : phantom.approach_distance + distance;
            seeds.Entries.push_back(
                {node,
                 to_alias<EdgeWeight>(seed_weight),
                 {node, to_alias<EdgeDuration>(seed_duration), length, phantom.approach_weight}});
            seeds.MinApproach = std::min(seeds.MinApproach, phantom.approach_weight);
        };
        if (source ? phantom.IsValidForwardSource() : phantom.IsValidForwardTarget())
            append(phantom.forward_segment_id.id,
                   phantom.forward_weight,
                   phantom.forward_weight_offset,
                   phantom.forward_duration,
                   phantom.forward_duration_offset,
                   phantom.GetForwardDistance());
        if (source ? phantom.IsValidReverseSource() : phantom.IsValidReverseTarget())
            append(phantom.reverse_segment_id.id,
                   phantom.reverse_weight,
                   phantom.reverse_weight_offset,
                   phantom.reverse_duration,
                   phantom.reverse_duration_offset,
                   phantom.GetReverseDistance());
    }
    return seeds;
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
    BOOST_ASSERT(source_index < candidates_list.size());
    BOOST_ASSERT(target_index < candidates_list.size());
    const PhantomEndpointCandidates endpoints{candidates_list[source_index],
                                              candidates_list[target_index]};
    auto sources = makeSeeds(endpoints.source_phantoms, true);
    auto targets = makeSeeds(endpoints.target_phantoms, false);

    SearchResult best;
    const auto result = [&]
    {
        return std::make_pair(std::vector<EdgeDuration>{best.Duration},
                              std::vector<EdgeDistance>(calculate_distance ? 1 : 0, best.Distance));
    };
    if (sources.Entries.empty() || targets.Entries.empty())
        return result();

    // Check direct meetings before allocating either heap.
    bool all_accepted = true;
    for (auto &source : sources.Entries)
    {
        for (auto &target : targets.Entries)
        {
            if (source.Node != target.Node)
                continue;
            source.Overlaps = target.Overlaps = true;
            const auto weight =
                from_alias<std::int64_t>(source.Weight) + from_alias<std::int64_t>(target.Weight);
            const auto approach = from_alias<std::int64_t>(source.Data.approach) +
                                  from_alias<std::int64_t>(target.Data.approach);
            if ((weight == approach && isSourceDownstream(source.Node,
                                                          endpoints.source_phantoms,
                                                          endpoints.target_phantoms)) ||
                !detail::updateTableMeeting(
                    best, source.Node, source.Weight, source.Data, target.Weight, target.Data))
                all_accepted = false;
        }
    }

    const auto all_shared = [](const Seeds &seeds)
    {
        return std::all_of(
            seeds.Entries.begin(), seeds.Entries.end(), [](const Seed &s) { return s.Overlaps; });
    };
    if (all_accepted && best.Middle != SPECIAL_NODEID && all_shared(sources) &&
        all_shared(targets) &&
        from_alias<std::int64_t>(best.Weight) == from_alias<std::int64_t>(sources.MinApproach) +
                                                     from_alias<std::int64_t>(targets.MinApproach))
        return result();

    engine_working_data.InitializeOrClearManyToManyBiDirectionalThreadLocalStorage(
        facade.GetNumberOfNodes(), facade.GetMaxBorderNodeID() + 1);
    auto &forward = *engine_working_data.many_to_many_heap;
    auto &reverse = *engine_working_data.many_to_many_reverse_heap;
    for (const auto &seed : targets.Entries)
        insertOrUpdate(reverse, seed.Node, seed.Weight, seed.Data);
    for (const auto &seed : sources.Entries)
        if (!seed.Overlaps)
            insertOrUpdate(forward, seed.Node, seed.Weight, seed.Data);

    // Leave shared sources unvisited so a same-edge detour can return to its start.
    for (const auto &seed : sources.Entries)
        if (seed.Overlaps)
            detail::relaxBorderEdges<FORWARD_DIRECTION>(
                facade, forward, seed.Node, seed.Weight, seed.Data, LevelID{0}, nullptr);

    if (const auto path = runSearch(facade, forward, reverse, {}, best.Weight, endpoints);
        path && path->metrics() < best.metrics())
        best = *path;
    return result();
}
} // namespace osrm::engine::routing_algorithms::mld
