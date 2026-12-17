#ifndef TRIP_DIRECTIONAL_GRAPH_HPP
#define TRIP_DIRECTIONAL_GRAPH_HPP

#include "util/tarjan_scc.hpp"
#include "util/typedefs.hpp"

#include <algorithm>
#include <ranges>
#include <span>
#include <vector>

namespace osrm::engine::trip
{

namespace detail
{
class DirectionalTripGraph
{
  public:
    DirectionalTripGraph(std::span<const EdgeDuration> durations,
                         std::span<const NodeID> offsets,
                         NodeID fixed_start,
                         NodeID fixed_end,
                         bool roundtrip)
        : m_durations(durations), m_road_states(offsets.back()),
          m_stop_count(static_cast<NodeID>(offsets.size() - 1)), m_fixed_start(fixed_start),
          m_fixed_end(fixed_end), m_break_node(roundtrip ? SPECIAL_NODEID : m_road_states),
          m_group_of(static_cast<std::size_t>(m_road_states) + !roundtrip)
    {
        BOOST_ASSERT(m_durations.size() == static_cast<std::size_t>(m_road_states) * m_road_states);
        for (NodeID group = 0; group < m_stop_count; ++group)
            std::fill(m_group_of.begin() + offsets[group],
                      m_group_of.begin() + offsets[group + 1],
                      group);
        if (!roundtrip)
            m_group_of[m_break_node] = m_stop_count;
    }

    NodeID groupOf(NodeID state) const { return m_group_of[state]; }

    EdgeDuration duration(NodeID from, NodeID to) const
    {
        const auto source = groupOf(from);
        const auto target = groupOf(to);
        if (source == target)
            return INVALID_EDGE_DURATION;

        if (m_break_node != SPECIAL_NODEID)
        {
            if (from == m_break_node)
                return m_fixed_start == SPECIAL_NODEID || target == m_fixed_start
                           ? EdgeDuration{0}
                           : INVALID_EDGE_DURATION;
            if (to == m_break_node)
                return m_fixed_end == SPECIAL_NODEID || source == m_fixed_end
                           ? EdgeDuration{0}
                           : INVALID_EDGE_DURATION;
            if (target == m_fixed_start || source == m_fixed_end)
                return INVALID_EDGE_DURATION;
        }
        else if (m_fixed_start != SPECIAL_NODEID && m_fixed_end != SPECIAL_NODEID &&
                 ((source == m_fixed_end) != (target == m_fixed_start)))
        {
            return INVALID_EDGE_DURATION;
        }

        return m_durations[static_cast<std::size_t>(from) * m_road_states + to];
    }

    NodeID GetNumberOfNodes() const { return static_cast<NodeID>(m_group_of.size()); }

    auto GetAdjacentEdgeRange(NodeID from) const
    {
        return std::views::iota(NodeID{0}, GetNumberOfNodes()) |
               std::views::filter([this, from](NodeID to)
                                  { return duration(from, to) != INVALID_EDGE_DURATION; });
    }

    static NodeID GetTarget(NodeID edge) { return edge; }

    std::vector<NodeID> blockedStops() const
    {
        util::TarjanSCC components(*this);
        components.Run(logDEBUG);

        std::vector<bool> eligible(components.GetNumberOfComponents(), false);
        if (m_break_node != SPECIAL_NODEID)
        {
            const auto component = components.GetComponentID(m_break_node);
            // Without a path connecting the endpoints there is no stop-specific witness.
            if (components.GetComponentSize(component) == 1)
                return {};
            eligible[component] = true;
        }
        else
        {
            const auto anchor = m_fixed_start != SPECIAL_NODEID ? m_fixed_start : m_fixed_end;
            if (anchor != SPECIAL_NODEID)
                for (NodeID state = 0; state < m_road_states; ++state)
                {
                    const auto component = components.GetComponentID(state);
                    if (groupOf(state) == anchor && components.GetComponentSize(component) > 1)
                        eligible[component] = true;
                }

            // Without an anchor on a cycle, only report stops that have no multi-stop cycle.
            if (std::ranges::none_of(eligible, [](bool value) { return value; }))
                for (NodeID state = 0; state < m_road_states; ++state)
                {
                    const auto component = components.GetComponentID(state);
                    eligible[component] = components.GetComponentSize(component) > 1;
                }
        }

        std::vector<bool> reachable(m_stop_count, false);
        for (NodeID state = 0; state < m_road_states; ++state)
            if (eligible[components.GetComponentID(state)])
                reachable[groupOf(state)] = true;

        std::vector<NodeID> blocked;
        for (NodeID stop = 0; stop < m_stop_count; ++stop)
            if (!reachable[stop])
                blocked.push_back(stop);
        return blocked;
    }

  private:
    std::span<const EdgeDuration> m_durations;
    NodeID m_road_states;
    NodeID m_stop_count;
    NodeID m_fixed_start;
    NodeID m_fixed_end;
    NodeID m_break_node;
    std::vector<NodeID> m_group_of;
};
} // namespace detail

inline std::vector<NodeID> findCompleteRoundTripStates(std::span<const EdgeDuration> durations,
                                                       std::span<const NodeID> offsets)
{
    const detail::DirectionalTripGraph graph(
        durations, offsets, SPECIAL_NODEID, SPECIAL_NODEID, true);
    util::TarjanSCC components(graph);
    components.Run(logDEBUG);

    const auto stop_count = offsets.size() - 1;
    std::vector<NodeID> last_stop(components.GetNumberOfComponents(), SPECIAL_NODEID);
    std::vector<std::size_t> stops_covered(components.GetNumberOfComponents(), 0);
    for (NodeID state = 0; state < graph.GetNumberOfNodes(); ++state)
    {
        const auto component = components.GetComponentID(state);
        const auto stop = graph.groupOf(state);
        if (last_stop[component] != stop)
        {
            last_stop[component] = stop;
            ++stops_covered[component];
        }
    }

    for (std::size_t component = 0; component < stops_covered.size(); ++component)
    {
        if (stops_covered[component] != stop_count)
            continue;

        std::vector<NodeID> selected;
        selected.reserve(stop_count);
        for (NodeID state = 0; state < graph.GetNumberOfNodes(); ++state)
            if (graph.groupOf(state) == selected.size() &&
                components.GetComponentID(state) == component)
                selected.push_back(state);
        BOOST_ASSERT(selected.size() == stop_count);

        // An SCC only guarantees paths between states. Insertion needs a finite
        // matrix entry for every ordered pair it might use as a leg.
        const auto complete = std::ranges::all_of(
            selected,
            [&](NodeID from)
            {
                return std::ranges::all_of(
                    selected,
                    [&](NodeID to)
                    { return from == to || graph.duration(from, to) != INVALID_EDGE_DURATION; });
            });
        if (complete)
            return selected;
    }
    return {};
}

inline std::vector<NodeID> findBlockedTripStops(std::span<const EdgeDuration> durations,
                                                std::span<const NodeID> offsets,
                                                NodeID fixed_start,
                                                NodeID fixed_end,
                                                bool roundtrip)
{
    return detail::DirectionalTripGraph(durations, offsets, fixed_start, fixed_end, roundtrip)
        .blockedStops();
}

} // namespace osrm::engine::trip

#endif // TRIP_DIRECTIONAL_GRAPH_HPP
