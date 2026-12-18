#ifndef OSRM_ENGINE_ISOCHRONE_ROAD_GRID_HPP
#define OSRM_ENGINE_ISOCHRONE_ROAD_GRID_HPP

#include "engine/isochrone/cell_contours.hpp"
#include "engine/isochrone/search_geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace osrm::engine::isochrone
{

struct RoadGrid
{
    util::FloatCoordinate Reference;
    double LongitudeScale;
    double CellSize;
    std::int64_t OriginX;
    std::int64_t OriginY;
    std::size_t Width;
    std::size_t Height;
    std::vector<double> Durations;

    util::FloatCoordinate coordinateAt(GridPoint point) const;
};

struct RasterLimits
{
    std::size_t MaximumCells;
    std::size_t MaximumSteps;
};

enum class RasterError : std::uint8_t
{
    None,
    InvalidInput,
    UnsupportedExtent,
    CellLimitReached,
    StepLimitReached
};

struct RasterResult
{
    RoadGrid Grid{};
    RasterError Error = RasterError::None;
};

// Reconcile labels on the same physical segment by profile weight before duration clipping.
// Equal weights retain input order. Cells store the shortest selected duration (deciseconds)
// or infinity. Cell boundaries are aligned relative to reference, independent of extent.
// The step limit bounds records, reconciliation and cell writes; failures return no grid.
RasterResult rasterizeRoads(std::span<const RoadSegment> roads,
                            std::span<const ApproachSegment> approaches,
                            util::Coordinate reference,
                            double cell_size,
                            EdgeDuration cutoff,
                            const RasterLimits &limits);

} // namespace osrm::engine::isochrone

#endif // OSRM_ENGINE_ISOCHRONE_ROAD_GRID_HPP
