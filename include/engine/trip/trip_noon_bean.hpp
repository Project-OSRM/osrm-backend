#ifndef TRIP_NOON_BEAN_HPP
#define TRIP_NOON_BEAN_HPP

#include "engine/trip/trip_directional_graph.hpp"
#include "engine/trip/trip_dynamic_programming.hpp"
#include "engine/trip/trip_farthest_insertion.hpp"
#include "util/dist_table_wrapper.hpp"
#include "util/typedefs.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace osrm::engine::trip
{

inline constexpr std::size_t DP_MAX_FEASIBLE = 15;

namespace detail
{
using TripCost = std::int64_t;
inline constexpr auto INVALID_TRIP_COST = std::numeric_limits<TripCost>::max();

// Choose an entry state in each group for a fixed cyclic order. This gives
// 2-opt a feasible seed on the sparse transformed graph whenever the order
// found by farthest insertion admits consistent directions.
inline std::vector<NodeID> chooseTripStates(const std::vector<NodeID> &order,
                                            const std::vector<NodeID> &offsets,
                                            const std::vector<NodeID> &predecessors,
                                            const util::DistTableWrapper<TripCost> &transformed)
{
    std::vector<NodeID> tour;
    auto best_cost = INVALID_TRIP_COST;
    for (auto start = offsets[order.front()]; start < offsets[order.front() + 1]; ++start)
    {
        std::vector<TripCost> costs(offsets.back(), INVALID_TRIP_COST);
        std::vector<NodeID> previous(offsets.back(), SPECIAL_NODEID);
        costs[start] = 0;
        for (std::size_t index = 1; index < order.size(); ++index)
        {
            const auto group = order[index];
            const auto preceding_group = order[index - 1];
            for (auto to = offsets[group]; to < offsets[group + 1]; ++to)
            {
                for (auto from = offsets[preceding_group]; from < offsets[preceding_group + 1];
                     ++from)
                {
                    const auto edge = transformed(predecessors[from], to);
                    if (costs[from] == INVALID_TRIP_COST || edge == INVALID_TRIP_COST)
                        continue;
                    if (costs[from] + edge < costs[to])
                    {
                        costs[to] = costs[from] + edge;
                        previous[to] = from;
                    }
                }
            }
        }

        const auto last_group = order.back();
        for (auto last = offsets[last_group]; last < offsets[last_group + 1]; ++last)
        {
            const auto closing = transformed(predecessors[last], start);
            if (costs[last] == INVALID_TRIP_COST || closing == INVALID_TRIP_COST ||
                costs[last] + closing >= best_cost)
                continue;

            best_cost = costs[last] + closing;
            tour.resize(offsets.back());
            auto pos = tour.rbegin();
            auto state = last;
            for (auto group : std::ranges::reverse_view(order))
            {
                auto node = predecessors[state];
                for (auto count = offsets[group + 1] - offsets[group]; count > 0; --count)
                {
                    *pos++ = node;
                    node = predecessors[node];
                }
                state = previous[state];
            }
        }
    }
    return tour;
}

inline void setRoundTripEndpoints(std::vector<NodeID> &order, NodeID first, NodeID last)
{
    std::rotate(order.begin(), std::ranges::find(order, first), order.end());
    if (last != SPECIAL_NODEID)
    {
        // These endpoints have to be adjacent across the round trip's closing leg.
        const auto end = std::ranges::find(order, last);
        std::rotate(end, std::next(end), order.end());
    }
}

inline std::vector<NodeID> makeRoundTripSeed(std::span<const EdgeDuration> durations,
                                             std::span<const NodeID> offsets,
                                             NodeID fixed_start,
                                             NodeID fixed_end)
{
    auto states = findCompleteRoundTripStates(durations, offsets);
    if (states.empty())
        return states;

    // Every selected pair has been verified, so input order already forms a cycle.
    // Putting the requested endpoints at the start and end preserves feasibility.
    const auto first =
        fixed_start != SPECIAL_NODEID ? fixed_start : (fixed_end != SPECIAL_NODEID ? fixed_end : 0);
    const auto last = fixed_start != SPECIAL_NODEID && fixed_end != SPECIAL_NODEID
                          ? states[fixed_end]
                          : SPECIAL_NODEID;
    setRoundTripEndpoints(states, states[first], last);
    return states;
}

inline TripCost roundTripDuration(const DirectionalTripGraph &graph, std::span<const NodeID> tour)
{
    TripCost cost = 0;
    auto from = tour.back();
    for (const auto to : tour)
    {
        const auto duration = graph.duration(from, to);
        BOOST_ASSERT(duration != INVALID_EDGE_DURATION);
        cost += from_alias<TripCost>(duration);
        from = to;
    }
    return cost;
}
} // namespace detail

// Each range [offsets[i], offsets[i+1]) contains the directed states for stop i.
// The result contains one state per stop, in travel order.
inline std::vector<NodeID> noonBeanTrip(std::span<const EdgeDuration> durations,
                                        std::vector<NodeID> offsets,
                                        const NodeID fixed_start,
                                        const NodeID fixed_end,
                                        const bool roundtrip)
{
    using detail::INVALID_TRIP_COST;
    using detail::TripCost;
    const detail::DirectionalTripGraph graph(durations, offsets, fixed_start, fixed_end, roundtrip);
    const auto road_states = offsets.back();
    const auto break_node = roundtrip ? SPECIAL_NODEID : road_states;
    if (!roundtrip)
        offsets.push_back(road_states + 1);

    const auto groups = static_cast<NodeID>(offsets.size() - 1);
    const auto nodes = offsets.back();

    std::vector<NodeID> predecessors(nodes);
    for (NodeID group = 0; group < groups; ++group)
    {
        for (auto state = offsets[group]; state < offsets[group + 1]; ++state)
            predecessors[state] = state == offsets[group] ? offsets[group + 1] - 1 : state - 1;
    }

    TripCost max_duration = 0;
    for (const auto duration : durations)
    {
        if (duration != INVALID_EDGE_DURATION)
            max_duration = std::max(max_duration, from_alias<TripCost>(duration));
    }

    // One extra inter-group edge must cost more than any valid tour's travel time.
    // Leave room for summing the penalized edges, including the heuristic's fallback.
    if (max_duration >= (INVALID_TRIP_COST / nodes / (groups + TripCost{1}) - 1) / 4)
        return {};
    const auto penalty = groups * max_duration + 1;
    const auto forbidden = 2 * penalty + max_duration + 1;

    auto scc_seed = roundtrip && nodes > DP_MAX_FEASIBLE
                        ? detail::makeRoundTripSeed(durations, offsets, fixed_start, fixed_end)
                        : std::vector<NodeID>{};

    util::DistTableWrapper<TripCost> transformed(
        std::vector<TripCost>(static_cast<std::size_t>(nodes) * nodes, INVALID_TRIP_COST), nodes);
    util::DistTableWrapper<TripCost> projected(
        std::vector<TripCost>(static_cast<std::size_t>(groups) * groups, penalty), groups);
    for (NodeID from = 0; from < nodes; ++from)
    {
        for (NodeID to = 0; to < nodes; ++to)
        {
            const auto source_group = graph.groupOf(from);
            const auto target_group = graph.groupOf(to);
            if (source_group == target_group)
            {
                // Add a zero-cost cycle within each group.
                if (predecessors[to] == from)
                    transformed.SetValue(from, to, 0);
                continue;
            }

            const auto duration = graph.duration(from, to);
            if (duration == INVALID_EDGE_DURATION)
                continue;
            const auto cost = from_alias<TripCost>(duration);
            // Shift outgoing edges to the predecessor of the chosen entry state.
            transformed.SetValue(predecessors[from], to, cost + penalty);
            projected.SetValue(
                source_group, target_group, std::min(projected(source_group, target_group), cost));
        }
    }
    for (NodeID group = 0; group < groups; ++group)
        projected.SetValue(group, group, 0);

    const auto decode = [&](const std::vector<NodeID> &tour) -> std::vector<NodeID>
    {
        std::vector<bool> visited(groups, false);
        std::vector<NodeID> choices;
        choices.reserve(groups);
        for (std::size_t index = 0; index < tour.size(); ++index)
        {
            const auto from = tour[index];
            const auto to = tour[(index + 1) % tour.size()];
            const auto group = graph.groupOf(to);
            if (transformed(from, to) == INVALID_TRIP_COST)
                return {};
            if (graph.groupOf(from) != group)
            {
                if (visited[group])
                    return {};
                visited[group] = true;
                choices.push_back(to);
            }
        }
        if (choices.size() != groups)
            return {};

        if (!roundtrip)
        {
            const auto split = std::ranges::find(choices, break_node);
            std::rotate(choices.begin(), std::next(split), choices.end());
            choices.pop_back();
        }
        else
        {
            const auto first_group = fixed_start != SPECIAL_NODEID
                                         ? fixed_start
                                         : (fixed_end != SPECIAL_NODEID ? fixed_end : 0);
            const auto first = std::ranges::find_if(
                choices, [&](auto node) { return graph.groupOf(node) == first_group; });
            std::rotate(choices.begin(), first, choices.end());
        }
        return choices;
    };

    if (nodes <= DP_MAX_FEASIBLE)
        return decode(DynamicProgrammingTrip(nodes, transformed, INVALID_TRIP_COST));

    auto order = TwoOptTrip(
        FarthestInsertionTrip(groups, projected, INVALID_TRIP_COST), projected, INVALID_TRIP_COST);
    if (!scc_seed.empty() && fixed_start != SPECIAL_NODEID && fixed_end != SPECIAL_NODEID)
        detail::setRoundTripEndpoints(order, fixed_start, fixed_end);
    const auto smallest_group = std::ranges::min_element(
        order,
        [&](auto first, auto second)
        { return offsets[first + 1] - offsets[first] < offsets[second + 1] - offsets[second]; });
    std::rotate(order.begin(), smallest_group, order.end());
    auto seed = detail::chooseTripStates(order, offsets, predecessors, transformed);
    if (!seed.empty())
    {
        auto choices = decode(TwoOptTrip(std::move(seed), transformed, INVALID_TRIP_COST));
        if (scc_seed.empty() ||
            (!choices.empty() && detail::roundTripDuration(graph, choices) <=
                                     detail::roundTripDuration(graph, scc_seed)))
            return choices;
    }
    if (!scc_seed.empty())
        return scc_seed;

    // The projected order can be incompatible with directional reachability.
    // Give insertion a chance on the full transform, then validate every edge.
    auto complete = transformed;
    std::replace(complete.begin(), complete.end(), INVALID_TRIP_COST, forbidden);
    return decode(TwoOptTrip(
        FarthestInsertionTrip(nodes, complete, INVALID_TRIP_COST), complete, INVALID_TRIP_COST));
}

} // namespace osrm::engine::trip

#endif // TRIP_NOON_BEAN_HPP
