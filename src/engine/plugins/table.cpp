#include "engine/plugins/table.hpp"
#include "engine/area_route.hpp"

#include "engine/api/table_api.hpp"
#include "engine/api/table_parameters.hpp"
#include "util/coordinate_calculation.hpp"
#include "util/string_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>

#include <vector>

#include <boost/assert.hpp>

namespace osrm::engine::plugins
{

namespace
{
// Converts a non-negative duration in deciseconds to EdgeDuration. Values that do not fit
// saturate to MAXIMAL_EDGE_DURATION - 1, because MAXIMAL_EDGE_DURATION itself means
// "no route". Casting an out-of-range double to an integer is undefined behaviour.
EdgeDuration saturateToEdgeDuration(const double deciseconds)
{
    if (!(deciseconds < from_alias<double>(MAXIMAL_EDGE_DURATION - EdgeDuration{1})))
    {
        return MAXIMAL_EDGE_DURATION - EdgeDuration{1};
    }
    return to_alias<EdgeDuration>(deciseconds);
}
} // namespace

TablePlugin::TablePlugin(const int max_locations_distance_table,
                         const std::optional<double> default_radius)
    : BasePlugin(default_radius), max_locations_distance_table(max_locations_distance_table)
{
}

Status TablePlugin::HandleRequest(const RoutingAlgorithmsInterface &algorithms,
                                  const api::TableParameters &params,
                                  osrm::engine::api::ResultT &result) const
{
    if (!algorithms.HasManyToManySearch())
    {
        return Error("NotImplemented",
                     "Many to many search is not implemented for the chosen search algorithm.",
                     result);
    }

    BOOST_ASSERT(params.IsValid());

    if (!CheckAllCoordinates(params.coordinates))
    {
        return Error("InvalidOptions", "Coordinates are invalid", result);
    }

    if (!params.bearings.empty() && params.coordinates.size() != params.bearings.size())
    {
        return Error(
            "InvalidOptions", "Number of bearings does not match number of coordinates", result);
    }

    // Empty sources or destinations means the user wants all of them included, respectively
    // The ManyToMany routing algorithm we dispatch to below already handles this perfectly.
    const auto num_sources =
        params.sources.empty() ? params.coordinates.size() : params.sources.size();
    const auto num_destinations =
        params.destinations.empty() ? params.coordinates.size() : params.destinations.size();

    if (max_locations_distance_table > 0 && num_destinations != 0)
    {
        const auto limit = static_cast<std::uint64_t>(max_locations_distance_table);
        const auto max_cells = limit * limit;
        // Use division to compare the cell count without overflowing the request dimensions.
        if (num_sources > max_cells / num_destinations)
        {
            return Error("TooBig", "Too many table coordinates", result);
        }
    }

    if (!CheckAlgorithms(params, algorithms, result))
        return Status::Error;

    const auto &facade = algorithms.GetFacade();
    auto phantom_nodes = GetPhantomNodes(facade, params);

    if (phantom_nodes.size() != params.coordinates.size())
    {
        return Error(
            "NoSegment", MissingPhantomErrorMessage(phantom_nodes, params.coordinates), result);
    }

    auto snapped_phantoms = SnapPhantomNodes(std::move(phantom_nodes));

    bool request_distance = params.annotations & api::TableParameters::AnnotationsType::Distance;
    bool request_duration = params.annotations & api::TableParameters::AnnotationsType::Duration;

    auto result_tables_pair = algorithms.ManyToManySearch(
        snapped_phantoms, params.sources, params.destinations, request_distance);

    if ((request_duration && result_tables_pair.first.empty()) ||
        (request_distance && result_tables_pair.second.empty()))
    {
        return Error("NoTable", "No table found", result);
    }

    // A pair of coordinates on one plaza is a journey the mesh answers badly, the same as
    // it is for a route -- see engine/area_route.hpp.  Here there is only a number to put
    // right.
    area::useGeodesicInTable(facade,
                             params.coordinates,
                             params.sources,
                             params.destinations,
                             result_tables_pair.first,
                             result_tables_pair.second);

    std::vector<api::TableAPI::TableCellRef> estimated_pairs;

    // Scan table for null results - if any exist, replace with distance estimates
    if (params.fallback_speed != from_alias<double>(INVALID_FALLBACK_SPEED) ||
        params.scale_factor != 1)
    {
        for (std::size_t row = 0; row < num_sources; row++)
        {
            for (std::size_t column = 0; column < num_destinations; column++)
            {
                const auto &table_index = row * num_destinations + column;
                BOOST_ASSERT(table_index < result_tables_pair.first.size());
                auto &duration = result_tables_pair.first[table_index];
                const bool apply_scale_factor = params.scale_factor > 0 && params.scale_factor != 1;

                if (params.fallback_speed != from_alias<double>(INVALID_FALLBACK_SPEED) &&
                    params.fallback_speed > 0 && duration == MAXIMAL_EDGE_DURATION)
                {
                    const auto &source =
                        snapped_phantoms[params.sources.empty() ? row : params.sources[row]];
                    const auto &destination =
                        snapped_phantoms[params.destinations.empty() ? column
                                                                     : params.destinations[column]];

                    auto distance_estimate =
                        params.fallback_coordinate_type ==
                                api::TableParameters::FallbackCoordinateType::Input
                            ? util::coordinate_calculation::greatCircleDistance(
                                  candidatesInputLocation(source),
                                  candidatesInputLocation(destination))
                            : util::coordinate_calculation::greatCircleDistance(
                                  candidatesSnappedLocation(source),
                                  candidatesSnappedLocation(destination));

                    // Durations are stored in deciseconds. Stay in floating point until the
                    // scale factor is applied, so a small fallback_speed saturates instead of
                    // overflowing EdgeDuration, and a scale factor below 1 can still bring a
                    // large estimate back into range.
                    double estimate = std::floor(distance_estimate * 10. / params.fallback_speed);
                    // As for routed cells, zero stays zero: 0 * infinity would be NaN.
                    if (apply_scale_factor && estimate != 0)
                    {
                        // A tiny fallback_speed can push the unscaled quotient past the range
                        // of double. Divide the two factors first in that case, so they can
                        // still cancel out.
                        estimate = std::isfinite(estimate)
                                       ? std::round(estimate * params.scale_factor)
                                       : std::round(distance_estimate * 10. *
                                                    (params.scale_factor / params.fallback_speed));
                    }
                    duration = saturateToEdgeDuration(estimate);

                    if (!result_tables_pair.second.empty())
                    {
                        result_tables_pair.second[table_index] =
                            to_alias<EdgeDistance>(distance_estimate);
                    }

                    estimated_pairs.emplace_back(row, column);
                }
                else if (apply_scale_factor && duration != MAXIMAL_EDGE_DURATION &&
                         duration != EdgeDuration{0})
                {
                    duration = saturateToEdgeDuration(
                        std::round(from_alias<double>(duration) * params.scale_factor));
                }
            }
        }
    }

    api::TableAPI table_api{facade, params};
    table_api.MakeResponse(result_tables_pair, snapped_phantoms, estimated_pairs, result);

    return Status::Ok;
}
} // namespace osrm::engine::plugins
