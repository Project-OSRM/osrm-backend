#include "partitioner/partitioner.hpp"
#include "partitioner/bisection_graph.hpp"
#include "partitioner/bisection_to_partition.hpp"
#include "partitioner/cell_statistics.hpp"
#include "partitioner/cell_storage.hpp"
#include "partitioner/edge_based_graph_reader.hpp"
#include "partitioner/files.hpp"
#include "partitioner/multi_level_partition.hpp"
#include "partitioner/recursive_bisection.hpp"
#include "partitioner/remove_unconnected.hpp"
#include "partitioner/renumber.hpp"
#include "storage/compact_dataset.hpp"

#include "extractor/compressed_node_based_graph_edge.hpp"
#include "extractor/files.hpp"
#include "extractor/heap_pages.hpp"

#include "util/coordinate.hpp"
#include "util/exception.hpp"
#include "util/geojson_debug_logger.hpp"
#include "util/integer_range.hpp"
#include "util/iterator_adapters.hpp"
#include "util/meminfo.hpp"

#include "util/json_container.hpp"
#include "util/log.hpp"
#include "util/mmap_file.hpp"
#include "util/timing_util.hpp"

#include <boost/assert.hpp>
#include <tbb/global_control.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <limits>
#include <vector>

namespace osrm::partitioner
{
auto getGraphBisection(const PartitionerConfig &config)
{
    std::vector<extractor::CompressedNodeBasedGraphEdge> edges;
    extractor::files::readCompressedNodeBasedGraph(config.GetPath(".osrm.cnbg"), edges);
    groupEdgesBySource(begin(edges), end(edges));

    std::vector<util::Coordinate> coordinates;
    extractor::files::readNodeCoordinates(config.GetPath(".osrm.nbg_nodes"), coordinates);

    util::Log() << "Loaded compressed node based graph: " << edges.size() << " edges, "
                << coordinates.size() << " nodes";

    auto graph = makeBisectionGraph(coordinates, adaptToBisectionEdge(std::move(edges)));

    util::Log() << " running partition: " << config.max_cell_sizes.front() << " " << config.balance
                << " " << config.boundary_factor << " " << config.num_optimizing_cuts << " "
                << config.small_component_size
                << " # max_cell_size balance boundary cuts small_component_size";
    RecursiveBisection recursive_bisection(graph,
                                           config.max_cell_sizes.front(),
                                           config.balance,
                                           config.boundary_factor,
                                           config.num_optimizing_cuts,
                                           config.small_component_size);

    // Return bisection ids, keyed by node based graph nodes
    return recursive_bisection.BisectionIDs();
}

namespace
{
std::vector<BisectionID> getCompactGraphBisection(const PartitionerConfig &config)
{
    if (config.small_component_size == 0)
        return getGraphBisection(config);

    constexpr auto coordinate_entry = "/common/nbn_data/coordinates";
    storage::tar::FileReader coordinates_reader(config.GetPath(".osrm.nbg_nodes"),
                                                storage::tar::FileReader::VerifyFingerprint);
    const auto count = coordinates_reader.ReadElementCount64(coordinate_entry);
    if (count > SPECIAL_NODEID)
        throw util::exception("Too many node-based coordinates for the node ID type");

    std::vector<bool> active(count);
    NodeID active_count = 0;
    BisectionGraph graph = [&]
    {
        std::vector<NodeID> mapping(count, SPECIAL_NODEID);
        std::vector<extractor::CompressedNodeBasedGraphEdge> input_edges;
        extractor::files::readCompressedNodeBasedGraph(config.GetPath(".osrm.cnbg"), input_edges);
        groupEdgesBySource(input_edges.begin(), input_edges.end());
        for (const auto &edge : input_edges)
        {
            active.at(edge.source) = true;
            active.at(edge.target) = true;
        }

        for (std::size_t original = 0; original < active.size(); ++original)
            if (active[original])
                mapping[original] = active_count++;

        std::vector<BisectionGraph::NodeT> nodes;
        nodes.reserve(static_cast<std::size_t>(active_count) + (active_count != count));
        std::vector<BisectionGraph::EdgeT> edges;
        edges.reserve(input_edges.size());
        auto next_edge = input_edges.begin();
        std::size_t original = 0;
        coordinates_reader.ReadStreaming<util::Coordinate>(
            coordinate_entry,
            util::make_function_output_iterator(
                [&](const util::Coordinate &coordinate)
                {
                    if (original >= mapping.size())
                        throw util::exception(
                            "Node-based coordinate count does not match its archive");
                    const auto id = mapping[original];
                    if (id != SPECIAL_NODEID)
                    {
                        const auto first = edges.size();
                        while (next_edge != input_edges.end() && next_edge->source == original)
                        {
                            edges.emplace_back(mapping[next_edge->target]);
                            ++next_edge;
                        }
                        nodes.emplace_back(first, edges.size(), coordinate, id);
                    }
                    ++original;
                }));
        if (original != mapping.size())
            throw util::exception("Node-based coordinate count does not match its archive");

        // Keep the common SCC prefix of the omitted singleton components.
        if (active_count != count)
            nodes.emplace_back(edges.size(), edges.size(), util::Coordinate{}, active_count);

        return BisectionGraph(std::move(nodes), std::move(edges));
    }();

    util::Log() << "Kept " << active_count << " active node-based vertices out of " << count;
    extractor::releaseUnusedHeapPages();
    if (active_count == 0)
    {
        util::Log() << "Full bisection done in 0s";
        return std::vector<BisectionID>(count, 0);
    }

    const RecursiveBisection bisection(graph,
                                       config.max_cell_sizes.front(),
                                       config.balance,
                                       config.boundary_factor,
                                       config.num_optimizing_cuts,
                                       config.small_component_size,
                                       true);
    const auto &ids = bisection.BisectionIDs();
    const auto isolated = active_count != count ? ids.back() : BisectionID{0};
    std::vector<BisectionID> result;
    result.reserve(count);
    NodeID compact = 0;
    for (const bool present : active)
        result.push_back(present ? ids[compact++] : isolated);
    return result;
}

void invalidatePreparedRoutingOutputs(const PartitionerConfig &config)
{
    // Prepared routing graphs and cell metrics refer to the previous node order.
    if (std::filesystem::remove(config.GetOutputPath(".osrm.hsgr")))
    {
        util::Log(logWARNING)
            << "Removed stale .osrm.hsgr. Re-run osrm-contract after osrm-partition.";
    }
    const auto &output_path = config.output_path.empty() ? config.base_path : config.output_path;
    for (const auto *suffix : {".osrm.mldgr", ".osrm.cell_metrics"})
    {
        std::filesystem::remove(output_path.string() + suffix);
    }
}

void renumberRoutingData(const PartitionerConfig &config,
                         const std::vector<NodeID> &permutation,
                         std::vector<extractor::NBGToEBG> mapping)
{
    {
        renumber(mapping, permutation);
        extractor::files::writeNBGMapping(config.GetOutputPath(".osrm.cnbg_to_ebg").string(),
                                          mapping);
        std::vector<extractor::NBGToEBG>().swap(mapping);
    }
    {
        // If writing to a different output path, copy the file first since we mmap in-place
        if (!config.output_path.empty())
        {
            std::filesystem::copy_file(config.GetPath(".osrm.fileIndex"),
                                       config.GetOutputPath(".osrm.fileIndex"),
                                       std::filesystem::copy_options::overwrite_existing);
        }
        boost::iostreams::mapped_file segment_region;
        auto segments = util::mmapFile<extractor::EdgeBasedNodeSegment>(
            config.GetOutputPath(".osrm.fileIndex"), segment_region);
        renumber(segments, permutation);
    }
    {
        extractor::EdgeBasedNodeDataContainer node_data;
        extractor::files::readNodeData(config.GetPath(".osrm.ebg_nodes"), node_data);
        renumber(node_data, permutation);
        extractor::files::writeNodeData(config.GetOutputPath(".osrm.ebg_nodes"), node_data);
    }
    {
        std::vector<EdgeWeight> node_weights;
        std::vector<EdgeDuration> node_durations;
        std::vector<EdgeDuration> node_distances;
        extractor::files::readEdgeBasedNodeWeightsDurations(
            config.GetPath(".osrm.enw"), node_weights, node_durations);
        extractor::files::readEdgeBasedNodeDistances(config.GetPath(".osrm.enw"), node_distances);
        util::inplacePermutation(node_weights.begin(), node_weights.end(), permutation);
        util::inplacePermutation(node_durations.begin(), node_durations.end(), permutation);
        util::inplacePermutation(node_distances.begin(), node_distances.end(), permutation);
        extractor::files::writeEdgeBasedNodeWeightsDurationsDistances(
            config.GetOutputPath(".osrm.enw"), node_weights, node_durations, node_distances);
    }
    {
        const auto &filename = config.GetPath(".osrm.maneuver_overrides");
        const auto &output_filename = config.GetOutputPath(".osrm.maneuver_overrides");
        std::vector<extractor::StorageManeuverOverride> maneuver_overrides;
        std::vector<NodeID> node_sequences;
        extractor::files::readManeuverOverrides(filename, maneuver_overrides, node_sequences);
        renumber(maneuver_overrides, permutation);
        renumber(node_sequences, permutation);

        // Although the vector is already sorted, the rename function changes the identifiers, so
        // the order is not sorted now. So we sort by `from_node` again, so that later lookups can
        // be done with a binary search.
        std::sort(maneuver_overrides.begin(),
                  maneuver_overrides.end(),
                  [](const auto &a, const auto &b) { return a.start_node < b.start_node; });

        extractor::files::writeManeuverOverrides(
            output_filename, maneuver_overrides, node_sequences);
    }
}

class CompactTurnGraph
{
  public:
    CompactTurnGraph(storage::tar::FileReader &reader, const NodeID node_count)
        : m_offsets(static_cast<std::size_t>(node_count) + 1),
          m_selected(reader.ReadElementCount64(edge_entry))
    {
        const auto usable = [](const extractor::EdgeBasedEdge &edge)
        { return edge.source != edge.target && edge.data.weight != INVALID_EDGE_WEIGHT; };
        reader.ReadStreaming<extractor::EdgeBasedEdge>(
            edge_entry,
            util::make_function_output_iterator(
                [&](const auto &edge)
                {
                    if (!usable(edge))
                        return;
                    ++m_offsets.at(static_cast<std::size_t>(edge.source) + 1);
                    ++m_offsets.at(static_cast<std::size_t>(edge.target) + 1);
                }));

        std::uint64_t total = 0;
        for (auto &offset : m_offsets)
        {
            total += offset;
            if (total > std::numeric_limits<EdgeID>::max())
                throw util::exception("Too many turn graph arcs for the edge ID type");
            offset = static_cast<EdgeID>(total);
        }
        m_targets.resize(total);
        m_forward.resize(total);
        m_backward.resize(total);

        // Normalize complete source rows in bounded batches. The ordinary loader sorts
        // all directed records at once before applying the same normalization.
        constexpr EdgeID max_batch_arcs = 8'000'000;
        EdgeID output = 0;
        for (NodeID from = 0; from < node_count;)
        {
            extractor::releaseUnusedHeapPages();
            auto to = from + 1;
            const auto first = m_offsets[from];
            while (to < node_count && m_offsets[to + 1] - first <= max_batch_arcs)
                ++to;

            std::vector<extractor::EdgeBasedEdge> directed;
            directed.reserve(m_offsets[to] - first);
            const auto add =
                [&](NodeID source, NodeID target, extractor::EdgeBasedEdge::EdgeData data)
            {
                if (source < from || source >= to)
                    return;
                data.weight = std::max(data.weight, EdgeWeight{1});
                directed.emplace_back(source, target, data);
            };
            reader.ReadStreaming<extractor::EdgeBasedEdge>(
                edge_entry,
                util::make_function_output_iterator(
                    [&](const auto &edge)
                    {
                        if (!usable(edge))
                            return;
                        add(edge.source, edge.target, edge.data);
                        auto data = edge.data;
                        data.forward = edge.data.backward;
                        data.backward = edge.data.forward;
                        add(edge.target, edge.source, data);
                    }));

            const auto normalized =
                prepareEdgesForUsageInGraph<DynamicEdgeBasedGraphEdge>(std::move(directed));
            auto edge = normalized.begin();
            for (auto node = from; node < to; ++node)
            {
                m_offsets[node] = output;
                while (edge != normalized.end() && edge->source == node)
                {
                    m_targets[output] = edge->target;
                    m_forward[output] = edge->data.forward;
                    m_backward[output] = edge->data.backward;
                    m_output_count =
                        std::max(m_output_count, static_cast<std::size_t>(edge->data.turn_id) + 1);
                    if (edge->data.forward)
                        m_selected.at(edge->data.turn_id) = true;
                    ++output;
                    ++edge;
                }
            }
            from = to;
        }
        m_offsets.back() = output;
        m_selected.resize(m_output_count);
    }

    NodeID GetNumberOfNodes() const { return m_offsets.size() - 1; }
    auto GetAdjacentEdgeRange(NodeID node) const
    { return util::irange<EdgeID>(m_offsets[node], m_offsets[static_cast<std::size_t>(node) + 1]); }
    NodeID GetTarget(EdgeID edge) const { return m_targets[edge]; }
    struct Directions
    {
        bool forward;
        bool backward;
    };
    Directions GetEdgeData(EdgeID edge) const { return {m_forward[edge], m_backward[edge]}; }

    std::vector<bool> takeSelectedTurns() { return std::move(m_selected); }
    static constexpr auto edge_entry = "/common/edge_based_edge_list";

  private:
    std::vector<EdgeID> m_offsets;
    std::vector<NodeID> m_targets;
    std::vector<bool> m_forward;
    std::vector<bool> m_backward;
    std::vector<bool> m_selected;
    std::size_t m_output_count = 1;
};

class RenumberedTurnGraph
{
  public:
    RenumberedTurnGraph(const CompactTurnGraph &graph, const std::vector<NodeID> &old_to_new)
        : m_graph(graph), m_old_to_new(old_to_new), m_new_to_old(old_to_new.size())
    {
        for (const auto old : util::irange<NodeID>(0, graph.GetNumberOfNodes()))
            m_new_to_old[old_to_new[old]] = old;
    }

    NodeID GetNumberOfNodes() const { return m_graph.GetNumberOfNodes(); }
    auto GetAdjacentEdgeRange(NodeID node) const
    { return m_graph.GetAdjacentEdgeRange(m_new_to_old[node]); }
    NodeID GetTarget(EdgeID edge) const { return m_old_to_new[m_graph.GetTarget(edge)]; }
    auto GetEdgeData(EdgeID edge) const { return m_graph.GetEdgeData(edge); }

  private:
    const CompactTurnGraph &m_graph;
    const std::vector<NodeID> &m_old_to_new;
    std::vector<NodeID> m_new_to_old;
};

int runLowMemoryPartition(const PartitionerConfig &config)
{
    auto node_ids = [&]
    {
        // Each concurrent direction needs its own residual graph and traversal scratch.
        const tbb::global_control bisection_threads(tbb::global_control::max_allowed_parallelism,
                                                    std::min(config.requested_num_threads, 2u));
        return getCompactGraphBisection(config);
    }();
    util::Log() << "Bisection peak RSS bytes: " << util::PeakRAMUsedInBytes();
    extractor::releaseUnusedHeapPages();

    storage::tar::FileReader ebg(config.GetPath(".osrm.ebg"),
                                 storage::tar::FileReader::VerifyFingerprint);
    NodeID node_count;
    std::uint32_t checksum;
    ebg.ReadInto("/common/number_of_edge_based_nodes", node_count);
    ebg.ReadInto("/common/connectivity_checksum", checksum);

    std::vector<BisectionID> edge_ids(node_count, SPECIAL_NODEID);
    {
        storage::tar::FileReader mapping(config.GetPath(".osrm.cnbg_to_ebg"),
                                         storage::tar::FileReader::VerifyFingerprint);
        mapping.ReadStreaming<extractor::NBGToEBG>(
            "/common/cnbg_to_ebg",
            util::make_function_output_iterator(
                [&](const auto &entry)
                {
                    edge_ids.at(entry.forward_ebg_node) = node_ids.at(entry.u);
                    if (entry.backward_ebg_node != SPECIAL_NODEID)
                        edge_ids.at(entry.backward_ebg_node) = node_ids.at(entry.v);
                }));
    }
    std::vector<BisectionID>().swap(node_ids);
    if (std::ranges::find(edge_ids, SPECIAL_NODEID) != edge_ids.end())
        throw util::exception("Incomplete edge-based partition assignment");

    std::vector<NodeID> permutation;
    std::vector<bool> selected_turns;
    {
        auto [partitions, counts] = bisectionToPartition(edge_ids, config.max_cell_sizes);
        std::vector<BisectionID>().swap(edge_ids);
        CompactTurnGraph graph(ebg, node_count);
        extractor::releaseUnusedHeapPages();
        util::Log() << "Compact turn graph peak RSS bytes: " << util::PeakRAMUsedInBytes();
        util::Log() << "Fixed " << removeUnconnectedBoundaryNodes(graph, partitions)
                    << " unconnected nodes";

        permutation = makePermutation(graph, partitions);
        renumber(partitions, permutation);
        const MultiLevelPartition mlp(partitions, counts);
        partitions.clear();
        const RenumberedTurnGraph renamed(graph, permutation);
        CellStorage cells(mlp, renamed);
        invalidatePreparedRoutingOutputs(config);
        files::writePartition(config.GetOutputPath(".osrm.partition"), mlp);
        files::writeCells(config.GetOutputPath(".osrm.cells"), cells);
        printCellStatistics(mlp, cells);
        selected_turns = graph.takeSelectedTurns();
    }
    util::Log() << "Partition and cells peak RSS bytes: " << util::PeakRAMUsedInBytes();
    extractor::releaseUnusedHeapPages();

    {
        std::vector<extractor::NBGToEBG> mapping;
        extractor::files::readNBGMapping(config.GetPath(".osrm.cnbg_to_ebg"), mapping);
        renumberRoutingData(config, permutation, std::move(mapping));
    }
    util::Log() << "Routing sidecars peak RSS bytes: " << util::PeakRAMUsedInBytes();
    extractor::releaseUnusedHeapPages();
    {
        std::vector<extractor::EdgeBasedEdge> edges(selected_turns.size());
        ebg.ReadStreaming<extractor::EdgeBasedEdge>(
            CompactTurnGraph::edge_entry,
            util::make_function_output_iterator(
                [&](extractor::EdgeBasedEdge edge)
                {
                    if (edge.source == edge.target || edge.data.weight == INVALID_EDGE_WEIGHT ||
                        edge.data.turn_id >= selected_turns.size() ||
                        !selected_turns[edge.data.turn_id])
                        return;

                    if (edge.data.backward && !edge.data.forward)
                        std::swap(edge.source, edge.target);
                    edge.source = permutation[edge.source];
                    edge.target = permutation[edge.target];
                    edge.data.weight = std::max(edge.data.weight, EdgeWeight{1});
                    edge.data.forward = true;
                    edge.data.backward = false;
                    edges[edge.data.turn_id] = edge;
                }));
        extractor::files::writeEdgeBasedGraph(
            config.GetOutputPath(".osrm.ebg"), node_count, edges, checksum);
    }
    util::Log() << "Edge-based graph output peak RSS bytes: " << util::PeakRAMUsedInBytes();
    return 0;
}

} // namespace

int Partitioner::Run(const PartitionerConfig &config)
{
    storage::requireMutableDataset(config.base_path);
    if (!config.output_path.empty())
        storage::requireMutableDataset(config.output_path);
    storage::invalidateQueryData(config.output_path.empty() ? config.base_path
                                                            : config.output_path);
    tbb::global_control gc(tbb::global_control::max_allowed_parallelism,
                           config.requested_num_threads);

    if (config.low_memory)
        return runLowMemoryPartition(config);

    const auto node_based_partition_ids = getGraphBisection(config);

    // Up until now we worked on the compressed node based graph.
    // But what we actually need is a partition for the edge based graph to work on.
    // The following loads a mapping from node based graph to edge based graph.
    // Then loads the edge based graph tanslates the partition and modifies it.
    // For details see #3205

    std::vector<extractor::NBGToEBG> mapping;
    extractor::files::readNBGMapping(config.GetPath(".osrm.cnbg_to_ebg").string(), mapping);
    util::Log() << "Loaded node based graph to edge based graph mapping";

    auto edge_based_graph = LoadEdgeBasedGraph(config.GetPath(".osrm.ebg").string());
    util::Log() << "Loaded edge based graph for mapping partition ids: "
                << edge_based_graph.GetNumberOfEdges() << " edges, "
                << edge_based_graph.GetNumberOfNodes() << " nodes";

    // Partition ids, keyed by edge based graph nodes
    std::vector<NodeID> edge_based_partition_ids(edge_based_graph.GetNumberOfNodes(),
                                                 SPECIAL_NODEID);

    // Only resolve all easy cases in the first pass
    for (const auto &entry : mapping)
    {
        const auto u = entry.u;
        const auto v = entry.v;
        const auto forward_node = entry.forward_ebg_node;
        const auto backward_node = entry.backward_ebg_node;

        // This heuristic strategy seems to work best, even beating chosing the minimum
        // border edge bisection ID
        edge_based_partition_ids[forward_node] = node_based_partition_ids[u];
        if (backward_node != SPECIAL_NODEID)
            edge_based_partition_ids[backward_node] = node_based_partition_ids[v];
    }

    BOOST_ASSERT(std::none_of(edge_based_partition_ids.begin(),
                              edge_based_partition_ids.end(),
                              [](auto x) { return x == SPECIAL_NODEID; }));

    std::vector<Partition> partitions;
    std::vector<std::uint32_t> level_to_num_cells;
    std::tie(partitions, level_to_num_cells) =
        bisectionToPartition(edge_based_partition_ids, config.max_cell_sizes);

    auto num_unconnected = removeUnconnectedBoundaryNodes(edge_based_graph, partitions);
    util::Log() << "Fixed " << num_unconnected << " unconnected nodes";

    util::Log() << "Edge-based-graph annotation:";
    for (std::size_t level = 0; level < level_to_num_cells.size(); ++level)
    {
        util::Log() << "  level " << level + 1 << " #cells " << level_to_num_cells[level]
                    << " bit size " << std::ceil(std::log2(level_to_num_cells[level] + 1));
    }

    TIMER_START(renumber);
    auto permutation = makePermutation(edge_based_graph, partitions);
    edge_based_graph.renumberNodes(permutation);
    renumber(partitions, permutation);
    invalidatePreparedRoutingOutputs(config);
    renumberRoutingData(config, permutation, std::move(mapping));
    TIMER_STOP(renumber);
    util::Log() << "Renumbered data in " << TIMER_SEC(renumber) << " seconds";

    TIMER_START(packed_mlp);
    MultiLevelPartition mlp{partitions, level_to_num_cells};
    TIMER_STOP(packed_mlp);
    util::Log() << "MultiLevelPartition constructed in " << TIMER_SEC(packed_mlp) << " seconds";

    TIMER_START(cell_storage);
    CellStorage storage(mlp, edge_based_graph);
    TIMER_STOP(cell_storage);
    util::Log() << "CellStorage constructed in " << TIMER_SEC(cell_storage) << " seconds";

    TIMER_START(writing_mld_data);
    files::writePartition(config.GetOutputPath(".osrm.partition"), mlp);
    files::writeCells(config.GetOutputPath(".osrm.cells"), storage);
    extractor::files::writeEdgeBasedGraph(config.GetOutputPath(".osrm.ebg"),
                                          edge_based_graph.GetNumberOfNodes(),
                                          graphToEdges(edge_based_graph),
                                          edge_based_graph.connectivity_checksum);
    TIMER_STOP(writing_mld_data);
    util::Log() << "MLD data writing took " << TIMER_SEC(writing_mld_data) << " seconds";

    printCellStatistics(mlp, storage);

    return 0;
}

} // namespace osrm::partitioner
