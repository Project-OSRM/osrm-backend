#include "extractor/extractor.hpp"

#include "extractor/area/area_manager.hpp"
#include "extractor/area/area_mesher.hpp"
#include "extractor/compressed_edge_container.hpp"
#include "extractor/compressed_node_based_graph_edge.hpp"
#include "extractor/edge_based_edge.hpp"
#include "extractor/extraction_containers.hpp"
#include "extractor/extraction_relation.hpp"
#include "extractor/extractor_callbacks.hpp"
#include "extractor/files.hpp"
#include "extractor/heap_pages.hpp"
#include "extractor/intersection/constants.hpp"
#include "extractor/maneuver_override_relation_parser.hpp"
#include "extractor/node_based_graph_factory.hpp"
#include "extractor/node_locations_for_ways.hpp"
#include "extractor/node_restriction_map.hpp"
#include "extractor/packed_osm_ids.hpp"
#include "extractor/profile_properties.hpp"
#include "extractor/restriction_graph.hpp"
#include "extractor/restriction_parser.hpp"
#include "extractor/scripting_environment.hpp"
#include "extractor/string_table.hpp"
#include "extractor/turn_path_filter.hpp"
#include "extractor/way_restriction_map.hpp"

#include "storage/compact_dataset.hpp"

#include "guidance/files.hpp"
#include "guidance/guidance_processing.hpp"
#include "guidance/segregated_intersection_classification.hpp"
#include "guidance/turn_data_container.hpp"

#include "util/exception.hpp"
#include "util/exception_utils.hpp"
#include "util/integer_range.hpp"
#include "util/log.hpp"
#include "util/static_graph.hpp"
#include "util/static_rtree.hpp"
#include "util/tarjan_scc.hpp"
#include "util/timing_util.hpp"

// Keep debug include to make sure the debug header is in sync with types.
#include "util/debug.hpp"

#include <boost/assert.hpp>

#include <oneapi/tbb/global_control.h>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_for_each.h>
#include <oneapi/tbb/parallel_pipeline.h>

#include <osmium/handler/node_locations_for_ways.hpp>
#include <osmium/io/any_input.hpp>
#include <osmium/io/xml_output.hpp>
#include <osmium/storage/item_stash.hpp>
#include <osmium/thread/pool.hpp>
#include <osmium/visitor.hpp>

#include <algorithm>
#include <filesystem>
#include <limits>
#include <memory>
#include <thread>
#include <tuple>
#include <vector>

namespace osrm::extractor
{

namespace
{
template <typename Map> auto convertIDMapToVector(const Map &map)
{
    std::vector<typename Map::key_type> result(map.size());
    for (const auto &pair : map)
    {
        BOOST_ASSERT(pair.second < map.size());
        result[pair.second] = pair.first;
    }
    return result;
}

// Converts the class name map into a fixed mapping of index to name
void SetClassNames(const std::vector<std::string> &class_names,
                   ExtractorCallbacks::ClassesMap &classes_map,
                   ProfileProperties &profile_properties)
{
    // if we get a list of class names we can validate if we set invalid classes
    // and add classes that were never reference
    if (!class_names.empty())
    {
        // add class names that were never used explicitly on a way
        // this makes sure we can correctly validate unknown class names later
        for (const auto &name : class_names)
        {
            if (!isValidClassName(name))
            {
                throw util::exception("Invalid class name " + name + " only [a-Z0-9] allowed.");
            }

            auto iter = classes_map.find(name);
            if (iter == classes_map.end())
            {
                auto index = classes_map.size();
                if (index > MAX_CLASS_INDEX)
                {
                    throw util::exception("Maximum number of classes is " +
                                          std::to_string(MAX_CLASS_INDEX + 1));
                }

                classes_map[name] = getClassData(index);
            }
        }

        // check if class names are only from the list supplied by the user
        for (const auto &pair : classes_map)
        {
            auto iter = std::find(class_names.begin(), class_names.end(), pair.first);
            if (iter == class_names.end())
            {
                throw util::exception("Profile used unknown class name: " + pair.first);
            }
        }
    }

    for (const auto &pair : classes_map)
    {
        auto range = getClassIndexes(pair.second);
        BOOST_ASSERT(range.size() == 1);
        profile_properties.SetClassName(range.front(), pair.first);
    }
}

// Converts the class name list to a mask list
void SetExcludableClasses(const ExtractorCallbacks::ClassesMap &classes_map,
                          const std::vector<std::vector<std::string>> &excludable_classes,
                          ProfileProperties &profile_properties)
{
    if (excludable_classes.size() > MAX_EXCLUDABLE_CLASSES)
    {
        throw util::exception("Only " + std::to_string(MAX_EXCLUDABLE_CLASSES) +
                              " excludable combinations allowed.");
    }

    // The exclude index 0 is reserve for not excludeing anything
    profile_properties.SetExcludableClasses(0, 0);

    std::size_t combination_index = 1;
    for (const auto &combination : excludable_classes)
    {
        ClassData mask = 0;
        for (const auto &name : combination)
        {
            auto iter = classes_map.find(name);
            if (iter == classes_map.end())
            {
                util::Log(logWARNING)
                    << "Unknown class name " + name + " in excludable combination. Ignoring.";
            }
            else
            {
                mask |= iter->second;
            }
        }

        if (mask > 0)
        {
            if (combination_index >= MAX_EXCLUDABLE_CLASSES)
                throw util::exception("Only " + std::to_string(MAX_EXCLUDABLE_CLASSES - 1) +
                                      " non-empty excludable combinations allowed.");
            profile_properties.SetExcludableClasses(combination_index++, mask);
        }
    }
}

void writeCompressedGraph(const std::filesystem::path &path,
                          const util::NodeBasedDynamicGraph &graph)
{
    const std::string name = "/extractor/cnbg";
    storage::tar::FileWriter writer(path, storage::tar::FileWriter::GenerateFingerprint);
    writer.WriteElementCount64(name, graph.GetNumberOfEdges());
    writer.WriteBatches<CompressedNodeBasedGraphEdge>(
        name,
        graph.GetNumberOfEdges(),
        [&](auto write)
        {
            constexpr std::size_t BatchSize = 16384;
            std::vector<CompressedNodeBasedGraphEdge> batch;
            batch.reserve(BatchSize);
            for (const NodeID source : util::irange(0u, graph.GetNumberOfNodes()))
            {
                for (const EdgeID edge : graph.GetAdjacentEdgeRange(source))
                {
                    batch.push_back({source, graph.GetTarget(edge)});
                    if (batch.size() == BatchSize)
                    {
                        write(batch);
                        batch.clear();
                    }
                }
            }
            if (!batch.empty())
                write(batch);
        });
}
} // namespace

/**
 * TODO: Refactor this function into smaller functions for better readability.
 *
 * This function is the entry point for the whole extraction process. The goal of the extraction
 * step is to filter and convert the OSM geometry to something more fitting for routing.
 * That includes:
 *  - extracting turn restrictions
 *  - splitting ways into (directional!) edge segments
 *  - checking if nodes are obstacles, that must be kept
 *  - discarding all tag information: All relevant type information for nodes/ways
 *    is extracted at this point.
 *
 * The result of this process are the following files:
 *  .names : Names of all streets, stored as long consecutive string with prefix sum based index
 *  .osrm  : Nodes and edges in a intermediate format that easy to digest for osrm-contract
 *  .restrictions : Turn restrictions that are used by osrm-contract to construct the edge-expanded
 * graph
 *
 */
int Extractor::run(ScriptingEnvironment &scripting_environment)
{
    storage::requireMutableDataset(config.base_path);
    storage::invalidateQueryData(config.base_path);
    util::LogPolicy::GetInstance().Unmute();

    const unsigned recommended_num_threads = std::thread::hardware_concurrency();
    const auto number_of_threads = std::min(recommended_num_threads, config.requested_num_threads);

    tbb::global_control gc(tbb::global_control::max_allowed_parallelism,
                           config.requested_num_threads);

    RecordSpool<NodeBasedEdge> prepared_edges(config.GetPath(".osrm.nbg").parent_path());
    auto parsed_osm_data = ParseOSMData(scripting_environment, number_of_threads, prepared_edges);
    releaseUnusedHeapPages();

    // Transform the node-based graph that OSM is based on into an edge-based graph
    // that is better for routing.  Every edge becomes a node, and every valid
    // movement (e.g. turn from A->B, and B->A) becomes an edge
    util::Log() << "Generating edge-expanded graph representation";

    TIMER_START(expansion);

    EdgeBasedNodeDataContainer edge_based_nodes_container;
    RecordSpool<EdgeBasedNodeSegment> edge_based_node_segments(
        config.GetPath(".osrm.fileIndex").parent_path());
    RecordSpool<EdgeBasedEdge> edge_based_edge_list(config.GetPath(".osrm.ebg").parent_path());
    std::vector<EdgeWeight> edge_based_node_weights;
    std::vector<EdgeDuration> edge_based_node_durations;
    std::vector<EdgeDistance> edge_based_node_distances;
    std::uint32_t ebg_connectivity_checksum = 0;

    // Create a node-based graph from the OSRM file
    NodeBasedGraphFactory node_based_graph_factory(
        scripting_environment,
        parsed_osm_data.turn_restrictions,
        parsed_osm_data.unresolved_maneuver_overrides,
        std::move(parsed_osm_data.osm_coordinates),
        prepared_edges,
        config.GetPath(".osrm.geometry").parent_path(),
        std::move(parsed_osm_data.annotation_data),
        std::move(parsed_osm_data.annotation_road_widths),
        parsed_osm_data.junction_exits);

    util::Log() << "Writing segment geometry before edge expansion";
    node_based_graph_factory.GetCompressedEdges().writeGeometryAndReleaseCosts(
        config.GetPath(".osrm.geometry"));
    releaseUnusedHeapPages();

    StringTable string_table;
    files::readNames(config.GetPath(".osrm.names"), string_table);

    util::Log() << "Find segregated edges in node-based graph ..." << std::flush;
    TIMER_START(segregated);

    auto segregated_edges = guidance::findSegregatedNodes(node_based_graph_factory, string_table);

    TIMER_STOP(segregated);
    util::Log() << "ok, after " << TIMER_SEC(segregated) << "s";
    util::Log() << "Segregated edges count = " << segregated_edges.size();

    auto const &coordinates = node_based_graph_factory.GetCoordinates();

    auto const &node_based_graph = node_based_graph_factory.GetGraph();

    // The osrm-partition tool requires the compressed node based graph with an embedding.
    //
    // The `Run` function above re-numbers non-reverse compressed node based graph edges
    // to a continuous range so that the nodes in the edge based graph are continuous.
    //
    // Luckily node based node ids still coincide with the coordinate array.
    // That's the reason we can only here write out the final compressed node based graph.
    writeCompressedGraph(config.GetPath(".osrm.cnbg"), node_based_graph);

    // stealing the annotation data from the node-based graph
    edge_based_nodes_container =
        EdgeBasedNodeDataContainer({},
                                   std::move(node_based_graph_factory.GetAnnotationData()),
                                   std::move(node_based_graph_factory.GetAnnotationRoadWidths()));

    parsed_osm_data.turn_restrictions =
        removeInvalidTurnPaths(std::move(parsed_osm_data.turn_restrictions), node_based_graph);
    parsed_osm_data.unresolved_maneuver_overrides = removeInvalidTurnPaths(
        std::move(parsed_osm_data.unresolved_maneuver_overrides), node_based_graph);
    auto restriction_graph = constructRestrictionGraph(parsed_osm_data.turn_restrictions);

    const auto number_of_node_based_nodes = node_based_graph.GetNumberOfNodes();

    const auto number_of_edge_based_nodes =
        BuildEdgeExpandedGraph(node_based_graph,
                               coordinates,
                               node_based_graph_factory.GetCompressedEdges(),
                               restriction_graph,
                               segregated_edges,
                               string_table,
                               parsed_osm_data.unresolved_maneuver_overrides,
                               parsed_osm_data.turn_lane_map,
                               scripting_environment,
                               edge_based_nodes_container,
                               edge_based_node_segments,
                               edge_based_node_weights,
                               edge_based_node_durations,
                               edge_based_node_distances,
                               edge_based_edge_list,
                               ebg_connectivity_checksum);

    util::Log() << "Saving edge-based node weights to file.";
    TIMER_START(timer_write_node_weights);
    extractor::files::writeEdgeBasedNodeWeightsDurationsDistances(config.GetPath(".osrm.enw"),
                                                                  edge_based_node_weights,
                                                                  edge_based_node_durations,
                                                                  edge_based_node_distances);
    std::vector<EdgeWeight>().swap(edge_based_node_weights);
    std::vector<EdgeDuration>().swap(edge_based_node_durations);
    std::vector<EdgeDistance>().swap(edge_based_node_distances);
    TIMER_STOP(timer_write_node_weights);
    util::Log() << "Done writing. (" << TIMER_SEC(timer_write_node_weights) << ")";
    releaseUnusedHeapPages();

    ProcessGuidanceTurns(node_based_graph_factory,
                         edge_based_nodes_container,
                         restriction_graph,
                         string_table,
                         parsed_osm_data.destination_signs,
                         std::move(parsed_osm_data.turn_lane_map),
                         scripting_environment);

    TIMER_STOP(expansion);

    util::Log() << "Computing strictly connected components ...";
    if (!FindComponents(number_of_edge_based_nodes,
                        edge_based_edge_list,
                        edge_based_node_segments,
                        edge_based_nodes_container))
    {
        throw util::exception("There are no snappable edges left after processing.  Are you "
                              "setting travel modes correctly in the profile?  Cannot continue." +
                              SOURCE_REF);
    }

    const auto edge_count = edge_based_edge_list.size();
    util::Log() << "Writing edge-based-graph edges       ... " << std::flush;
    TIMER_START(write_edges);
    files::writeEdgeBasedGraph(config.GetPath(".osrm.ebg"),
                               number_of_edge_based_nodes,
                               edge_based_edge_list,
                               ebg_connectivity_checksum);
    edge_based_edge_list.clear();
    TIMER_STOP(write_edges);
    util::Log() << "ok, after " << TIMER_SEC(write_edges) << "s";

    util::Log() << "Building r-tree ...";
    TIMER_START(rtree);
    BuildRTree(edge_based_node_segments.takeVector(), coordinates, edge_based_nodes_container);

    TIMER_STOP(rtree);

    files::writeNodeData(config.GetPath(".osrm.ebg_nodes"), edge_based_nodes_container);

    util::Log() << "Processed " << edge_count << " edges";

    const auto nodes_per_second =
        static_cast<std::uint64_t>(number_of_node_based_nodes / TIMER_SEC(expansion));
    const auto edges_per_second =
        static_cast<std::uint64_t>((number_of_edge_based_nodes) / TIMER_SEC(expansion));

    util::Log() << "Expansion: " << nodes_per_second << " nodes/sec and " << edges_per_second
                << " edges/sec";
    util::Log() << "To prepare the data for routing, run: " << "./osrm-partition "
                << config.base_path;

    return 0;
}

Extractor::ParsedOSMData Extractor::ParseOSMData(ScriptingEnvironment &scripting_environment,
                                                 unsigned number_of_threads,
                                                 RecordSpool<NodeBasedEdge> &prepared_edges)
{
    TIMER_START(extracting);

    util::Log() << "Input file: " << config.input_path.filename().string();
    if (!config.profile_path.empty())
    {
        util::Log() << "Profile: " << config.profile_path.filename().string();
    }
    util::Log() << "Threads: " << number_of_threads;

    const osmium::io::File input_file(config.input_path.string());
    osmium::thread::Pool pool(number_of_threads);

    util::Log() << "Parsing in progress ...";
    TIMER_START(parsing);

    { // Parse OSM header
        osmium::io::Reader reader(input_file, pool, osmium::osm_entity_bits::nothing);
        osmium::io::Header header = reader.header();

        std::string generator = header.get("generator");
        if (generator.empty())
        {
            generator = "unknown tool";
        }
        util::Log() << "input file generated by " << generator;

        // Existing routing files refer to the previous extraction.
        for (const auto *suffix :
             {".osrm.partition", ".osrm.cells", ".osrm.mldgr", ".osrm.cell_metrics", ".osrm.hsgr"})
        {
            std::filesystem::remove(config.base_path.string() + suffix);
        }

        // write .timestamp data file
        std::string timestamp = header.get("osmosis_replication_timestamp");
        if (config.data_version == "osmosis")
        {
            files::writeTimestamp(config.GetPath(".osrm.timestamp").string(), timestamp);
        }
        else
        {
            files::writeTimestamp(config.GetPath(".osrm.timestamp").string(), config.data_version);
        }
        if (timestamp.empty())
        {
            timestamp = "n/a";
        }
        util::Log() << "timestamp: " << timestamp;
    }
    ProfileProperties profile_properties = scripting_environment.GetProfileProperties();

    // Extraction containers and restriction parser
    ExtractionContainers extraction_containers(config.GetPath(".osrm.names").parent_path());
    ExtractorCallbacks::ClassesMap classes_map;
    LaneDescriptionMap turn_lane_map;
    auto extractor_callbacks = std::make_unique<ExtractorCallbacks>(
        extraction_containers, classes_map, turn_lane_map, profile_properties);

    std::vector<std::string> restrictions = scripting_environment.GetRestrictions();
    // setup restriction parser
    const RestrictionParser restriction_parser(
        profile_properties.use_turn_restrictions, config.parse_conditionals, restrictions);

    const ManeuverOverrideRelationParser maneuver_override_parser;

    // OSM data reader
    using OsmiumBuffer = std::shared_ptr<osmium::memory::Buffer>;

    const auto reader_source = [](auto &reader)
    {
        return tbb::filter<void, OsmiumBuffer>(
            tbb::filter_mode::serial_in_order,
            [&reader](tbb::flow_control &fc)
            {
                OsmiumBuffer buffer = std::make_shared<osmium::memory::Buffer>(reader.read());
                if (!*buffer)
                    fc.stop();
                return buffer;
            });
    };

    auto &area_manager = scripting_environment.m_area_manager;
    const bool cache_locations =
        scripting_environment.NeedsWayLocations() && config.use_locations_cache;
    const bool share_locations = cache_locations && !area_manager.is_enabled() &&
                                 std::filesystem::is_regular_file(config.input_path);
    bool unique_sorted_node_ids = true;
    osmium::object_id_type last_node_id = 0;

    NodeLocationIndex location_cache;
    osmium::handler::NodeLocationsForWays<NodeLocationIndex> location_handler(location_cache);
    // A way referencing a node the file does not contain is a broken extract,
    // not a reason to abort the parse: the handler would otherwise throw
    // osmium::not_found straight out of the pipeline, before OSRM gets to say
    // which nodes are missing. Those nodes keep an invalid location, and
    // everything that reads one checks it.
    location_handler.ignore_errors();

    // Measures the extract's extent from the nodes themselves, for the driving
    // side index. Serial and in order, which is what makes the extent complete
    // before any way reaches process_elements_filter: a buffer cannot enter that
    // stage until it has left this one, and an OSM file lists its nodes first.
    tbb::filter<OsmiumBuffer, OsmiumBuffer> extent_filter(
        tbb::filter_mode::serial_in_order,
        [&scripting_environment](const OsmiumBuffer &buffer)
        {
            scripting_environment.ObserveNodesForDrivingSide(*buffer);
            return buffer;
        });

    tbb::filter<OsmiumBuffer, OsmiumBuffer> location_cache_filter(
        tbb::filter_mode::serial_in_order,
        [&location_handler](const OsmiumBuffer &buffer)
        {
            osmium::apply(buffer->begin(), buffer->end(), location_handler);
            return buffer;
        });

    // OSM elements Lua parser
    tbb::filter<OsmiumBuffer, ScriptingResults> process_elements_filter(
        tbb::filter_mode::parallel,
        [&](const OsmiumBuffer &buffer)
        {
            ScriptingResults results;
            // keeps the buffer alive until the end of the pipe
            results.osmium_buffer = buffer;
            scripting_environment.ProcessElements(
                results, restriction_parser, maneuver_override_parser);
            return results;
        });

    // OSM elements Lua parser
    tbb::filter<OsmiumBuffer, void> process_relation_filter(
        tbb::filter_mode::parallel,
        [&](const OsmiumBuffer &buffer) -> void
        {
            ScriptingResults results;
            // keeps the buffer alive until the end of the pipe
            results.osmium_buffer = buffer;
            scripting_environment.ProcessRelation(results);
        });

    // Parsed nodes and ways handler
    unsigned number_of_nodes = 0;
    unsigned number_of_ways = 0;
    unsigned number_of_restrictions = 0;
    unsigned number_of_maneuver_overrides = 0;
    tbb::filter<ScriptingResults, void> extractor_callbacks_filter(
        tbb::filter_mode::serial_in_order,
        [&](const ScriptingResults &results)
        {
            number_of_nodes += results.resulting_nodes.size();
            // put parsed objects thru extractor callbacks
            for (const auto &[id, ref] : results.junction_refs)
                extraction_containers.junction_refs.emplace_back(id, ref);
            for (const auto *node_ptr : results.resulting_nodes)
            {
                const auto &node = *node_ptr;
                if (share_locations)
                {
                    if (!node.location().valid())
                        throw osmium::invalid_location{"invalid location"};
                    unique_sorted_node_ids &= node.id() > last_node_id;
                    last_node_id = node.id();
                }
                else
                {
                    extractor_callbacks->ProcessNode(node);
                }
            }

            number_of_ways += results.resulting_ways.size();
            for (const auto &result : results.resulting_ways)
            {
                extractor_callbacks->ProcessWay(result.first, result.second);
            }

            number_of_restrictions += results.resulting_restrictions.size();
            for (const auto &result : results.resulting_restrictions)
            {
                extractor_callbacks->ProcessRestriction(result);
            }

            number_of_maneuver_overrides = results.resulting_maneuver_overrides.size();
            for (const auto &result : results.resulting_maneuver_overrides)
            {
                extractor_callbacks->ProcessManeuverOverride(result);
            }
            auto &signs = extractor_callbacks->external_memory.input_destination_signs;
            signs.insert(signs.end(),
                         results.resulting_destination_signs.begin(),
                         results.resulting_destination_signs.end());
        });

    osmium::TagsFilter tags_filter{false};
    tbb::filter<OsmiumBuffer, void> stash_relations_filter(
        tbb::filter_mode::parallel,
        [&](const OsmiumBuffer &buffer) -> void
        {
            if (!buffer)
                return;

            for (const osmium::Relation &rel : buffer->select<osmium::Relation>())
            {
                if (osmium::tags::match_any_of(rel.tags(), tags_filter))
                {
                    scripting_environment.m_relations_stash.add_relation(rel);
                }
            };
        });

    // Parse OSM elements with parallel transformer
    // Number of pipeline tokens that yielded the best speedup was about 1.5 * num_cores
    const auto num_threads = std::thread::hardware_concurrency() * 1.5;
    const auto read_meta =
        config.use_metadata ? osmium::io::read_meta::yes : osmium::io::read_meta::no;

    // get list of supported relation types
    std::vector<std::string> relation_types = scripting_environment.GetRelations();
    if (relation_types.empty())
    {
        util::Log() << "No relation_types in properties.relation_types";
    }
    else
    {
        util::Log() << "Stashing relations of following types ...";
        for (auto &rel_type : relation_types)
        {
            tags_filter.add_rule(true, osmium::TagMatcher("type", rel_type));
            util::Log() << "  " << rel_type;
        }
        // Read the relations configured in `profile.relation_types`. We must read them
        // first because they are passed as argument to the LUA process_* functions.
        TIMER_START(parse_relations);

        osmium::io::Reader reader(input_file, pool, osmium::osm_entity_bits::relation, read_meta);
        tbb::parallel_pipeline(num_threads, reader_source(reader) & stash_relations_filter);

        TIMER_STOP(parse_relations);
        util::Log() << "... " << scripting_environment.m_relations_stash.get_relations_num()
                    << " relations in " << TIMER_SEC(parse_relations) << " seconds";
    }
    if (area_manager.is_enabled())
    {
        // Next we read the relations again and pass them to LUA's process_relation
        // function, so they can be registered for meshing.  Unfortunately we cannot
        // combine this run with the run above because we need its results, for example:
        // The user may want to mesh only those areas that are part of a hiking route.
        util::Log() << "Register pedestrian areas ...";
        TIMER_START(areas_first_pass);

        osmium::io::Reader reader(input_file, pool, osmium::osm_entity_bits::relation, read_meta);
        tbb::parallel_pipeline(num_threads, reader_source(reader) & process_relation_filter);

        TIMER_STOP(areas_first_pass);
        util::Log() << "... " << area_manager.number_of_relations << " pedestrian areas in "
                    << TIMER_SEC(areas_first_pass) << " seconds";
        // At this point we know the relations and the way ids of their members.
    }
    {
        util::Log() << "Parse ways and nodes and restrictions ...";
        TIMER_START(parse_ways);
        osmium::io::Reader reader(input_file,
                                  pool,
                                  osmium::osm_entity_bits::node | osmium::osm_entity_bits::way |
                                      osmium::osm_entity_bits::relation,
                                  read_meta);

        // Both optional stages are serial and in order, so neither is spliced in
        // unless it has work to do: an unused one would still hold every buffer
        // to a single file at that point in the pipeline.
        const bool measure_extent = scripting_environment.ObservesNodesForDrivingSide();
        const auto tail = process_elements_filter & extractor_callbacks_filter;

        // Without the cache a way's nodes carry no coordinates, so anything that
        // places a way by them silently stops answering: location-dependent tags
        // and the driving side index both fall back to the profile instead.
        if (scripting_environment.NeedsWayLocations() && !config.use_locations_cache)
        {
            util::Log(logWARNING) << "The node locations cache is disabled, so ways cannot be "
                                     "placed by their coordinates. Location-dependent tags and "
                                     "the driving side index will not answer for any way.";
        }

        if (measure_extent && cache_locations)
        {
            tbb::parallel_pipeline(
                num_threads, reader_source(reader) & extent_filter & location_cache_filter & tail);
        }
        else if (measure_extent)
        {
            tbb::parallel_pipeline(num_threads, reader_source(reader) & extent_filter & tail);
        }
        else if (cache_locations)
        {
            tbb::parallel_pipeline(num_threads,
                                   reader_source(reader) & location_cache_filter & tail);
        }
        else
        {
            tbb::parallel_pipeline(num_threads, reader_source(reader) & tail);
        }
        TIMER_STOP(parse_ways);
        util::Log() << "... in " << TIMER_SEC(parse_ways) << " seconds";
    }

    const bool has_areas = area_manager.number_of_ways + area_manager.number_of_relations != 0;
    const bool reread_nodes = share_locations && (!unique_sorted_node_ids || has_areas);
    const bool reuse_location_index = share_locations && !reread_nodes;
    if (reuse_location_index)
        util::Log() << "Node location index block storage: " << location_cache.used_memory()
                    << " bytes";
    if (!reuse_location_index)
        location_handler.clear();
    if (reread_nodes)
    {
        // Preserve the original node list for unusual IDs and areas registered during parsing.
        util::Log() << "Reading OSM nodes separately for area processing or irregular IDs";
        osmium::io::Reader reader(input_file, pool, osmium::osm_entity_bits::node, read_meta);
        while (const auto buffer = reader.read())
        {
            for (const auto &node : buffer.select<osmium::Node>())
                extractor_callbacks->ProcessNode(node);
        }
        reader.close();
    }

    if (has_areas)
    {
        util::Log() << "Parse pedestrian areas ...";
        TIMER_START(areas_second_pass);

        area_manager.prepare_for_lookup();

        // After the first pass the manager knows which ways and which relations we want
        // to mesh. In the second pass it will complete the relations with ways, nodes
        // and locations. This is the second pass.

        tbb::filter<OsmiumBuffer, void> manager_second_pass_filter(
            tbb::filter_mode::serial_out_of_order,
            [&area_manager](const OsmiumBuffer &buffer)
            { osmium::apply(buffer->begin(), buffer->end(), area_manager.handler()); });

        osmium::io::Reader reader(input_file, pool, osmium::osm_entity_bits::way, read_meta);
        if (config.use_locations_cache)
        {
            auto area_location_handler = NodeLocationsForWays(extraction_containers.all_nodes_list);
            area_location_handler.prepare_for_lookup();

            tbb::filter<OsmiumBuffer, OsmiumBuffer> area_location_cache_filter(
                tbb::filter_mode::parallel,
                [&area_location_handler](const OsmiumBuffer &buffer)
                {
                    osmium::apply(buffer->begin(), buffer->end(), area_location_handler);
                    return buffer;
                });

            tbb::parallel_pipeline(num_threads,
                                   reader_source(reader) & area_location_cache_filter &
                                       manager_second_pass_filter);
        }
        else
        {
            // location data has been provided by preprocessing the OSM file
            tbb::parallel_pipeline(num_threads, reader_source(reader) & manager_second_pass_filter);
        }
        reader.close();
        TIMER_STOP(areas_second_pass);

        util::Log() << "... " << area_manager.number_of_relations << " multipolygon relations and "
                    << area_manager.number_of_ways << " closed ways in "
                    << TIMER_SEC(areas_second_pass) << " seconds";

        util::Log() << "Mesh pedestrian areas ...";
        TIMER_START(mesh);
        // The manager has collected all information and assembled it into osmium::areas
        // in a big buffer.

        area::AreaMesher mesher;
        const auto &area_properties = scripting_environment.GetProfileProperties();
        mesher.area_walking_speed = area_properties.area_walking_speed;
        mesher.emit_visibility_graph = area_properties.area_emit_visibility_graph;
        mesher.area_simplify_threshold = area_properties.area_simplify_threshold;
        mesher.init(area_manager, extraction_containers);

        tbb::filter<OsmiumBuffer, OsmiumBuffer> mesh_areas_filter(
            tbb::filter_mode::parallel,
            [&](const OsmiumBuffer &buffer)
            {
                osmium::memory::Buffer out_buffer{16 * 1024,
                                                  osmium::memory::Buffer::auto_grow::yes};
                mesher.mesh_buffer(*buffer, out_buffer, scripting_environment.m_relations_stash);
                return std::make_shared<osmium::memory::Buffer>(std::move(out_buffer));
            });

        // Mesh areas and feed the resulting virtual ways through the usual pipeline
        area::BufferReader areader(area_manager.buffer());
        const auto pipeline2 = reader_source(areader) & mesh_areas_filter &
                               process_elements_filter & extractor_callbacks_filter;
        tbb::parallel_pipeline(num_threads, pipeline2);
        TIMER_STOP(mesh);

        // The pipeline filter is parallel, so the areas arrived in scheduler order.
        mesher.collector().finalize();
        WriteOpenAreas(mesher.collector().polygons());

        util::Log() << "... " << area_manager.number_of_ways + area_manager.number_of_relations
                    << " areas, yielding " << mesher.added_ways << " ways in " << TIMER_SEC(mesh)
                    << " seconds";
    }

    TIMER_STOP(parsing);
    util::Log() << "Parsing finished after " << TIMER_SEC(parsing) << " seconds";

    util::Log() << "Raw input contains " << number_of_nodes << " nodes, " << number_of_ways
                << " ways, and " << scripting_environment.m_relations_stash.get_relations_num()
                << " relations, " << number_of_restrictions << " restrictions";

    extractor_callbacks.reset();
    releaseUnusedHeapPages();

    if (!extraction_containers.hasEdges())
    {
        throw util::exception(std::string("There are no edges remaining after parsing.") +
                              SOURCE_REF);
    }

    extraction_containers.PrepareData(scripting_environment,
                                      config.GetPath(".osrm.names").string(),
                                      reuse_location_index ? &location_cache : nullptr,
                                      prepared_edges);

    SetClassNames(scripting_environment.GetClassNames(), classes_map, profile_properties);
    auto excludable_classes = scripting_environment.GetExcludableClasses();
    SetExcludableClasses(classes_map, excludable_classes, profile_properties);
    files::writeProfileProperties(config.GetPath(".osrm.properties").string(), profile_properties);

    TIMER_STOP(extracting);
    util::Log() << "extraction finished after " << TIMER_SEC(extracting) << "s";

    std::vector<util::Coordinate> osm_coordinates;
    extractor::PackedOSMIDs osm_node_ids;

    osm_coordinates.resize(extraction_containers.used_nodes.size());
    osm_node_ids.reserve(extraction_containers.used_nodes.size());
    for (size_t index = 0; index < extraction_containers.used_nodes.size(); ++index)
    {
        const auto &current_node = extraction_containers.used_nodes[index];
        osm_coordinates[index].lon = current_node.lon;
        osm_coordinates[index].lat = current_node.lat;
        checkPackedOSMNodeIdFits(current_node.node_id);
        osm_node_ids.push_back(current_node.node_id);
    }

    if (config.dump_nbg_graph)
    {
        storage::tar::FileWriter writer(config.GetPath(".osrm.nbg").string(),
                                        storage::tar::FileWriter::GenerateFingerprint);
        storage::serialization::write(writer, "/extractor/nodes", extraction_containers.used_nodes);
        files::writeRecords(writer, "/extractor/edges", prepared_edges);
    }

    files::writeNodes(config.GetPath(".osrm.nbg_nodes"), osm_coordinates, osm_node_ids);
    return ParsedOSMData{std::move(turn_lane_map),
                         std::move(extraction_containers.turn_restrictions),
                         std::move(extraction_containers.internal_maneuver_overrides),
                         std::move(extraction_containers.destination_signs),
                         std::move(osm_coordinates),
                         std::move(extraction_containers.all_edges_annotation_data_list),
                         std::move(extraction_containers.all_edges_road_width_list),
                         std::move(extraction_containers.junction_exits)};
}

bool Extractor::FindComponents(unsigned number_of_edge_based_nodes,
                               const RecordSpool<EdgeBasedEdge> &input_edge_list,
                               const RecordSpool<EdgeBasedNodeSegment> &input_node_segments,
                               EdgeBasedNodeDataContainer &nodes_container) const
{
    using UncontractedGraph = util::StaticGraph<void>;
    bool has_startpoint = false;
    const auto for_each_arc = [&](auto emit)
    {
        input_edge_list.forEachBatch(
            [&](std::span<const EdgeBasedEdge> edges)
            {
                for (const auto &edge : edges)
                {
                    BOOST_ASSERT(edge.source < number_of_edge_based_nodes);
                    BOOST_ASSERT(edge.target < number_of_edge_based_nodes);
                    if (edge.data.forward)
                        emit(edge.source, edge.target);
                    if (edge.data.backward)
                        emit(edge.target, edge.source);
                }
            });

        // Virtual reverse arcs put the two directions of a snappable segment in one component.
        std::pair<NodeID, NodeID> previous{SPECIAL_NODEID, SPECIAL_NODEID};
        input_node_segments.forEachBatch(
            [&](std::span<const EdgeBasedNodeSegment> segments)
            {
                for (const auto &segment : segments)
                {
                    has_startpoint |= segment.is_startpoint;
                    if (!segment.reverse_segment_id.enabled)
                        continue;
                    const std::pair<NodeID, NodeID> endpoints{segment.forward_segment_id.id,
                                                              segment.reverse_segment_id.id};
                    if (endpoints == previous)
                        continue;
                    BOOST_ASSERT(endpoints.first < number_of_edge_based_nodes);
                    BOOST_ASSERT(endpoints.second < number_of_edge_based_nodes);
                    emit(endpoints.first, endpoints.second);
                    emit(endpoints.second, endpoints.first);
                    previous = endpoints;
                }
            });
    };

    std::vector<std::size_t> offsets(std::size_t(number_of_edge_based_nodes) + 1);
    for_each_arc([&](NodeID source, NodeID) { ++offsets[std::size_t(source) + 1]; });
    for (std::size_t i = 1; i < offsets.size(); ++i)
        offsets[i] += offsets[i - 1];

    std::vector<UncontractedGraph::EdgeArrayEntry> edges(offsets.back());
    for_each_arc([&](NodeID source, NodeID target) { edges[offsets[source]++].target = target; });
    std::move_backward(offsets.begin(), offsets.end() - 1, offsets.end());
    offsets.front() = 0;

    // Tarjan visits targets in the same order as the sorted source/target pairs.
    const auto target_less = [](const auto &left, const auto &right)
    { return left.target < right.target; };
    tbb::parallel_for(NodeID{0},
                      number_of_edge_based_nodes,
                      [&](NodeID node)
                      {
                          std::sort(edges.begin() + offsets[node],
                                    edges.begin() + offsets[std::size_t(node) + 1],
                                    target_less);
                      });

    std::vector<UncontractedGraph::NodeArrayEntry> nodes(offsets.size());
    std::size_t written = 0;
    for (std::size_t node = 0; node < number_of_edge_based_nodes; ++node)
    {
        const auto begin = edges.begin() + offsets[node];
        const auto end = std::unique(begin,
                                     edges.begin() + offsets[node + 1],
                                     [](const auto &left, const auto &right)
                                     { return left.target == right.target; });
        nodes[node].first_edge = static_cast<EdgeID>(written);
        if (written < offsets[node])
            std::move(begin, end, edges.begin() + written);
        written += end - begin;
        if (written > std::numeric_limits<EdgeID>::max())
            throw util::exception("Too many edges in the component graph" + SOURCE_REF);
    }
    nodes.back().first_edge = static_cast<EdgeID>(written);
    edges.resize(written);
    std::vector<std::size_t>().swap(offsets);
    const auto uncontracted_graph = UncontractedGraph(std::move(nodes), std::move(edges));

    util::TarjanSCC<UncontractedGraph> component_search(uncontracted_graph);
    component_search.Run();

    for (NodeID node_id = 0; node_id < number_of_edge_based_nodes; ++node_id)
    {
        const auto forward_component = component_search.GetComponentID(node_id);
        const auto component_size = component_search.GetComponentSize(forward_component);
        const auto is_tiny = component_size < config.small_component_size;
        BOOST_ASSERT(node_id < nodes_container.NumberOfNodes());
        nodes_container.nodes[node_id].component_id = {1 + forward_component, is_tiny};
    }
    return has_startpoint;
}

/**
 \brief Building an edge-expanded graph from node-based input and turn restrictions
*/

EdgeID Extractor::BuildEdgeExpandedGraph(
    // input data
    const util::NodeBasedDynamicGraph &node_based_graph,
    const std::vector<util::Coordinate> &coordinates,
    const CompressedEdgeContainer &compressed_edge_container,
    const RestrictionGraph &restriction_graph,
    const std::unordered_set<EdgeID> &segregated_edges,
    const StringTable &string_table,
    const std::vector<UnresolvedManeuverOverride> &maneuver_overrides,
    const LaneDescriptionMap &turn_lane_map,
    // for calculating turn penalties
    ScriptingEnvironment &scripting_environment,
    // output data
    EdgeBasedNodeDataContainer &edge_based_nodes_container,
    RecordSpool<EdgeBasedNodeSegment> &edge_based_node_segments,
    std::vector<EdgeWeight> &edge_based_node_weights,
    std::vector<EdgeDuration> &edge_based_node_durations,
    std::vector<EdgeDistance> &edge_based_node_distances,
    RecordSpool<EdgeBasedEdge> &edge_based_edge_list,
    std::uint32_t &connectivity_checksum)
{
    EdgeBasedGraphFactory edge_based_graph_factory(node_based_graph,
                                                   edge_based_nodes_container,
                                                   compressed_edge_container,
                                                   coordinates,
                                                   string_table,
                                                   segregated_edges,
                                                   turn_lane_map,
                                                   edge_based_edge_list,
                                                   edge_based_node_segments);

    const auto create_edge_based_edges = [&]()
    {
        // scoped to release intermediate data structures right after the call
        RestrictionMap unconditional_node_restriction_map(restriction_graph);
        ConditionalRestrictionMap conditional_node_restriction_map(restriction_graph);
        WayRestrictionMap via_way_restriction_map(restriction_graph);
        edge_based_graph_factory.Run(scripting_environment,
                                     config.GetPath(".osrm.turn_weight_penalties").string(),
                                     config.GetPath(".osrm.turn_duration_penalties").string(),
                                     config.GetPath(".osrm.turn_penalties_index").string(),
                                     config.GetPath(".osrm.cnbg_to_ebg").string(),
                                     config.GetPath(".osrm.restrictions").string(),
                                     config.GetPath(".osrm.maneuver_overrides").string(),
                                     unconditional_node_restriction_map,
                                     conditional_node_restriction_map,
                                     via_way_restriction_map,
                                     maneuver_overrides);
        return edge_based_graph_factory.GetNumberOfEdgeBasedNodes();
    };

    const auto number_of_edge_based_nodes = create_edge_based_edges();

    edge_based_graph_factory.GetEdgeBasedNodeWeights(edge_based_node_weights);
    edge_based_graph_factory.GetEdgeBasedNodeDurations(edge_based_node_durations);
    edge_based_graph_factory.GetEdgeBasedNodeDistances(edge_based_node_distances);
    connectivity_checksum = edge_based_graph_factory.GetConnectivityChecksum();

    return number_of_edge_based_nodes;
}

/**
    \brief Writing the polygons of the meshed areas, and an r-tree to find them by.

    Saves the polygons into '.openareas' and the tree into '.openareas.ramIndex' /
    '.openareas.fileIndex'.

    The tree gets a coordinate list of its own, holding two opposite corners of each
    area's bounding box and nothing else.  util::StaticRTree reads every object's extent
    through the coordinates its @c u and @c v index, so it needs such a list; giving it
    the engine's own coordinates instead would mean appending corners to a vector whose
    indices are NodeIDs running parallel to the OSM node ids.
 */
void Extractor::WriteOpenAreas(const std::vector<area::PolygonRecord> &polygons)
{
    if (polygons.empty())
    {
        // Nothing to write, and nothing must be left over either.  The engine loads
        // .osrm.openareas whenever the file exists, so one left behind by an earlier
        // extraction with a different profile would be attached to this graph as if it
        // belonged to it, with edge-based node ids that mean something else entirely.
        // Every other output of an extraction is overwritten; these have to be removed.
        for (const auto &suffix :
             {".osrm.openareas", ".osrm.openareas.ramIndex", ".osrm.openareas.fileIndex"})
        {
            // A leftover that cannot be removed is a failure of this extraction: the
            // engine would load it as this dataset's, so the throw is the right answer.
            std::filesystem::remove(config.GetPath(suffix));
        }
        return;
    }

    std::vector<AreaPolygonSegment> areas;
    std::vector<util::Coordinate> bbox_corners;
    std::vector<util::Coordinate> vertices;
    std::vector<std::uint32_t> ring_lengths;

    areas.reserve(polygons.size());
    bbox_corners.reserve(2 * polygons.size());

    const auto to_coordinate = [](const osmium::NodeRef &node)
    {
        return util::Coordinate{util::FloatLongitude{node.location().lon()},
                                util::FloatLatitude{node.location().lat()}};
    };

    const auto append_ring = [&](const std::vector<osmium::NodeRef> &ring)
    {
        for (const auto &node : ring)
        {
            vertices.push_back(to_coordinate(node));
        }
        ring_lengths.push_back(boost::numeric_cast<std::uint32_t>(ring.size()));
    };

    for (const auto &polygon : polygons)
    {
        AreaPolygonSegment area;
        area.vertices_offset = boost::numeric_cast<std::uint32_t>(vertices.size());
        area.rings_offset = boost::numeric_cast<std::uint32_t>(ring_lengths.size());
        area.walking_speed = polygon.walking_speed;

        // the outer ring first, then the obstacles: the engine tells them apart by
        // position alone
        append_ring(polygon.boundary_vertices);
        for (const auto &obstacle : polygon.obstacle_rings)
        {
            append_ring(obstacle);
        }

        area.num_vertices =
            boost::numeric_cast<std::uint32_t>(vertices.size()) - area.vertices_offset;
        area.num_rings =
            boost::numeric_cast<std::uint32_t>(ring_lengths.size()) - area.rings_offset;

        // the obstacles lie inside the outer ring, so it alone bounds the area
        util::Coordinate south_west = vertices[area.vertices_offset];
        util::Coordinate north_east = south_west;
        for (std::uint32_t i = 0; i < polygon.boundary_vertices.size(); ++i)
        {
            const auto &vertex = vertices[area.vertices_offset + i];
            south_west.lon = std::min(south_west.lon, vertex.lon);
            south_west.lat = std::min(south_west.lat, vertex.lat);
            north_east.lon = std::max(north_east.lon, vertex.lon);
            north_east.lat = std::max(north_east.lat, vertex.lat);
        }
        area.u = boost::numeric_cast<NodeID>(bbox_corners.size());
        bbox_corners.push_back(south_west);
        area.v = boost::numeric_cast<NodeID>(bbox_corners.size());
        bbox_corners.push_back(north_east);

        areas.push_back(area);
    }

    files::writeOpenAreas(
        config.GetPath(".osrm.openareas"), areas, bbox_corners, vertices, ring_lengths);

    util::StaticRTree<AreaPolygonSegment> rtree(
        areas, bbox_corners, config.GetPath(".osrm.openareas.fileIndex"));
    // a name of its own, so that loading both trees into one layout does not collide
    files::writeRamIndex(
        config.GetPath(".osrm.openareas.ramIndex"), rtree, "/common/open_areas/rtree");

    util::Log() << "... wrote " << areas.size() << " areas with " << vertices.size()
                << " vertices for snapping";
}

/**
    \brief Building rtree-based nearest-neighbor data structure

    Saves tree into '.ramIndex' and leaves into '.fileIndex'.
 */
void Extractor::BuildRTree(const std::vector<EdgeBasedNodeSegment> &edge_based_node_segments,
                           const std::vector<util::Coordinate> &coordinates,
                           const EdgeBasedNodeDataContainer &edge_based_node_data)
{
    util::Log() << "Constructing r-tree of " << edge_based_node_segments.size()
                << " segments build on-top of " << coordinates.size() << " coordinates";

    TIMER_START(construction);
    const auto get_segment_half_width = [&edge_based_node_data](const EdgeBasedNodeSegment &segment)
    {
        double half_width = 0.;
        if (segment.forward_segment_id.enabled &&
            segment.forward_segment_id.id != SPECIAL_SEGMENTID)
        {
            half_width = std::max(
                half_width, 0.5 * edge_based_node_data.GetRoadWidth(segment.forward_segment_id.id));
        }
        if (segment.reverse_segment_id.enabled &&
            segment.reverse_segment_id.id != SPECIAL_SEGMENTID)
        {
            half_width = std::max(
                half_width, 0.5 * edge_based_node_data.GetRoadWidth(segment.reverse_segment_id.id));
        }
        return std::min(half_width, 0.5 * intersection::MAX_ROAD_SURFACE_WIDTH);
    };
    util::StaticRTree<EdgeBasedNodeSegment> rtree(edge_based_node_segments,
                                                  coordinates,
                                                  config.GetPath(".osrm.fileIndex"),
                                                  get_segment_half_width);

    files::writeRamIndex(config.GetPath(".osrm.ramIndex"), rtree);

    TIMER_STOP(construction);
    util::Log() << "finished r-tree construction in " << TIMER_SEC(construction) << " seconds";
}

void Extractor::ProcessGuidanceTurns(
    NodeBasedGraphFactory &node_based_graph_factory,
    const extractor::EdgeBasedNodeDataContainer &edge_based_node_container,
    const RestrictionGraph &restriction_graph,
    const StringTable &string_table,
    const DestinationSignMap &destination_signs,
    LaneDescriptionMap lane_description_map,
    ScriptingEnvironment &scripting_environment)
{
    // Output data
    osrm::guidance::TurnDataExternalContainer turn_data_container;
    util::guidance::LaneDataIdMap lane_data_map;
    osrm::guidance::BearingClassesVector bearing_class_by_node_based_node;
    osrm::guidance::BearingClassesMap bearing_class_hash;
    osrm::guidance::EntryClassesMap entry_class_hash;
    std::vector<osrm::guidance::TurnSign> turn_signs;
    std::uint32_t connectivity_checksum = 0;

    TIMER_START(turn_annotations);

    {
        SuffixTable street_name_suffix_table(scripting_environment);
        const auto &turn_lanes_data = transformTurnLaneMapIntoArrays(lane_description_map);

        RestrictionMap unconditional_node_restriction_map(restriction_graph);
        WayRestrictionMap way_restriction_map(restriction_graph);

        osrm::guidance::annotateTurns(node_based_graph_factory.GetGraph(),
                                      edge_based_node_container,
                                      node_based_graph_factory.GetCoordinates(),
                                      node_based_graph_factory.GetCompressedEdges(),
                                      scripting_environment.m_obstacle_map,
                                      unconditional_node_restriction_map,
                                      way_restriction_map,
                                      string_table,
                                      destination_signs,
                                      turn_signs,
                                      street_name_suffix_table,
                                      turn_lanes_data,
                                      lane_description_map,
                                      lane_data_map,
                                      turn_data_container,
                                      bearing_class_by_node_based_node,
                                      bearing_class_hash,
                                      entry_class_hash,
                                      connectivity_checksum);
    }

    TIMER_STOP(turn_annotations);
    node_based_graph_factory.releaseGraph();
    node_based_graph_factory.GetCompressedEdges().releaseGeometry();
    releaseUnusedHeapPages();
    util::Log() << "Guidance turn annotations took " << TIMER_SEC(turn_annotations) << "s";

    util::Log() << "Writing Intersection Classification Data";
    TIMER_START(write_intersections);
    files::writeIntersections(
        config.GetPath(".osrm.icd").string(),
        IntersectionBearingsContainer{bearing_class_by_node_based_node,
                                      convertIDMapToVector(bearing_class_hash.data)},
        convertIDMapToVector(entry_class_hash.data),
        turn_signs);
    TIMER_STOP(write_intersections);
    util::Log() << "ok, after " << TIMER_SEC(write_intersections) << "s";

    util::Log() << "Writing Turns and Lane Data...";
    TIMER_START(write_guidance_data);

    {
        auto turn_lane_data = convertIDMapToVector(lane_data_map.data);
        files::writeTurnLaneData(config.GetPath(".osrm.tld"), turn_lane_data);
    }

    { // Turn lanes handler modifies lane_description_map, so another transformation is needed
        std::vector<std::uint32_t> turn_lane_offsets;
        std::vector<TurnLaneType::Mask> turn_lane_masks;
        std::tie(turn_lane_offsets, turn_lane_masks) =
            transformTurnLaneMapIntoArrays(lane_description_map);
        files::writeTurnLaneDescriptions(
            config.GetPath(".osrm.tls"), turn_lane_offsets, turn_lane_masks);
    }

    osrm::guidance::files::writeTurnData(
        config.GetPath(".osrm.edges").string(), turn_data_container, connectivity_checksum);
    TIMER_STOP(write_guidance_data);
    util::Log() << "ok, after " << TIMER_SEC(write_guidance_data) << "s";
}

} // namespace osrm::extractor
