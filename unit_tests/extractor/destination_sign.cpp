#include "extractor/destination_sign_relation.hpp"
#include "guidance/annotate_signs.hpp"

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(destination_sign_relations)

BOOST_AUTO_TEST_CASE(only_a_single_direct_label_qualifies)
{
    using osrm::guidance::singleDestination;
    BOOST_CHECK_EQUAL(singleDestination({"Terminal 2", "Terminal 2", {}, {}}), "Terminal 2");
    BOOST_CHECK_EQUAL(singleDestination({"A1", {}, "A1", {}}), "A1");
    BOOST_CHECK(singleDestination({"A1", {}, {}, {}}).empty());
    BOOST_CHECK(singleDestination({"A1: Town", "Town", "A1", {}}).empty());
    BOOST_CHECK(singleDestination({"East, West", "East;West", {}, {}}).empty());
    BOOST_CHECK(singleDestination({"East", "East", {}, "A2"}).empty());
    BOOST_CHECK(singleDestination({"East", "East", {}, {}, "West"}).empty());
    BOOST_CHECK(singleDestination({"   ", "   ", {}, {}}).empty());
}

BOOST_AUTO_TEST_CASE(way_endpoints_and_node_roles)
{
    const std::vector<OSMNodeID> nodes{OSMNodeID{10}, OSMNodeID{20}, OSMNodeID{30}, OSMNodeID{40}};
    const OSMWayID west{100}, east{200}, through{300}, other{400};
    const std::unordered_map<OSMWayID, osrm::extractor::NodesOfWay> ways{
        {west, {west, {nodes[1], nodes[0]}}},
        {east, {east, {nodes[2], nodes[1]}}},
        {through, {through, {nodes[0], nodes[1], nodes[2]}}},
        {other, {other, {nodes[3], nodes[1]}}}};
    osrm::extractor::InputDestinationSign sign;
    sign.From = {{west}, {other}};
    sign.To.Way = east;
    osrm::extractor::DestinationSignMap turns;
    osrm::extractor::resolveDestinationSign(sign, ways, nodes, 5, turns);
    BOOST_REQUIRE_EQUAL(turns.size(), 1);
    BOOST_REQUIRE_EQUAL(turns.at(1).size(), 2);
    BOOST_CHECK_EQUAL(turns.at(1)[0].From, 0);
    BOOST_CHECK_EQUAL(turns.at(1)[1].From, 3);
    BOOST_CHECK_EQUAL(turns.at(1)[0].To, 2);
    BOOST_CHECK_EQUAL(turns.at(1)[0].Destination, 5);

    turns.clear();
    sign.Intersection = nodes[1];
    sign.From.clear();
    sign.To = {SPECIAL_OSM_WAYID, nodes[2]};
    osrm::extractor::resolveDestinationSign(sign, ways, nodes, 7, turns);
    BOOST_REQUIRE_EQUAL(turns.at(1).size(), 1);
    BOOST_CHECK_EQUAL(turns.at(1)[0].From, SPECIAL_NODEID);
    BOOST_CHECK_EQUAL(turns.at(1)[0].To, 2);

    turns.clear();
    sign.From = {{SPECIAL_OSM_WAYID, nodes[3]}};
    sign.To = {through};
    osrm::extractor::resolveDestinationSign(sign, ways, nodes, 1, turns);
    BOOST_CHECK(turns.empty());
    sign.To = {east};
    osrm::extractor::resolveDestinationSign(sign, ways, nodes, 1, turns);
    BOOST_REQUIRE_EQUAL(turns.at(1).size(), 1);
    BOOST_CHECK_EQUAL(turns.at(1)[0].From, 3);
    BOOST_CHECK_EQUAL(turns.at(1)[0].To, 2);
}

BOOST_AUTO_TEST_SUITE_END()
