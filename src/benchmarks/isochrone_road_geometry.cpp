#include "engine/isochrone/road_geometry.hpp"

#include "engine/api/base_parameters.hpp"
#include "engine/datafacade_provider.hpp"
#include "engine/isochrone/cell_contours.hpp"
#include "engine/isochrone/road_grid.hpp"
#include "engine/isochrone/search_geometry.hpp"
#include "engine/routing_algorithms/reachability.hpp"

#include "storage/storage_config.hpp"
#include "osrm/engine_config.hpp"
#include "osrm/isochrone_parameters.hpp"
#include "osrm/osrm.hpp"

#include "util/json_renderer.hpp"
#include "util/meminfo.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <string_view>
#include <vector>

namespace
{

using osrm::engine::DataFacade;
using osrm::engine::PhantomNodeCandidates;
using osrm::engine::SearchEngineData;
using osrm::engine::isochrone::Direction;
using osrm::engine::isochrone::GeometryError;
using osrm::engine::isochrone::materializeSearchGeometry;
using osrm::engine::isochrone::RoadLabel;
using osrm::engine::isochrone::RoadSegment;
using osrm::engine::isochrone::SearchGeometryError;
using osrm::engine::isochrone::SearchGeometryLimits;
using osrm::engine::routing_algorithms::mld::Algorithm;
using osrm::engine::routing_algorithms::mld::reachabilitySearch;

std::optional<double> parseCoordinate(const char *text, const double bound)
{
    std::istringstream input{text};
    input.imbue(std::locale::classic());
    double value;
    if (!(input >> value) || !input.eof() || !std::isfinite(value) || std::abs(value) > bound)
        return std::nullopt;
    return value;
}

int measureContours()
{
    using Clock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::duration<double, std::milli>;
    constexpr std::size_t width = 1200;
    constexpr std::size_t height = 1000;
    std::vector<double> values(width * height, std::numeric_limits<double>::infinity());
    for (std::size_t y = 100; y < height - 100; ++y)
        for (std::size_t x = 100; x < width - 100; ++x)
            if (x % 24 < 4 || y % 24 < 4)
                values[y * width + x] = 0.;

    std::cout << "cells,coordinates,contours_ms,output_bytes,peak_rss_bytes\n";
    for (int sample = 0; sample < 6; ++sample)
    {
        const auto start = Clock::now();
        const auto polygons =
            osrm::engine::isochrone::buildCellContours(values, width, height, 0., 100'000);
        const auto elapsed = Milliseconds(Clock::now() - start).count();
        if (!polygons)
            return 1;
        std::size_t coordinates = 0;
        std::size_t capacity = 0;
        for (const auto &polygon : *polygons)
        {
            coordinates += polygon.outer.size();
            capacity += polygon.outer.capacity();
            for (const auto &hole : polygon.holes)
            {
                coordinates += hole.size();
                capacity += hole.capacity();
            }
        }
        if (sample > 0)
            std::cout << values.size() << ',' << coordinates << ',' << elapsed << ','
                      << capacity * sizeof(osrm::engine::isochrone::GridPoint) << ','
                      << osrm::util::PeakRAMUsedInBytes() << '\n';
    }
    return 0;
}

int measureService(const char *path, const osrm::util::Coordinate coordinate, const bool outbound)
{
    using Clock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::duration<double, std::milli>;
    osrm::EngineConfig config;
    config.storage_config = {path};
    config.algorithm = osrm::EngineConfig::Algorithm::MLD;
    config.use_shared_memory = false;
    const osrm::OSRM router(config);
    osrm::IsochroneParameters params;
    params.coordinates = {coordinate};
    params.contours_seconds = {600.};
    if (!outbound)
        params.direction = osrm::IsochroneParameters::Direction::Inbound;

    std::cout << "service_ms,serialize_ms,total_ms,geojson_bytes,peak_rss_bytes\n";
    for (int sample = 0; sample < 6; ++sample)
    {
        osrm::json::Object result;
        const auto start = Clock::now();
        if (router.Isochrone(params, result) != osrm::Status::Ok)
        {
            std::string error;
            osrm::json::render(error, result);
            std::cerr << error << '\n';
            return 1;
        }
        const auto service_end = Clock::now();
        std::string response;
        osrm::json::render(response, result);
        const auto end = Clock::now();
        if (sample > 0)
            std::cout << Milliseconds(service_end - start).count() << ','
                      << Milliseconds(end - service_end).count() << ','
                      << Milliseconds(end - start).count() << ',' << response.size() << ','
                      << osrm::util::PeakRAMUsedInBytes() << '\n';
    }
    return 0;
}

template <bool Outbound>
int measure(const DataFacade<Algorithm> &facade,
            const PhantomNodeCandidates &phantoms,
            const std::string_view stage)
{
    using Clock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::duration<double, std::milli>;
    SearchEngineData<Algorithm> heap;
    constexpr EdgeDuration cutoff{6000};
    constexpr auto direction = Outbound ? Direction::Outbound : Direction::Inbound;
    constexpr SearchGeometryLimits limits{2'000'000, 10'000'000, 10'000'000};
    std::cout << "settled,within_cutoff,segments,search_ms,materialize_ms,total_ms,"
                 "search_label_bytes,input_bytes,segment_bytes,peak_rss_bytes,"
                 "raster_ms,contours_ms,cells,coordinates,grid_bytes\n";
    for (int sample = 0; sample < 6; ++sample)
    {
        const auto start = Clock::now();
        const auto result =
            reachabilitySearch<Outbound>(heap, facade, phantoms, cutoff, facade.GetNumberOfNodes());
        const auto search_end = Clock::now();
        if (!result.isComplete())
        {
            std::cerr << "Search did not complete\n";
            return 1;
        }
        const auto settled = result.nodes.size() + result.competitors.size();
        const auto search_bytes = (result.nodes.capacity() + result.competitors.capacity()) *
                                  sizeof(osrm::engine::routing_algorithms::ReachabilityNode);
        std::size_t segment_count = 0;
        std::size_t segment_bytes = 0;
        std::size_t input_bytes = 0;
        double geometry_ms = 0.;
        double raster_ms = 0.;
        double contours_ms = 0.;
        std::size_t cells = 0;
        std::size_t coordinates = 0;
        std::size_t grid_bytes = 0;
        auto end = search_end;
        if (stage == "geometry")
        {
            // Eager baseline: prepare network labels only, without reconstructing phantoms.
            std::vector<RoadLabel> labels;
            labels.reserve(settled);
            for (const auto *entries : {&result.nodes, &result.competitors})
            {
                for (const auto &entry : *entries)
                    labels.push_back(
                        {facade.GetGeometryIndex(entry.node), entry.weight, entry.duration});
            }
            input_bytes = labels.capacity() * sizeof(RoadLabel);
            const auto geometry_start = Clock::now();
            const auto geometry = osrm::engine::isochrone::materializeRoadGeometry(
                facade, labels, direction, limits.MaximumMaterializedSegments);
            end = Clock::now();
            geometry_ms = Milliseconds(end - geometry_start).count();
            if (geometry.Error != GeometryError::None)
            {
                std::cerr << "Materialization failed: " << static_cast<int>(geometry.Error) << '\n';
                return 1;
            }
            segment_count = geometry.Segments.size();
            segment_bytes = geometry.Segments.capacity() * sizeof(RoadSegment);
        }
        else if (stage == "adapter" || stage == "raster")
        {
            const auto geometry =
                materializeSearchGeometry(facade, result, phantoms, direction, cutoff, limits);
            end = Clock::now();
            geometry_ms = Milliseconds(end - search_end).count();
            if (geometry.Error != SearchGeometryError::None)
            {
                std::cerr << "Adapter failed: " << static_cast<int>(geometry.Error) << '\n';
                return 1;
            }
            segment_count = geometry.Segments.size();
            segment_bytes =
                geometry.Segments.capacity() * sizeof(RoadSegment) +
                geometry.Approaches.capacity() * sizeof(osrm::engine::isochrone::ApproachSegment);
            if (stage == "raster")
            {
                const auto raster =
                    osrm::engine::isochrone::rasterizeRoads(geometry.Segments,
                                                            geometry.Approaches,
                                                            phantoms.front().input_location,
                                                            100.,
                                                            cutoff,
                                                            {1'000'000, 10'000'000});
                const auto raster_end = Clock::now();
                raster_ms = Milliseconds(raster_end - end).count();
                if (raster.Error != osrm::engine::isochrone::RasterError::None)
                {
                    std::cerr << "Rasterization failed: " << static_cast<int>(raster.Error) << '\n';
                    return 1;
                }
                const auto &grid = raster.Grid;
                cells = grid.Durations.size();
                grid_bytes = grid.Durations.capacity() * sizeof(double);
                const auto polygons =
                    osrm::engine::isochrone::buildCellContours(grid.Durations,
                                                               grid.Width,
                                                               grid.Height,
                                                               osrm::from_alias<double>(cutoff),
                                                               100'000);
                end = Clock::now();
                contours_ms = Milliseconds(end - raster_end).count();
                if (!polygons)
                    return 1;
                for (const auto &polygon : *polygons)
                {
                    coordinates += polygon.outer.size();
                    for (const auto &hole : polygon.holes)
                        coordinates += hole.size();
                }
            }
        }
        const auto total_ms = Milliseconds(end - start).count();
        if (sample > 0)
            std::cout << settled << ',' << result.nodes.size() << ',' << segment_count << ','
                      << Milliseconds(search_end - start).count() << ',' << geometry_ms << ','
                      << total_ms << ',' << search_bytes << ',' << input_bytes << ','
                      << segment_bytes << ',' << osrm::util::PeakRAMUsedInBytes() << ','
                      << raster_ms << ',' << contours_ms << ',' << cells << ',' << coordinates
                      << ',' << grid_bytes << '\n';
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc == 2 && std::string_view{argv[1]} == "contours")
        return measureContours();
    const std::string_view direction = argc == 6 ? argv[4] : "";
    const std::string_view stage = argc == 6 ? argv[5] : "";
    if ((direction != "outbound" && direction != "inbound") ||
        (stage != "search" && stage != "geometry" && stage != "adapter" && stage != "raster" &&
         stage != "service"))
    {
        std::cerr << "Usage: isochrone-road-geometry-bench DATA.osrm LON LAT "
                     "{outbound|inbound} {search|geometry|adapter|raster|service}\n";
        return 1;
    }
    const auto lon = parseCoordinate(argv[2], 180.);
    const auto lat = parseCoordinate(argv[3], 90.);
    if (!lon || !lat)
    {
        std::cerr << "Invalid coordinate\n";
        return 1;
    }
    const osrm::util::Coordinate coordinate{osrm::FloatLongitude{*lon}, osrm::FloatLatitude{*lat}};
    if (stage == "service")
        return measureService(argv[1], coordinate, direction == "outbound");
    const osrm::engine::detail::ExternalProvider<Algorithm, DataFacade> provider{
        osrm::storage::StorageConfig{argv[1]}};
    const auto facade = provider.Get(osrm::engine::api::BaseParameters{});
    if (!facade)
        return 1;
    const auto nearest = facade->NearestCandidatesWithAlternativeFromBigComponent(
        coordinate, {}, {}, osrm::engine::Approach::UNRESTRICTED, false);
    if (nearest.first.empty())
    {
        std::cerr << "No snap found\n";
        return 1;
    }
    return direction == "outbound" ? measure<true>(*facade, nearest.first, stage)
                                   : measure<false>(*facade, nearest.first, stage);
}
