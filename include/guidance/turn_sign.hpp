#ifndef OSRM_GUIDANCE_TURN_SIGN_HPP
#define OSRM_GUIDANCE_TURN_SIGN_HPP

#include "util/typedefs.hpp"

#include <utility>

namespace osrm::guidance
{

// Unlike edge-based node IDs, directed geometry IDs survive partitioning.
// Only turns with a relation or a uniquely signed fork need an entry.
struct TurnSign
{
    unsigned From;
    unsigned To;
    StringViewID Destination;
    unsigned Unique;

    static unsigned directedID(GeometryID geometry)
    { return (static_cast<unsigned>(geometry.id) << 1u) | static_cast<unsigned>(geometry.forward); }

    auto key() const { return std::pair{From, To}; }
};
} // namespace osrm::guidance

#endif
