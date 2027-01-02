#ifndef OSRM_STOARGE_VIEW_FACTORY_HPP
#define OSRM_STOARGE_VIEW_FACTORY_HPP

#include "storage/shared_data_index.hpp"

#include "contractor/contracted_metric.hpp"
#include "contractor/query_graph.hpp"

#include "customizer/edge_based_graph.hpp"

#include "extractor/area_routing_data.hpp"
#include "extractor/class_data.hpp"
#include "extractor/compressed_edge_container.hpp"
#include "extractor/edge_based_edge.hpp"
#include "extractor/edge_based_node.hpp"
#include "extractor/edge_based_node_segment.hpp"
#include "extractor/maneuver_override.hpp"
#include "extractor/packed_osm_ids.hpp"
#include "extractor/query_node.hpp"
#include "extractor/string_table.hpp"
#include "extractor/travel_mode.hpp"

#include "guidance/turn_bearing.hpp"
#include "guidance/turn_data_container.hpp"
#include "guidance/turn_instruction.hpp"

#include "partitioner/cell_storage.hpp"
#include "partitioner/edge_based_graph_reader.hpp"
#include "partitioner/multi_level_partition.hpp"

#include "util/coordinate.hpp"
#include "util/packed_vector.hpp"
#include "util/range_table.hpp"
#include "util/spatial_delta_view.hpp"
#include "util/static_graph.hpp"
#include "util/static_rtree.hpp"
#include "util/typedefs.hpp"
#include "util/vector_view.hpp"

#include "util/filtered_graph.hpp"
namespace osrm::storage
{

template <typename T>
util::vector_view<T> make_vector_view(const SharedDataIndex &index, const std::string &name)
{ return util::vector_view<T>(index.GetBlockPtr<T>(name), index.GetBlockEntries(name)); }

template <>
inline util::vector_view<bool> make_vector_view(const SharedDataIndex &index,
                                                const std::string &name)
{
    return util::vector_view<bool>(index.GetBlockPtr<util::vector_view<bool>::Word>(name),
                                   index.GetBlockEntries(name));
}

template <typename T, std::size_t Bits>
util::PackedVectorView<T, Bits> make_packed_vector_view(const SharedDataIndex &index,
                                                        const std::string &name)
{
    using V = util::PackedVectorView<T, Bits>;
    auto packed_internal = util::vector_view<typename V::block_type>(
        index.GetBlockPtr<typename V::block_type>(name + "/packed"),
        index.GetBlockEntries(name + "/packed"));
    // the real size needs to come from an external source
    return V{packed_internal, std::numeric_limits<std::size_t>::max()};
}

inline auto make_string_table_view(const SharedDataIndex &index, const std::string &name)
{
    auto blocks = make_vector_view<extractor::StringTableView::IndexedData::BlockReference>(
        index, name + "/blocks");
    auto values = make_vector_view<extractor::StringTableView::IndexedData::ValueType>(
        index, name + "/values");

    extractor::StringTableView::IndexedData index_data_view{blocks, values};
    return extractor::StringTableView{index_data_view};
}

inline auto make_lane_data_view(const SharedDataIndex &index, const std::string &name)
{ return make_vector_view<util::guidance::LaneTupleIdPair>(index, name + "/data"); }

inline auto make_turn_lane_description_views(const SharedDataIndex &index, const std::string &name)
{
    auto offsets = make_vector_view<std::uint32_t>(index, name + "/offsets");
    auto masks = make_vector_view<extractor::TurnLaneType::Mask>(index, name + "/masks");

    return std::make_tuple(offsets, masks);
}

inline auto make_ebn_data_view(const SharedDataIndex &index, const std::string &name)
{
    util::vector_view<std::uint16_t> road_widths;
    if (index.HasBlock(name + "/road_widths"))
        road_widths = make_vector_view<std::uint16_t>(index, name + "/road_widths");
    if (index.HasBlock(name + "/nodes8"))
        return extractor::EdgeBasedNodeDataView{
            make_vector_view<std::uint64_t>(index, name + "/nodes8"),
            make_vector_view<extractor::NodeBasedEdgeAnnotation>(index, name + "/annotations"),
            road_widths};
    auto edge_based_node_data = make_vector_view<extractor::EdgeBasedNode>(index, name + "/nodes");
    auto annotation_data =
        make_vector_view<extractor::NodeBasedEdgeAnnotation>(index, name + "/annotations");

    return extractor::EdgeBasedNodeDataView(edge_based_node_data, annotation_data, road_widths);
}

inline auto make_turn_data_view(const SharedDataIndex &index, const std::string &name)
{
    auto lane_data_ids = make_vector_view<LaneDataID>(index, name + "/lane_data_ids");

    const auto turn_instructions =
        make_vector_view<guidance::TurnInstruction>(index, name + "/turn_instructions");

    const auto entry_class_ids = make_vector_view<EntryClassID>(index, name + "/entry_class_ids");

    const auto pre_turn_bearings =
        make_vector_view<guidance::TurnBearing>(index, name + "/pre_turn_bearings");

    const auto post_turn_bearings =
        make_vector_view<guidance::TurnBearing>(index, name + "/post_turn_bearings");

    return guidance::TurnDataView(
        turn_instructions, lane_data_ids, entry_class_ids, pre_turn_bearings, post_turn_bearings);
}

inline util::SpatialDeltaView make_spatial_delta_view(const SharedDataIndex &index,
                                                      const std::string &name)
{
    const auto headers = make_vector_view<util::BlockDeltaHeader>(index, name + "/headers");
    const auto words = make_vector_view<std::uint64_t>(index, name + "/words");
    return {{headers.data(), headers.size()}, {words.data(), words.size()}};
}

inline util::SpatialCoordinateView make_spatial_coordinate_view(const SharedDataIndex &index,
                                                                const std::string &name)
{
    const auto prefix = name + "_spatial";
    if (index.HasBlock(prefix + "/count"))
    {
        const auto count = make_vector_view<std::uint64_t>(index, prefix + "/count");
        if (count.size() != 1 || count.front() == 0 || count.front() >= SPECIAL_NODEID)
            throw util::exception("Invalid packed node coordinate count");
        const auto lon = make_spatial_delta_view(index, prefix + "/lon");
        const auto lat = make_spatial_delta_view(index, prefix + "/lat");
        lon.validate(count.front());
        lat.validate(count.front());
        return {lon, lat, static_cast<std::size_t>(count.front())};
    }
    const auto coords = make_vector_view<util::Coordinate>(index, name);
    return {coords.data(), coords.size()};
}

inline auto make_segment_data_view(const SharedDataIndex &index, const std::string &name)
{
    const auto forward_sources_name = index.HasBlock(name + "/constant_forward_sources")
                                          ? name + "/constant_forward_sources"
                                          : name + "/forward_data_sources";
    const auto reverse_sources_name = index.HasBlock(name + "/constant_reverse_sources")
                                          ? name + "/constant_reverse_sources"
                                          : name + "/reverse_data_sources";
    const auto cost_prefix = index.HasBlock(name + "/adaptive_costs/descriptors")
                                 ? name + "/adaptive_costs"
                                 : name + "/shared_costs";
    auto geometry_begin_indices = make_vector_view<unsigned>(index, name + "/index");

    util::vector_view<NodeID> node_list;
    if (index.HasBlock(name + "/nodes"))
        node_list = make_vector_view<NodeID>(index, name + "/nodes");

    if (geometry_begin_indices.empty())
        throw util::exception("Missing segment geometry index");
    auto num_entries = geometry_begin_indices.back();
    if (index.HasBlock(cost_prefix + "/descriptors"))
    {
        const auto pool = make_vector_view<std::uint64_t>(index, cost_prefix + "/packed");
        const auto descriptors =
            make_vector_view<std::uint64_t>(index, cost_prefix + "/descriptors");
        const auto count = descriptors.back();
        return extractor::SegmentDataView{
            geometry_begin_indices,
            node_list,
            make_vector_view<DatasourceID>(index, forward_sources_name),
            make_vector_view<DatasourceID>(index, reverse_sources_name),
            descriptors,
            extractor::SegmentDataView::SegmentWeightVector{pool, count},
            extractor::SegmentDataView::SegmentDurationVector{pool, count}};
    }

    extractor::SegmentDataView::SegmentWeightVector fwd_weight_list(
        make_vector_view<extractor::SegmentDataView::SegmentWeightVector::block_type>(
            index, name + "/forward_weights/packed"),
        num_entries);

    extractor::SegmentDataView::SegmentWeightVector rev_weight_list(
        make_vector_view<extractor::SegmentDataView::SegmentWeightVector::block_type>(
            index, name + "/reverse_weights/packed"),
        num_entries);

    extractor::SegmentDataView::SegmentDurationVector fwd_duration_list(
        make_vector_view<extractor::SegmentDataView::SegmentDurationVector::block_type>(
            index, name + "/forward_durations/packed"),
        num_entries);

    extractor::SegmentDataView::SegmentDurationVector rev_duration_list(
        make_vector_view<extractor::SegmentDataView::SegmentDurationVector::block_type>(
            index, name + "/reverse_durations/packed"),
        num_entries);

    auto fwd_datasources_list = make_vector_view<DatasourceID>(index, forward_sources_name);

    auto rev_datasources_list = make_vector_view<DatasourceID>(index, reverse_sources_name);

    return extractor::SegmentDataView{geometry_begin_indices,
                                      node_list,
                                      fwd_weight_list,
                                      rev_weight_list,
                                      fwd_duration_list,
                                      rev_duration_list,
                                      fwd_datasources_list,
                                      rev_datasources_list};
}

inline auto make_coordinates_view(const SharedDataIndex &index, const std::string &name)
{ return make_vector_view<util::Coordinate>(index, name); }

inline auto make_osm_ids_view(const SharedDataIndex &index, const std::string &name)
{
    return make_packed_vector_view<extractor::PackedOSMIDsView::value_type,
                                   extractor::PackedOSMIDsView::value_size>(index, name);
}

inline auto make_nbn_data_view(const SharedDataIndex &index, const std::string &name)
{
    return std::make_tuple(make_spatial_coordinate_view(index, name + "/coordinates"),
                           make_osm_ids_view(index, name + "/osm_node_ids"));
}

inline auto make_turn_weight_view(const SharedDataIndex &index, const std::string &name)
{ return make_vector_view<TurnPenalty>(index, name + "/weight"); }

inline auto make_turn_duration_view(const SharedDataIndex &index, const std::string &name)
{ return make_vector_view<TurnPenalty>(index, name + "/duration"); }

inline auto make_search_tree_view(const SharedDataIndex &index, const std::string &name)
{
    using RTreeLeaf = extractor::EdgeBasedNodeSegment;
    using RTreeNode = util::StaticRTree<RTreeLeaf, storage::Ownership::View>::TreeNode;

    const auto search_tree = make_vector_view<RTreeNode>(index, name + "/search_tree");

    const auto rtree_level_starts =
        make_vector_view<std::uint64_t>(index, name + "/search_tree_level_starts");
    util::vector_view<std::uint8_t> max_road_half_widths;
    if (index.HasBlock(name + "/max_road_half_widths"))
        max_road_half_widths =
            make_vector_view<std::uint8_t>(index, name + "/max_road_half_widths");

    const auto coordinates = make_spatial_coordinate_view(index, "/common/nbn_data/coordinates");
    const auto endpoint_name = name + "/spatial_endpoints";
    const auto endpoints = index.HasBlock(endpoint_name + "/headers")
                               ? make_spatial_delta_view(index, endpoint_name)
                               : util::SpatialDeltaView{};

    const char *path = index.template GetBlockPtr<char>(name + "/file_index_path");

    if (!std::filesystem::exists(std::filesystem::path{path}))
    {
        throw util::exception("Could not load " + std::string(path) + "Does the leaf file exist?" +
                              SOURCE_REF);
    }

    return util::StaticRTree<RTreeLeaf, storage::Ownership::View>{
        search_tree, rtree_level_starts, path, coordinates, endpoints, max_road_half_widths};
}

/**
 * @brief The polygons of the meshed open areas: every ring flattened, outer first.
 *
 * Returns the areas, the bounding-box corners the area r-tree indexes, the vertices, and
 * the length of each ring.
 */
inline auto make_open_areas_view(const SharedDataIndex &index, const std::string &name)
{
    return std::make_tuple(make_vector_view<extractor::AreaPolygonSegment>(index, name + "/areas"),
                           make_coordinates_view(index, name + "/bbox_corners"),
                           make_coordinates_view(index, name + "/vertices"),
                           make_vector_view<std::uint32_t>(index, name + "/ring_lengths"));
}

/**
 * @brief The r-tree that finds the open area a coordinate falls into.
 *
 * It indexes the bounding-box corner list that belongs to the areas, not the coordinates
 * the rest of the engine uses -- see extractor::AreaPolygonSegment.
 */
inline auto make_open_area_tree_view(const SharedDataIndex &index, const std::string &name)
{
    using RTreeLeaf = extractor::AreaPolygonSegment;
    using RTreeNode = util::StaticRTree<RTreeLeaf, storage::Ownership::View>::TreeNode;

    const auto search_tree = make_vector_view<RTreeNode>(index, name + "/search_tree");

    const auto rtree_level_starts =
        make_vector_view<std::uint64_t>(index, name + "/search_tree_level_starts");

    const auto coordinates = make_coordinates_view(index, "/common/open_areas/bbox_corners");

    const char *path = index.template GetBlockPtr<char>(name + "/file_index_path");

    if (!std::filesystem::exists(std::filesystem::path{path}))
    {
        throw util::exception("Could not load " + std::string(path) + "Does the leaf file exist?" +
                              SOURCE_REF);
    }

    return util::StaticRTree<RTreeLeaf, storage::Ownership::View>{
        search_tree, rtree_level_starts, path, coordinates};
}

inline auto make_intersection_bearings_view(const SharedDataIndex &index, const std::string &name)
{
    auto bearing_offsets =
        make_vector_view<unsigned>(index, name + "/class_id_to_ranges/block_offsets");
    auto bearing_blocks = make_vector_view<util::RangeTable<16, storage::Ownership::View>::BlockT>(
        index, name + "/class_id_to_ranges/diff_blocks");
    auto bearing_values = make_vector_view<DiscreteBearing>(index, name + "/bearing_values");
    util::RangeTable<16, storage::Ownership::View> bearing_range_table(
        bearing_offsets, bearing_blocks, static_cast<unsigned>(bearing_values.size()));

    if (index.HasBlock(name + "/node_to_class_id16"))
        return extractor::IntersectionBearingsView{
            bearing_values,
            make_vector_view<std::uint16_t>(index, name + "/node_to_class_id16"),
            bearing_range_table};
    auto bearing_class_id = make_vector_view<BearingClassID>(index, name + "/node_to_class_id");
    return extractor::IntersectionBearingsView{
        bearing_values, bearing_class_id, bearing_range_table};
}

inline auto make_entry_classes_view(const SharedDataIndex &index, const std::string &name)
{ return make_vector_view<util::guidance::EntryClass>(index, name); }

inline auto make_contracted_metric_view(const SharedDataIndex &index, const std::string &name)
{
    auto node_list = make_vector_view<contractor::QueryGraphView::NodeArrayEntry>(
        index, name + "/contracted_graph/node_array");
    auto edge_list = make_vector_view<contractor::QueryGraphView::EdgeArrayEntry>(
        index, name + "/contracted_graph/edge_array");

    // Exclusion indices are consecutive, but lexical order puts 10 before 2.
    const auto exclude_path = name + "/exclude/";
    std::size_t exclude_count = 0;
    index.List(exclude_path,
               util::make_function_output_iterator([&](const auto &) { ++exclude_count; }));
    std::vector<util::vector_view<bool>> edge_filter(exclude_count);
    for (std::size_t exclude_index = 0; exclude_index < exclude_count; ++exclude_index)
        edge_filter[exclude_index] = make_vector_view<bool>(
            index, exclude_path + std::to_string(exclude_index) + "/edge_filter");

    return contractor::ContractedMetricView{{node_list, edge_list}, std::move(edge_filter)};
}

inline auto make_partition_view(const SharedDataIndex &index, const std::string &name)
{
    auto level_data_ptr =
        index.template GetBlockPtr<partitioner::MultiLevelPartitionView::LevelData>(name +
                                                                                    "/level_data");
    if (index.HasBlock(name + "/partition_blocks/headers"))
        return partitioner::MultiLevelPartitionView{
            level_data_ptr,
            make_vector_view<CellID>(index, name + "/cell_to_children"),
            make_vector_view<util::BlockDeltaHeader>(index, name + "/partition_blocks/headers"),
            make_vector_view<std::uint64_t>(index, name + "/partition_blocks/words"),
            index.GetBlockPtr<std::uint64_t>(name + "/partition_blocks/count")};
    auto partition = make_vector_view<PartitionID>(index, name + "/partition");
    auto cell_to_children = make_vector_view<CellID>(index, name + "/cell_to_children");

    return partitioner::MultiLevelPartitionView{level_data_ptr, partition, cell_to_children};
}

inline auto make_timestamp_view(const SharedDataIndex &index, const std::string &name)
{ return std::string_view(index.GetBlockPtr<char>(name), index.GetBlockEntries(name)); }

inline auto make_cell_storage_view(const SharedDataIndex &index, const std::string &name)
{
    auto source_boundary = make_vector_view<NodeID>(index, name + "/source_boundary");
    auto destination_boundary = make_vector_view<NodeID>(index, name + "/destination_boundary");
    auto cells = make_vector_view<partitioner::CellStorageView::CellData>(index, name + "/cells");
    auto level_offsets = make_vector_view<std::uint64_t>(index, name + "/level_to_cell_offset");

    return partitioner::CellStorageView{
        source_boundary, destination_boundary, cells, level_offsets};
}

inline auto make_filtered_cell_metric_view(const SharedDataIndex &index,
                                           const std::string &name,
                                           const std::size_t exclude_index)
{
    customizer::CellMetricView cell_metric;

    auto prefix = name + "/exclude/" + std::to_string(exclude_index);
    if (index.HasBlock(prefix + "/cell_value_offsets"))
    {
        auto weights = make_vector_view<EdgeWeight>(index, name + "/shared/weights");
        auto durations = make_vector_view<EdgeDuration>(index, name + "/shared/durations");
        auto distances = make_vector_view<EdgeDistance>(index, name + "/shared/distances");
        auto offsets = make_vector_view<std::uint64_t>(index, prefix + "/cell_value_offsets");
        return customizer::CellMetricView{weights, durations, distances, offsets};
    }
    auto weights_block_id = prefix + "/weights";
    auto durations_block_id = prefix + "/durations";
    auto distances_block_id = prefix + "/distances";

    auto weights = make_vector_view<EdgeWeight>(index, weights_block_id);
    auto durations = make_vector_view<EdgeDuration>(index, durations_block_id);
    auto distances = make_vector_view<EdgeDistance>(index, distances_block_id);

    return customizer::CellMetricView{weights, durations, distances, {}};
}

inline auto make_multi_level_graph_view(const SharedDataIndex &index, const std::string &name)
{
    util::vector_view<customizer::MultiLevelEdgeBasedGraphView::NodeArrayEntry> node_list;
    const bool block_nodes = index.HasBlock(name + "/node_blocks/headers");
    if (!block_nodes)
        node_list = make_vector_view<customizer::MultiLevelEdgeBasedGraphView::NodeArrayEntry>(
            index, name + "/node_array");
    util::vector_view<customizer::MultiLevelEdgeBasedGraphView::EdgeArrayEntry> edge_list;
    const auto packed_name = name + "/edge_array6";
    const bool packed = index.HasBlock(packed_name);
    if (!packed)
        edge_list = make_vector_view<customizer::MultiLevelEdgeBasedGraphView::EdgeArrayEntry>(
            index, name + "/edge_array");
    auto node_to_offset = make_vector_view<customizer::MultiLevelEdgeBasedGraphView::EdgeOffset>(
        index, name + "/node_to_edge_offset");
    auto node_weights = make_vector_view<EdgeWeight>(index, name + "/node_weights");
    auto node_durations = make_vector_view<EdgeDuration>(index, name + "/node_durations");
    auto node_distances = make_vector_view<EdgeDistance>(index, name + "/node_distances");
    auto is_forward_edge = make_vector_view<bool>(index, name + "/is_forward_edge");
    auto is_backward_edge = make_vector_view<bool>(index, name + "/is_backward_edge");

    auto graph = customizer::MultiLevelEdgeBasedGraphView(node_list,
                                                          edge_list,
                                                          node_to_offset,
                                                          node_weights,
                                                          node_durations,
                                                          node_distances,
                                                          is_forward_edge,
                                                          is_backward_edge);
    if (block_nodes)
        graph.bindNodeBlocks(
            make_vector_view<util::BlockDeltaHeader>(index, name + "/node_blocks/headers"),
            make_vector_view<std::uint64_t>(index, name + "/node_blocks/words"),
            index.GetBlockPtr<std::uint64_t>(name + "/node_blocks/count"));
    if (packed)
    {
        const auto bytes = make_vector_view<std::uint8_t>(index, packed_name);
        if (index.GetBlockSize(packed_name) != bytes.size())
            throw util::exception("Packed graph byte count does not match the archive");
        graph.bindPackedEdges(bytes);
    }
    return graph;
}

inline auto make_maneuver_overrides_views(const SharedDataIndex &index, const std::string &name)
{
    auto maneuver_overrides =
        make_vector_view<extractor::StorageManeuverOverride>(index, name + "/overrides");
    auto maneuver_override_node_sequences =
        make_vector_view<NodeID>(index, name + "/node_sequences");

    return std::make_tuple(maneuver_overrides, maneuver_override_node_sequences);
}

inline auto make_filtered_graph_view(const SharedDataIndex &index,
                                     const std::string &name,
                                     const std::size_t exclude_index)
{
    auto exclude_prefix = name + "/exclude/" + std::to_string(exclude_index);
    auto edge_filter = make_vector_view<bool>(index, exclude_prefix + "/edge_filter");
    auto node_list = make_vector_view<contractor::QueryGraphView::NodeArrayEntry>(
        index, name + "/contracted_graph/node_array");
    auto edge_list = make_vector_view<contractor::QueryGraphView::EdgeArrayEntry>(
        index, name + "/contracted_graph/edge_array");

    return util::FilteredGraphView<contractor::QueryGraphView>({node_list, edge_list}, edge_filter);
}
} // namespace osrm::storage

#endif
