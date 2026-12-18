#include "engine/isochrone/search_geometry.hpp"

#include "engine/datafacade/datafacade_base.hpp"
#include "engine/routing_algorithms/reachability.hpp"

#include "util/coordinate_calculation.hpp"
#include "util/web_mercator.hpp"

#include <cstdint>
#include <optional>
#include <unordered_set>
#include <utility>

namespace osrm::engine::isochrone
{
namespace
{

SearchGeometry errorResult(const SearchGeometryError error) { return {{}, {}, error}; }

template <typename Metric> bool isValidCost(const Metric cost, const Metric invalid)
{ return cost >= Metric{0} && cost != invalid; }

SearchGeometryError appendSnap(const datafacade::BaseDataFacade &facade,
                               const PhantomNode &endpoint,
                               const bool forward,
                               const NodeID node,
                               std::vector<RoadLabel> &snaps)
{
    const auto geometry = facade.GetGeometryIndex(node);
    if (geometry.id == SPECIAL_GEOMETRYID || geometry.forward != forward)
        return SearchGeometryError::InvalidGeometry;

    const auto nodes = facade.GetUncompressedForwardGeometry(geometry.id);
    const auto index = endpoint.fwd_segment_position;
    if (nodes.size() <= 1 || index >= nodes.size() - 1)
        return SearchGeometryError::InvalidGeometry;

    const auto prefix_weight = forward ? endpoint.forward_weight : endpoint.reverse_weight;
    const auto prefix_duration = forward ? endpoint.forward_duration : endpoint.reverse_duration;
    if (!endpoint.location.IsValid() || !isValidCost(prefix_weight, INVALID_EDGE_WEIGHT) ||
        !isValidCost(prefix_duration, INVALID_EDGE_DURATION))
        return SearchGeometryError::InvalidLabel;

    const auto from = facade.GetCoordinateOfNode(nodes[index]);
    const auto to = facade.GetCoordinateOfNode(nodes[index + 1]);
    if (!from.IsValid() || !to.IsValid())
        return SearchGeometryError::InvalidGeometry;

    const auto fraction = util::coordinate_calculation::projectPointOnSegment(
                              util::web_mercator::fromWGS84(from),
                              util::web_mercator::fromWGS84(to),
                              util::web_mercator::fromWGS84(endpoint.location))
                              .first;
    snaps.push_back(
        {geometry,
         endpoint.approach_weight,
         endpoint.approach_duration,
         RoadPosition{index, fraction, endpoint.location, prefix_weight, prefix_duration}});
    return SearchGeometryError::None;
}

SearchGeometryError collectSnaps(const datafacade::BaseDataFacade &facade,
                                 const std::span<const PhantomNode> endpoints,
                                 const Direction direction,
                                 std::vector<RoadLabel> &snaps,
                                 std::vector<ApproachSegment> &approaches)
{
    const bool inbound = direction == Direction::Inbound;
    for (const auto &endpoint : endpoints)
    {
        const auto before = snaps.size();
        for (const bool forward : {true, false})
        {
            const auto valid =
                forward
                    ? (inbound ? endpoint.IsValidForwardTarget() : endpoint.IsValidForwardSource())
                    : (inbound ? endpoint.IsValidReverseTarget() : endpoint.IsValidReverseSource());
            if (!valid)
                continue;
            const auto node =
                forward ? endpoint.forward_segment_id.id : endpoint.reverse_segment_id.id;
            if (facade.ExcludeNode(node))
                continue;

            const auto error = appendSnap(facade, endpoint, forward, node, snaps);
            if (error != SearchGeometryError::None)
                return error;
        }
        if (snaps.size() == before)
            continue;

        if (!isValidCost(endpoint.approach_weight, INVALID_EDGE_WEIGHT) ||
            !isValidCost(endpoint.approach_duration, INVALID_EDGE_DURATION))
            return SearchGeometryError::InvalidLabel;

        // An ordinary snap has no off-road travel cost. A charged approach is retained once
        // per phantom, independently of whether its road can be reached within the cutoff.
        if (endpoint.approach_distance != EdgeDistance{0} ||
            endpoint.approach_weight != EdgeWeight{0} ||
            endpoint.approach_duration != EdgeDuration{0})
        {
            if (!endpoint.input_location.IsValid())
                return SearchGeometryError::InvalidLabel;
            const RoadPoint input{endpoint.input_location, inbound ? 1. : 0., 0., 0.};
            const RoadPoint snap{endpoint.location,
                                 inbound ? 0. : 1.,
                                 from_alias<double>(endpoint.approach_weight),
                                 from_alias<double>(endpoint.approach_duration)};
            approaches.push_back(inbound ? ApproachSegment{snap, input}
                                         : ApproachSegment{input, snap});
        }
    }
    return SearchGeometryError::None;
}

std::optional<bool>
canReachCutoff(const auto &durations, std::int64_t excess, std::size_t &remaining_probe_segments)
{
    for (const auto duration : durations)
    {
        if (remaining_probe_segments == 0)
            return std::nullopt;
        --remaining_probe_segments;
        // Do not prune based on a closed or invalid metric. The materializer handles it.
        if (duration == INVALID_SEGMENT_DURATION)
            return true;
        excess -= from_alias<std::int64_t>(duration);
        if (excess <= 0)
            return true;
    }
    return false;
}

} // namespace

SearchGeometry materializeSearchGeometry(const datafacade::BaseDataFacade &facade,
                                         const routing_algorithms::ReachabilitySearchResult &search,
                                         const std::span<const PhantomNode> endpoints,
                                         const Direction direction,
                                         const EdgeDuration maximum_duration,
                                         const SearchGeometryLimits &limits)
{
    using routing_algorithms::ReachabilitySearchStatus;
    switch (search.status)
    {
    case ReachabilitySearchStatus::SearchNodeLimitReached:
        return errorResult(SearchGeometryError::SearchNodeLimitReached);
    case ReachabilitySearchStatus::ArithmeticOverflow:
        return errorResult(SearchGeometryError::SearchArithmeticOverflow);
    case ReachabilitySearchStatus::Complete:
        break;
    }

    if (!isValidCost(maximum_duration, INVALID_EDGE_DURATION))
        return errorResult(SearchGeometryError::InvalidCutoff);
    const auto max_records = limits.MaximumInputRecords;
    if (search.nodes.size() > max_records ||
        search.competitors.size() > max_records - search.nodes.size() ||
        endpoints.size() > max_records - search.nodes.size() - search.competitors.size())
        return errorResult(SearchGeometryError::InputLimitReached);

    std::vector<RoadLabel> snaps;
    std::vector<ApproachSegment> approaches;
    const auto snap_error = collectSnaps(facade, endpoints, direction, snaps, approaches);
    if (snap_error != SearchGeometryError::None)
        return errorResult(snap_error);

    std::unordered_set<PackedGeometryID> candidates;
    for (const auto &snap : snaps)
        if (snap.Duration <= maximum_duration)
            candidates.insert(snap.Geometry.id);

    auto remaining_probe_segments = limits.MaximumProbeSegments;
    const auto cutoff = from_alias<std::int64_t>(maximum_duration);
    for (const auto *cohort : {&search.nodes, &search.competitors})
    {
        for (const auto &entry : *cohort)
        {
            const auto geometry = facade.GetGeometryIndex(entry.node);
            if (geometry.id == SPECIAL_GEOMETRYID)
                return errorResult(SearchGeometryError::InvalidGeometry);
            if (entry.weight == INVALID_EDGE_WEIGHT || entry.duration == INVALID_EDGE_DURATION)
                return errorResult(SearchGeometryError::InvalidLabel);
            if (entry.duration <= maximum_duration)
            {
                candidates.insert(geometry.id);
            }
            else if (direction == Direction::Inbound && !candidates.contains(geometry.id))
            {
                // Inbound labels are anchored at the legal start. The suffix can meet the
                // cutoff even when the start cannot. Use the same segment durations as the
                // materializer, not the graph-node cache or a duration tie-breaker.
                const auto excess = from_alias<std::int64_t>(entry.duration) - cutoff;
                const auto reaches =
                    geometry.forward
                        ? canReachCutoff(facade.GetUncompressedForwardDurations(geometry.id),
                                         excess,
                                         remaining_probe_segments)
                        : canReachCutoff(facade.GetUncompressedReverseDurations(geometry.id),
                                         excess,
                                         remaining_probe_segments);
                if (!reaches)
                    return errorResult(SearchGeometryError::ProbeLimitReached);
                if (*reaches)
                    candidates.insert(geometry.id);
            }
        }
    }

    // Selection is by physical road, not by its edge-based node or duration bucket. Expanding
    // both directions and all retained labels preserves any competitors on the same segments.
    if (candidates.empty())
        return {{}, std::move(approaches)};

    std::vector<RoadLabel> labels;
    for (const auto *cohort : {&search.nodes, &search.competitors})
    {
        for (const auto &entry : *cohort)
        {
            const auto geometry = facade.GetGeometryIndex(entry.node);
            if (candidates.contains(geometry.id))
                labels.push_back({geometry, entry.weight, entry.duration});
        }
    }
    for (const auto &snap : snaps)
        if (candidates.contains(snap.Geometry.id))
            labels.push_back(snap);

    auto roads =
        materializeRoadGeometry(facade, labels, direction, limits.MaximumMaterializedSegments);
    switch (roads.Error)
    {
    case GeometryError::None:
        return {std::move(roads.Segments), std::move(approaches)};
    case GeometryError::InvalidLabel:
        return errorResult(SearchGeometryError::InvalidLabel);
    case GeometryError::InvalidGeometry:
        return errorResult(SearchGeometryError::InvalidGeometry);
    case GeometryError::SegmentLimitReached:
        return errorResult(SearchGeometryError::MaterializationLimitReached);
    }
    return errorResult(SearchGeometryError::InvalidGeometry);
}

} // namespace osrm::engine::isochrone
