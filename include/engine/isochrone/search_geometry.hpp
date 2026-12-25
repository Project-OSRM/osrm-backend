#ifndef OSRM_ENGINE_ISOCHRONE_SEARCH_GEOMETRY_HPP
#define OSRM_ENGINE_ISOCHRONE_SEARCH_GEOMETRY_HPP

#include "engine/isochrone/road_geometry.hpp"
#include "engine/phantom_node.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace osrm::engine::routing_algorithms
{
struct ReachabilitySearchResult;
}

namespace osrm::engine::isochrone
{

struct SearchGeometryLimits
{
    std::size_t MaximumInputRecords;
    std::size_t MaximumProbeSegments;
    std::size_t MaximumMaterializedSegments;
};

struct ApproachSegment
{
    RoadPoint First;
    RoadPoint Last;
};

enum class SearchGeometryError : std::uint8_t
{
    None,
    SearchNodeLimitReached,
    SearchArithmeticOverflow,
    InvalidCutoff,
    InvalidLabel,
    InvalidGeometry,
    InputLimitReached,
    ProbeLimitReached,
    MaterializationLimitReached
};

struct SearchGeometry
{
    std::vector<RoadSegment> Segments;
    std::vector<ApproachSegment> Approaches;
    SearchGeometryError Error = SearchGeometryError::None;
};

// Adapt a completed native MLD search using the same facade, endpoint candidates and direction.
// Keep all alternatives on roads that could contribute at the maximum cutoff. Returned road
// segments are not clipped or reconciled by weight. Approaches are separate off-road connections
// in legal travel order. Input records count both search vectors and all supplied phantoms;
// inbound duration probes and materialization have separate segment-visit limits.
// No segments or approaches are returned on error.
SearchGeometry materializeSearchGeometry(const datafacade::BaseDataFacade &facade,
                                         const routing_algorithms::ReachabilitySearchResult &search,
                                         std::span<const PhantomNode> endpoints,
                                         Direction direction,
                                         EdgeDuration maximum_duration,
                                         const SearchGeometryLimits &limits);

} // namespace osrm::engine::isochrone

#endif // OSRM_ENGINE_ISOCHRONE_SEARCH_GEOMETRY_HPP
