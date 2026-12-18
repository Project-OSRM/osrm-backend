#ifndef OSRM_SERVER_ISOCHRONE_SERVICE_HPP
#define OSRM_SERVER_ISOCHRONE_SERVICE_HPP

#include "server/service/base_service.hpp"

namespace osrm::server::service
{

class IsochroneService final : public BaseService
{
  public:
    explicit IsochroneService(OSRM &osrm) : BaseService(osrm) {}

    engine::Status
    RunQuery(std::size_t prefix_length, std::string &query, engine::api::ResultT &result) override;
    unsigned GetVersion() override { return 1; }
};

} // namespace osrm::server::service

#endif
