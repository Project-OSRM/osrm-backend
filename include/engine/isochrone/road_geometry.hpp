#ifndef OSRM_ENGINE_ISOCHRONE_ROAD_GEOMETRY_HPP
#define OSRM_ENGINE_ISOCHRONE_ROAD_GEOMETRY_HPP

#include "util/coordinate.hpp"
#include "util/typedefs.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace osrm::engine::datafacade
{
class BaseDataFacade;
}

namespace osrm::engine::isochrone
{

enum class Direction : std::uint8_t
{
    Outbound,
    Inbound
};

struct RoadPosition
{
    // Index and fraction in the stored forward geometry, even for a reverse road label.
    unsigned SegmentIndex;
    double Fraction;
    util::Coordinate Coordinate;
    // Exact costs from the start of this segment in legal travel order to the snap. Do not
    // recompute them from Fraction: snapping has already rounded them to internal units.
    EdgeWeight PrefixWeight;
    EdgeDuration PrefixDuration;
};

struct RoadLabel
{
    GeometryID Geometry;
    // A network label is anchored at the first coordinate in legal road order for either
    // query direction. A partial label is anchored at the snap (including any approach cost).
    EdgeWeight Weight;
    EdgeDuration Duration;
    std::optional<RoadPosition> Position = std::nullopt;
};

struct RoadPoint
{
    util::Coordinate Coordinate;
    double Fraction;
    double Weight;
    double Duration;
};

struct RoadSegment
{
    // Alternatives on the same physical segment share this key even in opposite directions.
    PackedGeometryID Geometry;
    unsigned SegmentIndex;
    RoadPoint First;
    RoadPoint Last;
};

enum class GeometryError : std::uint8_t
{
    None,
    InvalidLabel,
    InvalidGeometry,
    SegmentLimitReached
};

struct RoadGeometry
{
    std::vector<RoadSegment> Segments;
    GeometryError Error = GeometryError::None;
};

// Expands alternatives in input order without choosing a winner or applying a cutoff. Segments
// within each label are in legal travel order, with signed costs in OSRM's internal units
// (durations in deciseconds). Geometry IDs must belong to the supplied facade. The budget counts
// segment visits, including blocked segments; on error there is no partial output.
RoadGeometry materializeRoadGeometry(const datafacade::BaseDataFacade &facade,
                                     std::span<const RoadLabel> labels,
                                     Direction direction,
                                     std::size_t maximum_segments);

// Clip an already selected segment/interval to an inclusive elapsed-duration cutoff. Clipping
// alternatives before selecting by profile weight would discard out-of-cutoff competitors.
std::optional<RoadSegment> clipRoadSegment(RoadSegment segment, EdgeDuration cutoff);

} // namespace osrm::engine::isochrone

#endif // OSRM_ENGINE_ISOCHRONE_ROAD_GEOMETRY_HPP
