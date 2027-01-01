#ifndef OSRM_EXTRACTOR_NODE_DATA_CONTAINER_HPP
#define OSRM_EXTRACTOR_NODE_DATA_CONTAINER_HPP

#include "extractor/class_data.hpp"
#include "extractor/edge_based_node.hpp"
#include "extractor/intersection/constants.hpp"
#include "extractor/node_based_edge.hpp"
#include "extractor/travel_mode.hpp"

#include "storage/shared_memory_ownership.hpp"
#include "storage/tar_fwd.hpp"

#include "util/permutation.hpp"
#include "util/typedefs.hpp"
#include "util/vector_view.hpp"

#include <algorithm>
#include <cstdint>

namespace osrm::extractor
{

class Extractor;
class EdgeBasedGraphFactory;

namespace detail
{
template <storage::Ownership Ownership> class EdgeBasedNodeDataContainerImpl;
} // namespace detail

namespace serialization
{
template <storage::Ownership Ownership>
void read(storage::tar::FileReader &reader,
          const std::string &name,
          detail::EdgeBasedNodeDataContainerImpl<Ownership> &ebn_data);

template <storage::Ownership Ownership>
void write(storage::tar::FileWriter &writer,
           const std::string &name,
           const detail::EdgeBasedNodeDataContainerImpl<Ownership> &ebn_data);
} // namespace serialization

namespace detail
{
template <storage::Ownership Ownership> class EdgeBasedNodeDataContainerImpl
{
    template <typename T> using Vector = util::ViewOrVector<T, Ownership>;
    using TravelMode = extractor::TravelMode;

    // to fill in data on edgeBasedNodes
    friend class osrm::extractor::Extractor;
    friend class osrm::extractor::EdgeBasedGraphFactory;

  public:
    EdgeBasedNodeDataContainerImpl() = default;

    EdgeBasedNodeDataContainerImpl(const NodeID number_of_edge_based_nodes,
                                   const AnnotationID number_of_annotations)
        : nodes(number_of_edge_based_nodes), annotation_data(number_of_annotations)
    {
    }

    EdgeBasedNodeDataContainerImpl(Vector<EdgeBasedNode> nodes,
                                   Vector<NodeBasedEdgeAnnotation> annotation_data,
                                   Vector<std::uint16_t> annotation_road_widths = {})
        : nodes(std::move(nodes)), annotation_data(std::move(annotation_data)),
          annotation_road_widths(std::move(annotation_road_widths))
    {
    }

    EdgeBasedNodeDataContainerImpl(Vector<std::uint64_t> packed,
                                   Vector<NodeBasedEdgeAnnotation> annotations,
                                   Vector<std::uint16_t> road_widths = {})
        requires(Ownership == storage::Ownership::View)
        : annotation_data(std::move(annotations)), annotation_road_widths(std::move(road_widths)),
          packed_nodes(std::move(packed))
    {
    }

    GeometryID GetGeometryID(const NodeID node_id) const { return GetNode(node_id).geometry_id; }

    ComponentID GetComponentID(const NodeID node_id) const { return GetNode(node_id).component_id; }

    TravelMode GetTravelMode(const NodeID node_id) const
    { return annotation_data[GetNode(node_id).annotation_id].travel_mode; }

    bool IsLeftHandDriving(const NodeID node_id) const
    { return annotation_data[GetNode(node_id).annotation_id].is_left_hand_driving; }

    bool IsSegregated(const NodeID node_id) const { return GetNode(node_id).segregated; }

    StringViewID GetNameID(const NodeID node_id) const
    { return annotation_data[GetNode(node_id).annotation_id].string_view_id; }

    ClassData GetClassData(const NodeID node_id) const
    { return annotation_data[GetNode(node_id).annotation_id].classes; }

    double GetRoadWidth(const NodeID node_id) const
    {
        if (annotation_road_widths.empty())
            return 0.;
        return annotation_road_widths[GetNode(node_id).annotation_id] / 100.;
    }

    double ComputeMaxRoadHalfWidth() const
    {
        if (annotation_road_widths.empty())
            return 0.;
        std::uint16_t max_width = 0;
        for (const auto width : annotation_road_widths)
        {
            max_width = std::max(max_width, width);
        }
        return 0.5 * std::min<double>(max_width / 100., intersection::MAX_ROAD_SURFACE_WIDTH);
    }

    friend void serialization::read<Ownership>(storage::tar::FileReader &reader,
                                               const std::string &name,
                                               EdgeBasedNodeDataContainerImpl &ebn_data_container);
    friend void
    serialization::write<Ownership>(storage::tar::FileWriter &writer,
                                    const std::string &name,
                                    const EdgeBasedNodeDataContainerImpl &ebn_data_container);

    void Renumber(const std::vector<std::uint32_t> &permutation)
        requires(Ownership == storage::Ownership::Container)
    { util::inplacePermutation(nodes.begin(), nodes.end(), permutation); }

    NodeID NumberOfNodes() const
    { return packed_nodes.empty() ? nodes.size() : packed_nodes.size(); }

    // the number of annotations differs from the number of nodes, since annotations can be shared
    // between a large set of nodes
    AnnotationID NumberOfAnnotations() const { return annotation_data.size(); }

    EdgeBasedNode GetNode(const NodeID node_id) const
    {
        if (packed_nodes.empty())
            return nodes[node_id];
        const auto word = packed_nodes[node_id];
        EdgeBasedNode node;
        node.geometry_id = {unsigned(word & 0xffffff), bool((word >> 24) & 1)};
        node.component_id = {unsigned((word >> 25) & 0x1ffff), bool((word >> 42) & 1)};
        node.annotation_id = (word >> 43) & 0xfffff;
        node.segregated = word >> 63;
        return node;
    }

    NodeBasedEdgeAnnotation const &GetAnnotation(const AnnotationID annotation) const
    { return annotation_data[annotation]; }

  private:
    Vector<EdgeBasedNode> nodes;
    Vector<NodeBasedEdgeAnnotation> annotation_data;
    Vector<std::uint16_t> annotation_road_widths;
    Vector<std::uint64_t> packed_nodes;
};
} // namespace detail

using EdgeBasedNodeDataExternalContainer =
    detail::EdgeBasedNodeDataContainerImpl<storage::Ownership::External>;
using EdgeBasedNodeDataContainer =
    detail::EdgeBasedNodeDataContainerImpl<storage::Ownership::Container>;
using EdgeBasedNodeDataView = detail::EdgeBasedNodeDataContainerImpl<storage::Ownership::View>;
} // namespace osrm::extractor

#endif
