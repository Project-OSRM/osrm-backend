#ifndef OSRM_GUIDANCE_ANNOTATE_SIGNS_HPP
#define OSRM_GUIDANCE_ANNOTATE_SIGNS_HPP

#include "extractor/compressed_edge_container.hpp"
#include "extractor/destination_sign_relation.hpp"
#include "extractor/string_table.hpp"
#include "guidance/intersection.hpp"
#include "guidance/turn_sign.hpp"

#include <boost/algorithm/string/predicate.hpp>

#include <algorithm>
#include <string_view>
#include <vector>

namespace osrm::guidance
{

// A list, indirect destination or an unstructured display string cannot prove
// that one particular sign distinguishes two roads.
inline std::string_view singleDestination(const extractor::DestinationSign &sign)
{
    if (!sign.names_to.empty() || !sign.refs_to.empty() || sign.names.empty() == sign.refs.empty())
        return {};
    const auto label = sign.names.empty() ? sign.refs : sign.names;
    if (label.find_first_of(";|") != std::string_view::npos ||
        label.find_first_of("\t\r\n") != std::string_view::npos || label.starts_with(' ') ||
        label.ends_with(' ') || label.find("  ") != std::string_view::npos || label != sign.display)
        return {};
    return label;
}

inline void annotateSigns(const util::NodeBasedDynamicGraph &graph,
                          const extractor::EdgeBasedNodeDataContainer &nodes,
                          const extractor::CompressedEdgeContainer &geometry,
                          const extractor::StringTable &strings,
                          const std::vector<extractor::DestinationSignTurn> *relations,
                          NodeID via,
                          const extractor::intersection::IntersectionEdge &incoming,
                          const Intersection &intersection,
                          std::vector<TurnSign> &result)
{
    if (!relations &&
        std::none_of(intersection.begin(),
                     intersection.end(),
                     [](const auto &road) { return road.instruction.type == TurnType::Fork; }))
        return;

    const auto in_geometry = graph.GetEdgeData(incoming.edge).geometry_id;
    NodeID from = SPECIAL_NODEID;
    if (relations)
    {
        const auto path = geometry.getGeometryNodes(incoming.edge, in_geometry, via);
        if (path.size() > 1)
            from = path[path.size() - 2];
        else
            from = incoming.node;
    }

    struct Branch
    {
        const ConnectedRoad &Road;
        StringViewID Destination;
        bool Override;
        std::string_view Label;
    };
    std::vector<Branch> branches;
    for (std::size_t i = 1; i < intersection.size(); ++i)
    {
        const auto &road = intersection[i];
        if (!road.entry_allowed)
            continue;
        const auto &edge = graph.GetEdgeData(road.eid);
        auto destination = nodes.GetAnnotation(edge.annotation_data).string_view_id;
        bool has_override = false;
        bool conflict = false;
        if (relations)
        {
            const auto path =
                geometry.getGeometryNodes(road.eid, edge.geometry_id, graph.GetTarget(road.eid));
            if (!path.empty())
                for (const auto &sign : *relations)
                {
                    if (sign.To != path.front() ||
                        (sign.From != SPECIAL_NODEID && sign.From != from))
                        continue;
                    if (has_override && destination != sign.Destination)
                    {
                        conflict = true;
                        break;
                    }
                    destination = sign.Destination;
                    has_override = true;
                }
        }
        const auto label = conflict
                               ? std::string_view{}
                               : singleDestination(strings.GetDestinationSignForID(destination));
        branches.push_back({road, destination, has_override && !conflict, label});
    }
    for (const auto &branch : branches)
    {
        const bool unique = branch.Road.instruction.type == TurnType::Fork &&
                            !branch.Label.empty() && branches.size() > 1 &&
                            std::all_of(branches.begin(),
                                        branches.end(),
                                        [&](const auto &other)
                                        {
                                            return &branch == &other ||
                                                   (!other.Label.empty() &&
                                                    !boost::iequals(branch.Label, other.Label));
                                        });
        if (unique || branch.Override)
        {
            const auto out_geometry = graph.GetEdgeData(branch.Road.eid).geometry_id;
            result.push_back({TurnSign::directedID(in_geometry),
                              TurnSign::directedID(out_geometry),
                              branch.Destination,
                              unique});
        }
    }
}

} // namespace osrm::guidance

#endif
