#include "util/static_rtree.hpp"
#include "extractor/edge_based_node_segment.hpp"
#include "storage/tar.hpp"
#include "engine/geospatial_query.hpp"
#include "util/block_delta_encoding.hpp"
#include "util/coordinate.hpp"
#include "util/coordinate_calculation.hpp"
#include "util/exception.hpp"
#include "util/rectangle.hpp"
#include "util/serialization.hpp"
#include "util/std_hash.hpp"
#include "util/typedefs.hpp"

#include "../common/random_seed.hpp"
#include "../common/temporary_file.hpp"
#include "mocks/mock_datafacade.hpp"

#include <boost/test/unit_test.hpp>

#include <cmath>
#include <cstdint>

#include <algorithm>
#include <array>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

BOOST_AUTO_TEST_SUITE(static_rtree)

using namespace osrm;
using namespace osrm::util;
using namespace osrm::test;

constexpr uint32_t TEST_BRANCHING_FACTOR = 8;
constexpr uint32_t TEST_LEAF_NODE_SIZE = 64;

using TestData = extractor::EdgeBasedNodeSegment;
using TestStaticRTree = StaticRTree<TestData,
                                    osrm::storage::Ownership::Container,
                                    TEST_BRANCHING_FACTOR,
                                    TEST_LEAF_NODE_SIZE>;
using MiniStaticRTree = StaticRTree<TestData, osrm::storage::Ownership::Container, 2, 128>;
using TestDataFacade = MockDataFacade<osrm::engine::routing_algorithms::ch::Algorithm>;

struct RoadSurfaceDataFacade final
    : MockBaseDataFacade,
      MockAlgorithmDataFacade<osrm::engine::routing_algorithms::ch::Algorithm>
{
    double GetRoadWidth(const NodeID id) const override final
    { return id < road_widths.size() ? road_widths[id] : 0.; }

    double GetMaxRoadHalfWidth() const override final
    {
        double max_road_half_width = 0.;
        for (const auto road_width : road_widths)
        {
            max_road_half_width = std::max(max_road_half_width, 0.5 * road_width);
        }
        return max_road_half_width;
    }

    std::vector<double> road_widths;
};

// Chosen by a fair W20 dice roll (this value is completely arbitrary)
static const int32_t WORLD_MIN_LAT = -85 * COORDINATE_PRECISION;
static const int32_t WORLD_MAX_LAT = 85 * COORDINATE_PRECISION;
static const int32_t WORLD_MIN_LON = -180 * COORDINATE_PRECISION;
static const int32_t WORLD_MAX_LON = 180 * COORDINATE_PRECISION;

template <typename DataT> class LinearSearchNN
{
  public:
    LinearSearchNN(const std::vector<Coordinate> &coords, const std::vector<DataT> &edges)
        : coords(coords), edges(edges)
    {
    }

    std::vector<DataT> Nearest(const Coordinate &input_coordinate, const unsigned num_results)
    {
        std::vector<DataT> local_edges(edges);

        auto projected_input = web_mercator::fromWGS84(input_coordinate);
        const auto segment_comparator = [this, &projected_input](const DataT &lhs, const DataT &rhs)
        {
            using web_mercator::fromWGS84;
            const auto lhs_result = coordinate_calculation::projectPointOnSegment(
                fromWGS84(coords[lhs.u]), fromWGS84(coords[lhs.v]), projected_input);
            const auto rhs_result = coordinate_calculation::projectPointOnSegment(
                fromWGS84(coords[rhs.u]), fromWGS84(coords[rhs.v]), projected_input);
            const auto lhs_squared_dist = coordinate_calculation::squaredEuclideanDistance(
                lhs_result.second, projected_input);
            const auto rhs_squared_dist = coordinate_calculation::squaredEuclideanDistance(
                rhs_result.second, projected_input);
            return lhs_squared_dist < rhs_squared_dist;
        };

        std::nth_element(local_edges.begin(),
                         local_edges.begin() + num_results,
                         local_edges.end(),
                         segment_comparator);
        local_edges.resize(num_results);

        return local_edges;
    }

  private:
    const std::vector<Coordinate> &coords;
    const std::vector<TestData> &edges;
};

template <unsigned NUM_NODES, unsigned NUM_EDGES> struct RandomGraphFixture
{
    RandomGraphFixture()
    {
        std::mt19937 g(osrm::test::getTestRandomSeed());

        std::uniform_int_distribution<> lat_udist(WORLD_MIN_LAT, WORLD_MAX_LAT);
        std::uniform_int_distribution<> lon_udist(WORLD_MIN_LON, WORLD_MAX_LON);

        for (unsigned i = 0; i < NUM_NODES; i++)
        {
            int lon = lon_udist(g);
            int lat = lat_udist(g);
            coords.emplace_back(Coordinate(FixedLongitude{lon}, FixedLatitude{lat}));
        }

        std::uniform_int_distribution<> edge_udist(0, coords.size() - 1);

        std::unordered_set<std::pair<unsigned, unsigned>> used_edges;

        while (edges.size() < NUM_EDGES)
        {
            TestData data;
            data.u = edge_udist(g);
            data.v = edge_udist(g);
            data.is_startpoint = true;
            if (!used_edges.contains(std::pair<unsigned, unsigned>(std::min(data.u, data.v),
                                                                   std::max(data.u, data.v))))
            {
                edges.emplace_back(data);
                used_edges.emplace(std::min(data.u, data.v), std::max(data.u, data.v));
            }
        }
    }

    std::vector<Coordinate> coords;
    std::vector<TestData> edges;
};

struct GraphFixture
{
    GraphFixture(const std::vector<std::pair<FloatLongitude, FloatLatitude>> &input_coords,
                 const std::vector<std::tuple<unsigned, unsigned, bool>> &input_edges)
    {

        for (unsigned i = 0; i < input_coords.size(); i++)
        {
            coords.emplace_back(input_coords[i].first, input_coords[i].second);
        }

        for (const auto &pair : input_edges)
        {
            TestData d;
            d.u = std::get<0>(pair);
            d.v = std::get<1>(pair);
            // We set the forward nodes to the target node-based-node IDs, just
            // so we have something to test against.  Because this isn't a real
            // graph, the actual values aren't important, we just need something
            // to examine during tests.
            d.forward_segment_id = {std::get<1>(pair), true};
            d.reverse_segment_id = {std::get<0>(pair), true};
            d.fwd_segment_position = 0;
            d.is_startpoint = std::get<2>(pair);
            edges.emplace_back(d);
        }
    }

    std::vector<Coordinate> coords;
    std::vector<TestData> edges;
};

using TestRandomGraphFixture_LeafHalfFull =
    RandomGraphFixture<TEST_LEAF_NODE_SIZE * 3, TEST_LEAF_NODE_SIZE / 2>;
using TestRandomGraphFixture_LeafFull =
    RandomGraphFixture<TEST_LEAF_NODE_SIZE * 5, TEST_LEAF_NODE_SIZE>;
using TestRandomGraphFixture_TwoLeaves =
    RandomGraphFixture<TEST_LEAF_NODE_SIZE * 10, TEST_LEAF_NODE_SIZE * 2>;
using TestRandomGraphFixture_Branch =
    RandomGraphFixture<TEST_LEAF_NODE_SIZE * TEST_BRANCHING_FACTOR * 3,
                       TEST_LEAF_NODE_SIZE * TEST_BRANCHING_FACTOR>;
using TestRandomGraphFixture_MultipleLevels =
    RandomGraphFixture<TEST_LEAF_NODE_SIZE * TEST_BRANCHING_FACTOR * 3,
                       TEST_LEAF_NODE_SIZE * TEST_BRANCHING_FACTOR * 2>;
using TestRandomGraphFixture_10_30 = RandomGraphFixture<10, 30>;

template <typename RTreeT>
void simple_verify_rtree(RTreeT &rtree,
                         const std::vector<Coordinate> &coords,
                         const std::vector<TestData> &edges)
{
    for (const auto &e : edges)
    {
        const Coordinate &pu = coords[e.u];
        const Coordinate &pv = coords[e.v];
        auto result_u = rtree.Nearest(pu, 1);
        auto result_v = rtree.Nearest(pv, 1);
        BOOST_CHECK(result_u.size() == 1 && result_v.size() == 1);
        BOOST_CHECK(result_u.front().data.u == e.u || result_u.front().data.v == e.u);
        BOOST_CHECK(result_v.front().data.u == e.v || result_v.front().data.v == e.v);
    }
}

template <typename RTreeT>
void sampling_verify_rtree(RTreeT &rtree,
                           LinearSearchNN<TestData> &lsnn,
                           const std::vector<Coordinate> &coords,
                           unsigned num_samples)
{
    std::mt19937 g(osrm::test::getTestRandomSeed());
    std::uniform_int_distribution<> lat_udist(WORLD_MIN_LAT, WORLD_MAX_LAT);
    std::uniform_int_distribution<> lon_udist(WORLD_MIN_LON, WORLD_MAX_LON);
    std::vector<Coordinate> queries;
    queries.reserve(num_samples);
    for (unsigned i = 0; i < num_samples; i++)
    {
        queries.emplace_back(FixedLongitude{lon_udist(g)}, FixedLatitude{lat_udist(g)});
    }

    for (const auto &q : queries)
    {
        auto result_rtree = rtree.Nearest(q, 1);
        auto result_lsnn = lsnn.Nearest(q, 1);
        BOOST_CHECK(result_rtree.size() == 1);
        BOOST_CHECK(result_lsnn.size() == 1);
        auto rtree_u = result_rtree.back().data.u;
        auto rtree_v = result_rtree.back().data.v;
        auto lsnn_u = result_lsnn.back().u;
        auto lsnn_v = result_lsnn.back().v;

        const double rtree_dist =
            coordinate_calculation::perpendicularDistance(coords[rtree_u], coords[rtree_v], q);
        const double lsnn_dist =
            coordinate_calculation::perpendicularDistance(coords[lsnn_u], coords[lsnn_v], q);

        BOOST_CHECK_CLOSE(rtree_dist, lsnn_dist, 0.0001);
    }
}

template <typename RTreeT, typename FixtureT>
auto make_rtree(const std::filesystem::path &path, FixtureT &fixture)
{ return RTreeT(fixture.edges, fixture.coords, path); }

template <typename RTreeT = TestStaticRTree, typename FixtureT>
void construction_test(const std::string &path, FixtureT &fixture)
{
    auto rtree = make_rtree<RTreeT>(path, fixture);
    LinearSearchNN<TestData> lsnn(fixture.coords, fixture.edges);

    simple_verify_rtree(rtree, fixture.coords, fixture.edges);
    sampling_verify_rtree(rtree, lsnn, fixture.coords, 100);
}

BOOST_FIXTURE_TEST_CASE(construct_tiny, TestRandomGraphFixture_10_30)
{
    using TinyTestTree = StaticRTree<TestData, osrm::storage::Ownership::Container, 2, 64>;
    construction_test<TinyTestTree>("test_tiny", *this);
}

BOOST_FIXTURE_TEST_CASE(construct_half_leaf_test, TestRandomGraphFixture_LeafHalfFull)
{ construction_test("test_1", *this); }

BOOST_FIXTURE_TEST_CASE(construct_full_leaf_test, TestRandomGraphFixture_LeafFull)
{ construction_test("test_2", *this); }

BOOST_FIXTURE_TEST_CASE(construct_two_leaves_test, TestRandomGraphFixture_TwoLeaves)
{ construction_test("test_3", *this); }

BOOST_FIXTURE_TEST_CASE(construct_branch_test, TestRandomGraphFixture_Branch)
{ construction_test("test_4", *this); }

BOOST_FIXTURE_TEST_CASE(construct_multiple_levels_test, TestRandomGraphFixture_MultipleLevels)
{ construction_test("test_5", *this); }

// Bug: If you querry a point that lies between two BBs that have a gap,
// one BB will be pruned, even if it could contain a nearer match.
BOOST_AUTO_TEST_CASE(regression_test)
{
    using Coord = std::pair<FloatLongitude, FloatLatitude>;
    using Edge = std::tuple<unsigned, unsigned, bool>;
    GraphFixture fixture(
        {
            Coord{FloatLongitude{0.0}, FloatLatitude{40.0}},   //
            Coord{FloatLongitude{5.0}, FloatLatitude{35.0}},   //
            Coord{FloatLongitude{5.0}, FloatLatitude{5.0}},    //
            Coord{FloatLongitude{10.0}, FloatLatitude{0.0}},   //
            Coord{FloatLongitude{10.0}, FloatLatitude{20.0}},  //
            Coord{FloatLongitude{5.0}, FloatLatitude{20.0}},   //
            Coord{FloatLongitude{100.0}, FloatLatitude{40.0}}, //
            Coord{FloatLongitude{105.0}, FloatLatitude{35.0}}, //
            Coord{FloatLongitude{105.0}, FloatLatitude{5.0}},  //
            Coord{FloatLongitude{110.0}, FloatLatitude{0.0}},  //
        },
        {Edge(0, 1, true), Edge(2, 3, true), Edge(4, 5, true), Edge(6, 7, true), Edge(8, 9, true)});

    TemporaryFile tmp;
    auto rtree = make_rtree<MiniStaticRTree>(tmp.path, fixture);
    LinearSearchNN<TestData> lsnn(fixture.coords, fixture.edges);

    // query a node just right of the center of the gap
    Coordinate input(FloatLongitude{55.1}, FloatLatitude{20.0});
    auto result_rtree = rtree.Nearest(input, 1);
    auto result_ls = lsnn.Nearest(input, 1);

    BOOST_CHECK(result_rtree.size() == 1);
    BOOST_CHECK(result_ls.size() == 1);

    BOOST_CHECK_EQUAL(result_ls.front().u, result_rtree.front().data.u);
    BOOST_CHECK_EQUAL(result_ls.front().v, result_rtree.front().data.v);
}

// Bug: If you querry a point with a narrow radius, no result should be returned
BOOST_AUTO_TEST_CASE(radius_regression_test)
{
    using Coord = std::pair<FloatLongitude, FloatLatitude>;
    using Edge = std::tuple<unsigned, unsigned, bool>;
    GraphFixture fixture(
        {
            Coord(FloatLongitude{0.0}, FloatLatitude{0.0}),
            Coord(FloatLongitude{10.0}, FloatLatitude{10.0}),
        },
        {Edge(0, 1, true), Edge(1, 0, true)});

    TemporaryFile tmp;
    auto rtree = make_rtree<MiniStaticRTree>(tmp.path, fixture);
    TestDataFacade mockfacade;
    engine::GeospatialQuery<MiniStaticRTree, TestDataFacade> query(
        rtree, fixture.coords, mockfacade);

    Coordinate input(FloatLongitude{5.2}, FloatLatitude{5.0});

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 0.01, std::nullopt, true);
        BOOST_CHECK_EQUAL(results.size(), 0);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 1, 0.01, std::nullopt, true);
        BOOST_CHECK_EQUAL(results.size(), 0);
    }
}

BOOST_AUTO_TEST_CASE(radius_search_accounts_for_road_width_and_prunes_locally)
{
    using Coord = std::pair<FloatLongitude, FloatLatitude>;
    using Edge = std::tuple<unsigned, unsigned, bool>;
    std::vector<Coord> coords;
    std::vector<Edge> raw_edges;
    std::vector<double> road_widths;

    // 8 wide-road edges near lon 0.0..0.008 and 8 narrow-road edges near lon 1.0..1.008
    // so MiniStaticRTree (leaf capacity ~6, branching 2) puts them in separate subtrees.
    for (unsigned i = 0; i < 8; ++i)
    {
        const double lon = i * 0.001;
        const unsigned base = static_cast<unsigned>(coords.size());
        coords.emplace_back(FloatLongitude{lon}, FloatLatitude{0.0});
        coords.emplace_back(FloatLongitude{lon + 0.0008}, FloatLatitude{0.0});
        raw_edges.emplace_back(base, base + 1, true);
        raw_edges.emplace_back(base + 1, base, true);
        road_widths.push_back(i == 0 ? 0. : 50.);
        road_widths.push_back(50.);
    }
    for (unsigned i = 0; i < 8; ++i)
    {
        const double lon = 1.0 + i * 0.001;
        const unsigned base = static_cast<unsigned>(coords.size());
        coords.emplace_back(FloatLongitude{lon}, FloatLatitude{0.0});
        coords.emplace_back(FloatLongitude{lon + 0.0008}, FloatLatitude{0.0});
        raw_edges.emplace_back(base, base + 1, true);
        raw_edges.emplace_back(base + 1, base, true);
        road_widths.push_back(0.);
        road_widths.push_back(0.);
    }

    GraphFixture fixture(coords, raw_edges);
    RoadSurfaceDataFacade facade;
    facade.road_widths = road_widths;

    auto get_half_width = [&road_widths](const TestData &edge)
    {
        double hw = 0.;
        if (edge.forward_segment_id.enabled && edge.forward_segment_id.id != SPECIAL_SEGMENTID &&
            edge.forward_segment_id.id < road_widths.size())
            hw = std::max(hw, 0.5 * road_widths[edge.forward_segment_id.id]);
        if (edge.reverse_segment_id.enabled && edge.reverse_segment_id.id != SPECIAL_SEGMENTID &&
            edge.reverse_segment_id.id < road_widths.size())
            hw = std::max(hw, 0.5 * road_widths[edge.reverse_segment_id.id]);
        return hw;
    };

    TemporaryFile tmp_local;
    MiniStaticRTree rtree_local(fixture.edges, fixture.coords, tmp_local.path, get_half_width);
    engine::GeospatialQuery<MiniStaticRTree, RoadSurfaceDataFacade> query_local(
        rtree_local, fixture.coords, facade);

    const Coordinate near_wide(FloatLongitude{0.0004}, FloatLatitude{0.0002});
    {
        auto results = query_local.NearestPhantomNodes(
            near_wide, osrm::engine::Approach::UNRESTRICTED, 0.01, std::nullopt, true);
        BOOST_CHECK_EQUAL(results.size(), 2);
    }
    {
        auto results = query_local.NearestPhantomNodes(
            near_wide, osrm::engine::Approach::UNRESTRICTED, 1, 0.01, std::nullopt, true);
        BOOST_CHECK_EQUAL(results.size(), 0);
    }

    // Near the narrow road, ~22 m away with 0.01 m radius: must NOT expand via the distant 50 m
    // road.
    const Coordinate near_narrow(FloatLongitude{1.0 + 0.0004}, FloatLatitude{0.0002});
    std::size_t filter_calls = 0;
    auto local_hits = rtree_local.SearchInRange(
        near_narrow,
        0.01,
        [&filter_calls](const MiniStaticRTree::CandidateSegment &)
        {
            ++filter_calls;
            return std::make_pair(true, true);
        },
        get_half_width,
        facade.GetMaxRoadHalfWidth());
    BOOST_CHECK_EQUAL(local_hits.size(), 0);
    BOOST_CHECK_EQUAL(filter_calls, 0);

    // Round-trip serialization preserves max_road_half_widths.
    TemporaryFile tmp_tar;
    {
        storage::tar::FileWriter writer(tmp_tar.path,
                                        storage::tar::FileWriter::GenerateFingerprint);
        util::serialization::write(writer, "/common/rtree", rtree_local);
    }
    storage::tar::FileReader reader(tmp_tar.path, storage::tar::FileReader::VerifyFingerprint);
    BOOST_CHECK(reader.HasEntry("/common/rtree/max_road_half_widths"));
    MiniStaticRTree rtree_loaded(tmp_local.path, fixture.coords);
    util::serialization::read(reader, "/common/rtree", rtree_loaded);
    std::size_t loaded_filter_calls = 0;
    auto loaded_hits = rtree_loaded.SearchInRange(
        near_narrow,
        0.01,
        [&loaded_filter_calls](const MiniStaticRTree::CandidateSegment &)
        {
            ++loaded_filter_calls;
            return std::make_pair(true, true);
        },
        get_half_width,
        facade.GetMaxRoadHalfWidth());
    BOOST_CHECK_EQUAL(loaded_hits.size(), 0);
    BOOST_CHECK_EQUAL(loaded_filter_calls, 0);

    // Fallback: tree without stored half-widths still finds the wide road via GetMaxRoadHalfWidth.
    TemporaryFile tmp_legacy;
    auto rtree_legacy = make_rtree<MiniStaticRTree>(tmp_legacy.path, fixture);
    engine::GeospatialQuery<MiniStaticRTree, RoadSurfaceDataFacade> query_legacy(
        rtree_legacy, fixture.coords, facade);
    auto legacy_results = query_legacy.NearestPhantomNodes(
        near_wide, osrm::engine::Approach::UNRESTRICTED, 0.01, std::nullopt, true);
    BOOST_CHECK_EQUAL(legacy_results.size(), 2);
}

BOOST_AUTO_TEST_CASE(permissive_edge_snapping)
{
    using Coord = std::pair<FloatLongitude, FloatLatitude>;
    using Edge = std::tuple<unsigned, unsigned, bool>;
    GraphFixture fixture(
        {
            Coord(FloatLongitude{0.0}, FloatLatitude{0.0}),
            Coord(FloatLongitude{0.001}, FloatLatitude{0.001}),
        },
        {Edge(0, 1, true), Edge(1, 0, false)});

    TemporaryFile tmp;
    auto rtree = make_rtree<MiniStaticRTree>(tmp.path, fixture);
    TestDataFacade mockfacade;
    engine::GeospatialQuery<MiniStaticRTree, TestDataFacade> query(
        rtree, fixture.coords, mockfacade);

    Coordinate input(FloatLongitude{0.0005}, FloatLatitude{0.0005});

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 1000, std::nullopt, false);
        BOOST_CHECK_EQUAL(results.size(), 1);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 1000, std::nullopt, true);
        BOOST_CHECK_EQUAL(results.size(), 2);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 10, 1000, std::nullopt, false);
        BOOST_CHECK_EQUAL(results.size(), 1);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 10, 1000, std::nullopt, true);
        BOOST_CHECK_EQUAL(results.size(), 2);
    }
}

BOOST_AUTO_TEST_CASE(bearing_tests)
{
    using Coord = std::pair<FloatLongitude, FloatLatitude>;
    using Edge = std::tuple<unsigned, unsigned, bool>;
    GraphFixture fixture(
        {
            Coord(FloatLongitude{0.0}, FloatLatitude{0.0}),
            Coord(FloatLongitude{10.0}, FloatLatitude{10.0}),
        },
        {Edge(0, 1, true), Edge(1, 0, true)});

    TemporaryFile tmp;
    auto rtree = make_rtree<MiniStaticRTree>(tmp.path, fixture);
    TestDataFacade mockfacade;
    engine::GeospatialQuery<MiniStaticRTree, TestDataFacade> query(
        rtree, fixture.coords, mockfacade);

    Coordinate input(FloatLongitude{5.1}, FloatLatitude{5.0});

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 5, std::nullopt, std::nullopt, false);
        BOOST_CHECK_EQUAL(results.size(), 2);
        BOOST_CHECK_EQUAL(results.back().phantom_node.forward_segment_id.id, 0);
        BOOST_CHECK_EQUAL(results.back().phantom_node.reverse_segment_id.id, 1);
    }

    {
        auto results = query.NearestPhantomNodes(input,
                                                 osrm::engine::Approach::UNRESTRICTED,
                                                 5,
                                                 std::nullopt,
                                                 engine::Bearing{270, 10},
                                                 false);
        BOOST_CHECK_EQUAL(results.size(), 0);
    }

    {
        auto results = query.NearestPhantomNodes(input,
                                                 osrm::engine::Approach::UNRESTRICTED,
                                                 5,
                                                 std::nullopt,
                                                 engine::Bearing{45, 10},
                                                 false);
        BOOST_CHECK_EQUAL(results.size(), 2);

        BOOST_CHECK(results[0].phantom_node.forward_segment_id.enabled);
        BOOST_CHECK(!results[0].phantom_node.reverse_segment_id.enabled);
        BOOST_CHECK_EQUAL(results[0].phantom_node.forward_segment_id.id, 1);

        BOOST_CHECK(!results[1].phantom_node.forward_segment_id.enabled);
        BOOST_CHECK(results[1].phantom_node.reverse_segment_id.enabled);
        BOOST_CHECK_EQUAL(results[1].phantom_node.reverse_segment_id.id, 1);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 11000, std::nullopt, true);
        BOOST_CHECK_EQUAL(results.size(), 2);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 10, 11000, std::nullopt, true);
        BOOST_CHECK_EQUAL(results.size(), 2);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 11000, engine::Bearing{270, 10}, true);
        BOOST_CHECK_EQUAL(results.size(), 0);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 10, 11000, engine::Bearing{270, 10}, true);
        BOOST_CHECK_EQUAL(results.size(), 0);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 11000, engine::Bearing{45, 10}, true);
        BOOST_CHECK_EQUAL(results.size(), 2);

        BOOST_CHECK(results[0].phantom_node.forward_segment_id.enabled);
        BOOST_CHECK(!results[0].phantom_node.reverse_segment_id.enabled);
        BOOST_CHECK_EQUAL(results[0].phantom_node.forward_segment_id.id, 1);

        BOOST_CHECK(!results[1].phantom_node.forward_segment_id.enabled);
        BOOST_CHECK(results[1].phantom_node.reverse_segment_id.enabled);
        BOOST_CHECK_EQUAL(results[1].phantom_node.reverse_segment_id.id, 1);
    }

    {
        auto results = query.NearestPhantomNodes(
            input, osrm::engine::Approach::UNRESTRICTED, 10, 11000, engine::Bearing{45, 10}, true);
        BOOST_CHECK_EQUAL(results.size(), 2);

        BOOST_CHECK(results[0].phantom_node.forward_segment_id.enabled);
        BOOST_CHECK(!results[0].phantom_node.reverse_segment_id.enabled);
        BOOST_CHECK_EQUAL(results[0].phantom_node.forward_segment_id.id, 1);

        BOOST_CHECK(!results[1].phantom_node.forward_segment_id.enabled);
        BOOST_CHECK(results[1].phantom_node.reverse_segment_id.enabled);
        BOOST_CHECK_EQUAL(results[1].phantom_node.reverse_segment_id.id, 1);
    }
}

BOOST_AUTO_TEST_CASE(bbox_search_tests)
{
    using Coord = std::pair<FloatLongitude, FloatLatitude>;
    using Edge = std::tuple<unsigned, unsigned, bool>;

    GraphFixture fixture(
        {
            Coord(FloatLongitude{0.0}, FloatLatitude{0.0}),
            Coord(FloatLongitude{1.0}, FloatLatitude{1.0}),
            Coord(FloatLongitude{2.0}, FloatLatitude{2.0}),
            Coord(FloatLongitude{3.0}, FloatLatitude{3.0}),
            Coord(FloatLongitude{4.0}, FloatLatitude{4.0}),
        },
        {Edge(0, 1, true), Edge(1, 2, true), Edge(2, 3, true), Edge(3, 4, true)});

    TemporaryFile tmp;
    auto rtree = make_rtree<MiniStaticRTree>(tmp.path, fixture);
    TestDataFacade mockfacade;
    engine::GeospatialQuery<MiniStaticRTree, TestDataFacade> query(
        rtree, fixture.coords, mockfacade);

    {
        RectangleInt2D bbox = {
            FloatLongitude{0.5}, FloatLongitude{1.5}, FloatLatitude{0.5}, FloatLatitude{1.5}};
        auto results = query.Search(bbox);
        BOOST_CHECK_EQUAL(results.size(), 2);
    }

    {
        RectangleInt2D bbox = {
            FloatLongitude{1.5}, FloatLongitude{3.5}, FloatLatitude{1.5}, FloatLatitude{3.5}};
        auto results = query.Search(bbox);
        BOOST_CHECK_EQUAL(results.size(), 3);
    }
}

BOOST_AUTO_TEST_CASE(rejects_unaligned_packed_leaf_file)
{
    TemporaryFile tmp;
    {
        std::ofstream leaves(tmp.path, std::ios::binary);
        leaves.put('\0');
        BOOST_REQUIRE(leaves.good());
    }

    const std::array<unsigned, 2> endpoints{0, 1};
    const auto encoded = encodeBlockDelta<unsigned>(endpoints);
    BOOST_REQUIRE(encoded);
    const SpatialDeltaView packed{encoded->Headers, encoded->Words};
    std::array<std::uint64_t, 2> levels{0, 0};
    using View = StaticRTree<TestData, storage::Ownership::View>;
    BOOST_CHECK_EXCEPTION(
        View({}, {levels.data(), levels.size()}, tmp.path, {}, packed),
        exception,
        [](const exception &error)
        { return std::string_view(error.what()) == "Invalid packed R-tree leaf file size"; });
}

BOOST_AUTO_TEST_SUITE_END()
