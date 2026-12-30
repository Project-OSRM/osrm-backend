#include "extractor/railway_routes.hpp"

#include "extractor/extraction_containers.hpp"
#include "extractor/scripting_environment_lua.hpp"
#include "util/exception.hpp"

#include "../mocks/mock_scripting_environment.hpp"

#include <boost/test/unit_test.hpp>

#include <osmium/builder/attr.hpp>
#include <osmium/memory/buffer.hpp>

#include <limits>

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
        routes.addRelation(buffer.get<osmium::Relation>(pos), "rail", 10, 10 / 3.6);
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

BOOST_AUTO_TEST_CASE(only_profiles_requesting_services_need_the_relation_pass)
{
    osrm::test::MockScriptingEnvironment default_environment;
    osrm::extractor::Sol2ScriptingEnvironment car(OSRM_PROFILES_DIR "/car.lua", {});
    osrm::extractor::Sol2ScriptingEnvironment bicycle(OSRM_PROFILES_DIR "/bicycle.lua", {});
    BOOST_CHECK(!default_environment.HasRouteRelations());
    BOOST_CHECK(!car.HasRouteRelations());
    BOOST_CHECK(bicycle.HasRouteRelations());
}

BOOST_AUTO_TEST_CASE(geometry_must_fit_the_node_id_space)
{
    const std::uint64_t limit = SPECIAL_NODEID;
    BOOST_CHECK_EQUAL(osrm::extractor::detail::checkedNodeCount(limit), limit);
    BOOST_CHECK_THROW(osrm::extractor::detail::checkedNodeCount(limit + 1), osrm::util::exception);
}

BOOST_AUTO_TEST_CASE(invalid_service_speeds_do_not_create_legs)
{
    const auto pos =
        osmium::builder::add_relation(buffer,
                                      attr::_member(osmium::item_type::node, 1, "stop"),
                                      attr::_member(osmium::item_type::node, 2, "stop"),
                                      attr::_member(osmium::item_type::way, 10, ""));
    for (const double speed : {0.,
                               -1.,
                               std::numeric_limits<double>::infinity(),
                               std::numeric_limits<double>::quiet_NaN()})
    {
        routes.addRelation(buffer.get<osmium::Relation>(pos), "rail", speed, 1);
        routes.addRelation(buffer.get<osmium::Relation>(pos), "rail", 10, speed);
    }
    addTrack(10, {1, 2});
    BOOST_CHECK(routes.buildLegs().empty());
}

BOOST_AUTO_TEST_CASE(shared_service_legs_keep_the_lowest_weight_and_its_corresponding_speed)
{
    const auto pos =
        osmium::builder::add_relation(buffer,
                                      attr::_member(osmium::item_type::node, 1, "stop"),
                                      attr::_member(osmium::item_type::node, 2, "stop"),
                                      attr::_member(osmium::item_type::way, 10, ""));
    const auto &service = buffer.get<osmium::Relation>(pos);
    routes.addRelation(service, "rail", 10, 2);
    routes.addRelation(service, "rail", 20, 1);
    routes.addRelation(service, "rail", 12, 2);
    addTrack(10, {1, 2});

    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 1);
    const auto &cost = legs.begin()->second.forward;
    BOOST_CHECK_EQUAL(cost.speed, 12);
    BOOST_CHECK_EQUAL(cost.rate, 2);
}

BOOST_AUTO_TEST_CASE(restricted_intermediate_stops_cannot_be_used_as_regular_stops)
{
    for (const auto *role : {"stop_entry_only", "stop_exit_only"})
        addService(attr::_member(osmium::item_type::node, 1, "stop"),
                   attr::_member(osmium::item_type::node, 2, role),
                   attr::_member(osmium::item_type::node, 3, "stop"),
                   attr::_member(osmium::item_type::way, 10, ""));
    addTrack(10, {1, 2, 3});
    BOOST_CHECK(routes.buildLegs().empty());
}

BOOST_AUTO_TEST_CASE(unsupported_member_roles_do_not_create_partial_services)
{
    addService(attr::_member(osmium::item_type::node, 1, "stop"),
               attr::_member(osmium::item_type::node, 2, "stop"),
               attr::_member(osmium::item_type::way, 10, ""),
               attr::_member(osmium::item_type::way, 11, "forward"));
    addTrack(10, {1, 2});
    BOOST_CHECK(routes.buildLegs().empty());
}

BOOST_AUTO_TEST_CASE(a_loop_back_to_the_same_stop_does_not_create_a_self_edge)
{
    addService(attr::_member(osmium::item_type::node, 1, "stop"),
               attr::_member(osmium::item_type::node, 1, "stop"),
               attr::_member(osmium::item_type::node, 3, "stop"),
               attr::_member(osmium::item_type::way, 10, ""));
    addTrack(10, {1, 2, 1, 3});
    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 1);
    BOOST_CHECK_EQUAL(legs.at({{1}, {3}}).forward.speed, 10);
}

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
    const auto &[path, leg] = *legs.begin();
    BOOST_CHECK((path == std::vector<OSMNodeID>{{2}, {4}, {3}}));
    BOOST_CHECK_EQUAL(leg.forward.speed, 10);
    BOOST_CHECK_EQUAL(leg.backward.speed, 0);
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
    BOOST_CHECK_EQUAL(legs.begin()->second.forward.speed, 0);
    BOOST_CHECK_EQUAL(legs.begin()->second.backward.speed, 10);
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
    BOOST_CHECK_EQUAL(legs.begin()->second.forward.speed, 10);
    BOOST_CHECK_EQUAL(legs.begin()->second.backward.speed, 10);
}

BOOST_AUTO_TEST_CASE(closed_way_orientation_follows_service_stops)
{
    addService(attr::_member(osmium::item_type::node, 3, "stop"),
               attr::_member(osmium::item_type::node, 2, "stop"),
               attr::_member(osmium::item_type::node, 4, "stop"),
               attr::_member(osmium::item_type::way, 10, ""),
               attr::_member(osmium::item_type::way, 11, ""));
    addTrack(10, {1, 2, 3, 1});
    addTrack(11, {1, 4});

    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 2);
    BOOST_CHECK_EQUAL(legs.at({{2}, {3}}).backward.speed, 10);
    BOOST_CHECK_EQUAL(legs.at({{2}, {1}, {4}}).forward.speed, 10);
}

BOOST_AUTO_TEST_CASE(passing_a_later_stop_does_not_create_a_shortcut)
{
    addService(attr::_member(osmium::item_type::node, 1, "stop"),
               attr::_member(osmium::item_type::node, 2, "stop"),
               attr::_member(osmium::item_type::node, 3, "stop"),
               attr::_member(osmium::item_type::way, 10, ""),
               attr::_member(osmium::item_type::way, 11, ""));
    addTrack(10, {1, 3, 2});
    addTrack(11, {2, 4, 3});

    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 2);
    BOOST_CHECK_EQUAL(legs.at({{1}, {3}, {2}}).forward.speed, 10);
    BOOST_CHECK_EQUAL(legs.at({{2}, {4}, {3}}).forward.speed, 10);
}

BOOST_AUTO_TEST_CASE(closed_way_preserves_incoming_geometry_in_either_direction)
{
    addService(attr::_member(osmium::item_type::node, 5, "stop"),
               attr::_member(osmium::item_type::node, 3, "stop"),
               attr::_member(osmium::item_type::node, 2, "stop"),
               attr::_member(osmium::item_type::node, 4, "stop"),
               attr::_member(osmium::item_type::way, 10, ""),
               attr::_member(osmium::item_type::way, 11, ""),
               attr::_member(osmium::item_type::way, 12, ""));
    addTrack(10, {5, 1});
    addTrack(11, {1, 2, 3, 1});
    addTrack(12, {1, 4});

    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 3);
    BOOST_CHECK_EQUAL(legs.at({{3}, {1}, {5}}).backward.speed, 10);
    BOOST_CHECK_EQUAL(legs.at({{2}, {3}}).backward.speed, 10);
    BOOST_CHECK_EQUAL(legs.at({{2}, {1}, {4}}).forward.speed, 10);
}

BOOST_AUTO_TEST_CASE(repeated_stop_visits_do_not_skip_the_intervening_leg)
{
    addService(attr::_member(osmium::item_type::node, 1, "stop"),
               attr::_member(osmium::item_type::node, 2, "stop"),
               attr::_member(osmium::item_type::node, 1, "stop"),
               attr::_member(osmium::item_type::node, 3, "stop"),
               attr::_member(osmium::item_type::way, 10, ""));
    addTrack(10, {1, 2, 4, 1, 3});

    const auto legs = routes.buildLegs();
    BOOST_REQUIRE_EQUAL(legs.size(), 3);
    BOOST_CHECK_EQUAL(legs.at({{1}, {2}}).forward.speed, 10);
    BOOST_CHECK_EQUAL(legs.at({{1}, {4}, {2}}).backward.speed, 10);
    BOOST_CHECK_EQUAL(legs.at({{1}, {3}}).forward.speed, 10);
}

BOOST_AUTO_TEST_SUITE_END()
