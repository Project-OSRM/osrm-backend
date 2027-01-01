#include "extractor/parallel_edge_selection.hpp"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <limits>
#include <vector>

using namespace osrm::extractor;

namespace
{

InternalExtractorEdge make_edge(RoadPriorityClass::Enum priority,
                                int weight = 100,
                                int duration = 100,
                                AnnotationID annotation = 0,
                                bool forward = true,
                                bool backward = true)
{
    InternalExtractorEdge edge;

    edge.result.source = 1;
    edge.result.target = 2;
    edge.result.weight = EdgeWeight{weight};
    edge.result.duration = EdgeDuration{duration};
    edge.result.annotation_data = annotation;

    edge.result.flags.forward = forward;
    edge.result.flags.backward = backward;

    edge.result.flags.road_classification.SetClass(priority);

    edge.source_coordinate = {};

    return edge;
}

std::vector<NodeBasedEdgeAnnotation> annotations()
{
    std::vector<NodeBasedEdgeAnnotation> result(3);

    result[0].string_view_id = EMPTY_STRINGVIEWID;
    result[1].string_view_id = 5;
    result[2].string_view_id = EMPTY_STRINGVIEWID;

    return result;
}

void check_selection(const std::vector<InternalExtractorEdge> &edges,
                     std::size_t expected_forward,
                     std::size_t expected_backward)
{
    const auto data = annotations();

    std::size_t i = 0;

    const auto [forward, backward] = SelectParallelEdges(edges, data, i, 1, 2);

    BOOST_CHECK_EQUAL(forward, expected_forward);
    BOOST_CHECK_EQUAL(backward, expected_backward);
    BOOST_CHECK_EQUAL(i, edges.size());
}

} // namespace

BOOST_AUTO_TEST_SUITE(parallel_edge_selection)

BOOST_AUTO_TEST_CASE(equal_cost_same_name)
{
    std::vector<InternalExtractorEdge> edges{make_edge(RoadPriorityClass::FOOT_PATH),
                                             make_edge(RoadPriorityClass::MAIN_RESIDENTIAL)};

    check_selection(edges, 1, 1);

    std::reverse(edges.begin(), edges.end());

    check_selection(edges, 0, 0);
}

BOOST_AUTO_TEST_CASE(weight_precedence)
{
    const std::vector<InternalExtractorEdge> edges{
        make_edge(RoadPriorityClass::MAIN_RESIDENTIAL, 101, 50),
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 200)};

    check_selection(edges, 1, 1);
}

BOOST_AUTO_TEST_CASE(duration_precedence)
{
    const std::vector<InternalExtractorEdge> edges{
        make_edge(RoadPriorityClass::MAIN_RESIDENTIAL, 100, 101),
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 100)};

    check_selection(edges, 1, 1);
}

BOOST_AUTO_TEST_CASE(name_precedence)
{
    // Named edge is ordered before the unnamed edge.
    const std::vector<InternalExtractorEdge> edges{
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 100, 1),
        make_edge(RoadPriorityClass::MAIN_RESIDENTIAL, 100, 100, 0)};

    check_selection(edges, 0, 0);
}

BOOST_AUTO_TEST_CASE(cost_precedes_name)
{
    const std::vector<InternalExtractorEdge> edges{
        make_edge(RoadPriorityClass::MAIN_RESIDENTIAL, 101, 100, 1),
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 100, 0)};

    check_selection(edges, 1, 1);
}

BOOST_AUTO_TEST_CASE(same_name_different_annotations)
{
    const std::vector<InternalExtractorEdge> edges{
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 100, 0),
        make_edge(RoadPriorityClass::MAIN_RESIDENTIAL, 100, 100, 2)};

    check_selection(edges, 1, 1);
}

BOOST_AUTO_TEST_CASE(direction_eligibility)
{
    const std::vector<InternalExtractorEdge> edges{
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 100, 0, true, true),
        make_edge(RoadPriorityClass::MAIN_RESIDENTIAL, 100, 100, 0, true, false)};

    check_selection(edges, 1, 0);
}

BOOST_AUTO_TEST_CASE(missing_backward_direction)
{
    const std::vector<InternalExtractorEdge> edges{
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 100, 0, true, false)};

    check_selection(edges, 0, std::numeric_limits<std::size_t>::max());
}

BOOST_AUTO_TEST_CASE(endpoint_group_boundary)
{
    std::vector<InternalExtractorEdge> edges{make_edge(RoadPriorityClass::FOOT_PATH),
                                             make_edge(RoadPriorityClass::MAIN_RESIDENTIAL)};

    edges[1].result.target = 3;

    const auto data = annotations();

    std::size_t i = 0;

    const auto [forward, backward] = SelectParallelEdges(edges, data, i, 1, 2);

    BOOST_CHECK_EQUAL(forward, 0);
    BOOST_CHECK_EQUAL(backward, 0);
    BOOST_CHECK_EQUAL(i, 1);
}

BOOST_AUTO_TEST_CASE(three_candidate_permutations)
{
    const std::vector<InternalExtractorEdge> candidates{
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 100, 1),
        make_edge(RoadPriorityClass::MAIN_RESIDENTIAL, 100, 100, 1),
        make_edge(RoadPriorityClass::PRIMARY, 100, 100, 1)};

    std::vector<std::size_t> order{0, 1, 2};

    do
    {
        std::vector<InternalExtractorEdge> edges;

        for (const auto index : order)
            edges.push_back(candidates[index]);

        const auto expected =
            static_cast<std::size_t>(std::find(order.begin(), order.end(), 2) - order.begin());

        check_selection(edges, expected, expected);

    } while (std::next_permutation(order.begin(), order.end()));
}

BOOST_AUTO_TEST_CASE(directional_candidate_permutations)
{
    const std::vector<InternalExtractorEdge> candidates{
        make_edge(RoadPriorityClass::FOOT_PATH, 100, 100, 1, true, true),
        make_edge(RoadPriorityClass::MAIN_RESIDENTIAL, 100, 100, 1, false, true),
        make_edge(RoadPriorityClass::PRIMARY, 100, 100, 1, true, false)};

    std::vector<std::size_t> order{0, 1, 2};

    do
    {
        std::vector<InternalExtractorEdge> edges;

        for (const auto index : order)
            edges.push_back(candidates[index]);

        const auto expected_forward =
            static_cast<std::size_t>(std::find(order.begin(), order.end(), 2) - order.begin());

        const auto expected_backward =
            static_cast<std::size_t>(std::find(order.begin(), order.end(), 1) - order.begin());

        check_selection(edges, expected_forward, expected_backward);

    } while (std::next_permutation(order.begin(), order.end()));
}

BOOST_AUTO_TEST_SUITE_END()
