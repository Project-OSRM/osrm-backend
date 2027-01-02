#include "extractor/node_based_graph_factory.hpp"
#include "extractor/files.hpp"
#include "extractor/graph_compressor.hpp"
#include "extractor/heap_pages.hpp"
#include "storage/io.hpp"

#include "util/log.hpp"
#include "util/timing_util.hpp"

#include <boost/assert.hpp>
#include <boost/numeric/conversion/cast.hpp>

#include <algorithm>
#include <set>

namespace osrm::extractor
{

NodeBasedGraphFactory::NodeBasedGraphFactory(
    ScriptingEnvironment &scripting_environment,
    std::vector<TurnRestriction> &turn_restrictions,
    std::vector<UnresolvedManeuverOverride> &maneuver_overrides,
    std::vector<util::Coordinate> &&coordinates,
    RecordSpool<NodeBasedEdge> &prepared_edges,
    const std::filesystem::path &geometry_spool_parent,
    std::vector<NodeBasedEdgeAnnotation> &&annotation_data,
    std::vector<std::uint16_t> &&annotation_road_widths,
    std::span<const JunctionExit> junction_exits)
    : annotation_data(std::move(annotation_data)),
      annotation_road_widths(std::move(annotation_road_widths)),
      coordinates(std::move(coordinates)), compressed_edge_container(geometry_spool_parent)
{
    BuildCompressedOutputGraph(prepared_edges);
    prepared_edges.clear();
    releaseUnusedHeapPages();
    Compress(scripting_environment, turn_restrictions, maneuver_overrides);
    applyJunctionExits(junction_exits);
    compressed_edge_container.PrintStatistics(compressed_output_graph.GetNumberOfEdges());
    CompressGeometry();
    compressed_edge_container.finalizeGeometry(compressed_output_graph);
    releaseUnusedHeapPages();
    CompressAnnotationData();
}

void NodeBasedGraphFactory::applyJunctionExits(std::span<const JunctionExit> junction_exits)
{
    auto &graph = compressed_output_graph;
    const auto find_branch = [&](NodeID via, AnnotationID annotation) -> EdgeID
    {
        if (graph.GetOutDegree(via) != 3)
            return SPECIAL_EDGEID;

        const auto can_continue = [&](EdgeID from, EdgeID to)
        {
            const auto incoming = graph.FindEdge(graph.GetTarget(from), via);
            BOOST_ASSERT(incoming != SPECIAL_EDGEID);
            return !graph.GetEdgeData(incoming).reversed && !graph.GetEdgeData(to).reversed;
        };

        // A primary road can be the exit from a motorway or trunk, or a main road itself.
        const auto edges = graph.GetAdjacentEdgeRange(via);
        const auto has_motorway = std::any_of(
            edges.begin(),
            edges.end(),
            [&](EdgeID edge)
            { return graph.GetEdgeData(edge).flags.road_classification.IsMotorwayClass(); });
        EdgeID branch = SPECIAL_EDGEID;
        EdgeID main = SPECIAL_EDGEID;
        for (const auto edge : edges)
        {
            const auto &data = graph.GetEdgeData(edge);
            const auto road = data.flags.road_classification;
            if (data.flags.roundabout || data.flags.circular)
                return SPECIAL_EDGEID;

            const bool is_main = has_motorway ? road.IsMotorwayClass()
                                              : road.GetClass() == RoadPriorityClass::PRIMARY;
            if (!is_main)
            {
                // Compression can select a compatible annotation with downstream turn lanes.
                if (branch != SPECIAL_EDGEID || data.reversed ||
                    !annotation_data[data.annotation_data].CanCombineWith(
                        annotation_data[annotation]))
                    return SPECIAL_EDGEID;
                branch = edge;
            }
            else if (main == SPECIAL_EDGEID)
                main = edge;
            else if (graph.GetEdgeData(main).flags.road_classification.GetClass() !=
                         road.GetClass() ||
                     !(can_continue(main, edge) || can_continue(edge, main)))
                return SPECIAL_EDGEID;
        }
        return branch;
    };

    for (const auto &[via, annotation, signage] : junction_exits)
    {
        const auto branch = find_branch(via, annotation);
        if (branch == SPECIAL_EDGEID)
            continue;

        // The reverse direction and other edges sharing the old annotation keep their signage.
        auto &edge = graph.GetEdgeData(branch);
        auto copy = annotation_data[edge.annotation_data];
        copy.string_view_id = signage;
        if (!annotation_road_widths.empty())
        {
            const auto width = annotation_road_widths[edge.annotation_data];
            annotation_road_widths.push_back(width);
        }
        edge.annotation_data = boost::numeric_cast<AnnotationID>(annotation_data.size());
        annotation_data.push_back(copy);
    }
}

void NodeBasedGraphFactory::BuildCompressedOutputGraph(
    const RecordSpool<NodeBasedEdge> &prepared_edges)
{
    const auto number_of_node_based_nodes = coordinates.size();
    if (prepared_edges.empty())
    {
        throw util::exception("Node-based-graph contains no edges." + SOURCE_REF);
    }

    // at this point, the data isn't compressed, but since we update the graph in-place, we assign
    // it here.
    compressed_output_graph =
        util::NodeBasedDynamicGraphFromEdges(number_of_node_based_nodes, prepared_edges);

    // check whether the graph is sane
    BOOST_ASSERT(
        [this]()
        {
            for (const auto nbg_node_u :
                 util::irange(0u, compressed_output_graph.GetNumberOfNodes()))
            {
                for (EdgeID nbg_edge_id : compressed_output_graph.GetAdjacentEdgeRange(nbg_node_u))
                {
                    // we cannot have invalid edge-ids in the graph
                    if (nbg_edge_id == SPECIAL_EDGEID)
                        return false;

                    const auto nbg_node_v = compressed_output_graph.GetTarget(nbg_edge_id);

                    auto reverse = compressed_output_graph.FindEdge(nbg_node_v, nbg_node_u);

                    // found an edge that is reversed in both directions, should be two distinct
                    // edges
                    if (compressed_output_graph.GetEdgeData(nbg_edge_id).reversed &&
                        compressed_output_graph.GetEdgeData(reverse).reversed)
                        return false;
                }
            }
            return true;
        }());
}

void NodeBasedGraphFactory::Compress(ScriptingEnvironment &scripting_environment,
                                     std::vector<TurnRestriction> &turn_restrictions,
                                     std::vector<UnresolvedManeuverOverride> &maneuver_overrides)
{
    GraphCompressor graph_compressor;
    graph_compressor.Compress(scripting_environment,
                              turn_restrictions,
                              maneuver_overrides,
                              compressed_output_graph,
                              annotation_data,
                              compressed_edge_container,
                              &annotation_road_widths);
}

void NodeBasedGraphFactory::CompressGeometry()
{
    for (const auto nbg_node_u : util::irange(0u, compressed_output_graph.GetNumberOfNodes()))
    {
        for (EdgeID nbg_edge_id : compressed_output_graph.GetAdjacentEdgeRange(nbg_node_u))
        {
            BOOST_ASSERT(nbg_edge_id != SPECIAL_EDGEID);

            const auto &nbg_edge_data = compressed_output_graph.GetEdgeData(nbg_edge_id);
            const auto nbg_node_v = compressed_output_graph.GetTarget(nbg_edge_id);
            BOOST_ASSERT(nbg_node_v != SPECIAL_NODEID);
            BOOST_ASSERT(nbg_node_u != nbg_node_v);

            // pick only every other edge, since we have every edge as an outgoing
            // and incoming egde
            if (nbg_node_u >= nbg_node_v)
            {
                continue;
            }

            auto from = nbg_node_u, to = nbg_node_v;
            // if we found a non-forward edge reverse and try again
            if (nbg_edge_data.reversed)
                std::swap(from, to);

            // find forward edge id and
            const EdgeID edge_id_1 = compressed_output_graph.FindEdge(from, to);
            BOOST_ASSERT(edge_id_1 != SPECIAL_EDGEID);

            // find reverse edge id and
            const EdgeID edge_id_2 = compressed_output_graph.FindEdge(to, from);
            BOOST_ASSERT(edge_id_2 != SPECIAL_EDGEID);

            auto packed_geometry_id =
                compressed_edge_container.ZipEdges(compressed_output_graph, edge_id_1, edge_id_2);

            // remember the geometry ID for both edges in the node-based graph
            compressed_output_graph.GetEdgeData(edge_id_1).geometry_id = {packed_geometry_id, true};
            compressed_output_graph.GetEdgeData(edge_id_2).geometry_id = {packed_geometry_id,
                                                                          false};
            compressed_edge_container.releaseEquivalentEdgeGeometry(edge_id_1, edge_id_2);
        }
    }
}

void NodeBasedGraphFactory::CompressAnnotationData()
{
    TIMER_START(compress_annotation);
    /** Main idea, that we need to remove duplicated and unreferenced data
     * For that:
     * 1. We create set, that contains indecies of unique data items. Just create
     * comparator, that compare data from annotation_data vector by passed index.
     * 2. Create cached id's unordered_map, where key - stored id in set,
     * value - index of item in a set from begin. We need that map, because
     * std::distance(set.begin(), it) is too slow O(N). So any words in that step we reorder
     * annotation data to the order it stored in a set. Apply new id's to edge data.
     * 3. Remove unused annotation_data items.
     * 4. At final step just need to sort result annotation_data in the same order as set.
     * That makes id's stored in edge data valid.
     */
    struct IndexComparator
    {
        IndexComparator(const std::vector<NodeBasedEdgeAnnotation> &annotation_data_,
                        const std::vector<std::uint16_t> &road_widths_)
            : annotation_data(annotation_data_), road_widths(road_widths_)
        {
        }

        bool operator()(AnnotationID a, AnnotationID b) const
        {
            if (annotation_data[a] < annotation_data[b])
                return true;
            if (annotation_data[b] < annotation_data[a])
                return false;
            const auto width_a = road_widths.empty() ? std::uint16_t{0} : road_widths[a];
            const auto width_b = road_widths.empty() ? std::uint16_t{0} : road_widths[b];
            return width_a < width_b;
        }

      private:
        const std::vector<NodeBasedEdgeAnnotation> &annotation_data;
        const std::vector<std::uint16_t> &road_widths;
    };

    /** 1 */
    IndexComparator comparator(annotation_data, annotation_road_widths);
    std::set<AnnotationID, IndexComparator> unique_annotations(comparator);

    // first we mark entries, by setting their mapping to 0
    for (const auto nbg_node_u : util::irange(0u, compressed_output_graph.GetNumberOfNodes()))
    {
        BOOST_ASSERT(nbg_node_u != SPECIAL_NODEID);
        for (EdgeID nbg_edge_id : compressed_output_graph.GetAdjacentEdgeRange(nbg_node_u))
        {
            auto const &edge = compressed_output_graph.GetEdgeData(nbg_edge_id);
            unique_annotations.insert(edge.annotation_data);
        }
    }

    // make additional map, because std::distance of std::set seems is O(N)
    // that very slow
    /** 2 */
    AnnotationID new_id = 0;
    std::unordered_map<AnnotationID, AnnotationID> cached_ids;
    for (auto id : unique_annotations)
        cached_ids[id] = new_id++;

    // apply the mapping
    for (const auto nbg_node_u : util::irange(0u, compressed_output_graph.GetNumberOfNodes()))
    {
        BOOST_ASSERT(nbg_node_u != SPECIAL_NODEID);
        for (EdgeID nbg_edge_id : compressed_output_graph.GetAdjacentEdgeRange(nbg_node_u))
        {
            auto &edge = compressed_output_graph.GetEdgeData(nbg_edge_id);
            auto const it = unique_annotations.find(edge.annotation_data);
            BOOST_ASSERT(it != unique_annotations.end());
            auto const it2 = cached_ids.find(*it);
            BOOST_ASSERT(it2 != cached_ids.end());

            edge.annotation_data = it2->second;
        }
    }

    /** 3 & 4 */
    const auto old_size = annotation_data.size();
    std::vector<NodeBasedEdgeAnnotation> compacted_annotations;
    compacted_annotations.reserve(unique_annotations.size());
    std::vector<std::uint16_t> compacted_road_widths;
    if (!annotation_road_widths.empty())
        compacted_road_widths.reserve(unique_annotations.size());
    for (const auto id : unique_annotations)
    {
        compacted_annotations.push_back(annotation_data[id]);
        if (!annotation_road_widths.empty())
            compacted_road_widths.push_back(annotation_road_widths[id]);
    }
    annotation_data = std::move(compacted_annotations);
    annotation_road_widths = std::move(compacted_road_widths);

    TIMER_STOP(compress_annotation);
    util::Log() << " graph compression removed " << (old_size - annotation_data.size())
                << " annotations of " << old_size << " in " << TIMER_SEC(compress_annotation)
                << " seconds";
}

} // namespace osrm::extractor
