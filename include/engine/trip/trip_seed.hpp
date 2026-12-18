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
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace osrm::engine::trip
{

namespace detail
{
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
            const auto forward = phantom.IsValidForwardSource() && phantom.IsValidForwardTarget();
            const auto reverse = phantom.IsValidReverseSource() && phantom.IsValidReverseTarget();
            if (!forward && !reverse)
                continue;
            const auto node =
                forward ? phantom.forward_segment_id.id : phantom.reverse_segment_id.id;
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

} // namespace osrm::engine::trip

#endif // OSRM_ENGINE_TRIP_SEED_HPP
