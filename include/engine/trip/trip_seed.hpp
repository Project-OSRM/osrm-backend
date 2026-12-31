#ifndef OSRM_ENGINE_TRIP_SEED_HPP
#define OSRM_ENGINE_TRIP_SEED_HPP

#include "engine/datafacade/datafacade_base.hpp"
#include "engine/phantom_node.hpp"
#include "util/typedefs.hpp"

#include <boost/assert.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace osrm::engine::trip
{

namespace detail
{
struct DirectedTripState
{
    NodeID Node;
    bool CanDepart;
    bool CanArrive;
};

inline DirectedTripState getDirectedTripState(const PhantomNode &phantom)
{
    // Trip states are split into one direction each.
    const auto departure = phantom.IsValidForwardSource();
    const auto arrival = phantom.IsValidForwardTarget();
    if (departure || arrival)
        return {phantom.forward_segment_id.id, departure, arrival};
    return {phantom.reverse_segment_id.id,
            phantom.IsValidReverseSource(),
            phantom.IsValidReverseTarget()};
}

inline void setRoundTripEndpoints(std::vector<NodeID> &order, NodeID first, NodeID last)
{
    const auto start = std::ranges::find(order, first);
    BOOST_ASSERT(start != order.end());
    std::rotate(order.begin(), start, order.end());
    if (last != SPECIAL_NODEID)
    {
        const auto end = std::ranges::find(order, last);
        BOOST_ASSERT(end != order.end());
        std::rotate(end, std::next(end), order.end());
    }
}

struct TripSeedState
{
    std::array<std::uint32_t, 5> location_key;
    NodeID stop;
    NodeID state;
};

inline void groupTripSeedStates(std::vector<TripSeedState> &states)
{
    // A stable radix sort keeps the states for each key in original stop order.
    // The fixed number of bytes makes the work linear in the number of states.
    std::vector<TripSeedState> buffer(states.size());
    for (std::size_t field = 5; field-- > 0;)
        for (unsigned shift = 0; shift < 32; shift += 8)
        {
            std::array<std::size_t, 256> offsets{};
            const auto digit = [&](const TripSeedState &state)
            { return (state.location_key[field] >> shift) & 0xff; };
            for (const auto &state : states)
                ++offsets[digit(state)];
            std::size_t begin = 0;
            for (auto &offset : offsets)
            {
                const auto count = std::exchange(offset, begin);
                begin += count;
            }
            for (const auto &state : states)
                buffer[offsets[digit(state)]++] = state;
            states.swap(buffer);
        }
}

inline std::vector<NodeID> findBlockedRoundTripStops(std::span<const TripSeedState> candidates,
                                                     std::size_t stop_count,
                                                     NodeID fixed_start,
                                                     NodeID fixed_end)
{
    enum class CycleCoverage : std::uint8_t
    {
        None,
        AnotherStop,
        FixedEndpoints
    };

    std::vector<CycleCoverage> coverage(stop_count, CycleCoverage::None);
    auto required = CycleCoverage::AnotherStop;
    for (auto first = candidates.begin(); first != candidates.end();)
    {
        auto last = first;
        bool includes_start = fixed_start == SPECIAL_NODEID;
        bool includes_end = fixed_end == SPECIAL_NODEID;
        do
        {
            includes_start |= last->stop == fixed_start;
            includes_end |= last->stop == fixed_end;
            ++last;
        } while (last != candidates.end() && last->location_key == first->location_key);

        // A group with multiple directions for just one stop cannot serve a second stop.
        if (first->stop != std::prev(last)->stop)
        {
            const auto group_coverage = includes_start && includes_end
                                            ? CycleCoverage::FixedEndpoints
                                            : CycleCoverage::AnotherStop;
            required = std::max(required, group_coverage);
            for (auto candidate = first; candidate != last; ++candidate)
                coverage[candidate->stop] = std::max(coverage[candidate->stop], group_coverage);
        }
        first = last;
    }

    // If the fixed endpoints cannot share a group, only report stops with no partner at all.
    std::vector<NodeID> blocked;
    for (NodeID stop = 0; stop < stop_count; ++stop)
        if (coverage[stop] < required)
            blocked.push_back(stop);
    return blocked;
}
} // namespace detail

struct DirectedRoundTripSeed
{
    std::vector<NodeID> Order;
    std::vector<NodeID> BlockedStops;
};

inline DirectedRoundTripSeed
makeDirectedRoundTripSeed(const datafacade::BaseDataFacade &facade,
                          std::span<const PhantomNodeCandidates> states,
                          std::span<const NodeID> offsets,
                          NodeID fixed_start,
                          NodeID fixed_end)
{
    const auto labels = facade.GetDirectedTripComponents();
    const auto stop_count = offsets.size() - 1;
    std::vector<detail::TripSeedState> candidates;
    candidates.reserve(states.size());
    for (NodeID stop = 0; stop < stop_count; ++stop)
        for (auto state = offsets[stop]; state < offsets[stop + 1]; ++state)
        {
            const auto &phantom = states[state].front();
            const auto [node, can_depart, can_arrive] = detail::getDirectedTripState(phantom);
            if (!can_depart || !can_arrive)
                continue;
            BOOST_ASSERT(node < labels.size());
            if (facade.ExcludeNode(node))
                continue;
            const auto component = labels[node];
            // A noncyclic directed segment can only serve a zero-length round trip.
            const auto key =
                component != SPECIAL_NODEID
                    ? std::array<std::uint32_t, 5>{0, component, 0, 0, 0}
                    : std::array<std::uint32_t, 5>{1,
                                                   node,
                                                   phantom.fwd_segment_position,
                                                   from_alias<std::uint32_t>(phantom.location.lon),
                                                   from_alias<std::uint32_t>(phantom.location.lat)};
            candidates.push_back({key, stop, state});
        }

    detail::groupTripSeedStates(candidates);
    std::vector<NodeID> seed;
    seed.reserve(stop_count);
    for (auto candidate = candidates.begin(); candidate != candidates.end();)
    {
        const auto key = candidate->location_key;
        seed.clear();
        do
        {
            if (candidate->stop == seed.size())
                seed.push_back(candidate->state);
            ++candidate;
        } while (candidate != candidates.end() && candidate->location_key == key);

        if (seed.size() == stop_count)
        {
            const auto first = fixed_start != SPECIAL_NODEID
                                   ? fixed_start
                                   : (fixed_end != SPECIAL_NODEID ? fixed_end : 0);
            const auto last = fixed_start != SPECIAL_NODEID && fixed_end != SPECIAL_NODEID
                                  ? seed[fixed_end]
                                  : SPECIAL_NODEID;
            detail::setRoundTripEndpoints(seed, seed[first], last);
            return {std::move(seed), {}};
        }
    }
    return {{}, detail::findBlockedRoundTripStops(candidates, stop_count, fixed_start, fixed_end)};
}

inline std::optional<std::vector<NodeID>>
findOpenTripInfeasibility(const datafacade::BaseDataFacade &facade,
                          std::span<const PhantomNodeCandidates> states,
                          std::span<const NodeID> offsets,
                          NodeID fixed_start,
                          NodeID fixed_end)
{
    const auto labels = facade.GetDirectedTripComponents();
    const auto at_stop = [&](NodeID stop)
    { return states.subspan(offsets[stop], offsets[stop + 1] - offsets[stop]); };

    // Component IDs never increase along a path. Unknown labels give no bound.
    const auto endpoint_bound = [&](NodeID stop, bool departure) -> std::optional<NodeID>
    {
        if (labels.empty() || stop == SPECIAL_NODEID)
            return std::nullopt;
        std::optional<NodeID> bound;
        for (const auto &state : at_stop(stop))
        {
            const auto [node, can_depart, can_arrive] = detail::getDirectedTripState(state.front());
            if (!(departure ? can_depart : can_arrive) || facade.ExcludeNode(node))
                continue;
            BOOST_ASSERT(node < labels.size());
            const auto label = labels[node];
            if (label == SPECIAL_NODEID)
                return std::nullopt;
            const auto previous = bound.value_or(label);
            bound = departure ? std::max(previous, label) : std::min(previous, label);
        }
        return bound;
    };

    const auto upper_bound = endpoint_bound(fixed_start, true);
    const auto lower_bound = endpoint_bound(fixed_end, false);
    const auto inverted_bounds = upper_bound && lower_bound && *upper_bound < *lower_bound;
    const auto within_bounds = [&](NodeID node)
    {
        if (inverted_bounds || (!upper_bound && !lower_bound))
            return true;
        BOOST_ASSERT(node < labels.size());
        const auto label = labels[node];
        if (label == SPECIAL_NODEID)
        {
            // Equal bounds force the entire path to stay in that cyclic component.
            return !upper_bound || !lower_bound || *upper_bound != *lower_bound;
        }
        return (!upper_bound || label <= *upper_bound) && (!lower_bound || label >= *lower_bound);
    };

    std::vector<NodeID> blocked;
    std::size_t stops_requiring_free_endpoint = 0;
    for (NodeID stop = 0; stop < offsets.size() - 1; ++stop)
    {
        const auto is_start = stop == fixed_start;
        const auto is_end = stop == fixed_end;
        const auto is_fixed = is_start || is_end;
        const auto can_start_here = is_start || (!is_fixed && fixed_start == SPECIAL_NODEID);
        const auto can_end_here = is_end || (!is_fixed && fixed_end == SPECIAL_NODEID);
        bool can_be_endpoint = false;
        bool can_be_via = false;
        for (const auto &state : at_stop(stop))
        {
            const auto [node, can_depart, can_arrive] = detail::getDirectedTripState(state.front());
            if (facade.ExcludeNode(node) || (!is_fixed && !within_bounds(node)))
                continue;
            can_be_endpoint |= (can_start_here && can_depart) || (can_end_here && can_arrive);
            can_be_via |= !is_fixed && can_depart && can_arrive;
        }
        if (!can_be_endpoint && !can_be_via)
            blocked.push_back(stop);
        if (!is_fixed && !can_be_via && can_be_endpoint)
            ++stops_requiring_free_endpoint;
    }

    // These conflicts rule out the trip without singling out a stop.
    if (!blocked.empty() || inverted_bounds || stops_requiring_free_endpoint > 1)
        return blocked;
    return std::nullopt;
}

} // namespace osrm::engine::trip

#endif // OSRM_ENGINE_TRIP_SEED_HPP
