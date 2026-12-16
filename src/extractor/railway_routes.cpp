#include "extractor/railway_routes.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace osrm::extractor
{

void RailwayRoutes::addRelation(const osmium::Relation &relation,
                                const std::string &railway,
                                double speed,
                                double rate)
{
    if (!std::isfinite(speed) || speed <= 0 || !std::isfinite(rate) || rate <= 0)
        return;

    Service service{railway, {speed, rate}, {}, {}};
    bool exit_only = false;
    for (const auto &member : relation.members())
    {
        const std::string_view role = member.role();
        if (member.type() == osmium::item_type::node &&
            (role == "stop" || role == "stop_entry_only" || role == "stop_exit_only"))
        {
            // Interior stops would need separate boarding and alighting vertices.
            if (exit_only || (role == "stop_entry_only" && !service.stops.empty()))
                return;
            exit_only = role == "stop_exit_only";
            service.stops.push_back(to_alias<OSMNodeID>(member.ref()));
        }
        else if (role.empty() && member.type() == osmium::item_type::way)
            service.ways.push_back(member.ref());
        else if (role != "platform" && role != "platform_entry_only" &&
                 role != "platform_exit_only")
            return;
    }
    if (service.stops.size() < 2 || service.ways.empty())
        return;

    const std::lock_guard lock(m_mutex);
    for (const auto id : service.ways)
        m_tracks.try_emplace(id);
    m_services.push_back(std::move(service));
}

void RailwayRoutes::addWay(const osmium::Way &way, bool forward, bool backward)
{
    const auto it = m_tracks.find(way.id());
    if (it == m_tracks.end() || way.nodes().size() < 2 || (!forward && !backward))
        return;

    Track track{way.get_value_by_key("railway", ""), {}, forward, backward};
    for (const auto &node : way.nodes())
        track.nodes.push_back(to_alias<OSMNodeID>(node.ref()));

    const std::lock_guard lock(m_mutex);
    it->second = std::move(track);
}

namespace
{
// At a given endpoint, paths waiting for the same stop have identical
// continuations. Keep the one that has served the most consecutive stops.
struct Traversal
{
    std::vector<OSMNodeID> nodes;
    std::vector<std::size_t> stops;
};
using Candidates = std::map<std::size_t, Traversal>;
using Ends = std::map<OSMNodeID, Candidates>;

void visitStop(Candidates &paths, OSMNodeID node, const std::vector<std::size_t> &indices)
{
    // Visit repeated occurrences in reverse order so a single
    // node cannot satisfy two successive stops.
    for (const auto index : indices)
    {
        const auto incoming = paths.find(index);
        auto &outgoing = paths[index + 1];
        if (incoming != paths.end())
        {
            auto &path = incoming->second;
            path.stops.push_back(path.nodes.size() - 1);
            if (path.stops.size() > outgoing.stops.size())
                outgoing = std::move(path);
            paths.erase(incoming);
        }
        else if (outgoing.stops.empty())
            outgoing = {{node}, {0}};
    }
}

void finishStretch(Ends &previous, RailwayRoutes::Legs &legs, const RailwayRoutes::Cost &cost)
{
    // Commit a single direction for each continuous stretch of track.
    const Traversal *best = nullptr;
    for (const auto &[end, candidates] : previous)
        for (const auto &[next, path] : candidates)
            if (!best || path.stops.size() > best->stops.size())
                best = &path;

    if (best)
    {
        const auto begin = best->nodes.begin();
        for (std::size_t i = 1; i < best->stops.size(); ++i)
        {
            std::vector<OSMNodeID> leg(begin + best->stops[i - 1], begin + best->stops[i] + 1);
            if (leg.front() == leg.back())
                continue;
            const bool reverse = leg.front() > leg.back();
            if (reverse)
                std::reverse(leg.begin(), leg.end());
            auto &directions = legs[std::move(leg)];
            auto &best_cost = reverse ? directions.backward : directions.forward;
            // For equal geometry a higher rate means a lower routing weight.
            if (cost.rate > best_cost.rate ||
                (cost.rate == best_cost.rate && cost.speed > best_cost.speed))
                best_cost = cost;
        }
    }
    previous.clear();
}
} // namespace

RailwayRoutes::Legs RailwayRoutes::buildLegs()
{
    Legs legs;
    for (const auto &service : m_services)
    {
        std::unordered_map<OSMNodeID, std::vector<std::size_t>> occurrences;
        for (auto index = service.stops.size(); index > 0; --index)
            occurrences[service.stops[index - 1]].push_back(index - 1);

        Ends previous;
        for (const auto id : service.ways)
        {
            const auto &track = m_tracks.at(id);
            const auto &nodes = track.nodes;
            if (track.railway != service.railway || nodes.empty())
            {
                finishStretch(previous, legs, service.cost);
                continue;
            }

            // Missing members in a regional extract break the chain. Start
            // again at the first available stop after the gap.
            if (!(track.forward && previous.contains(nodes.front())) &&
                !(track.backward && previous.contains(nodes.back())))
                finishStretch(previous, legs, service.cost);

            Ends current;
            const auto follow = [&](auto first, const auto &last, bool fork)
            {
                const auto source = previous.find(*first);
                if (!previous.empty() && source == previous.end())
                    return;

                Candidates paths;
                if (source != previous.end())
                    paths = fork ? source->second : std::move(source->second);

                auto last_node = source == previous.end() ? SPECIAL_OSM_NODEID : *first;
                for (; first != last; ++first)
                {
                    const auto node = *first;
                    if (last_node == node)
                        continue;
                    last_node = node;
                    for (auto &[next, path] : paths)
                        if (next != service.stops.size())
                            path.nodes.push_back(node);

                    const auto stop = occurrences.find(node);
                    if (stop != occurrences.end())
                        visitStop(paths, node, stop->second);
                }
                auto &destination = current[last_node];
                for (auto &[next, path] : paths)
                {
                    auto &candidate = destination[next];
                    if (path.stops.size() > candidate.stops.size())
                        candidate = std::move(path);
                }
            };
            // Both directions of a closed way can extend the same prefix.
            if (track.forward)
                follow(nodes.begin(), nodes.end(), track.backward && nodes.front() == nodes.back());
            if (track.backward)
                follow(nodes.rbegin(), nodes.rend(), false);
            previous = std::move(current);
        }
        finishStretch(previous, legs, service.cost);
    }
    m_services.clear();
    m_tracks.clear();
    return legs;
}

} // namespace osrm::extractor
