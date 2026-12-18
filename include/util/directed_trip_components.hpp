#ifndef OSRM_UTIL_DIRECTED_TRIP_COMPONENTS_HPP
#define OSRM_UTIL_DIRECTED_TRIP_COMPONENTS_HPP

#include "extractor/edge_based_edge.hpp"
#include "util/tarjan_scc.hpp"
#include "util/typedefs.hpp"

#include <algorithm>
#include <numeric>
#include <ranges>
#include <span>
#include <vector>

namespace osrm::util
{

inline std::vector<std::vector<NodeID>>
computeDirectedTripComponents(NodeID node_count,
                              std::span<const extractor::EdgeBasedEdge> edges,
                              const std::vector<std::vector<bool>> &filters)
{
    if (node_count == 0)
        return {};

    const auto visit_edges = [&](auto visit)
    {
        for (const auto &edge : edges)
        {
            if (edge.data.weight == INVALID_EDGE_WEIGHT)
                continue;
            if (edge.data.forward)
                visit(edge.source, edge.target);
            if (edge.data.backward)
                visit(edge.target, edge.source);
        }
    };

    std::vector<std::size_t> offsets(static_cast<std::size_t>(node_count) + 1);
    visit_edges([&](NodeID from, NodeID) { ++offsets[static_cast<std::size_t>(from) + 1]; });
    std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
    std::vector<NodeID> targets(offsets.back());
    {
        auto cursor = offsets;
        visit_edges([&](NodeID from, NodeID to) { targets[cursor[from]++] = to; });
    }

    struct FilteredGraph
    {
        std::span<const std::size_t> offsets;
        std::span<const NodeID> targets;
        const std::vector<bool> &allowed;

        NodeID GetNumberOfNodes() const { return static_cast<NodeID>(offsets.size() - 1); }
        auto GetAdjacentEdgeRange(NodeID from) const
        {
            const auto begin = offsets[from];
            const auto end = allowed[from] ? offsets[static_cast<std::size_t>(from) + 1] : begin;
            return targets.subspan(begin, end - begin) |
                   std::views::filter([this](NodeID to) { return allowed[to]; });
        }
        static NodeID GetTarget(NodeID edge) { return edge; }
    };

    std::vector<std::vector<NodeID>> labels;
    labels.reserve(filters.size());
    for (const auto &allowed : filters)
    {
        BOOST_ASSERT(allowed.size() == node_count);
        const FilteredGraph graph{offsets, targets, allowed};
        TarjanSCC components(graph);
        components.Run(logDEBUG);
        // Keep Tarjan's reverse topological order for the trip feasibility checks.
        auto &mask_labels = labels.emplace_back(node_count, SPECIAL_NODEID);
        for (NodeID node = 0; node < node_count; ++node)
        {
            const auto component = components.GetComponentID(node);
            // A singleton cannot carry a round trip along the segment unless it has a self-loop.
            auto adjacent = graph.GetAdjacentEdgeRange(node);
            if (components.GetComponentSize(component) > 1 ||
                std::ranges::find(adjacent, node) != adjacent.end())
                mask_labels[node] = component;
        }
    }
    return labels;
}

} // namespace osrm::util

#endif // OSRM_UTIL_DIRECTED_TRIP_COMPONENTS_HPP
