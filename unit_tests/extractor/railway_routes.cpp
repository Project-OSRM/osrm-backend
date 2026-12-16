#include "extractor/railway_routes.hpp"

#include <boost/test/unit_test.hpp>

#include <osmium/builder/attr.hpp>
#include <osmium/memory/buffer.hpp>

namespace
{
namespace attr = osmium::builder::attr;

struct RailwayFixture
{
    osrm::extractor::RailwayRoutes routes;
    osmium::memory::Buffer buffer{4096, osmium::memory::Buffer::auto_grow::yes};

    template <typename... Members> void addService(Members... members)
    {
        const auto pos = osmium::builder::add_relation(buffer, members...);
        routes.addRelation(buffer.get<osmium::Relation>(pos), "rail", 10);
    }

    void addTrack(int id, std::initializer_list<osmium::object_id_type> nodes)
    {
        const auto pos = osmium::builder::add_way(
            buffer, attr::_id(id), attr::_tag("railway", "rail"), attr::_nodes(nodes));
        routes.addWay(buffer.get<osmium::Way>(pos), true, true);
    }
};
} // namespace

BOOST_FIXTURE_TEST_SUITE(railway_routes, RailwayFixture)

BOOST_AUTO_TEST_CASE(clipped_service_keeps_only_connected_consecutive_stops)
{
    addService(attr::_member(osmium::item_type::node, 1, "stop"),
               attr::_member(osmium::item_type::node, 2, "stop"),
               attr::_member(osmium::item_type::node, 3, "stop"),
               attr::_member(osmium::item_type::way, 10, ""),
               attr::_member(osmium::item_type::way, 11, ""),
               attr::_member(osmium::item_type::way, 12, ""));
    // The first track and stop fall outside the extract.
    addTrack(11, {4, 2});
    addTrack(12, {4, 3});

    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 1);
    const auto &[path, speeds] = *legs.begin();
    BOOST_CHECK((path == std::vector<OSMNodeID>{{2}, {4}, {3}}));
    BOOST_CHECK_EQUAL(speeds.forward, 10);
    BOOST_CHECK_EQUAL(speeds.backward, 0);
}

BOOST_AUTO_TEST_CASE(terminal_roles_and_platforms_do_not_allow_reverse_boarding)
{
    addService(attr::_member(osmium::item_type::node, 3, "stop_entry_only"),
               attr::_member(osmium::item_type::node, 2, "platform"),
               attr::_member(osmium::item_type::node, 1, "stop_exit_only"),
               attr::_member(osmium::item_type::way, 10, ""));
    addTrack(10, {1, 2, 3});
    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 1);
    BOOST_CHECK_EQUAL(legs.begin()->second.forward, 0);
    BOOST_CHECK_EQUAL(legs.begin()->second.backward, 10);
}

BOOST_AUTO_TEST_CASE(repeated_services_share_a_single_bidirectional_leg)
{
    for (const auto start : {1, 3, 1})
    {
        addService(attr::_member(osmium::item_type::node, start, "stop"),
                   attr::_member(osmium::item_type::node, 4 - start, "stop"),
                   attr::_member(osmium::item_type::way, 10, ""));
    }
    addTrack(10, {1, 2, 3});
    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 1);
    BOOST_CHECK_EQUAL(legs.begin()->second.forward, 10);
    BOOST_CHECK_EQUAL(legs.begin()->second.backward, 10);
}

BOOST_AUTO_TEST_SUITE_END()
