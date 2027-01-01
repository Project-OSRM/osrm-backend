#include "partitioner/bisection_graph_view.hpp"
#include "partitioner/dinic_max_flow.hpp"
#include "partitioner/graph_generator.hpp"
#include "partitioner/recursive_bisection_state.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

using namespace osrm::partitioner;
using namespace osrm::util;

BOOST_AUTO_TEST_SUITE(dinic_algorithm)

BOOST_AUTO_TEST_CASE(horizontal_cut_between_two_grids)
{
    // 40 entries of left/right edges
    const double step_size = 0.01;
    const int rows = 10;
    const int cols = 10;

    // build a small grid (10*10) and a (100 * 10) below (to make the different steps unique)
    auto graph = [&]()
    {
        std::vector<Coordinate> grid_coordinates;
        std::vector<EdgeWithSomeAdditionalData> grid_edges;

        const auto connect = [&grid_edges](const NodeID from, const NodeID to)
        {
            grid_edges.push_back({from, to, 1});
            grid_edges.push_back({to, from, 1});
        };

        // 10 rows of large components, interrupted by small disconnected components
        const auto small_coordinates = makeGridCoordinates(rows, cols, step_size, 0, 0);
        grid_coordinates.insert(
            grid_coordinates.end(), small_coordinates.begin(), small_coordinates.end());

        // connect the grid edges, starting with i * (rows * cols + 1) as first id (0,11,22...)
        const auto small_edges = makeGridEdges(rows, cols, 0);
        grid_edges.insert(grid_edges.end(), small_edges.begin(), small_edges.end());

        const auto large_coordinates =
            makeGridCoordinates(10 * rows, cols, step_size, 0, rows * step_size);
        grid_coordinates.insert(
            grid_coordinates.end(), large_coordinates.begin(), large_coordinates.end());
        const auto large_edges = makeGridEdges(10 * rows, cols, (rows * cols));
        grid_edges.insert(grid_edges.end(), large_edges.begin(), large_edges.end());

        connect(45, 1001);
        connect(55, 800);
        connect(65, 600);
        connect(75, 200);

        groupEdgesBySource(grid_edges.begin(), grid_edges.end());
        return makeBisectionGraph(grid_coordinates, adaptToBisectionEdge(std::move(grid_edges)));
    }();

    RecursiveBisectionState bisection_state(graph);
    BisectionGraphView view(graph);

    using Terminal = DinicMaxFlow::Terminal;
    std::vector<Terminal> terminals(view.NumberOfNodes(), Terminal::None);

    for (int i = 0; i < 10; ++i)
    {
        terminals[i] = Terminal::Source;
        terminals[1000 + i] = Terminal::Sink;
    }

    DinicMaxFlow flow;
    const auto cut = flow(view, terminals);
    BOOST_REQUIRE(cut);
    BOOST_CHECK_EQUAL(cut->num_edges, 4);
    const std::atomic<std::size_t> too_small{3};
    const std::atomic<std::size_t> equal{4};
    BOOST_CHECK(!flow(view, terminals, &too_small));
    const auto accepted = flow(view, terminals, &equal);
    BOOST_REQUIRE(accepted);
    BOOST_CHECK(accepted->flags == cut->flags);
}

BOOST_AUTO_TEST_CASE(cut_with_a_single_junction_cycle)
{
    const std::vector<std::pair<NodeID, NodeID>> links{{0, 1}, {0, 2}, {2, 3}, {3, 0}};
    std::vector<BisectionInputEdge> edges;
    for (const auto &[from, to] : links)
    {
        edges.emplace_back(from, to);
        edges.emplace_back(to, from);
    }
    groupEdgesBySource(edges.begin(), edges.end());
    const auto graph = makeBisectionGraph(std::vector<Coordinate>(4), edges);
    const BisectionGraphView view(graph);

    using Terminal = DinicMaxFlow::Terminal;
    std::vector<Terminal> terminals{
        Terminal::Source, Terminal::Sink, Terminal::None, Terminal::None};
    const auto cut = DinicMaxFlow{}(view, terminals);
    BOOST_REQUIRE(cut);
    const std::vector<bool> attached_to_source{true, false, true, true};
    BOOST_CHECK_EQUAL(cut->num_edges, 1);
    BOOST_CHECK(cut->flags == attached_to_source);

    terminals[3] = Terminal::Sink;
    const auto cut_through_cycle = DinicMaxFlow{}(view, terminals);
    BOOST_REQUIRE(cut_through_cycle);
    const std::vector<bool> source_only{true, false, false, false};
    BOOST_CHECK_EQUAL(cut_through_cycle->num_edges, 3);
    BOOST_CHECK(cut_through_cycle->flags == source_only);
}

BOOST_AUTO_TEST_SUITE_END()
