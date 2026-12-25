#include "server/service/isochrone_service.hpp"

#include "server/api/parameters_parser.hpp"
#include "engine/api/isochrone_parameters.hpp"

namespace osrm::server::service
{

engine::Status IsochroneService::RunQuery(const std::size_t prefix_length,
                                          std::string &query,
                                          engine::api::ResultT &result)
{
    result = util::json::Object{};
    auto &response = std::get<util::json::Object>(result);
    auto iter = query.begin();
    const auto params = api::parseParameters<engine::api::IsochroneParameters>(iter, query.end());
    if (!params)
    {
        response.values["code"] = "InvalidQuery";
        response.values["message"] =
            "Query string malformed close to position " +
            std::to_string(prefix_length + std::distance(query.begin(), iter));
        return engine::Status::Error;
    }
    return routing_machine.Isochrone(*params, response);
}

} // namespace osrm::server::service
