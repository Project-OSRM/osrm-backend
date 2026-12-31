#include "extractor/destination_sign_relation.hpp"
#include "extractor/destination_sign.hpp"

#include <algorithm>
#include <string_view>

namespace osrm::extractor
{

std::string InputDestinationSign::pack() const
{
    const auto join = [](std::string_view values)
    {
        std::string text;
        for (const auto value : DestinationSign::split(values))
        {
            if (!text.empty())
                text += ", ";
            text += value;
        }
        return text;
    };
    auto display = join(Refs);
    const auto names = join(Names);
    if (!display.empty() && !names.empty())
        display += ": ";
    display += names;
    return DestinationSign{display, Names, Refs, RefsTo, NamesTo}.pack();
}

std::optional<InputDestinationSign> parseDestinationSign(const osmium::Relation &relation)
{
    const auto &tags = relation.tags();
    if (!tags.has_tag("type", "destination_sign"))
        return std::nullopt;

    // Mode-specific guideposts must not leak into unrelated travel profiles.
    for (const auto key : {"foot", "bicycle", "motorcar", "motor_vehicle", "vehicle", "hgv", "ski"})
        if (tags.has_key(key))
            return std::nullopt;

    InputDestinationSign sign;
    sign.Names = tags.get_value_by_key("destination", "");
    sign.Refs = tags.get_value_by_key("destination:ref", "");
    sign.RefsTo = tags.get_value_by_key("destination:ref:to", "");
    sign.NamesTo = tags.get_value_by_key("destination:to", "");
    if (sign.Names.empty() && sign.Refs.empty())
        return std::nullopt;

    bool has_to = false;
    for (const auto &member : relation.members())
    {
        const std::string_view role = member.role();
        if (role == "sign")
            continue;
        const auto id = static_cast<std::uint64_t>(member.ref());
        SignMember arm;
        if (member.type() == osmium::item_type::way)
            arm.Way = OSMWayID{id};
        else if (member.type() == osmium::item_type::node)
            arm.Node = OSMNodeID{id};
        else
            return std::nullopt;

        if (role == "from")
        {
            sign.From.push_back(arm);
        }
        else if (role == "to" && !has_to)
        {
            sign.To = arm;
            has_to = true;
        }
        else if ((role == "intersection" || role == "via") &&
                 sign.Intersection == SPECIAL_OSM_NODEID && arm.Node != SPECIAL_OSM_NODEID)
        {
            sign.Intersection = arm.Node;
        }
        else
        {
            return std::nullopt;
        }
    }
    if (!has_to || (sign.Intersection == SPECIAL_OSM_NODEID && sign.From.empty()))
        return std::nullopt;
    return sign;
}

namespace
{
// A way through the middle of the junction does not identify a single arm.
OSMNodeID adjacentNode(const SignMember &arm,
                       const std::unordered_map<OSMWayID, NodesOfWay> &ways,
                       OSMNodeID junction)
{
    if (arm.Node != SPECIAL_OSM_NODEID)
        return arm.Node;
    const auto it = ways.find(arm.Way);
    if (it == ways.end())
        return SPECIAL_OSM_NODEID;
    const auto &nodes = it->second.node_ids;
    if (nodes.size() < 2 || nodes.front() == nodes.back())
        return SPECIAL_OSM_NODEID;
    if (nodes.front() == junction)
        return nodes[1];
    if (nodes.back() == junction)
        return nodes[nodes.size() - 2];
    return SPECIAL_OSM_NODEID;
}
} // namespace

void resolveDestinationSign(const InputDestinationSign &sign,
                            const std::unordered_map<OSMWayID, NodesOfWay> &ways,
                            const std::vector<OSMNodeID> &nodes,
                            StringViewID destination,
                            DestinationSignMap &signs)
{
    const auto internal = [&](OSMNodeID node) -> NodeID
    {
        const auto it = std::ranges::lower_bound(nodes, node);
        return it == nodes.end() || *it != node ? SPECIAL_NODEID
                                                : static_cast<NodeID>(it - nodes.begin());
    };

    const auto resolve = [&](const SignMember &from, bool any_approach)
    {
        auto junction = sign.Intersection;
        if (junction == SPECIAL_OSM_NODEID)
        {
            // With no explicit intersection, require a single shared endpoint.
            const auto it = ways.find(sign.To.Way);
            if (from.Way == SPECIAL_OSM_WAYID || it == ways.end() || it->second.node_ids.size() < 2)
                return;
            const auto &to_nodes = it->second.node_ids;
            for (const auto candidate : {to_nodes.front(), to_nodes.back()})
                if (adjacentNode(from, ways, candidate) != SPECIAL_OSM_NODEID)
                {
                    if (junction != SPECIAL_OSM_NODEID)
                        return;
                    junction = candidate;
                }
        }
        const auto via = internal(junction);
        const auto in =
            any_approach ? SPECIAL_NODEID : internal(adjacentNode(from, ways, junction));
        const auto out = internal(adjacentNode(sign.To, ways, junction));
        if (via == SPECIAL_NODEID || out == SPECIAL_NODEID || out == via || in == via ||
            in == out || (!any_approach && in == SPECIAL_NODEID))
            return;
        signs[via].push_back({in, out, destination});
    };
    if (sign.From.empty())
        resolve({}, true);
    for (const auto &from : sign.From)
        resolve(from, false);
}

} // namespace osrm::extractor
