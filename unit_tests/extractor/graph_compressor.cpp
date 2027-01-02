#include "extractor/graph_compressor.hpp"
#include "extractor/compressed_edge_container.hpp"
#include "extractor/maneuver_override.hpp"
#include "extractor/restriction.hpp"
#include "util/node_based_graph.hpp"
#include "util/typedefs.hpp"

#include "../unit_tests/mocks/mock_scripting_environment.hpp"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <unordered_set>
#include <vector>

BOOST_AUTO_TEST_SUITE(graph_compressor)

using namespace osrm;
using namespace osrm::extractor;
using InputEdge = util::NodeBasedDynamicGraph::InputEdge;
using Graph = util::NodeBasedDynamicGraph;

namespace
{

// creates a default edge of unit weight
inline InputEdge MakeUnitEdge(const NodeID from, const NodeID to)
{
    return {from,                          // source
            to,                            // target
            EdgeWeight{1},                 // weight
            EdgeDuration{1},               // duration
            EdgeDistance{1},               // distance
            GeometryID{0, false},          // geometry_id
            false,                         // reversed
            NodeBasedEdgeClassification(), // default flags
            0};                            // AnnotationID
}

bool compatible(Graph const &graph,
                const std::vector<NodeBasedEdgeAnnotation> &node_data_container,
                EdgeID const first,
                EdgeID second)
{
    auto const &first_flags = graph.GetEdgeData(first).flags;
    auto const &second_flags = graph.GetEdgeData(second).flags;
    if (!(first_flags == second_flags))
        return false;

    if (graph.GetEdgeData(first).reversed != graph.GetEdgeData(second).reversed)
        return false;

    auto const &first_annotation = node_data_container[graph.GetEdgeData(first).annotation_data];
    auto const &second_annotation = node_data_container[graph.GetEdgeData(second).annotation_data];

    return first_annotation.CanCombineWith(second_annotation);
}

} // namespace

BOOST_AUTO_TEST_CASE(long_road_test)
{
    //
    // 0---1---2---3---4
    //
    GraphCompressor compressor;

    std::vector<TurnRestriction> restrictions;
    std::vector<NodeBasedEdgeAnnotation> annotations(1);
    CompressedEdgeContainer container;
    test::MockScriptingEnvironment scripting_environment;
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;

    std::vector<InputEdge> edges = {MakeUnitEdge(0, 1),
                                    MakeUnitEdge(1, 0),
                                    MakeUnitEdge(1, 2),
                                    MakeUnitEdge(2, 1),
                                    MakeUnitEdge(2, 3),
                                    MakeUnitEdge(3, 2),
                                    MakeUnitEdge(3, 4),
                                    MakeUnitEdge(4, 3)};

    Graph graph(5, edges);
    BOOST_CHECK(compatible(graph, annotations, 0, 2));
    BOOST_CHECK(compatible(graph, annotations, 2, 4));
    BOOST_CHECK(compatible(graph, annotations, 4, 6));

    compressor.Compress(
        scripting_environment, restrictions, maneuver_overrides, graph, annotations, container);
    BOOST_CHECK_EQUAL(graph.FindEdge(0, 1), SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(graph.FindEdge(1, 2), SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(graph.FindEdge(2, 3), SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(graph.FindEdge(3, 4), SPECIAL_EDGEID);
    BOOST_CHECK(graph.FindEdge(0, 4) != SPECIAL_EDGEID);
}

BOOST_AUTO_TEST_CASE(loop_test)
{
    //
    // 0---1---2
    // |       |
    // 5---4---3
    //
    GraphCompressor compressor;

    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    std::vector<NodeBasedEdgeAnnotation> annotations(1);
    test::MockScriptingEnvironment scripting_environment;
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;

    std::vector<InputEdge> edges = {MakeUnitEdge(0, 1),
                                    MakeUnitEdge(0, 5),
                                    MakeUnitEdge(1, 0),
                                    MakeUnitEdge(1, 2),
                                    MakeUnitEdge(2, 1),
                                    MakeUnitEdge(2, 3),
                                    MakeUnitEdge(3, 2),
                                    MakeUnitEdge(3, 4),
                                    MakeUnitEdge(4, 3),
                                    MakeUnitEdge(4, 5),
                                    MakeUnitEdge(5, 0),
                                    MakeUnitEdge(5, 4)};

    Graph graph(6, edges);
    BOOST_CHECK(edges.size() == 12);
    BOOST_CHECK(compatible(graph, annotations, 0, 1));
    BOOST_CHECK(compatible(graph, annotations, 1, 2));
    BOOST_CHECK(compatible(graph, annotations, 2, 3));
    BOOST_CHECK(compatible(graph, annotations, 3, 4));
    BOOST_CHECK(compatible(graph, annotations, 4, 5));
    BOOST_CHECK(compatible(graph, annotations, 5, 6));
    BOOST_CHECK(compatible(graph, annotations, 6, 7));
    BOOST_CHECK(compatible(graph, annotations, 7, 8));
    BOOST_CHECK(compatible(graph, annotations, 8, 9));
    BOOST_CHECK(compatible(graph, annotations, 9, 10));
    BOOST_CHECK(compatible(graph, annotations, 10, 11));
    BOOST_CHECK(compatible(graph, annotations, 11, 0));

    compressor.Compress(
        scripting_environment, restrictions, maneuver_overrides, graph, annotations, container);

    BOOST_CHECK_EQUAL(graph.FindEdge(5, 0), SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(graph.FindEdge(0, 1), SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(graph.FindEdge(1, 2), SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(graph.FindEdge(2, 3), SPECIAL_EDGEID);
    BOOST_CHECK(graph.FindEdge(5, 3) != SPECIAL_EDGEID);
    BOOST_CHECK(graph.FindEdge(3, 4) != SPECIAL_EDGEID);
    BOOST_CHECK(graph.FindEdge(4, 5) != SPECIAL_EDGEID);
}

BOOST_AUTO_TEST_CASE(t_intersection)
{
    //
    // 0---1---2
    //     |
    //     3
    //
    GraphCompressor compressor;

    std::vector<NodeBasedEdgeAnnotation> annotations(1);
    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    test::MockScriptingEnvironment scripting_environment;
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;

    std::vector<InputEdge> edges = {MakeUnitEdge(0, 1),
                                    MakeUnitEdge(1, 0),
                                    MakeUnitEdge(1, 2),
                                    MakeUnitEdge(1, 3),
                                    MakeUnitEdge(2, 1),
                                    MakeUnitEdge(3, 1)};

    Graph graph(4, edges);
    BOOST_CHECK(compatible(graph, annotations, 0, 1));
    BOOST_CHECK(compatible(graph, annotations, 1, 2));
    BOOST_CHECK(compatible(graph, annotations, 2, 3));
    BOOST_CHECK(compatible(graph, annotations, 3, 4));
    BOOST_CHECK(compatible(graph, annotations, 4, 5));

    compressor.Compress(
        scripting_environment, restrictions, maneuver_overrides, graph, annotations, container);

    BOOST_CHECK(graph.FindEdge(0, 1) != SPECIAL_EDGEID);
    BOOST_CHECK(graph.FindEdge(1, 2) != SPECIAL_EDGEID);
    BOOST_CHECK(graph.FindEdge(1, 3) != SPECIAL_EDGEID);
}

BOOST_AUTO_TEST_CASE(street_name_changes)
{
    //
    // 0---1---2
    //
    GraphCompressor compressor;

    std::vector<NodeBasedEdgeAnnotation> annotations(2);
    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    test::MockScriptingEnvironment scripting_environment;
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;

    std::vector<InputEdge> edges = {
        MakeUnitEdge(0, 1), MakeUnitEdge(1, 0), MakeUnitEdge(1, 2), MakeUnitEdge(2, 1)};

    annotations[1].string_view_id = 1;
    edges[2].data.annotation_data = edges[3].data.annotation_data = 1;

    Graph graph(5, edges);
    BOOST_CHECK(compatible(graph, annotations, 0, 1));
    BOOST_CHECK(compatible(graph, annotations, 2, 3));

    compressor.Compress(
        scripting_environment, restrictions, maneuver_overrides, graph, annotations, container);

    BOOST_CHECK(graph.FindEdge(0, 1) != SPECIAL_EDGEID);
    BOOST_CHECK(graph.FindEdge(1, 2) != SPECIAL_EDGEID);
}

BOOST_AUTO_TEST_CASE(direction_changes)
{
    //
    // 0-->1---2
    //
    GraphCompressor compressor;

    std::vector<NodeBasedEdgeAnnotation> annotations(1);
    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    test::MockScriptingEnvironment scripting_environment;
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;

    std::vector<InputEdge> edges = {
        MakeUnitEdge(0, 1), MakeUnitEdge(1, 0), MakeUnitEdge(1, 2), MakeUnitEdge(2, 1)};
    // make first edge point forward
    edges[1].data.reversed = true;

    Graph graph(5, edges);
    compressor.Compress(
        scripting_environment, restrictions, maneuver_overrides, graph, annotations, container);

    BOOST_CHECK(graph.FindEdge(0, 1) != SPECIAL_EDGEID);
    BOOST_CHECK(graph.FindEdge(1, 2) != SPECIAL_EDGEID);
}

BOOST_AUTO_TEST_CASE(road_width_changes_block_compression)
{
    GraphCompressor compressor;
    test::MockScriptingEnvironment scripting_environment;

    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    std::vector<NodeBasedEdgeAnnotation> annotations(3);
    std::vector<std::uint16_t> road_widths = {650, 650, 2600};
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;
    std::vector<InputEdge> edges = {MakeUnitEdge(0, 1),
                                    MakeUnitEdge(1, 0),
                                    MakeUnitEdge(1, 2),
                                    MakeUnitEdge(2, 1),
                                    MakeUnitEdge(2, 3),
                                    MakeUnitEdge(3, 2)};

    edges[2].data.annotation_data = edges[3].data.annotation_data = 1;
    edges[4].data.annotation_data = edges[5].data.annotation_data = 2;

    Graph graph(4, edges);
    compressor.Compress(scripting_environment,
                        restrictions,
                        maneuver_overrides,
                        graph,
                        annotations,
                        container,
                        &road_widths);

    // Equal widths (0-1 and 1-2, both 6.5 m) compress together.
    BOOST_CHECK_EQUAL(graph.FindEdge(0, 1), SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(graph.FindEdge(1, 2), SPECIAL_EDGEID);
    const auto narrow_edge = graph.FindEdge(0, 2);
    BOOST_REQUIRE(narrow_edge != SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(road_widths[graph.GetEdgeData(narrow_edge).annotation_data], 650);

    // Differing width (2-3, 26.0 m) stays separate so widening does not leak backward.
    const auto wide_edge = graph.FindEdge(2, 3);
    BOOST_REQUIRE(wide_edge != SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(road_widths[graph.GetEdgeData(wide_edge).annotation_data], 2600);
}

BOOST_AUTO_TEST_CASE(road_width_change_propagates_turn_lanes_without_width)
{
    GraphCompressor compressor;
    test::MockScriptingEnvironment scripting_environment;

    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    std::vector<NodeBasedEdgeAnnotation> annotations(2);
    annotations[0].lane_description_id = 42;
    annotations[1].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    std::vector<std::uint16_t> road_widths = {975, 650};
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;
    std::vector<InputEdge> edges = {
        MakeUnitEdge(0, 1), MakeUnitEdge(1, 0), MakeUnitEdge(1, 2), MakeUnitEdge(2, 1)};
    edges[1].data.reversed = true;
    edges[3].data.reversed = true;
    edges[2].data.annotation_data = edges[3].data.annotation_data = 1;

    Graph graph(3, edges);
    compressor.Compress(scripting_environment,
                        restrictions,
                        maneuver_overrides,
                        graph,
                        annotations,
                        container,
                        &road_widths);

    // Edges stay separate with their own local widths.
    const auto e01 = graph.FindEdge(0, 1);
    const auto e12 = graph.FindEdge(1, 2);
    BOOST_REQUIRE(e01 != SPECIAL_EDGEID);
    BOOST_REQUIRE(e12 != SPECIAL_EDGEID);
    const auto a01 = graph.GetEdgeData(e01).annotation_data;
    const auto a12 = graph.GetEdgeData(e12).annotation_data;
    BOOST_CHECK_EQUAL(road_widths[a01], 975);
    BOOST_CHECK_EQUAL(road_widths[a12], 650);
    // Downstream edge inherits turn-lane description id.
    BOOST_CHECK_EQUAL(annotations[a12].lane_description_id, 42);
}

BOOST_AUTO_TEST_CASE(road_width_change_propagates_turn_lanes_in_descending_node_order)
{
    GraphCompressor compressor;
    test::MockScriptingEnvironment scripting_environment;

    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    std::vector<NodeBasedEdgeAnnotation> annotations(4);
    annotations[0].lane_description_id = 42;
    annotations[1].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    annotations[2].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    annotations[3].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    std::vector<std::uint16_t> road_widths = {700, 750, 800, 850};
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;

    // One-way descending chain: 4 -> 3 -> 2 -> 1 -> 0
    std::vector<InputEdge> edges = {MakeUnitEdge(4, 3),
                                    MakeUnitEdge(3, 4),
                                    MakeUnitEdge(3, 2),
                                    MakeUnitEdge(2, 3),
                                    MakeUnitEdge(2, 1),
                                    MakeUnitEdge(1, 2),
                                    MakeUnitEdge(1, 0),
                                    MakeUnitEdge(0, 1)};
    edges[1].data.reversed = true;
    edges[3].data.reversed = true;
    edges[5].data.reversed = true;
    edges[7].data.reversed = true;
    edges[2].data.annotation_data = edges[3].data.annotation_data = 1;
    edges[4].data.annotation_data = edges[5].data.annotation_data = 2;
    edges[6].data.annotation_data = edges[7].data.annotation_data = 3;
    std::sort(edges.begin(), edges.end());

    Graph graph(5, edges);
    compressor.Compress(scripting_environment,
                        restrictions,
                        maneuver_overrides,
                        graph,
                        annotations,
                        container,
                        &road_widths);

    const std::vector<std::pair<NodeID, NodeID>> segments = {{4, 3}, {3, 2}, {2, 1}, {1, 0}};
    const std::vector<std::uint16_t> expected_widths = {700, 750, 800, 850};
    for (std::size_t i = 0; i < segments.size(); ++i)
    {
        const auto e = graph.FindEdge(segments[i].first, segments[i].second);
        BOOST_REQUIRE(e != SPECIAL_EDGEID);
        const auto ann_id = graph.GetEdgeData(e).annotation_data;
        BOOST_CHECK_EQUAL(road_widths[ann_id], expected_widths[i]);
        BOOST_CHECK_EQUAL(annotations[ann_id].lane_description_id, 42);
    }
}

BOOST_AUTO_TEST_CASE(road_width_change_preserves_explicit_downstream_turn_lanes)
{
    GraphCompressor compressor;
    test::MockScriptingEnvironment scripting_environment;

    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    std::vector<NodeBasedEdgeAnnotation> annotations(4);
    annotations[0].lane_description_id = 42;
    annotations[1].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    annotations[2].lane_description_id = 99;
    annotations[3].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    std::vector<std::uint16_t> road_widths = {700, 750, 800, 850};
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;

    // One-way descending chain: 4 -> 3 -> 2 -> 1 -> 0
    std::vector<InputEdge> edges = {MakeUnitEdge(4, 3),
                                    MakeUnitEdge(3, 4),
                                    MakeUnitEdge(3, 2),
                                    MakeUnitEdge(2, 3),
                                    MakeUnitEdge(2, 1),
                                    MakeUnitEdge(1, 2),
                                    MakeUnitEdge(1, 0),
                                    MakeUnitEdge(0, 1)};
    edges[1].data.reversed = true;
    edges[3].data.reversed = true;
    edges[5].data.reversed = true;
    edges[7].data.reversed = true;
    edges[2].data.annotation_data = edges[3].data.annotation_data = 1;
    edges[4].data.annotation_data = edges[5].data.annotation_data = 2;
    edges[6].data.annotation_data = edges[7].data.annotation_data = 3;
    std::sort(edges.begin(), edges.end());

    Graph graph(5, edges);
    compressor.Compress(scripting_environment,
                        restrictions,
                        maneuver_overrides,
                        graph,
                        annotations,
                        container,
                        &road_widths);

    const std::vector<std::pair<NodeID, NodeID>> segments = {{4, 3}, {3, 2}, {2, 1}, {1, 0}};
    const std::vector<std::uint16_t> expected_widths = {700, 750, 800, 850};
    const std::vector<LaneDescriptionID> expected_lanes = {42, 42, 99, 99};
    for (std::size_t i = 0; i < segments.size(); ++i)
    {
        const auto e = graph.FindEdge(segments[i].first, segments[i].second);
        BOOST_REQUIRE(e != SPECIAL_EDGEID);
        const auto ann_id = graph.GetEdgeData(e).annotation_data;
        BOOST_CHECK_EQUAL(road_widths[ann_id], expected_widths[i]);
        BOOST_CHECK_EQUAL(annotations[ann_id].lane_description_id, expected_lanes[i]);
    }
}

BOOST_AUTO_TEST_CASE(road_width_change_propagates_turn_lanes_after_equal_width_compression)
{
    GraphCompressor compressor;
    test::MockScriptingEnvironment scripting_environment;

    std::vector<TurnRestriction> restrictions;
    CompressedEdgeContainer container;
    std::vector<NodeBasedEdgeAnnotation> annotations(4);
    annotations[0].lane_description_id = 42;
    annotations[1].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    annotations[2].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    annotations[3].lane_description_id = INVALID_LANE_DESCRIPTIONID;
    std::vector<std::uint16_t> road_widths = {700, 700, 800, 850};
    std::vector<UnresolvedManeuverOverride> maneuver_overrides;

    // One-way descending chain: 4 -> 3 -> 2 -> 1 -> 0
    // Node 2 (700 vs 800) is visited before node 3 (700 vs 700) compresses 4->3->2 into 4->2.
    std::vector<InputEdge> edges = {MakeUnitEdge(4, 3),
                                    MakeUnitEdge(3, 4),
                                    MakeUnitEdge(3, 2),
                                    MakeUnitEdge(2, 3),
                                    MakeUnitEdge(2, 1),
                                    MakeUnitEdge(1, 2),
                                    MakeUnitEdge(1, 0),
                                    MakeUnitEdge(0, 1)};
    edges[1].data.reversed = true;
    edges[3].data.reversed = true;
    edges[5].data.reversed = true;
    edges[7].data.reversed = true;
    edges[2].data.annotation_data = edges[3].data.annotation_data = 1;
    edges[4].data.annotation_data = edges[5].data.annotation_data = 2;
    edges[6].data.annotation_data = edges[7].data.annotation_data = 3;
    std::sort(edges.begin(), edges.end());

    Graph graph(5, edges);
    compressor.Compress(scripting_environment,
                        restrictions,
                        maneuver_overrides,
                        graph,
                        annotations,
                        container,
                        &road_widths);

    BOOST_CHECK_EQUAL(graph.FindEdge(4, 3), SPECIAL_EDGEID);
    BOOST_CHECK_EQUAL(graph.FindEdge(3, 2), SPECIAL_EDGEID);

    const std::vector<std::pair<NodeID, NodeID>> segments = {{4, 2}, {2, 1}, {1, 0}};
    const std::vector<std::uint16_t> expected_widths = {700, 800, 850};
    for (std::size_t i = 0; i < segments.size(); ++i)
    {
        const auto e = graph.FindEdge(segments[i].first, segments[i].second);
        BOOST_REQUIRE(e != SPECIAL_EDGEID);
        const auto ann_id = graph.GetEdgeData(e).annotation_data;
        BOOST_CHECK_EQUAL(road_widths[ann_id], expected_widths[i]);
        BOOST_CHECK_EQUAL(annotations[ann_id].lane_description_id, 42);
    }
}

BOOST_AUTO_TEST_SUITE_END()
