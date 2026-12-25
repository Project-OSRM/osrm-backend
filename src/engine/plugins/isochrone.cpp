#include "engine/plugins/isochrone.hpp"

#include "engine/api/isochrone_parameters.hpp"
#include "engine/area_snapping.hpp"
#include "engine/datafacade.hpp"
#include "engine/engine_config.hpp"
#include "engine/isochrone/road_grid.hpp"
#include "engine/routing_algorithms/reachability.hpp"

#include "util/json_container.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>

namespace osrm::engine::plugins
{
namespace
{

namespace json = util::json;
using isochrone::Direction;
using isochrone::SearchGeometry;
using isochrone::SearchGeometryError;

constexpr std::size_t MAX_CONTOURS = 8;
constexpr double MAX_DURATION_SECONDS = 3600.;
constexpr std::size_t MAX_ENDPOINTS = 1024;
constexpr std::size_t MAX_PROBE_SEGMENTS = 20'000'000;
constexpr std::size_t MAX_MATERIALIZED_SEGMENTS = 500'000;
constexpr std::size_t MAX_RASTER_STEPS = 5'000'000;

Status error(json::Object &result, const char *code, const char *message)
{
    result.values = {{"code", code}, {"message", message}};
    return Status::Error;
}

EdgeDuration durationCutoff(const double seconds)
{ return to_alias<EdgeDuration>(std::floor(seconds * 10.)); }

bool usableSnap(const datafacade::BaseDataFacade &facade,
                const PhantomNode &phantom,
                const Direction direction)
{
    return ((direction == Direction::Outbound ? phantom.IsValidForwardSource()
                                              : phantom.IsValidForwardTarget()) &&
            !facade.ExcludeNode(phantom.forward_segment_id.id)) ||
           ((direction == Direction::Outbound ? phantom.IsValidReverseSource()
                                              : phantom.IsValidReverseTarget()) &&
            !facade.ExcludeNode(phantom.reverse_segment_id.id));
}

PhantomNodeCandidates snapEndpoint(const datafacade::BaseDataFacade &facade,
                                   const api::IsochroneParameters &params,
                                   const Direction direction,
                                   const double default_radius)
{
    const auto coordinate = params.coordinates.front();
    const auto approach = params.approaches.empty()
                              ? Approach::UNRESTRICTED
                              : params.approaches.front().value_or(Approach::UNRESTRICTED);
    const auto radius = params.radiuses.empty() || !params.radiuses.front()
                            ? (default_radius < 0. ? std::nullopt : std::optional(default_radius))
                            : params.radiuses.front();
    const auto bearing = params.bearings.empty() ? std::nullopt : params.bearings.front();
    const auto role = direction == Direction::Outbound ? area::ApproachRole::Departure
                                                       : area::ApproachRole::Arrival;
    auto candidates =
        bearing ? std::nullopt : area::SnapInsideOpenArea(facade, coordinate, approach, role);
    if (candidates)
    {
        std::erase_if(*candidates,
                      [&](const PhantomNode &phantom)
                      {
                          return !usableSnap(facade, phantom, direction) ||
                                 (radius &&
                                  from_alias<double>(phantom.approach_distance) > *radius);
                      });
        if (!candidates->empty())
            return std::move(*candidates);
    }

    auto [nearest, alternative] = facade.NearestCandidatesWithAlternativeFromBigComponent(
        coordinate,
        radius,
        bearing,
        approach,
        params.snapping == api::BaseParameters::SnappingType::Any);
    const auto filter = [&](PhantomNodeCandidates &candidates)
    {
        std::erase_if(candidates,
                      [&](const PhantomNode &phantom)
                      { return !usableSnap(facade, phantom, direction); });
    };
    filter(nearest);
    if (!nearest.empty())
        return nearest;
    filter(alternative);
    return alternative;
}

SearchGeometry
searchAndMaterialize(SearchEngineData<routing_algorithms::mld::Algorithm> &working_data,
                     const DataFacade<routing_algorithms::mld::Algorithm> &facade,
                     const PhantomNodeCandidates &endpoints,
                     const Direction direction,
                     const EdgeDuration cutoff,
                     const std::size_t max_search_nodes)
{
    using routing_algorithms::mld::reachabilitySearch;
    const auto search =
        direction == Direction::Outbound
            ? reachabilitySearch<true>(working_data, facade, endpoints, cutoff, max_search_nodes)
            : reachabilitySearch<false>(working_data, facade, endpoints, cutoff, max_search_nodes);
    return isochrone::materializeSearchGeometry(
        facade,
        search,
        endpoints,
        direction,
        cutoff,
        {max_search_nodes + MAX_ENDPOINTS, MAX_PROBE_SEGMENTS, MAX_MATERIALIZED_SEGMENTS});
}

Status geometryError(const SearchGeometryError status, json::Object &result)
{
    switch (status)
    {
    case SearchGeometryError::SearchNodeLimitReached:
        return error(result, "TooBig", "Isochrone search exceeded the search node limit.");
    case SearchGeometryError::InputLimitReached:
    case SearchGeometryError::ProbeLimitReached:
    case SearchGeometryError::MaterializationLimitReached:
        return error(result, "TooBig", "Isochrone geometry exceeded a work limit.");
    case SearchGeometryError::SearchArithmeticOverflow:
        return error(result, "InternalError", "Isochrone search costs overflowed.");
    case SearchGeometryError::InvalidCutoff:
    case SearchGeometryError::InvalidLabel:
    case SearchGeometryError::InvalidGeometry:
    case SearchGeometryError::None:
        return error(result, "InternalError", "Could not materialize isochrone geometry.");
    }
    return error(result, "InternalError", "Unknown isochrone geometry error.");
}

Status rasterError(const isochrone::RasterError status, json::Object &result)
{
    switch (status)
    {
    case isochrone::RasterError::UnsupportedExtent:
        return error(result, "NotImplemented", "Isochrone grids cannot wrap or reach a pole.");
    case isochrone::RasterError::CellLimitReached:
        return error(result, "TooBig", "Isochrone grid exceeded the cell limit.");
    case isochrone::RasterError::StepLimitReached:
        return error(result, "TooBig", "Isochrone rasterization exceeded the work limit.");
    case isochrone::RasterError::InvalidInput:
    case isochrone::RasterError::None:
        return error(result, "InternalError", "Could not rasterize isochrone geometry.");
    }
    return error(result, "InternalError", "Unknown isochrone rasterization error.");
}

json::Array renderRing(const isochrone::RoadGrid &grid, const isochrone::GridRing &ring)
{
    json::Array coordinates;
    coordinates.values.reserve(ring.size());
    for (const auto point : ring)
    {
        const auto coordinate = grid.coordinateAt(point);
        coordinates.values.emplace_back(
            json::Array{{from_alias<double>(coordinate.lon), from_alias<double>(coordinate.lat)}});
    }
    return coordinates;
}

json::Object renderFeature(const isochrone::RoadGrid &grid,
                           const std::span<const isochrone::GridPolygon> polygons,
                           const bool filled,
                           const double seconds)
{
    json::Array coordinates;
    for (const auto &polygon : polygons)
    {
        json::Array rings;
        auto &output = filled ? rings : coordinates;
        output.values.push_back(renderRing(grid, polygon.outer));
        for (const auto &hole : polygon.holes)
            output.values.push_back(renderRing(grid, hole));
        if (filled)
            coordinates.values.push_back(std::move(rings));
    }
    json::Object geometry{{{"type", filled ? "MultiPolygon" : "MultiLineString"},
                           {"coordinates", std::move(coordinates)}}};
    json::Object properties{
        {{"contour_seconds", seconds},
         {"effective_contour_seconds", from_alias<double>(durationCutoff(seconds)) / 10.}}};
    return {{{"type", "Feature"},
             {"geometry", std::move(geometry)},
             {"properties", std::move(properties)}}};
}

Status renderResponse(const isochrone::RoadGrid &grid,
                      const api::IsochroneParameters &params,
                      std::size_t remaining_coordinates,
                      json::Object &result)
{
    json::Array features;
    features.values.reserve(params.contours_seconds.size());
    for (const auto seconds : params.contours_seconds)
    {
        const auto polygons =
            isochrone::buildCellContours(grid.Durations,
                                         grid.Width,
                                         grid.Height,
                                         from_alias<double>(durationCutoff(seconds)),
                                         remaining_coordinates);
        if (!polygons)
            return error(result, "TooBig", "Isochrone response exceeded the coordinate limit.");
        for (const auto &polygon : *polygons)
        {
            remaining_coordinates -= polygon.outer.size();
            for (const auto &hole : polygon.holes)
                remaining_coordinates -= hole.size();
        }
        features.values.push_back(renderFeature(grid, *polygons, params.polygons, seconds));
    }
    result.values = {
        {"code", "Ok"}, {"type", "FeatureCollection"}, {"features", std::move(features)}};
    return Status::Ok;
}

} // namespace

IsochronePlugin::IsochronePlugin(const EngineConfig &config)
    : m_max_search_nodes(config.max_isochrone_search_nodes),
      m_max_grid_cells(config.max_isochrone_grid_cells),
      m_max_output_coordinates(config.max_isochrone_output_coordinates),
      m_default_radius(config.default_radius)
{
}

Status
IsochronePlugin::handleRequest(SearchEngineData<routing_algorithms::mld::Algorithm> &working_data,
                               const DataFacade<routing_algorithms::mld::Algorithm> *facade,
                               const api::IsochroneParameters &params,
                               json::Object &result) const
{
    if (params.contours_seconds.size() > MAX_CONTOURS)
        return error(result, "TooBig", "Isochrone requests support at most eight thresholds.");
    if (!params.isValid())
        return error(
            result, "InvalidOptions", "Invalid isochrone coordinates, thresholds or options.");
    const auto seconds = *std::ranges::max_element(params.contours_seconds);
    if (seconds > MAX_DURATION_SECONDS)
        return error(result, "TooBig", "Isochrone thresholds cannot exceed 3600 seconds.");
    if (!facade)
        return error(result, "InvalidValue", "Exclude flag combination is not supported.");
    if (m_max_search_nodes <= 0 || m_max_grid_cells <= 0 || m_max_output_coordinates <= 0)
        return error(result, "InvalidOptions", "Isochrone limits must be positive.");

    const auto direction = params.direction == api::IsochroneParameters::Direction::Outbound
                               ? Direction::Outbound
                               : Direction::Inbound;
    const auto endpoints = snapEndpoint(*facade, params, direction, m_default_radius);
    if (endpoints.empty())
        return error(
            result, "NoSegment", "No routable snap for the requested isochrone direction.");
    if (endpoints.size() > MAX_ENDPOINTS)
        return error(result, "TooBig", "Isochrone snapping exceeded the candidate limit.");

    const auto cutoff = durationCutoff(seconds);
    const auto search_nodes =
        std::min(static_cast<unsigned>(m_max_search_nodes), facade->GetNumberOfNodes());
    const auto geometry =
        searchAndMaterialize(working_data, *facade, endpoints, direction, cutoff, search_nodes);
    if (geometry.Error != SearchGeometryError::None)
        return geometryError(geometry.Error, result);

    const auto raster =
        isochrone::rasterizeRoads(geometry.Segments,
                                  geometry.Approaches,
                                  params.coordinates.front(),
                                  params.cell_size,
                                  cutoff,
                                  {static_cast<std::size_t>(m_max_grid_cells), MAX_RASTER_STEPS});
    if (raster.Error != isochrone::RasterError::None)
        return rasterError(raster.Error, result);
    return renderResponse(
        raster.Grid, params, static_cast<std::size_t>(m_max_output_coordinates), result);
}

} // namespace osrm::engine::plugins
