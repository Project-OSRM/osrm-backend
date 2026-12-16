#include "extractor/railway_routes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <utility>

namespace osrm::extractor
{

void RailwayRoutes::addRelation(const osmium::Relation &relation,
                                const std::string &railway,
                                double speed)
{
    if (!std::isfinite(speed) || speed <= 0)
        return;

    Service service{railway, speed, {}, {}};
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

RailwayRoutes::Legs RailwayRoutes::buildLegs()
{
    Legs legs;
    for (const auto &service : m_services)
    {
        // A regional extract may contain only part of the service. Only join
        // consecutive stops that occur on one continuous stretch of track.
        std::unordered_multimap<OSMNodeID, OSMNodeID> next_stop;
        for (auto it = service.stops.begin() + 1; it != service.stops.end(); ++it)
            next_stop.emplace(*(it - 1), *it);
        next_stop.emplace(service.stops.back(), SPECIAL_OSM_NODEID);

        // Each way may be drawn in either direction. Keep the path from the
        // last stop to each reachable end of the preceding way. A missing or
        // disconnected track breaks the chain without discarding later stops.
        std::array<Path, 2> previous;
        for (const auto id : service.ways)
        {
            const auto &track = m_tracks.at(id);
            const auto &nodes = track.nodes;
            std::array<Path, 2> current;
            const auto follow = [&](auto first, auto last, Path &path)
            {
                for (auto &prefix : previous)
                    if (!prefix.empty() && prefix.back() == *first)
                    {
                        path = std::move(prefix);
                        break;
                    }

                for (; first != last; ++first)
                {
                    const auto node = *first;
                    if (!path.empty() && path.back() == node)
                        continue;
                    if (!path.empty())
                        path.push_back(node);
                    if (!next_stop.contains(node))
                        continue;

                    if (path.size() > 1 && path.front() != node)
                    {
                        const auto [begin, end] = next_stop.equal_range(path.front());
                        if (std::any_of(begin,
                                        end,
                                        [node](const auto &stop) { return stop.second == node; }))
                        {
                            // Deduplicate shared legs, including opposite services.
                            const bool reverse = path.front() > node;
                            if (reverse)
                                std::reverse(path.begin(), path.end());
                            auto &speeds = legs[path];
                            auto &speed = reverse ? speeds.backward : speeds.forward;
                            speed = std::max(speed, service.speed);
                        }
                    }
                    path.assign(1, node);
                }
            };
            if (track.railway == service.railway && !nodes.empty())
            {
                if (track.forward)
                    follow(nodes.begin(), nodes.end(), current[0]);
                if (track.backward)
                    follow(nodes.rbegin(), nodes.rend(), current[1]);
            }
            previous = std::move(current);
        }
    }
    m_services.clear();
    m_tracks.clear();
    return legs;
}

} // namespace osrm::extractor
