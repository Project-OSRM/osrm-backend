#ifndef OSRM_EXTRACTOR_RAILWAY_ROUTES_HPP
#define OSRM_EXTRACTOR_RAILWAY_ROUTES_HPP

#include "util/typedefs.hpp"

#include <osmium/osm/relation.hpp>
#include <osmium/osm/way.hpp>

#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace osrm::extractor
{

// A service connects only its ordered stops. Track nodes between stops describe
// geometry, even where an OSM road or another service shares the same node.
class RailwayRoutes
{
    using WayID = osmium::object_id_type;
    using Path = std::vector<OSMNodeID>;

    struct Service
    {
        std::string railway;
        double speed;
        Path stops;
        std::vector<WayID> ways;
    };
    struct Track
    {
        std::string railway;
        Path nodes;
        bool forward;
        bool backward;
    };

    std::mutex m_mutex;
    std::vector<Service> m_services;
    std::unordered_map<WayID, Track> m_tracks;

  public:
    struct Speeds
    {
        double forward = 0;
        double backward = 0;
    };
    using Legs = std::map<Path, Speeds>;

    void addRelation(const osmium::Relation &relation, const std::string &railway, double speed);
    void addWay(const osmium::Way &way, bool forward, bool backward);
    Legs buildLegs();
};

} // namespace osrm::extractor

#endif
