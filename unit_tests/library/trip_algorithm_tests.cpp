#include <boost/test/unit_test.hpp>

#include "storage/trip_components.hpp"
#include "engine/trip/trip_brute_force.hpp"
#include "engine/trip/trip_directional_graph.hpp"
#include "engine/trip/trip_dynamic_programming.hpp"
#include "engine/trip/trip_farthest_insertion.hpp"
#include "engine/trip/trip_local_search.hpp"
#include "engine/trip/trip_noon_bean.hpp"
#include "util/directed_trip_components.hpp"
#include "util/dist_table_wrapper.hpp"
#include "util/typedefs.hpp"

#include <cstdlib>
#include <vector>

using osrm::engine::trip::BruteForceTrip;
using osrm::engine::trip::DynamicProgrammingTrip;
using osrm::engine::trip::findBlockedTripStops;
using osrm::engine::trip::noonBeanTrip;
using osrm::util::DistTableWrapper;

static EdgeDuration route_cost(const DistTableWrapper<EdgeDuration> &dist,
                               const std::vector<NodeID> &route)
{
    if (route.empty())
        return INVALID_EDGE_DURATION;
    EdgeDuration sum{0};
    const std::size_t n = route.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto a = route[i];
        const auto b = route[(i + 1) % n];
        const auto w = dist(a, b);
        if (w == INVALID_EDGE_DURATION)
            return INVALID_EDGE_DURATION;
        sum += w;
    }
    return sum;
}

BOOST_AUTO_TEST_SUITE(trip_algorithm_tests)

BOOST_AUTO_TEST_CASE(dp_equals_bruteforce_small)
{
    const std::size_t n = 4;
    std::vector<EdgeDuration> table;
    table.reserve(n * n);
    const int raw[n][n] = {{0, 1, 3, 4}, {1, 0, 2, 5}, {3, 2, 0, 1}, {4, 5, 1, 0}};

    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = 0; j < n; ++j)
            table.push_back(EdgeDuration{raw[i][j]});

    DistTableWrapper<EdgeDuration> dist(table, n);

    const auto bf = BruteForceTrip(n, dist);
    const auto dp = DynamicProgrammingTrip(n, dist);

    const auto cost_bf = route_cost(dist, bf);
    const auto cost_dp = route_cost(dist, dp);

    BOOST_CHECK(cost_bf != INVALID_EDGE_DURATION);
    BOOST_CHECK(cost_dp != INVALID_EDGE_DURATION);
    BOOST_CHECK_EQUAL(cost_bf, cost_dp);
}

BOOST_AUTO_TEST_CASE(dp_single_node)
{
    const std::size_t n = 1;
    std::vector<EdgeDuration> table = {EdgeDuration{0}};
    DistTableWrapper<EdgeDuration> dist(table, n);

    const auto dp = DynamicProgrammingTrip(n, dist);
    BOOST_CHECK_EQUAL(dp.size(), 1u);
    BOOST_CHECK_EQUAL(dp[0], static_cast<NodeID>(0));
    const auto cost = route_cost(dist, dp);
    BOOST_CHECK_EQUAL(cost, EdgeDuration{0});
}

BOOST_AUTO_TEST_CASE(dp_handles_unreachable_edges)
{
    const std::size_t n = 3;
    std::vector<EdgeDuration> table;
    table.reserve(n * n);

    // 0->1,1->2,2->0 valid; other directions invalid
    for (std::size_t i = 0; i < n; ++i)
    {
        for (std::size_t j = 0; j < n; ++j)
        {
            if (i == j)
                table.push_back(EdgeDuration{0});
            else if (i == 0 && j == 1)
                table.push_back(EdgeDuration{1});
            else if (i == 1 && j == 2)
                table.push_back(EdgeDuration{1});
            else if (i == 2 && j == 0)
                table.push_back(EdgeDuration{1});
            else
                table.push_back(INVALID_EDGE_DURATION);
        }
    }

    DistTableWrapper<EdgeDuration> dist(table, n);
    const auto dp = DynamicProgrammingTrip(n, dist);
    const auto cost_dp = route_cost(dist, dp);
    BOOST_CHECK(cost_dp != INVALID_EDGE_DURATION);
    BOOST_CHECK_EQUAL(cost_dp, EdgeDuration{3});
}

BOOST_AUTO_TEST_CASE(two_opt_improves_suboptimal_route)
{
    const std::size_t n = 4;
    std::vector<EdgeDuration> table;
    table.reserve(n * n);
    const int raw[n][n] = {{0, 10, 1, 10}, {10, 0, 10, 1}, {1, 10, 0, 10}, {10, 1, 10, 0}};

    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = 0; j < n; ++j)
            table.push_back(EdgeDuration{raw[i][j]});

    DistTableWrapper<EdgeDuration> dist(table, n);
    const std::vector<NodeID> route = {0, 1, 2, 3};

    const auto optimized = osrm::engine::trip::TwoOptTrip(route, dist);

    BOOST_CHECK_EQUAL(route_cost(dist, route), EdgeDuration{40});
    BOOST_CHECK_EQUAL(route_cost(dist, optimized), EdgeDuration{22});
    BOOST_CHECK(route_cost(dist, optimized) < route_cost(dist, route));
}

BOOST_AUTO_TEST_CASE(two_opt_does_not_worsen_asymmetric_route)
{
    const std::size_t n = 5;
    std::vector<EdgeDuration> table;
    table.reserve(n * n);
    const int raw[n][n] = {
        {0, 7, 31, 38, 40},
        {37, 0, 6, 13, 24},
        {39, 15, 0, 26, 22},
        {8, 6, 5, 0, 15},
        {17, 37, 21, 32, 0},
    };

    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = 0; j < n; ++j)
            table.push_back(EdgeDuration{raw[i][j]});

    DistTableWrapper<EdgeDuration> dist(table, n);
    const std::vector<NodeID> route = {0, 1, 2, 3, 4};

    const auto optimized = osrm::engine::trip::TwoOptTrip(route, dist);

    BOOST_CHECK(route_cost(dist, optimized) != INVALID_EDGE_DURATION);
    BOOST_CHECK(route_cost(dist, optimized) <= route_cost(dist, route));
}

BOOST_AUTO_TEST_CASE(two_opt_first_and_best_improvement_on_an_asymmetric_tour)
{
    using osrm::engine::trip::TwoOptStrategy;
    using osrm::engine::trip::TwoOptTrip;

    // Swapping 1 and 2 saves 3, but prevents swapping 2 and 3 to save 9.
    std::vector<EdgeDuration> table;
    for (const int cost : {0, 4, 5, 9, 9, 0, 4, 1, 1, 3, 0, 4, 4, 9, 1, 0})
        table.push_back(EdgeDuration{cost});
    const DistTableWrapper<EdgeDuration> dist(table, 4);
    const std::vector<NodeID> route{0, 1, 2, 3};
    const auto first = TwoOptTrip(route, dist);
    const auto best =
        TwoOptTrip(route, dist, INVALID_EDGE_DURATION, TwoOptStrategy::BestImprovement);
    BOOST_CHECK(route_cost(dist, first) == EdgeDuration{13});
    BOOST_CHECK(route_cost(dist, best) == EdgeDuration{7});
}

BOOST_AUTO_TEST_CASE(noon_bean_reverses_decoded_stops_with_their_selected_directions)
{
    // Odd states have cheap departures but no arrivals. The projected order visits
    // stops 4, 3, 2 in that order, whereas the usable even states lie on a line.
    const std::vector<NodeID> offsets{0, 2, 4, 6, 8, 10, 12, 14, 16};
    const std::vector<int> projected{0, 1, 4, 3, 2, 5, 6, 7};
    const auto states = offsets.back();
    std::vector<EdgeDuration> durations(states * states, INVALID_EDGE_DURATION);
    for (NodeID from = 0; from < projected.size(); ++from)
    {
        for (NodeID to = 0; to < projected.size(); ++to)
        {
            const auto distance = std::abs(static_cast<int>(from) - static_cast<int>(to));
            durations[2 * from * states + 2 * to] = EdgeDuration{10 * distance};
            durations[(2 * from + 1) * states + 2 * to] =
                EdgeDuration{std::abs(projected[from] - projected[to])};
        }
    }

    const std::vector<NodeID> cycle{0, 2, 4, 6, 8, 10, 12, 14};
    const auto roundtrip = noonBeanTrip(durations, offsets, 0, 7, true);
    BOOST_CHECK_EQUAL_COLLECTIONS(roundtrip.begin(), roundtrip.end(), cycle.begin(), cycle.end());

    // The open path can depart from the cheaper odd state at the fixed start.
    const std::vector<NodeID> path{1, 2, 4, 6, 8, 10, 12, 14};
    const auto open_trip = noonBeanTrip(durations, offsets, 0, 7, false);
    BOOST_CHECK_EQUAL_COLLECTIONS(open_trip.begin(), open_trip.end(), path.begin(), path.end());

    // Both boundary edges still improve, but an interior reverse leg is missing.
    durations[4 * states + 6] = INVALID_EDGE_DURATION;
    const std::vector<NodeID> detour{1, 2, 6, 4, 8, 10, 12, 14};
    const auto blocked = noonBeanTrip(durations, offsets, 0, 7, false);
    BOOST_CHECK_EQUAL_COLLECTIONS(blocked.begin(), blocked.end(), detour.begin(), detour.end());
}

BOOST_AUTO_TEST_CASE(direction_flip_unlocks_a_second_two_opt_move_on_a_round_trip)
{
    using osrm::engine::trip::detail::DirectionalTripGraph;
    using osrm::engine::trip::detail::optimizeTripOrderAndDirections;

    const std::vector<NodeID> offsets{0, 1, 2, 4, 5, 6, 7};
    std::vector<EdgeDuration> durations(7 * 7, INVALID_EDGE_DURATION);
    const auto edge = [&](NodeID from, NodeID to, int cost)
    { durations[from * 7 + to] = EdgeDuration{cost}; };
    edge(0, 1, 9);
    edge(1, 2, 9);
    edge(2, 4, 25);
    edge(4, 5, 9);
    edge(5, 6, 1);
    edge(6, 0, 1);
    // Reversing [1, 2] makes it possible to flip state 2 to state 3.
    edge(0, 2, 5);
    edge(2, 1, 5);
    edge(1, 4, 5);
    edge(0, 3, 1);
    edge(3, 1, 3);
    // Only the new direction makes the second reversal [1, 4] cheaper.
    edge(3, 4, 1);
    edge(4, 1, 1);
    edge(1, 5, 1);

    const DirectionalTripGraph graph(durations, offsets, 0, 5, true);
    std::vector<NodeID> tour{0, 1, 2, 4, 5, 6};
    optimizeTripOrderAndDirections(graph, offsets, tour);
    const std::vector<NodeID> expected{0, 3, 4, 1, 5, 6};
    BOOST_CHECK_EQUAL_COLLECTIONS(tour.begin(), tour.end(), expected.begin(), expected.end());

    // Now the same flip saves time immediately but blocks a better reversal.
    edge(2, 4, 1);
    durations[3 * 7 + 4] = INVALID_EDGE_DURATION;
    tour = {0, 1, 2, 4, 5, 6};
    optimizeTripOrderAndDirections(graph, offsets, tour);
    const std::vector<NodeID> alternative{0, 2, 4, 1, 5, 6};
    BOOST_CHECK_EQUAL_COLLECTIONS(tour.begin(), tour.end(), alternative.begin(), alternative.end());
}

BOOST_AUTO_TEST_CASE(reinserting_an_open_trip_can_flip_an_already_inserted_stop)
{
    using osrm::engine::trip::detail::DirectionalTripGraph;
    using osrm::engine::trip::detail::improveDecodedTrip;

    std::vector<NodeID> offsets{0, 1, 3, 5, 6, 7};
    std::vector<EdgeDuration> durations(7 * 7, INVALID_EDGE_DURATION);
    const auto edge = [&](NodeID from, NodeID to, int cost)
    { durations[from * 7 + to] = EdgeDuration{cost}; };
    edge(0, 1, 10);
    edge(1, 3, 10);
    edge(3, 5, 10);
    edge(5, 6, 10);
    edge(0, 6, 50);
    edge(0, 5, 2);
    // State 3 is required until inserting state 2 opens the cheaper 5 -> 4 -> 2.
    edge(5, 3, 2);
    edge(3, 6, 4);
    edge(3, 2, 3);
    edge(2, 6, 1);
    edge(5, 4, 1);
    edge(4, 2, 1);

    const DirectionalTripGraph graph(durations, offsets, 0, 4, false);
    offsets.push_back(8); // Virtual break at state 7.
    const std::vector<NodeID> initial{7, 0, 1, 3, 5, 6};
    auto tour = initial;
    improveDecodedTrip(graph, offsets, tour, false);
    const std::vector<NodeID> expected{7, 0, 5, 4, 2, 6};
    BOOST_CHECK_EQUAL_COLLECTIONS(tour.begin(), tour.end(), expected.begin(), expected.end());

    // A failed partial insertion must leave the feasible incumbent intact.
    durations[5 * 7 + 3] = INVALID_EDGE_DURATION;
    tour = initial;
    improveDecodedTrip(graph, offsets, tour, false);
    BOOST_CHECK_EQUAL_COLLECTIONS(tour.begin(), tour.end(), initial.begin(), initial.end());
}

BOOST_AUTO_TEST_CASE(noon_bean_uses_one_direction_per_stop)
{
    // The cheapest A->B and B->C legs use different states at B. The
    // best consistent cycle traverses C first and costs more than a 32-bit duration.
    const auto unavailable = INVALID_EDGE_DURATION;
    const std::vector<EdgeDuration> durations{EdgeDuration{0},
                                              EdgeDuration{1},
                                              EdgeDuration{1200000000},
                                              EdgeDuration{1000000000},
                                              unavailable,
                                              EdgeDuration{0},
                                              unavailable,
                                              EdgeDuration{1100000000},
                                              EdgeDuration{1200000000},
                                              unavailable,
                                              EdgeDuration{0},
                                              EdgeDuration{1},
                                              EdgeDuration{1200000000},
                                              unavailable,
                                              EdgeDuration{1},
                                              EdgeDuration{0}};
    const std::vector<NodeID> offsets{0, 1, 3, 4};
    const std::vector<NodeID> cycle{0, 3, 2};
    const auto roundtrip = noonBeanTrip(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true);
    BOOST_CHECK_EQUAL_COLLECTIONS(roundtrip.begin(), roundtrip.end(), cycle.begin(), cycle.end());

    const std::vector<NodeID> path{0, 1, 3};
    const auto open_trip = noonBeanTrip(durations, offsets, 0, 2, false);
    BOOST_CHECK_EQUAL_COLLECTIONS(open_trip.begin(), open_trip.end(), path.begin(), path.end());
    const auto fixed_roundtrip = noonBeanTrip(durations, offsets, 0, 2, true);
    BOOST_CHECK_EQUAL_COLLECTIONS(
        fixed_roundtrip.begin(), fixed_roundtrip.end(), path.begin(), path.end());

    auto no_return = durations;
    no_return[12] = unavailable;
    BOOST_CHECK(noonBeanTrip(no_return, offsets, 0, 2, true).empty());
}

BOOST_AUTO_TEST_CASE(noon_bean_rejects_a_cycle_that_enters_each_stop_twice)
{
    constexpr NodeID states = 4;
    const std::vector<NodeID> offsets{0, 2, states};
    std::vector<EdgeDuration> durations(states * states, INVALID_EDGE_DURATION);
    // The four directional states form a cycle, but no pair of states can make
    // a round trip with one visit per stop.
    durations[3] = EdgeDuration{1};
    durations[3 * states + 1] = EdgeDuration{1};
    durations[states + 2] = EdgeDuration{1};
    durations[2 * states] = EdgeDuration{1};
    BOOST_CHECK(noonBeanTrip(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true).empty());
}

BOOST_AUTO_TEST_CASE(noon_bean_rejects_unreachable_heuristic_tour)
{
    constexpr NodeID stops = 8;
    constexpr NodeID states = stops * 2;
    std::vector<EdgeDuration> durations(states * states, INVALID_EDGE_DURATION);
    std::vector<NodeID> offsets;
    for (NodeID stop = 0; stop < stops; ++stop)
    {
        const auto departure = 2 * stop;
        const auto next_arrival = 2 * ((stop + 1) % stops) + 1;
        offsets.push_back(departure);
        durations[departure * states + next_arrival] = EdgeDuration{1};
    }
    offsets.push_back(states);

    // Every stop can reach the next, but their arrival and departure states
    // differ. The projected order and the full transform must reject the tour.
    BOOST_CHECK(noonBeanTrip(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true).empty());
}

BOOST_AUTO_TEST_CASE(blocked_open_trip_stop_needs_a_consistent_direction)
{
    constexpr NodeID states = 6;
    const std::vector<NodeID> offsets{0, 2, 3, 5, states};
    std::vector<EdgeDuration> durations(states * states, INVALID_EDGE_DURATION);
    durations[2] = EdgeDuration{1};
    durations[2 * states + 5] = EdgeDuration{1};
    // Input stop 2 can be reached in state 3 and left in state 4.
    durations[3] = EdgeDuration{1};
    durations[4 * states + 5] = EdgeDuration{1};

    BOOST_CHECK(noonBeanTrip(durations, offsets, 0, 3, false).empty());
    const auto blocked = findBlockedTripStops(durations, offsets, 0, 3, false);
    BOOST_REQUIRE_EQUAL(blocked.size(), 1u);
    BOOST_CHECK_EQUAL(blocked.front(), 2u);

    // The same stop can be a valid endpoint if either end is free.
    BOOST_CHECK(findBlockedTripStops(durations, offsets, 0, SPECIAL_NODEID, false).empty());
    BOOST_CHECK(findBlockedTripStops(durations, offsets, SPECIAL_NODEID, 3, false).empty());

    durations[2 * states + 5] = INVALID_EDGE_DURATION;
    BOOST_CHECK(findBlockedTripStops(durations, offsets, 0, 3, false).empty());
    durations[2 * states + 5] = EdgeDuration{1};

    durations[3 * states + 5] = EdgeDuration{1};
    durations[3 * states + 2] = EdgeDuration{1};
    BOOST_CHECK(findBlockedTripStops(durations, offsets, 0, 3, false).empty());
    BOOST_CHECK_EQUAL(noonBeanTrip(durations, offsets, 0, 3, false).size(), 4u);
}

BOOST_AUTO_TEST_CASE(blocked_round_trip_stops_cannot_share_a_cycle_with_the_fixed_start)
{
    constexpr NodeID states = 6;
    const std::vector<NodeID> offsets{0, 2, 3, 5, states};
    std::vector<EdgeDuration> durations(states * states, INVALID_EDGE_DURATION);
    durations[2] = EdgeDuration{1};
    durations[2 * states] = EdgeDuration{1};
    durations[2 * states + 3] = EdgeDuration{1};
    durations[3 * states + 5] = EdgeDuration{1};
    durations[5 * states + 3] = EdgeDuration{1};

    BOOST_CHECK(noonBeanTrip(durations, offsets, 0, SPECIAL_NODEID, true).empty());
    const auto blocked = findBlockedTripStops(durations, offsets, 0, SPECIAL_NODEID, true);
    const std::vector<NodeID> expected{2, 3};
    BOOST_CHECK_EQUAL_COLLECTIONS(blocked.begin(), blocked.end(), expected.begin(), expected.end());

    // With no fixed endpoint, every stop belongs to a cycle and no one stop can be blamed.
    BOOST_CHECK(
        findBlockedTripStops(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true).empty());
}

BOOST_AUTO_TEST_CASE(no_blocked_stops_when_heuristic_misses_a_feasible_cycle)
{
    constexpr NodeID stops = 8;
    constexpr NodeID states = stops * 2;
    const std::vector<NodeID> offsets{0, 2, 4, 6, 8, 10, 12, 14, states};
    std::vector<EdgeDuration> durations(states * states, INVALID_EDGE_DURATION);
    std::vector<NodeID> seed;
    // The even-numbered states form a feasible tour. The unused direction
    // at each stop still counts toward the heuristic threshold.
    for (NodeID from = 0; from < states; from += 2)
    {
        durations[from * states + (from + 2) % states] = EdgeDuration{100};
        seed.push_back(from);
    }

    BOOST_CHECK(noonBeanTrip(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true).empty());
    BOOST_CHECK(noonBeanTrip(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true, seed) ==
                seed);
    BOOST_CHECK(
        findBlockedTripStops(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true).empty());
}

BOOST_AUTO_TEST_CASE(noon_bean_heuristic_preserves_compatible_directions)
{
    constexpr NodeID stops = 10;
    constexpr NodeID states = stops * 2;
    std::vector<EdgeDuration> durations(states * states, INVALID_EDGE_DURATION);
    std::vector<NodeID> offsets;
    for (NodeID stop = 0; stop < stops; ++stop)
    {
        offsets.push_back(2 * stop);
        const auto from = 2 * stop + 1;
        for (NodeID to = 1; to < states; to += 2)
            durations[from * states + to] = EdgeDuration{100};
        const auto next = 2 * ((stop + 1) % stops) + 1;
        durations[from * states + next] = EdgeDuration{1};
    }
    offsets.push_back(states);

    std::vector<NodeID> selected;
    for (NodeID stop = 0; stop < stops; ++stop)
        selected.push_back(2 * stop + 1);

    const auto check_tour = [&](const std::vector<NodeID> &tour)
    {
        BOOST_REQUIRE_EQUAL(tour.size(), stops);
        auto sorted = tour;
        std::ranges::sort(sorted);
        BOOST_CHECK_EQUAL_COLLECTIONS(
            sorted.begin(), sorted.end(), selected.begin(), selected.end());
        for (NodeID leg = 0; leg < stops; ++leg)
            BOOST_CHECK(durations[tour[leg] * states + tour[(leg + 1) % stops]] !=
                        INVALID_EDGE_DURATION);
    };

    check_tour(noonBeanTrip(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true));

    auto fixed_seed = selected;
    osrm::engine::trip::detail::setRoundTripEndpoints(fixed_seed, selected[3], selected[2]);
    check_tour(fixed_seed);
    BOOST_CHECK_EQUAL(fixed_seed.front(), selected[3]);
    BOOST_CHECK_EQUAL(fixed_seed.back(), selected[2]);

    const auto fixed = noonBeanTrip(durations, offsets, 3, 2, true, fixed_seed);
    check_tour(fixed);
    BOOST_CHECK_EQUAL(fixed.front(), selected[3]);
    BOOST_CHECK_EQUAL(fixed.back(), selected[2]);

    // The SCC seed is independent of the duration matrix. A missing shortcut
    // still permits optimizing a tour whose actual legs have finite costs.
    durations[states + 5] = INVALID_EDGE_DURATION;
    check_tour(noonBeanTrip(durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true, selected));
}

BOOST_AUTO_TEST_CASE(road_components_respect_direction_excludes_and_closures)
{
    using osrm::extractor::EdgeBasedEdge;
    const auto road = [](NodeID from, NodeID to, EdgeWeight weight = EdgeWeight{1})
    { return EdgeBasedEdge{from, to, 0, weight, EdgeDuration{1}, EdgeDistance{1}, true, false}; };
    const std::vector edges{
        road(0, 1), road(1, 0), road(1, 2), road(2, 1, INVALID_EDGE_WEIGHT), road(2, 2)};
    const std::vector<std::vector<bool>> filters{{true, true, true}, {true, false, true}};
    const auto labels = osrm::util::computeDirectedTripComponents(3, edges, filters);
    BOOST_REQUIRE_EQUAL(labels.size(), 2u);
    BOOST_CHECK(labels[0][0] != SPECIAL_NODEID);
    BOOST_CHECK_EQUAL(labels[0][0], labels[0][1]);
    BOOST_CHECK_GT(labels[0][0], labels[0][2]);
    BOOST_CHECK_EQUAL(labels[1][0], SPECIAL_NODEID);
    BOOST_CHECK_EQUAL(labels[1][1], SPECIAL_NODEID);
    BOOST_CHECK_NE(labels[1][2], SPECIAL_NODEID);
}

BOOST_AUTO_TEST_CASE(packed_road_components_keep_exact_labels)
{
    const auto check_labels = [](const std::vector<NodeID> &labels)
    {
        const auto packed = osrm::storage::packTripComponents(labels);
        const osrm::util::TripComponentView view{
            packed.Header, packed.Directory, packed.Blocks, packed.Exceptions};
        BOOST_REQUIRE_EQUAL(view.size(), labels.size());
        BOOST_CHECK_LT(packed.sizeBytes(), labels.size() * sizeof(NodeID));
        for (std::size_t i = 0; i < labels.size(); ++i)
            BOOST_CHECK_EQUAL(view[i], labels[i]);
    };

    std::vector<NodeID> labels(1025, 37);
    for (const auto i : {0, 63, 64, 127, 128, 191, 192, 255, 256, 511, 1024})
        labels[i] = static_cast<NodeID>(i);
    labels[65] = SPECIAL_NODEID;
    check_labels(labels);
    check_labels(std::vector<NodeID>(1025, SPECIAL_NODEID));
}

BOOST_AUTO_TEST_SUITE_END()
