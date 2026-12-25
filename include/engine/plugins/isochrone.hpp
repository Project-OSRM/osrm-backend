#ifndef OSRM_ENGINE_PLUGINS_ISOCHRONE_HPP
#define OSRM_ENGINE_PLUGINS_ISOCHRONE_HPP

#include "engine/concepts.hpp"
#include "engine/status.hpp"

namespace osrm::util::json
{
struct Object;
}

namespace osrm::engine::datafacade
{
template <typename AlgorithmT> class ContiguousInternalMemoryDataFacade;
}

namespace osrm::engine
{
struct EngineConfig;
template <routing_algorithms::RoutingAlgorithm Algorithm> struct SearchEngineData;
namespace api
{
struct IsochroneParameters;
}

namespace plugins
{
class IsochronePlugin final
{
  public:
    explicit IsochronePlugin(const EngineConfig &config);

    Status handleRequest(
        SearchEngineData<routing_algorithms::mld::Algorithm> &working_data,
        const datafacade::ContiguousInternalMemoryDataFacade<routing_algorithms::mld::Algorithm>
            *facade,
        const api::IsochroneParameters &parameters,
        util::json::Object &result) const;

  private:
    int m_max_search_nodes;
    int m_max_grid_cells;
    int m_max_output_coordinates;
    double m_default_radius;
};
} // namespace plugins
} // namespace osrm::engine

#endif
