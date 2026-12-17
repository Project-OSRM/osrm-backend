#include "contractor/files.hpp"
#include "engine/datafacade/mmap_memory_allocator.hpp"
#include "engine/routing_algorithms.hpp"

#include "../common/temporary_file.hpp"

#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace osrm::engine
{
namespace
{
using Algorithm = routing_algorithms::ch::Algorithm;

class TableGraphFixture
{
  public:
    TableGraphFixture()
    {
        std::filesystem::create_directory(m_root);
        for (const auto &entry : std::filesystem::directory_iterator(OSRM_TEST_DATA_DIR "/ch"))
        {
            const auto name = entry.path().filename().string();
            if (name.starts_with("monaco.osrm.") && name != "monaco.osrm.hsgr")
                std::filesystem::copy_file(entry.path(), m_root / name);
        }
    }

    ~TableGraphFixture() { std::filesystem::remove_all(m_root); }

    std::shared_ptr<const DataFacade<Algorithm>>
    loadChain(NodeID length,
              NodeID peak,
              EdgeWeight weight,
              EdgeDuration duration,
              bool with_loop = false,
              std::optional<EdgeID> excluded_edge = std::nullopt) const
    {
        // The directed path is 0 -> ... -> peak -> ... -> length, plus an isolated node.
        // CH stores both halves of the path as arcs pointing toward the peak.
        std::vector<contractor::QueryEdge> edges;
        if (with_loop)
            edges.emplace_back(
                0,
                0,
                contractor::QueryEdge::EdgeData{
                    0, false, EdgeWeight{9}, EdgeDuration{90}, EdgeDistance{0}, true, false});
        for (NodeID node = 0; node < length; ++node)
        {
            const bool forward = node < peak;
            edges.emplace_back(forward ? node : node + 1,
                               forward ? node + 1 : node,
                               contractor::QueryEdge::EdgeData{
                                   0, false, weight, duration, EdgeDistance{0}, forward, !forward});
        }
        std::vector<bool> filter(edges.size(), true);
        if (excluded_edge)
            filter[*excluded_edge] = false;
        return loadGraph(length + 2, edges, std::move(filter));
    }

    std::shared_ptr<const DataFacade<Algorithm>> loadCycle() const
    {
        const contractor::QueryEdge::EdgeData edge{
            0, false, EdgeWeight{1}, EdgeDuration{10}, EdgeDistance{0}, true, false};
        return loadGraph(3, {{0, 1, edge}, {1, 0, edge}}, {true, true});
    }

  private:
    std::shared_ptr<const DataFacade<Algorithm>>
    loadGraph(NodeID nodes,
              const std::vector<contractor::QueryEdge> &edges,
              std::vector<bool> filter) const
    {
        std::unordered_map<std::string, contractor::ContractedMetric> metrics;
        metrics.emplace("test",
                        contractor::ContractedMetric{contractor::QueryGraph(nodes, edges),
                                                     {std::move(filter)}});

        const auto dataset = m_root / "monaco.osrm";
        storage::tar::FileReader reader(dataset.string() + ".edges",
                                        storage::tar::FileReader::VerifyFingerprint);
        unsigned checksum;
        reader.ReadInto("/common/connectivity_checksum", checksum);
        const guidance::QueryTurnData turns;
        contractor::files::writeGraph(dataset.string() + ".hsgr", metrics, checksum, &turns);
        auto allocator =
            std::make_shared<datafacade::MMapMemoryAllocator>(storage::StorageConfig{dataset});
        return std::make_shared<DataFacade<Algorithm>>(allocator, "test", 0);
    }

    std::filesystem::path m_root = std::filesystem::temp_directory_path() / random_string(16);
};

PhantomNode makePhantom(NodeID node, double order_ratio = 0.)
{
    PhantomNode segment;
    segment.forward_segment_id = SegmentID{node, true};
    return PhantomNode{segment,
                       segment.component,
                       EdgeWeight{0},
                       INVALID_EDGE_WEIGHT,
                       EdgeWeight{0},
                       EdgeWeight{0},
                       EdgeDistance{0},
                       INVALID_EDGE_DISTANCE,
                       EdgeDistance{0},
                       EdgeDistance{0},
                       EdgeDuration{0},
                       MAXIMAL_EDGE_DURATION,
                       EdgeDuration{0},
                       EdgeDuration{0},
                       true,
                       true,
                       false,
                       false,
                       {},
                       {},
                       order_ratio,
                       0,
                       0,
                       0};
}

} // namespace

BOOST_AUTO_TEST_SUITE(ch_dag_rphast)

BOOST_FIXTURE_TEST_CASE(weight_at_infinity_falls_back_to_stock_ch, TableGraphFixture)
{
    // Each edge is encodable. Their sum plus the lane bias is exactly the infinity sentinel.
    constexpr int edge_weight = ((1U << 31) - (1U << 28)) / 4;
    const std::vector<PhantomNodeCandidates> candidates{
        {makePhantom(0)}, {makePhantom(4)}, {makePhantom(5)}};
    SearchEngineData<Algorithm> working;
    for (const NodeID peak : {0, 2, 4})
    {
        const auto facade = loadChain(4, peak, EdgeWeight{edge_weight}, EdgeDuration{10});
        const RoutingAlgorithms<Algorithm> algorithms(working, facade, ManyToManyMode::Table);
        for (const bool transposed : {false, true})
        {
            const std::vector<std::size_t> sources =
                transposed ? std::vector<std::size_t>{0, 2} : std::vector<std::size_t>{0};
            const std::vector<std::size_t> targets =
                transposed ? std::vector<std::size_t>{1} : std::vector<std::size_t>{1, 2};
            BOOST_TEST_CONTEXT("peak " << peak << ", transposed " << transposed)
            {
                BOOST_CHECK(!routing_algorithms::ch::tryBatchedTable(
                    working, *facade, candidates, sources, targets));
                const auto durations =
                    algorithms.ManyToManySearch(candidates, sources, targets, false).first;
                BOOST_CHECK(durations ==
                            (std::vector<EdgeDuration>{EdgeDuration{40}, MAXIMAL_EDGE_DURATION}));
            }
        }
    }
}

BOOST_FIXTURE_TEST_CASE(duration_wrap_is_rejected_even_with_small_weights, TableGraphFixture)
{
    // Nine durations of 500,000,000 can wrap into an encodable lane even when the weight fits.
    // The total is not representable by stock CH either, so only exercise the batched guard.
    const auto facade = loadChain(9, 4, EdgeWeight{1}, EdgeDuration{500000000});
    const std::vector<PhantomNodeCandidates> candidates{
        {makePhantom(0)}, {makePhantom(9)}, {makePhantom(10)}};
    SearchEngineData<Algorithm> working;
    BOOST_CHECK(
        !routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0}, {1, 2}));
}

BOOST_FIXTURE_TEST_CASE(safe_chain_still_uses_batching, TableGraphFixture)
{
    const auto facade = loadChain(4, 2, EdgeWeight{1}, EdgeDuration{10});
    const std::vector<PhantomNodeCandidates> candidates{
        {makePhantom(0)}, {makePhantom(4)}, {makePhantom(5)}};
    SearchEngineData<Algorithm> working;
    const auto durations =
        routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0}, {1, 2});
    BOOST_REQUIRE(durations);
    BOOST_CHECK(*durations == (std::vector<EdgeDuration>{EdgeDuration{40}, MAXIMAL_EDGE_DURATION}));
}

BOOST_FIXTURE_TEST_CASE(cycles_in_either_sweep_decline_batching, TableGraphFixture)
{
    const auto facade = loadCycle();
    const std::vector<PhantomNodeCandidates> candidates{
        {makePhantom(0)}, {makePhantom(1)}, {makePhantom(2)}};
    SearchEngineData<Algorithm> working;
    BOOST_CHECK(
        !routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0}, {1, 2}));
    BOOST_CHECK(
        !routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0, 2}, {1}));
}

BOOST_FIXTURE_TEST_CASE(batched_sweeps_honor_the_active_edge_filter, TableGraphFixture)
{
    const auto facade = loadChain(4, 2, EdgeWeight{1}, EdgeDuration{10}, false, EdgeID{1});
    const std::vector<PhantomNodeCandidates> candidates{
        {makePhantom(0)}, {makePhantom(4)}, {makePhantom(1)}};
    SearchEngineData<Algorithm> working;
    const auto durations =
        routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0}, {1, 2});
    BOOST_REQUIRE(durations);
    BOOST_CHECK(*durations == (std::vector<EdgeDuration>{MAXIMAL_EDGE_DURATION, EdgeDuration{10}}));
}

BOOST_FIXTURE_TEST_CASE(only_duration_tables_take_the_batched_dispatch, TableGraphFixture)
{
    const auto facade = loadChain(4, 2, EdgeWeight{1}, EdgeDuration{10});
    const std::vector<PhantomNodeCandidates> candidates{
        {makePhantom(0)}, {makePhantom(4)}, {makePhantom(5)}};
    SearchEngineData<Algorithm> working;
    const RoutingAlgorithms<Algorithm> table(working, facade, ManyToManyMode::Table);
    const RoutingAlgorithms<Algorithm> general(working, facade);

    const std::vector<EdgeDuration> expected{EdgeDuration{40}, MAXIMAL_EDGE_DURATION};
    // Stock many-to-many initializes its heap; this safe batched request never needs it.
    working.many_to_many_heap.reset();
    const RoutingAlgorithmsInterface &table_interface = table;
    const auto durations_only = table_interface.ManyToManySearch(candidates, {0}, {1, 2}, false);
    BOOST_CHECK(durations_only.first == expected);
    BOOST_CHECK(durations_only.second.empty());
    BOOST_CHECK(!working.many_to_many_heap);

    const auto with_distances = table_interface.ManyToManySearch(candidates, {0}, {1, 2}, true);
    BOOST_CHECK(with_distances.first == expected);
    BOOST_CHECK(with_distances.second ==
                (std::vector<EdgeDistance>{EdgeDistance{0}, MAXIMAL_EDGE_DISTANCE}));
    BOOST_CHECK(working.many_to_many_heap);

    working.many_to_many_heap.reset();
    const RoutingAlgorithmsInterface &general_interface = general;
    const auto general_result = general_interface.ManyToManySearch(candidates, {0}, {1, 2}, false);
    BOOST_CHECK(general_result.first == expected);
    BOOST_CHECK(working.many_to_many_heap);
}

BOOST_FIXTURE_TEST_CASE(workset_lookup_grows_and_keeps_both_tiles, TableGraphFixture)
{
    const auto facade = loadChain(512, 256, EdgeWeight{1}, EdgeDuration{10});
    const std::vector<PhantomNodeCandidates> candidates{
        {makePhantom(0)}, {makePhantom(512)}, {makePhantom(513)}};
    const std::vector<std::size_t> sources(129, 0);
    std::vector<std::size_t> targets(130, 1);
    targets.back() = 2;

    SearchEngineData<Algorithm> working;
    const auto durations =
        routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, sources, targets);
    BOOST_REQUIRE(durations);
    std::vector<EdgeDuration> expected(sources.size() * targets.size(), EdgeDuration{5120});
    for (std::size_t row = 0; row < sources.size(); ++row)
        expected[(row + 1) * targets.size() - 1] = MAXIMAL_EDGE_DURATION;
    BOOST_CHECK(*durations == expected);
}

BOOST_FIXTURE_TEST_CASE(oversized_label_workspace_declines_batching, TableGraphFixture)
{
    constexpr NodeID length = 128 * 1024 - 2;
    const auto facade = loadChain(length, length / 2, EdgeWeight{1}, EdgeDuration{1});
    const std::vector<PhantomNodeCandidates> candidates{{makePhantom(0)}, {makePhantom(length)}};
    const std::vector<std::size_t> sources(128, 0), targets(128, 1);
    SearchEngineData<Algorithm> working;
    BOOST_CHECK(
        !routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, sources, targets));

    // The same workset is small enough to batch when the tile has only one lane.
    const auto small =
        routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0}, {1, 1});
    BOOST_REQUIRE(small);
    BOOST_CHECK(*small == (std::vector<EdgeDuration>(2, EdgeDuration{length})));
}

BOOST_FIXTURE_TEST_CASE(oversized_union_declines_even_for_a_small_table, TableGraphFixture)
{
    constexpr NodeID length = 128 * 1024;
    const auto facade = loadChain(length, length, EdgeWeight{1}, EdgeDuration{1});
    const std::vector<PhantomNodeCandidates> candidates{{makePhantom(0)}, {makePhantom(length)}};
    SearchEngineData<Algorithm> working;
    BOOST_CHECK(
        !routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0}, {1, 1}));
}

BOOST_FIXTURE_TEST_CASE(fallback_mask_preserves_same_node_loop, TableGraphFixture)
{
    const auto facade = loadChain(4, 2, EdgeWeight{8}, EdgeDuration{10}, true);
    auto source = makePhantom(0);
    source.forward_weight = EdgeWeight{5};
    source.forward_duration = EdgeDuration{5};
    const std::vector<PhantomNodeCandidates> candidates{
        {source}, {makePhantom(0)}, {makePhantom(4)}};
    SearchEngineData<Algorithm> working;
    const auto durations =
        routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0}, {1, 2});
    BOOST_REQUIRE(durations);
    BOOST_CHECK(*durations == (std::vector<EdgeDuration>{EdgeDuration{85}, EdgeDuration{35}}));
}

BOOST_FIXTURE_TEST_CASE(equal_rounded_weights_preserve_the_same_node_loop, TableGraphFixture)
{
    const auto facade = loadChain(4, 2, EdgeWeight{8}, EdgeDuration{10}, true);
    const std::vector<PhantomNodeCandidates> candidates{
        {makePhantom(0, 0.75)}, {makePhantom(0, 0.25)}, {makePhantom(4)}, {makePhantom(5)}};
    SearchEngineData<Algorithm> working;

    // The downstream source needs a loop despite tying the target's rounded weight.
    const auto forward =
        routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0}, {1, 2});
    BOOST_REQUIRE(forward);
    BOOST_CHECK(*forward == (std::vector<EdgeDuration>{EdgeDuration{90}, EdgeDuration{40}}));

    const auto transposed =
        routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {0, 3}, {1});
    BOOST_REQUIRE(transposed);
    BOOST_CHECK(*transposed ==
                (std::vector<EdgeDuration>{EdgeDuration{90}, MAXIMAL_EDGE_DURATION}));

    const auto upstream =
        routing_algorithms::ch::tryBatchedTable(working, *facade, candidates, {1}, {0, 2});
    BOOST_REQUIRE(upstream);
    BOOST_CHECK(*upstream == (std::vector<EdgeDuration>{EdgeDuration{0}, EdgeDuration{40}}));
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace osrm::engine
