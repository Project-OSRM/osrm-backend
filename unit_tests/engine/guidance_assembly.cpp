#include "extractor/travel_mode.hpp"

#include "engine/guidance/assemble_geometry.hpp"
#include "engine/guidance/assemble_leg.hpp"
#include "engine/guidance/assemble_overview.hpp"
#include "engine/guidance/assemble_route.hpp"
#include "engine/guidance/assemble_steps.hpp"
#include "engine/guidance/lane_processing.hpp"
#include "engine/guidance/post_processing.hpp"

#include "mocks/mock_datafacade.hpp"

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(guidance_assembly)

BOOST_AUTO_TEST_CASE(trim_short_segments)
{
    using namespace osrm::extractor;
    using namespace osrm::guidance;
    using namespace osrm::engine::guidance;
    using namespace osrm::engine;
    using namespace osrm::util;

    IntermediateIntersection intersection1{{-73.981154_lon, 40.767762_lat},
                                           {302},
                                           {1},
                                           IntermediateIntersection::NO_INDEX,
                                           0,
                                           {0, 255},
                                           {},
                                           {}};
    IntermediateIntersection intersection2{{-73.981495_lon, 40.768275_lat},
                                           {180},
                                           {1},
                                           0,
                                           IntermediateIntersection::NO_INDEX,
                                           {0, 255},
                                           {},
                                           {}};

    // Check that duplicated coordinate in the end is removed
    std::vector<RouteStep> steps = {{0,
                                     324,
                                     false,
                                     "Central Park West",
                                     "",
                                     "",
                                     {},
                                     "",
                                     "",
                                     "",
                                     0.2,
                                     1.9076601161280742,
                                     0.2,
                                     TRAVEL_MODE_DRIVING,
                                     {{-73.981492_lon, 40.768258_lat},
                                      329,
                                      348,
                                      {TurnType::ExitRotary, DirectionModifier::Straight},
                                      WaypointType::Depart,
                                      0},
                                     0,
                                     3,
                                     {intersection1},
                                     false},
                                    {0,
                                     324,
                                     false,
                                     "Central Park West",
                                     "",
                                     "",
                                     {},
                                     "",
                                     "",
                                     "",
                                     0,
                                     0,
                                     0,
                                     TRAVEL_MODE_DRIVING,
                                     {{-73.981495_lon, 40.768275_lat},
                                      0,
                                      0,
                                      {TurnType::NoTurn, DirectionModifier::UTurn},
                                      WaypointType::Arrive,
                                      0},
                                     2,
                                     3,
                                     {intersection2},
                                     false}};

    LegGeometry geometry;
    geometry.locations = {{-73.981492_lon, 40.768258_lat},
                          {-73.981495_lon, 40.768275_lat},
                          {-73.981495_lon, 40.768275_lat}};
    geometry.segment_offsets = {0, 2};
    geometry.segment_distances = {1.9076601161280742};
    geometry.node_ids = {NodeID{0}, NodeID{1}, NodeID{2}};
    geometry.annotations = {{1.9076601161280742, 0.2, 0.2, 0}, {0, 0, 0, 0}};

    trimShortSegments(steps, geometry);

    BOOST_CHECK_EQUAL(geometry.segment_distances.size(), 1);
    BOOST_CHECK_EQUAL(geometry.segment_offsets.size(), 2);
    BOOST_CHECK_EQUAL(geometry.segment_offsets.back(), 1);
    BOOST_CHECK_EQUAL(geometry.annotations.size(), 1);
    BOOST_CHECK_EQUAL(geometry.locations.size(), 2);
    BOOST_CHECK_EQUAL(geometry.node_ids.size(), 2);
}

using osrm::engine::guidance::LegGeometry;
using osrm::engine::guidance::RouteStep;
using osrm::engine::guidance::WaypointType;
using osrm::util::operator""_lat;
using osrm::util::operator""_lon;

namespace
{
std::vector<RouteStep> makeSteps(const LegGeometry &geometry)
{
    std::vector<RouteStep> steps(geometry.segment_offsets.size());
    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        auto &step = steps[i];
        const bool arrive = i == geometry.GetNumberOfSegments();
        step.geometry_begin = geometry.FrontIndex(i);
        step.geometry_end = arrive ? geometry.locations.size() : geometry.BackIndex(i) + 1;
        step.distance = arrive ? 0 : geometry.segment_distances[i];
        step.maneuver.location = geometry.locations[step.geometry_begin];
        step.intersections = {{step.maneuver.location, {90}, {true}, 0, 0, {}, {}, {}}};
    }
    steps.front().maneuver.waypoint_type = WaypointType::Depart;
    steps.front().maneuver.bearing_after = 90;
    steps.back().maneuver.waypoint_type = WaypointType::Arrive;
    return steps;
}
} // namespace

BOOST_AUTO_TEST_CASE(group_only_unambiguous_consecutive_forks)
{
    RouteStep fork{};
    fork.unique_destination = true;
    fork.destinations = {"Terminal 2", "Terminal 2", {}, {}};
    fork.distance = 100;
    fork.mode = osrm::extractor::TRAVEL_MODE_DRIVING;
    fork.maneuver.instruction.type = osrm::guidance::TurnType::Fork;
    fork.intersections.resize(1);
    std::vector<RouteStep> steps(3, fork);
    osrm::engine::guidance::groupSignedForks(steps);
    BOOST_REQUIRE_EQUAL(steps.size(), 3);
    BOOST_CHECK_EQUAL(steps[0].follow_signs, 3);
    BOOST_CHECK_EQUAL(steps[1].follow_signs, 0);
    BOOST_CHECK_EQUAL(steps[2].follow_signs, 0);

    const auto check_separate = [](RouteStep first, RouteStep second)
    {
        std::vector<RouteStep> pair{first, second};
        osrm::engine::guidance::groupSignedForks(pair);
        BOOST_CHECK_EQUAL(pair[0].follow_signs, 0);
        BOOST_CHECK_EQUAL(pair[1].follow_signs, 0);
    };
    auto other = fork;
    other.unique_destination = false;
    check_separate(fork, other);
    other = fork;
    other.distance = 100.1;
    check_separate(other, fork);
    other = fork;
    other.intersections.resize(2);
    check_separate(other, fork);
    other = fork;
    other.mode = osrm::extractor::TRAVEL_MODE_CYCLING;
    check_separate(fork, other);
    other = fork;
    other.maneuver.waypoint_type = WaypointType::Arrive;
    check_separate(fork, other);
    other = fork;
    other.maneuver.instruction.type = osrm::guidance::TurnType::Turn;
    check_separate(fork, other);
    other = fork;
    other.destinations = {"Terminal 3", "Terminal 3", {}, {}};
    check_separate(fork, other);
    other.destinations = {"Terminal 2", {}, "Terminal 2", {}};
    check_separate(fork, other);
}

BOOST_AUTO_TEST_CASE(trim_short_departure_keeps_the_whole_approach)
{
    LegGeometry geometry;
    geometry.locations = {{1.000000_lon, 1.0_lat},
                          {1.000002_lon, 1.0_lat},
                          {1.000005_lon, 1.0_lat},
                          {1.000005_lon, 1.001_lat},
                          {1.001005_lon, 1.001_lat}};
    geometry.node_ids = {0, 1, 2, 3, 4};
    geometry.annotations = {{0.2, 0, 0, 0}, {0.4, 0, 0, 0}, {111, 0, 0, 0}, {111, 0, 0, 0}};
    geometry.segment_offsets = {0, 2, 3, 4};
    geometry.segment_distances = {0.6, 111, 111};

    auto steps = makeSteps(geometry);
    const auto original = geometry;
    trimShortSegments(steps, geometry);

    BOOST_REQUIRE_EQUAL(steps.size(), 3);
    BOOST_CHECK_EQUAL(steps.front().distance, 111.6);
    BOOST_CHECK_EQUAL(steps.front().geometry_begin, 0);
    BOOST_CHECK_EQUAL(steps.front().geometry_end, 4);
    BOOST_CHECK_EQUAL(steps[1].geometry_begin, 3);
    BOOST_CHECK(steps.front().maneuver.location == original.locations.front());
    BOOST_CHECK(steps.front().intersections.front().location == original.locations.front());
    BOOST_CHECK_EQUAL(steps.front().maneuver.bearing_after, 0);
    BOOST_CHECK_EQUAL(steps.front().intersections.front().bearings.front(), 0);
    BOOST_CHECK(geometry.locations == original.locations);
    BOOST_CHECK(geometry.node_ids == original.node_ids);
    BOOST_CHECK_EQUAL(geometry.annotations.size(), original.annotations.size());
    BOOST_CHECK(geometry.segment_offsets == std::vector<std::size_t>({0, 3, 4}));
    BOOST_CHECK(geometry.segment_distances == std::vector<double>({111.6, 111}));
}

BOOST_AUTO_TEST_CASE(trim_zero_length_departure_keeps_turn_cost_and_fallback_bearing)
{
    LegGeometry geometry;
    geometry.locations = {{1.0_lon, 1.0_lat}, {1.0_lon, 1.0_lat}, {1.0_lon, 1.0_lat}};
    geometry.node_ids = {0, 1, 2};
    geometry.annotations = {{0, 0, 0, 0}, {0, 0, 0, 0}};
    geometry.segment_offsets = {0, 1, 2};
    geometry.segment_distances = {0, 0};
    auto steps = makeSteps(geometry);
    steps.front().duration = 20;
    steps.front().weight = 5;

    trimShortSegments(steps, geometry);

    BOOST_REQUIRE_EQUAL(steps.size(), 2);
    BOOST_CHECK_EQUAL(steps.front().duration, 20);
    BOOST_CHECK_EQUAL(steps.front().weight, 5);
    BOOST_CHECK_EQUAL(steps.front().maneuver.bearing_after, 90);
    BOOST_CHECK_EQUAL(steps.front().intersections.front().bearings.front(), 90);
    BOOST_CHECK_EQUAL(steps.front().geometry_begin, 0);
    BOOST_CHECK_EQUAL(steps.back().geometry_begin, 1);
    BOOST_CHECK(geometry.node_ids == std::vector<NodeID>({1, 2}));
    BOOST_CHECK(geometry.segment_offsets == std::vector<std::size_t>({0, 1}));
    BOOST_CHECK_EQUAL(geometry.annotations.size(), 1);
}

BOOST_AUTO_TEST_CASE(trim_repeated_coordinate_on_a_single_short_segment)
{
    LegGeometry geometry;
    geometry.locations = {{1.0_lon, 1.0_lat}, {1.0_lon, 1.0_lat}, {1.0_lon, 1.000005_lat}};
    geometry.node_ids = {0, 1, 2};
    geometry.annotations = {{0, 0, 0, 0}, {0.6, 0, 0, 0}};
    geometry.segment_offsets = {0, 2};
    geometry.segment_distances = {0.6};
    auto steps = makeSteps(geometry);

    trimShortSegments(steps, geometry);

    BOOST_REQUIRE_EQUAL(steps.size(), 2);
    BOOST_CHECK_EQUAL(steps.front().distance, 0.6);
    BOOST_CHECK_EQUAL(steps.front().maneuver.bearing_after, 0);
    BOOST_CHECK_EQUAL(steps.front().geometry_end, 2);
    BOOST_CHECK_EQUAL(steps.back().geometry_begin, 1);
    BOOST_CHECK(geometry.segment_distances == std::vector<double>({0.6}));
    BOOST_CHECK(geometry.segment_offsets == std::vector<std::size_t>({0, 1}));
    BOOST_CHECK(geometry.node_ids == std::vector<NodeID>({1, 2}));
    BOOST_REQUIRE_EQUAL(geometry.annotations.size(), 1);
    BOOST_CHECK_EQUAL(geometry.annotations.front().distance, 0.6);
}

BOOST_AUTO_TEST_CASE(divided_right_turn_requires_approach_arrows_and_a_forced_crossing)
{
    namespace Direction = osrm::guidance::DirectionModifier;
    namespace Turn = osrm::guidance::TurnType;
    namespace Lane = osrm::extractor::TurnLaneType;

    struct SignedApproach final : osrm::test::MockBaseDataFacade
    {
        LaneDescriptionID GetLaneDescriptionID(const NodeID id) const override
        { return id == 1 ? 0 : MockBaseDataFacade::GetLaneDescriptionID(id); }

        osrm::extractor::TurnLaneDescription
        GetTurnDescription(const LaneDescriptionID) const override
        { return {Lane::left, Lane::right}; }
    };

    // Three 30-degree bends take the route from north to east. The other exit goes west.
    std::vector<RouteStep> steps(4);
    steps.front().from_id = 1;
    for (std::size_t i = 1; i < steps.size(); ++i)
    {
        steps[i].name = "Approach";
        steps[i].distance = 10.;
        steps[i].geometry_begin = i;
        steps[i].maneuver.instruction = {Turn::Suppressed, Direction::Straight};
    }
    steps[1].intersections = {{{}, {30, 180, 270}, {true, false, true}, 1, 0, {}, {}, {}}};
    steps[2].intersections = {{{}, {60, 210, 300}, {true, false, false}, 1, 0, {}, {}, {}}};
    steps[3].intersections = {{{}, {90, 240, 330}, {true, false, false}, 1, 0, {}, {}, {}}};
    auto &exit = steps.back().maneuver.instruction;
    exit = {Turn::Turn, Direction::Straight};

    correctDividedTurns(osrm::test::MockBaseDataFacade{}, steps);
    BOOST_CHECK(exit.direction_modifier == Direction::Straight);

    steps[2].intersections.front().entry[2] = true;
    correctDividedTurns(SignedApproach{}, steps);
    BOOST_CHECK(exit.direction_modifier == Direction::Straight);

    steps[2].intersections.front().entry[2] = false;
    correctDividedTurns(SignedApproach{}, steps);
    BOOST_CHECK(exit.direction_modifier == Direction::Right);
}

BOOST_AUTO_TEST_SUITE_END()
