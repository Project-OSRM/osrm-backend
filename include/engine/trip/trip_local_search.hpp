#ifndef TRIP_LOCAL_SEARCH_HPP
#define TRIP_LOCAL_SEARCH_HPP

#include "engine/trip/trip_directional_graph.hpp"
#include "engine/trip/trip_farthest_insertion.hpp"
#include "util/typedefs.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace osrm::engine::trip::detail
{

using TripCost = std::int64_t;
inline constexpr auto INVALID_TRIP_COST = std::numeric_limits<TripCost>::max();

// Find the cheapest consistent directions for a full or partial cyclic stop order.
inline std::vector<NodeID> chooseTripStates(const DirectionalTripGraph &graph,
                                            std::span<const NodeID> offsets,
                                            std::span<const NodeID> order)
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
                    const auto edge = graph.duration(from, to);
                    if (costs[from] == INVALID_TRIP_COST || edge == INVALID_EDGE_DURATION)
                        continue;
                    const auto cost = costs[from] + from_alias<TripCost>(edge);
                    if (cost < costs[to])
                    {
                        costs[to] = cost;
                        previous[to] = from;
                    }
                }
            }
        }

        const auto last_group = order.back();
        for (auto last = offsets[last_group]; last < offsets[last_group + 1]; ++last)
        {
            const auto closing = graph.duration(last, start);
            if (costs[last] == INVALID_TRIP_COST || closing == INVALID_EDGE_DURATION ||
                costs[last] + from_alias<TripCost>(closing) >= best_cost)
                continue;

            best_cost = costs[last] + from_alias<TripCost>(closing);
            tour.resize(order.size());
            auto state = last;
            for (auto &choice : std::views::reverse(tour))
            {
                choice = state;
                state = previous[state];
            }
        }
    }
    return tour;
}

inline TripCost roundTripDuration(const DirectionalTripGraph &graph, std::span<const NodeID> tour)
{
    if (tour.empty())
        return INVALID_TRIP_COST;
    TripCost cost = 0;
    auto from = tour.back();
    for (const auto to : tour)
    {
        const auto duration = graph.duration(from, to);
        if (duration == INVALID_EDGE_DURATION)
            return INVALID_TRIP_COST;
        cost += from_alias<TripCost>(duration);
        from = to;
    }
    return cost;
}

// Reverse one segment, then jointly optimize every arrival/departure direction.
// Both moves require a strict improvement, so tied alternatives cannot cycle.
inline void optimizeTripOrderAndDirections(const DirectionalTripGraph &graph,
                                           std::span<const NodeID> offsets,
                                           std::vector<NodeID> &tour)
{
    const auto duration = [&](NodeID from, NodeID to) { return graph.duration(from, to); };
    std::vector<NodeID> order(tour.size());
    std::vector<NodeID> alternative;
    while (true)
    {
        const auto reversed =
            twoOptStep(tour, duration, INVALID_EDGE_DURATION, TwoOptStrategy::BestImprovement);
        std::ranges::transform(
            tour, order.begin(), [&](NodeID state) { return graph.groupOf(state); });
        auto flipped = chooseTripStates(graph, offsets, order);
        const auto cost = roundTripDuration(graph, tour);
        if (roundTripDuration(graph, flipped) < cost)
        {
            // An early flip can preclude a better reversal. Keep the fixed-direction
            // result at the first divergence and resume from it if it wins.
            if (reversed && alternative.empty())
                alternative = TwoOptTrip(
                    tour, duration, INVALID_EDGE_DURATION, TwoOptStrategy::BestImprovement);
            tour = std::move(flipped);
        }
        else if (!reversed)
        {
            if (roundTripDuration(graph, alternative) >= cost)
                return;
            tour.swap(alternative);
        }
    }
}

// Rebuild the interior in reverse visit order. After each insertion, any stop
// can change direction, including the endpoints.
inline std::vector<NodeID> reinsertTripStops(const DirectionalTripGraph &graph,
                                             std::span<const NodeID> offsets,
                                             std::span<const NodeID> tour,
                                             bool roundtrip)
{
    // Open paths have the virtual break immediately before the first stop.
    const std::size_t first_gap = roundtrip ? 1 : 2;
    if (tour.size() <= first_gap + 1)
        return {};
    std::vector<NodeID> partial;
    partial.reserve(tour.size());
    for (const auto state : tour.first(first_gap))
        partial.push_back(graph.groupOf(state));
    partial.push_back(graph.groupOf(tour.back()));
    auto candidate = chooseTripStates(graph, offsets, partial);
    for (auto next = tour.size() - 1; next > first_gap;)
    {
        if (candidate.empty())
            return {};
        const auto group = graph.groupOf(tour[--next]);
        auto best_delta = INVALID_TRIP_COST;
        std::size_t position = 0;
        for (auto i = first_gap; i < candidate.size(); ++i)
        {
            const auto from = candidate[i - 1];
            const auto to = candidate[i];
            const auto direct = graph.duration(from, to);
            for (auto state = offsets[group]; state < offsets[group + 1]; ++state)
            {
                const auto before = graph.duration(from, state);
                const auto after = graph.duration(state, to);
                if (before == INVALID_EDGE_DURATION || after == INVALID_EDGE_DURATION)
                    continue;
                const auto delta = from_alias<TripCost>(before) + from_alias<TripCost>(after) -
                                   from_alias<TripCost>(direct);
                if (delta < best_delta)
                {
                    best_delta = delta;
                    position = i;
                }
            }
        }
        if (position == 0)
            return {};
        partial.insert(partial.begin() + position, group);
        candidate = chooseTripStates(graph, offsets, partial);
    }
    return candidate;
}

inline void improveDecodedTrip(const DirectionalTripGraph &graph,
                               std::span<const NodeID> offsets,
                               std::vector<NodeID> &tour,
                               bool roundtrip)
{
    optimizeTripOrderAndDirections(graph, offsets, tour);
    auto candidate = reinsertTripStops(graph, offsets, tour, roundtrip);
    if (candidate.empty())
        return;

    optimizeTripOrderAndDirections(graph, offsets, candidate);
    if (roundTripDuration(graph, candidate) < roundTripDuration(graph, tour))
        tour = std::move(candidate);
}

} // namespace osrm::engine::trip::detail

#endif // TRIP_LOCAL_SEARCH_HPP
