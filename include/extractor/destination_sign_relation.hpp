#ifndef OSRM_EXTRACTOR_DESTINATION_SIGN_RELATION_HPP
#define OSRM_EXTRACTOR_DESTINATION_SIGN_RELATION_HPP

#include "extractor/nodes_of_way.hpp"
#include "util/typedefs.hpp"

#include <osmium/osm/relation.hpp>

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace osrm::extractor
{

struct SignMember
{
    OSMWayID Way = SPECIAL_OSM_WAYID;
    OSMNodeID Node = SPECIAL_OSM_NODEID;
};

struct InputDestinationSign
{
    std::vector<SignMember> From;
    OSMNodeID Intersection = SPECIAL_OSM_NODEID;
    SignMember To;
    std::string Names;
    std::string Refs;
    std::string RefsTo;
    std::string NamesTo;

    std::string pack() const;
};

struct DestinationSignTurn
{
    NodeID From;
    NodeID To;
    StringViewID Destination;
};

using DestinationSignMap = std::unordered_map<NodeID, std::vector<DestinationSignTurn>>;

std::optional<InputDestinationSign> parseDestinationSign(const osmium::Relation &relation);

DestinationSignMap
resolveDestinationSigns(std::span<const InputDestinationSign> signs,
                        const std::unordered_map<OSMWayID, NodesOfWay> &ways,
                        const std::vector<OSMNodeID> &nodes,
                        const std::function<StringViewID(const std::string &)> &store);

} // namespace osrm::extractor

#endif
