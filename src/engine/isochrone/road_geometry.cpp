#include "engine/isochrone/road_geometry.hpp"

#include "engine/datafacade/datafacade_base.hpp"

#include <boost/assert.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace osrm::engine::isochrone
{
namespace
{

GeometryError materializeRoad(const datafacade::BaseDataFacade &facade,
                              const RoadLabel &label,
                              const Direction direction,
                              const auto &nodes,
                              const auto &weights,
                              const auto &durations,
                              std::size_t &remaining_visits,
                              std::vector<RoadSegment> &segments)
{
    const auto count = weights.size();
    if (count == 0 || count > std::numeric_limits<unsigned>::max() || count != durations.size() ||
        nodes.empty() || count != nodes.size() - 1)
        return GeometryError::InvalidGeometry;

    const bool inbound = direction == Direction::Inbound;
    const auto &position = label.Position;
    if (position &&
        (position->SegmentIndex >= count || !position->Coordinate.IsValid() ||
         !std::isfinite(position->Fraction) || position->Fraction < 0. || position->Fraction > 1.))
        return GeometryError::InvalidLabel;

    const auto snap_index = position ? (label.Geometry.forward ? position->SegmentIndex
                                                               : count - 1 - position->SegmentIndex)
                                     : 0;
    const bool from_snap_backwards = position && inbound;
    const auto visits = from_snap_backwards ? snap_index + 1 : count - snap_index;
    const auto begin = segments.size();
    const auto first_fraction = label.Geometry.forward ? 0. : 1.;
    const auto last_fraction = 1. - first_fraction;
    const auto cost_sign = inbound && !position ? -1. : 1.;
    auto weight = from_alias<double>(label.Weight);
    auto duration = from_alias<double>(label.Duration);
    auto coordinate = position ? position->Coordinate : facade.GetCoordinateOfNode(nodes.front());
    if (!coordinate.IsValid())
        return GeometryError::InvalidGeometry;

    for (std::size_t i = 0; i < visits; ++i)
    {
        if (remaining_visits == 0)
            return GeometryError::SegmentLimitReached;
        --remaining_visits;

        const auto index = from_snap_backwards ? snap_index - i : snap_index + i;
        const auto segment_weight = weights[static_cast<std::ptrdiff_t>(index)];
        if (segment_weight == INVALID_SEGMENT_WEIGHT)
        {
            // An outbound arrival can reach the entrance to a road with a later closure.
            // An inbound network label needs the whole road to reach the continuation.
            if (inbound && !position)
                segments.resize(begin);
            break;
        }
        const auto segment_duration = durations[static_cast<std::ptrdiff_t>(index)];
        if (segment_duration == INVALID_SEGMENT_DURATION)
            return GeometryError::InvalidGeometry;

        auto travel_weight = from_alias<double>(segment_weight);
        auto travel_duration = from_alias<double>(segment_duration);
        const auto at_snap = position && i == 0;
        if (at_snap)
        {
            const auto prefix_weight = from_alias<double>(position->PrefixWeight);
            const auto prefix_duration = from_alias<double>(position->PrefixDuration);
            if (prefix_weight < 0. || prefix_duration < 0. || prefix_weight > travel_weight ||
                prefix_duration > travel_duration)
                return GeometryError::InvalidLabel;
            travel_weight = inbound ? prefix_weight : travel_weight - prefix_weight;
            travel_duration = inbound ? prefix_duration : travel_duration - prefix_duration;
        }

        const auto next_coordinate =
            facade.GetCoordinateOfNode(nodes[from_snap_backwards ? index : index + 1]);
        if (!next_coordinate.IsValid())
            return GeometryError::InvalidGeometry;

        const auto next_weight = weight + cost_sign * travel_weight;
        const auto next_duration = duration + cost_sign * travel_duration;
        const auto segment_index = label.Geometry.forward ? index : count - 1 - index;
        const RoadPoint current{coordinate,
                                at_snap ? position->Fraction
                                        : (from_snap_backwards ? last_fraction : first_fraction),
                                weight,
                                duration};
        const RoadPoint next{next_coordinate,
                             from_snap_backwards ? first_fraction : last_fraction,
                             next_weight,
                             next_duration};
        segments.push_back({label.Geometry.id,
                            static_cast<unsigned>(segment_index),
                            from_snap_backwards ? next : current,
                            from_snap_backwards ? current : next});
        coordinate = next_coordinate;
        weight = next_weight;
        duration = next_duration;
    }
    if (from_snap_backwards)
        std::reverse(segments.begin() + static_cast<std::ptrdiff_t>(begin), segments.end());
    return GeometryError::None;
}

util::Coordinate
interpolateCoordinate(const util::Coordinate from, const util::Coordinate to, const double fraction)
{
    const auto from_lon = from_alias<double>(from.lon);
    const auto to_lon = from_alias<double>(to.lon);
    constexpr auto half_turn = 180. * COORDINATE_PRECISION;
    constexpr auto turn = 2. * half_turn;
    // Interpolate along the short arc when the stored segment crosses the antimeridian.
    auto lon = from_lon + fraction * std::remainder(to_lon - from_lon, turn);
    if (lon > half_turn)
        lon -= turn;
    else if (lon < -half_turn)
        lon += turn;
    const auto lat = std::lerp(from_alias<double>(from.lat), from_alias<double>(to.lat), fraction);
    return {FixedLongitude{static_cast<int>(std::round(lon))},
            FixedLatitude{static_cast<int>(std::round(lat))}};
}

} // namespace

RoadGeometry materializeRoadGeometry(const datafacade::BaseDataFacade &facade,
                                     const std::span<const RoadLabel> labels,
                                     const Direction direction,
                                     const std::size_t maximum_segments)
{
    RoadGeometry result;
    auto remaining_visits = maximum_segments;
    for (const auto &label : labels)
    {
        const auto id = label.Geometry.id;
        if (id == SPECIAL_GEOMETRYID || label.Weight == INVALID_EDGE_WEIGHT ||
            label.Duration == INVALID_EDGE_DURATION)
            return {{}, GeometryError::InvalidLabel};

        const auto error = label.Geometry.forward
                               ? materializeRoad(facade,
                                                 label,
                                                 direction,
                                                 facade.GetUncompressedForwardGeometry(id),
                                                 facade.GetUncompressedForwardWeights(id),
                                                 facade.GetUncompressedForwardDurations(id),
                                                 remaining_visits,
                                                 result.Segments)
                               : materializeRoad(facade,
                                                 label,
                                                 direction,
                                                 facade.GetUncompressedReverseGeometry(id),
                                                 facade.GetUncompressedReverseWeights(id),
                                                 facade.GetUncompressedReverseDurations(id),
                                                 remaining_visits,
                                                 result.Segments);
        if (error != GeometryError::None)
            return {{}, error};
    }
    return result;
}

std::optional<RoadSegment> clipRoadSegment(RoadSegment segment, const EdgeDuration cutoff)
{
    BOOST_ASSERT(cutoff >= EdgeDuration{0} && cutoff != INVALID_EDGE_DURATION);
    const auto maximum = from_alias<double>(cutoff);
    const auto first_inside = segment.First.Duration <= maximum;
    const auto last_inside = segment.Last.Duration <= maximum;
    if (!first_inside && !last_inside)
        return std::nullopt;
    if (first_inside != last_inside)
    {
        const auto &inside = first_inside ? segment.First : segment.Last;
        auto &outside = first_inside ? segment.Last : segment.First;
        if (inside.Duration == maximum)
        {
            outside = inside;
        }
        else
        {
            const auto fraction =
                (maximum - inside.Duration) / (outside.Duration - inside.Duration);
            outside = {interpolateCoordinate(inside.Coordinate, outside.Coordinate, fraction),
                       std::lerp(inside.Fraction, outside.Fraction, fraction),
                       std::lerp(inside.Weight, outside.Weight, fraction),
                       maximum};
        }
    }
    return segment;
}

} // namespace osrm::engine::isochrone
