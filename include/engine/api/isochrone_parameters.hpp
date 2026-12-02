#ifndef ENGINE_API_ISOCHRONE_PARAMETERS_HPP
#define ENGINE_API_ISOCHRONE_PARAMETERS_HPP

#include "engine/api/base_parameters.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace osrm::engine::api
{

struct IsochroneParameters : public BaseParameters
{
    enum class Direction : std::uint8_t
    {
        Outbound,
        Inbound
    };

    // Elapsed seconds, returned in the order requested.
    std::vector<double> contours_seconds;
    Direction direction = Direction::Outbound;
    double cell_size = 100.;
    bool polygons = true;

    bool isValid() const
    {
        return BaseParameters::IsValid() && coordinates.size() == 1 &&
               coordinates.front().IsValid() && hints.empty() &&
               (!format || *format == OutputFormatType::JSON) && !contours_seconds.empty() &&
               (direction == Direction::Outbound || direction == Direction::Inbound) &&
               (snapping == SnappingType::Default || snapping == SnappingType::Any) &&
               cell_size >= 50. && cell_size <= 1000. &&
               std::ranges::all_of(contours_seconds,
                                   [](const double seconds)
                                   { return std::isfinite(seconds) && seconds > 0.; }) &&
               std::ranges::all_of(radiuses,
                                   [](const auto &radius) { return !radius || *radius >= 0.; }) &&
               std::ranges::all_of(approaches,
                                   [](const auto &approach)
                                   {
                                       return !approach || *approach == Approach::UNRESTRICTED ||
                                              *approach == Approach::CURB ||
                                              *approach == Approach::OPPOSITE;
                                   });
    }
};

} // namespace osrm::engine::api

#endif
