#ifndef OSRM_INCLUDE_GUIDANCE_TURN_BEARING_HPP_
#define OSRM_INCLUDE_GUIDANCE_TURN_BEARING_HPP_

#include "util/guidance/bearing_class.hpp"

#include <cmath>
#include <cstdint>

#include <boost/assert.hpp>

namespace osrm::guidance
{

#pragma pack(push, 1)
class TurnBearing
{
  public:
    static constexpr double bearing_scale = 360.0 / 256.0;
    // discretizes a bearing into distinct units of 1.4 degrees
    TurnBearing(const double value = 0)
        // Safe conversion: [0,360) / 1.40625 = [0,256) fits exactly in uint8_t
        : bearing(static_cast<std::uint8_t>(value / bearing_scale))
    {
        BOOST_ASSERT_MSG(value >= 0 && value < 360.0,
                         "Bearing value needs to be between 0 and 360 (exclusive)");
    }

    // Keep the selected road when compact storage and integer decoding move
    // a bearing across the boundary between two roads, including non-discretized intersections.
    static TurnBearing ForIntersection(double angle, const util::guidance::BearingClass &roads)
    {
        TurnBearing encoded(angle);
        if (roads.getAvailableBearings().size() < 2)
            return encoded;
        const auto rounded = std::round(angle);
        const auto decoded = static_cast<DiscreteBearing>(encoded.Get());
        if (rounded == decoded)
            return encoded;

        const auto intended = roads.findMatchingBearing(rounded);
        if (roads.findMatchingBearing(decoded) == intended)
            return encoded;

        // Decoding truncates to whole degrees. A code just below the rounded
        // degree can be the only one selecting the correct arm of a narrow fork.
        const auto upper = static_cast<unsigned>(std::ceil(rounded / bearing_scale));
        for (unsigned code = encoded.bearing + 1u; code <= upper; ++code)
        {
            auto candidate = encoded;
            candidate.bearing = static_cast<std::uint8_t>(code); // 256 wraps to north.
            if (roads.findMatchingBearing(candidate.Get()) == intended)
                return candidate;
        }
        return encoded;
    }

    double Get() const { return bearing * bearing_scale; }

  private:
    std::uint8_t bearing;
};
#pragma pack(pop)

} // namespace osrm::guidance

#endif /* OSRM_INCLUDE_GUIDANCE_TURN_BEARING_HPP_ */
