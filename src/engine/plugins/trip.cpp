#include "engine/plugins/trip.hpp"
#include "engine/area_route.hpp"

#include "engine/api/trip_api.hpp"
#include "engine/api/trip_parameters.hpp"
#include "engine/trip/trip_directional_graph.hpp"
#include "engine/trip/trip_dynamic_programming.hpp"
#include "engine/trip/trip_farthest_insertion.hpp"
#include "engine/trip/trip_noon_bean.hpp"
#include "engine/trip/trip_seed.hpp"
#include "util/dist_table_wrapper.hpp" // to access the dist table more easily

#include <boost/assert.hpp>

#include <algorithm>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace osrm::engine::plugins
{

bool IsStronglyConnectedComponent(const util::DistTableWrapper<EdgeDuration> &result_table)
{
    return std::find(std::begin(result_table), std::end(result_table), INVALID_EDGE_DURATION) ==
           std::end(result_table);
}

bool IsSupportedParameterCombination(const bool fixed_start,
                                     const bool fixed_end,
                                     const bool roundtrip)
{ return roundtrip || fixed_start || fixed_end; }

// given the node order in which to visit, compute the actual route (with geometry, travel time and
// so on) and return the result
InternalRouteResult
TripPlugin::ComputeRoute(const RoutingAlgorithmsInterface &algorithms,
                         std::vector<PhantomNodeCandidates> &waypoint_candidates,
                         const std::vector<NodeID> &trip,
                         const bool roundtrip,
                         const bool continue_straight) const
{

    // TODO make a more efficient solution that doesn't require copying all the waypoints vectors.
    std::vector<PhantomNodeCandidates> trip_candidates;
    std::transform(trip.begin(),
                   trip.end(),
                   std::back_inserter(trip_candidates),
                   [&](const auto &node) { return waypoint_candidates[node]; });
    // return back to the first node if it is a round trip
    if (roundtrip)
    {
        trip_candidates.push_back(waypoint_candidates[trip.front()]);
        // trip comes out to be something like 0 1 4 3 2 0
        BOOST_ASSERT(trip_candidates.size() == trip.size() + 1);
    }
    else
    {
        // trip comes out to be something like 0 1 4 3 2
        BOOST_ASSERT(trip_candidates.size() == trip.size());
    }

    auto min_route = algorithms.ShortestPathSearch(trip_candidates, {continue_straight});
    if (continue_straight || min_route.shortest_path_weight == INVALID_EDGE_WEIGHT)
        return min_route;

    // The legs run in tour order, so the waypoints they answer to are the original
    // candidates picked out in that order -- the response reports those, not the copies
    // ShortestPathSearch was handed.
    std::vector<PhantomNodeCandidates *> waypoints;
    waypoints.reserve(trip_candidates.size());
    for (const auto node : trip)
    {
        waypoints.push_back(&waypoint_candidates[node]);
    }
    if (roundtrip)
    {
        waypoints.push_back(&waypoint_candidates[trip.front()]);
    }
    area::useGeodesicWhereShorter(algorithms.GetFacade(), min_route, waypoints);
    return min_route;
}

void ManipulateTableForFSE(const std::size_t source_id,
                           const std::size_t destination_id,
                           util::DistTableWrapper<EdgeDuration> &result_table)
{
    // ****************** Change Table *************************
    // The following code manipulates the table and produces the new table for
    // Trip with Fixed Start and End (TFSE). In the example the source is a
    // and destination is c. The new table forces the roundtrip to start at
    // source and end at destination by virtually squashing them together.
    // This way the brute force and the farthest insertion algorithms don't
    // have to be modified, and instead we can just pass a modified table to
    // return a non-roundtrip "optimal" route from a start node to an end node.

    // Original Table           // New Table
    //   a  b  c  d  e          //   a        b         c        d         e
    // a 0  15 36 34 30         // a 0        15        10000    34        30
    // b 15 0  25 30 34         // b 10000    0         25       30        34
    // c 36 25 0  18 32         // c 0        10000     0        10000     10000
    // d 34 30 18 0  15         // d 10000    30        18       0         15
    // e 30 34 32 15 0          // e 10000    34        32       15        0

    // change parameters.source column
    // set any node to source to impossibly high numbers so it will never
    // try to use any node->source in the middle of the "optimal path"
    for (std::size_t i = 0; i < result_table.GetNumberOfNodes(); i++)
    {
        if (i == source_id)
            continue;
        result_table.SetValue(i, source_id, INVALID_EDGE_DURATION);
    }

    // change parameters.destination row
    // set destination to anywhere else to impossibly high numbers so it will
    // never try to use destination->any node in the middle of the "optimal path"
    for (std::size_t i = 0; i < result_table.GetNumberOfNodes(); i++)
    {
        if (i == destination_id)
            continue;
        result_table.SetValue(destination_id, i, INVALID_EDGE_DURATION);
    }

    // set destination->source to zero so roundtrip treats source and
    // destination as one location
    result_table.SetValue(destination_id, source_id, {0});

    // set source->destination as very high number so algorithm is forced
    // to find another path to get to destination
    result_table.SetValue(source_id, destination_id, INVALID_EDGE_DURATION);

    //*********  End of changes to table  *************************************
}

void ManipulateTableForNonRoundtripFS(const std::size_t source_id,
                                      util::DistTableWrapper<EdgeDuration> &result_table)
{
    // We can use the round-trip calculation to simulate non-round-trip fixed start
    // by making all paths to the source location zero. Effectively finding an 'optimal'
    // round-trip path that ignores the cost of getting back from any destination to the
    // source.
    for (const auto i : util::irange<size_t>(0, result_table.GetNumberOfNodes()))
    {
        result_table.SetValue(i, source_id, {0});
    }
}

void ManipulateTableForNonRoundtripFE(const std::size_t destination_id,
                                      util::DistTableWrapper<EdgeDuration> &result_table)
{
    // We can use the round-trip calculation to simulate non-round-trip fixed end
    // by making all paths from the destination to other locations zero.
    // Effectively, finding an 'optimal' round-trip path that ignores the cost of getting
    // from the destination to any source.
    for (const auto i : util::irange<size_t>(0, result_table.GetNumberOfNodes()))
    {
        result_table.SetValue(destination_id, i, {0});
    }
}

namespace
{
struct DirectionalOrder
{
    std::vector<NodeID> order;
    std::vector<NodeID> blocked_stops;
};

std::optional<DirectionalOrder>
computeDirectionalOrder(const RoutingAlgorithmsInterface &algorithms,
                        std::vector<PhantomNodeCandidates> &stops,
                        const std::span<const NodeID> active_stops,
                        const NodeID fixed_start,
                        const NodeID fixed_end,
                        const bool roundtrip,
                        const std::size_t max_states)
{
    std::vector<PhantomNodeCandidates> states;
    std::vector<NodeID> offsets{0};
    std::vector<NodeID> blocked_stops;
    for (const auto input_index : active_stops)
    {
        for (const auto &candidate : stops[input_index])
        {
            if (candidate.IsValidForwardSource() || candidate.IsValidForwardTarget())
                states.push_back({candidate.withDirection(true)});
            if (candidate.IsValidReverseSource() || candidate.IsValidReverseTarget())
                states.push_back({candidate.withDirection(false)});
            if (states.size() > max_states)
                return std::nullopt;
        }
        if (states.size() == offsets.back())
            blocked_stops.push_back(static_cast<NodeID>(offsets.size() - 1));
        offsets.push_back(static_cast<NodeID>(states.size()));
    }

    if (!blocked_stops.empty())
        return DirectionalOrder{{}, std::move(blocked_stops)};

    std::vector<NodeID> seed;
    if (roundtrip)
    {
        auto result = trip::makeDirectedRoundTripSeed(
            algorithms.GetFacade(), states, offsets, fixed_start, fixed_end);
        if (result.Order.empty())
            return DirectionalOrder{{}, std::move(result.BlockedStops)};
        seed = std::move(result.Order);
    }
    else if (auto blocked = trip::findOpenTripInfeasibility(
                 algorithms.GetFacade(), states, offsets, fixed_start, fixed_end))
    {
        return DirectionalOrder{{}, std::move(*blocked)};
    }
    auto durations = algorithms.ManyToManySearch(states, {}, {}, false).first;

    const auto choices =
        durations.empty()
            ? std::move(seed)
            : trip::noonBeanTrip(
                  durations, offsets, fixed_start, fixed_end, roundtrip, std::move(seed));
    if (choices.empty())
        return durations.empty()
                   ? DirectionalOrder{}
                   : DirectionalOrder{{},
                                      trip::findBlockedTripStops(
                                          durations, offsets, fixed_start, fixed_end, roundtrip)};

    std::vector<NodeID> order;
    order.reserve(choices.size());
    for (const auto state : choices)
    {
        const auto group = std::upper_bound(offsets.begin(), offsets.end(), state);
        const auto stop = active_stops[std::distance(offsets.begin(), group) - 1];
        stops[stop] = std::move(states[state]);
        order.push_back(stop);
    }
    return DirectionalOrder{std::move(order), {}};
}

std::vector<NodeID> computeTripOrder(util::DistTableWrapper<EdgeDuration> &result_duration_table,
                                     const NodeID source_id,
                                     const NodeID destination_id,
                                     const bool roundtrip)
{
    const auto number_of_locations = result_duration_table.GetNumberOfNodes();
    const auto fixed_start = source_id != SPECIAL_NODEID;
    const auto fixed_end = destination_id != SPECIAL_NODEID;
    if (fixed_start && fixed_end)
    {
        ManipulateTableForFSE(source_id, destination_id, result_duration_table);
    }
    else if (!roundtrip && fixed_start)
    {
        ManipulateTableForNonRoundtripFS(source_id, result_duration_table);
    }
    else if (!roundtrip && fixed_end)
    {
        ManipulateTableForNonRoundtripFE(destination_id, result_duration_table);
    }

    std::vector<NodeID> duration_trip;
    duration_trip.reserve(number_of_locations);
    // get an optimized order in which the destinations should be visited
    if (number_of_locations <= trip::DP_MAX_FEASIBLE)
    {
        duration_trip = trip::DynamicProgrammingTrip(number_of_locations, result_duration_table);
    }
    else
    {
        duration_trip = trip::TwoOptTrip(
            trip::FarthestInsertionTrip(number_of_locations, result_duration_table),
            result_duration_table);
    }

    if (!fixed_end || fixed_start)
    {
        // rotate result such that trip starts at node with index 0
        auto desired_start_index = std::find(std::begin(duration_trip), std::end(duration_trip), 0);
        BOOST_ASSERT(desired_start_index != std::end(duration_trip));
        std::rotate(std::begin(duration_trip), desired_start_index, std::end(duration_trip));
    }
    else
    { // fixed_end
        auto destination_index =
            std::find(std::begin(duration_trip), std::end(duration_trip), destination_id);
        BOOST_ASSERT(destination_index != std::end(duration_trip));
        if (!roundtrip)
        {
            // We want the location after destination to be at the front
            std::advance(destination_index, 1);
            if (destination_index == std::end(duration_trip))
            {
                destination_index = std::begin(duration_trip);
            }
        }
        std::rotate(std::begin(duration_trip), destination_index, std::end(duration_trip));
    }

    return duration_trip;
}
} // namespace

Status TripPlugin::HandleRequest(const RoutingAlgorithmsInterface &algorithms,
                                 const api::TripParameters &parameters,
                                 osrm::engine::api::ResultT &result) const
{
    if (!algorithms.HasShortestPathSearch())
    {
        return Error("NotImplemented",
                     "Shortest path search is not implemented for the chosen search algorithm.",
                     result);
    }
    if (!algorithms.HasManyToManySearch())
    {
        return Error("NotImplemented",
                     "Many to many search is not implemented for the chosen search algorithm.",
                     result);
    }

    BOOST_ASSERT(parameters.IsValid());
    const auto number_of_locations = parameters.coordinates.size();

    std::size_t source_id = INVALID_INDEX;
    std::size_t destination_id = INVALID_INDEX;
    if (parameters.source == api::TripParameters::SourceType::First)
    {
        source_id = 0;
    }
    if (parameters.destination == api::TripParameters::DestinationType::Last)
    {
        BOOST_ASSERT(number_of_locations > 0);
        destination_id = number_of_locations - 1;
    }
    bool fixed_start = (source_id == 0);
    bool fixed_end = (destination_id == number_of_locations - 1);
    if (!IsSupportedParameterCombination(fixed_start, fixed_end, parameters.roundtrip))
    {
        return Error("NotImplemented", "This request is not supported", result);
    }

    // enforce maximum number of locations for performance reasons
    if (max_locations_trip > 0 && static_cast<int>(number_of_locations) > max_locations_trip)
    {
        return Error("TooBig", "Too many trip coordinates", result);
    }

    if (!CheckAllCoordinates(parameters.coordinates))
    {
        return Error("InvalidValue", "Invalid coordinate value.", result);
    }

    if (!CheckAlgorithms(parameters, algorithms, result))
        return Status::Error;

    const auto &facade = algorithms.GetFacade();
    const auto continue_straight = parameters.continue_straight.value_or(false);
    if (parameters.skip_unreachable && !continue_straight)
        return Error("InvalidOptions", "skip_unreachable requires continue_straight=true.", result);
    bool has_area_snap = false;
    auto phantom_node_pairs =
        GetPhantomNodes(facade, parameters, continue_straight ? &has_area_snap : nullptr);
    if (has_area_snap)
        return Error("NotImplemented",
                     "continue_straight is unavailable for waypoints snapped inside open areas.",
                     result);
    if (phantom_node_pairs.size() != number_of_locations)
    {
        return Error("NoSegment",
                     MissingPhantomErrorMessage(phantom_node_pairs, parameters.coordinates),
                     result);
    }
    BOOST_ASSERT(phantom_node_pairs.size() == number_of_locations);

    if (fixed_start && fixed_end &&
        (source_id >= parameters.coordinates.size() ||
         destination_id >= parameters.coordinates.size()))
    {
        return Error("InvalidValue", "Invalid source or destination value.", result);
    }

    auto snapped_phantoms = SnapPhantomNodes(std::move(phantom_node_pairs));

    BOOST_ASSERT(snapped_phantoms.size() == number_of_locations);

    const auto start = fixed_start ? static_cast<NodeID>(source_id) : SPECIAL_NODEID;
    const auto end = fixed_end ? static_cast<NodeID>(destination_id) : SPECIAL_NODEID;
    std::vector<NodeID> duration_trip;
    std::vector<NodeID> blocked_stops;
    if (continue_straight)
    {
        if (parameters.roundtrip && facade.GetDirectedTripComponents().empty())
            return Error("NotImplemented",
                         "Continue straight round trips require directed components. Re-run "
                         "osrm-contract or osrm-customize for this dataset.",
                         result);
        const auto trip_size_limit = max_locations_trip > 0
                                         ? static_cast<std::size_t>(max_locations_trip)
                                         : number_of_locations;
        auto state_limit = 2 * trip_size_limit;
        if (parameters.roundtrip)
        {
            // Tied snaps can add directions at a junction. Bound their total by the
            // request size so the round-trip seed remains linear in the stop count.
            constexpr std::size_t max_states_per_stop = 8;
            state_limit = std::min(state_limit, max_states_per_stop * number_of_locations);
        }
        // Keep the original snaps and indices even when a smaller problem is solved.
        std::vector<NodeID> active(number_of_locations);
        std::iota(active.begin(), active.end(), 0u);
        std::vector<bool> blocked(number_of_locations, false);
        while (active.size() >= 2)
        {
            const auto last = fixed_end ? static_cast<NodeID>(active.size() - 1) : SPECIAL_NODEID;
            auto order = computeDirectionalOrder(algorithms,
                                                 snapped_phantoms,
                                                 active,
                                                 start,
                                                 last,
                                                 parameters.roundtrip,
                                                 state_limit);
            if (!order)
                return Error("TooBig", "Too many directional trip states.", result);
            if (order->blocked_stops.empty())
            {
                duration_trip = std::move(order->order);
                break;
            }

            for (const auto stop : order->blocked_stops)
                blocked[active[stop]] = true;
            if (!parameters.skip_unreachable || (fixed_start && blocked[start]) ||
                (fixed_end && blocked[end]))
                break;
            std::erase_if(active, [&](NodeID stop) { return blocked[stop]; });
        }
        for (NodeID stop = 0; stop < number_of_locations; ++stop)
            if (blocked[stop])
                blocked_stops.push_back(stop);
    }
    else
    {
        auto durations = algorithms.ManyToManySearch(snapped_phantoms, {}, {}, false).first;
        if (durations.empty())
            return Status::Error;
        // A pair on one plaza is a journey the mesh answers badly, and the tour is chosen
        // from these numbers. See engine/area_route.hpp.
        std::vector<EdgeDistance> no_distances;
        area::useGeodesicInTable(facade, parameters.coordinates, {}, {}, durations, no_distances);
        auto result_duration_table =
            util::DistTableWrapper<EdgeDuration>(std::move(durations), number_of_locations);
        if (IsStronglyConnectedComponent(result_duration_table))
            duration_trip =
                computeTripOrder(result_duration_table, start, end, parameters.roundtrip);
    }
    const auto no_trips = [&]()
    {
        if (blocked_stops.empty())
            return Error("NoTrips", "No trip visiting all destinations possible.", result);
        std::string message = "No compatible visit for input stop indices ";
        message += std::to_string(blocked_stops.front());
        for (std::size_t i = 1; i < blocked_stops.size(); ++i)
            message += ", " + std::to_string(blocked_stops[i]);
        return Error("NoTrips", message + " (zero-based).", result, blocked_stops);
    };
    if (duration_trip.empty())
        return no_trips();

    auto route = ComputeRoute(
        algorithms, snapped_phantoms, duration_trip, parameters.roundtrip, continue_straight);
    if (route.shortest_path_weight == INVALID_EDGE_WEIGHT)
        return no_trips();

    // get api response
    const std::vector<std::vector<NodeID>> trips = {duration_trip};
    const std::vector<InternalRouteResult> routes = {route};
    api::TripAPI trip_api{facade, parameters, blocked_stops};
    trip_api.MakeResponse(trips, routes, snapped_phantoms, result);

    return Status::Ok;
}
} // namespace osrm::engine::plugins
