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
  public:
    struct Cost
    {
        double speed = 0;
        double rate = 0;
        bool operator==(const Cost &) const = default;
    };

  private:
    using WayID = osmium::object_id_type;
    using Path = std::vector<OSMNodeID>;

    struct Service
    {
        std::string railway;
        Cost cost;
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
    struct Leg
    {
        Cost forward;
        Cost backward;
    };
    using Legs = std::map<Path, Leg>;

    void addRelation(const osmium::Relation &relation,
                     const std::string &railway,
                     double speed,
                     double rate);
    void addWay(const osmium::Way &way, bool forward, bool backward);
    Legs buildLegs();
};

} // namespace osrm::extractor

#endif
