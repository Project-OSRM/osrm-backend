#include "extractor/destination_sign_relation.hpp"
#include "guidance/annotate_signs.hpp"

#include <boost/test/unit_test.hpp>

#include <osmium/builder/attr.hpp>
#include <osmium/memory/buffer.hpp>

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

BOOST_AUTO_TEST_CASE(parse_sign_members_and_labels)
{
    using osmium::builder::attr::_member;
    using osmium::builder::attr::_tag;
    const auto parse = [](const auto &...attributes)
    {
        osmium::memory::Buffer buffer{4096};
        const auto pos = osmium::builder::add_relation(buffer, attributes...);
        return osrm::extractor::parseDestinationSign(buffer.get<osmium::Relation>(pos));
    };

    const auto type = _tag("type", "destination_sign");
    const auto from = _member(osmium::item_type::way, 10, "from");
    const auto to = _member(osmium::item_type::way, 20, "to");
    const auto names = _tag("destination", "Newport, KY;Dayton");
    const auto sign = parse(type,
                            from,
                            to,
                            _member(osmium::item_type::node, 30, "sign"),
                            _member(osmium::item_type::node, 40, "via"),
                            names,
                            _tag("destination:ref", "US 27;KY 8"));
    BOOST_REQUIRE(sign.has_value());
    BOOST_CHECK(sign->Intersection == OSMNodeID{40});
    const auto packed = sign->pack();
    const auto labels = osrm::extractor::DestinationSign::unpack(packed);
    BOOST_CHECK_EQUAL(labels.display, "US 27, KY 8: Newport, KY, Dayton");
    BOOST_CHECK_EQUAL(labels.names, "Newport, KY;Dayton");
    BOOST_CHECK_EQUAL(labels.refs, "US 27;KY 8");

    BOOST_CHECK(!parse(_tag("type", "route"), from, to, names));
    BOOST_CHECK(!parse(type, from, to, names, _tag("bicycle", "yes")));
    BOOST_CHECK(!parse(type, from, to, _tag("destination:to", "Dayton")));
    BOOST_CHECK(!parse(type, from, names));
    BOOST_CHECK(!parse(type, to, names));
    BOOST_CHECK(!parse(type, from, to, _member(osmium::item_type::way, 40, "to"), names));
    BOOST_CHECK(!parse(type, from, _member(osmium::item_type::relation, 40, "to"), names));
}

BOOST_AUTO_TEST_CASE(reject_missing_or_ambiguous_endpoints)
{
    const std::vector<OSMNodeID> nodes{OSMNodeID{10}, OSMNodeID{20}, OSMNodeID{30}};
    const OSMWayID approach{1}, parallel{2}, loop{3}, missing{4};
    const std::unordered_map<OSMWayID, osrm::extractor::NodesOfWay> ways{
        {approach, {approach, {nodes[0], nodes[1]}}},
        {parallel, {parallel, {nodes[1], nodes[2], nodes[0]}}},
        {loop, {loop, {nodes[1], nodes[2], nodes[1]}}}};
    osrm::extractor::InputDestinationSign sign;
    sign.From = {{approach}};
    osrm::extractor::DestinationSignMap turns;
    for (const auto way : {parallel, missing})
    {
        sign.To = {way};
        osrm::extractor::resolveDestinationSign(sign, ways, nodes, 5, turns);
        BOOST_CHECK(turns.empty());
    }

    sign.Intersection = nodes[1];
    for (const auto way : {loop, missing})
    {
        sign.To = {way};
        osrm::extractor::resolveDestinationSign(sign, ways, nodes, 5, turns);
        BOOST_CHECK(turns.empty());
    }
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
