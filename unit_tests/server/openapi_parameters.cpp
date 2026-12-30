// Feeds the parameter values documented in docs/openapi.yaml through the real URL and JSON
// parsers. The cases are generated from the spec by scripts/build_openapi.js into
// unit_tests/fixtures/openapi_parameter_cases.json, so a value that the spec documents but the
// parsers reject (or an undocumented value that they accept) fails here.

#include "server/api/json_parameters_parser.hpp"
#include "server/api/parameters_parser.hpp"

#include "engine/api/match_parameters.hpp"
#include "engine/api/nearest_parameters.hpp"
#include "engine/api/route_parameters.hpp"
#include "engine/api/table_parameters.hpp"
#include "engine/api/trip_parameters.hpp"

#include <boost/test/unit_test.hpp>

#include <rapidjson/document.h>

#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>

BOOST_AUTO_TEST_SUITE(openapi_parameters)

namespace
{
struct ParserResult
{
    bool accepted;
    bool valid;
};

template <typename ParametersT> ParserResult parseGet(const std::string &input)
{
    const auto parameters = osrm::server::api::parseParameters<ParametersT>(input);
    return {parameters.has_value(), parameters && parameters->IsValid()};
}

template <typename ParametersT> ParserResult parsePost(const std::string &input)
{
    std::string error;
    const auto parameters = osrm::server::api::parseJSONParameters<ParametersT>(input, error);
    return {parameters.has_value(), parameters && parameters->IsValid()};
}

std::optional<ParserResult>
parse(const std::string &service, const std::string &method, const std::string &input)
{
    namespace api = osrm::engine::api;
    if (method == "get")
    {
        if (service == "route")
            return parseGet<api::RouteParameters>(input);
        if (service == "table")
            return parseGet<api::TableParameters>(input);
        if (service == "nearest")
            return parseGet<api::NearestParameters>(input);
        if (service == "trip")
            return parseGet<api::TripParameters>(input);
        if (service == "match")
            return parseGet<api::MatchParameters>(input);
    }
    else if (method == "post")
    {
        if (service == "route")
            return parsePost<api::RouteParameters>(input);
        if (service == "table")
            return parsePost<api::TableParameters>(input);
        if (service == "nearest")
            return parsePost<api::NearestParameters>(input);
        if (service == "match")
            return parsePost<api::MatchParameters>(input);
    }
    return std::nullopt;
}
} // namespace

BOOST_AUTO_TEST_CASE(documented_values_are_accepted)
{
    std::ifstream file(OSRM_OPENAPI_CASES);
    BOOST_REQUIRE_MESSAGE(file, "cannot open " OSRM_OPENAPI_CASES);
    const std::string content{std::istreambuf_iterator<char>(file),
                              std::istreambuf_iterator<char>()};

    rapidjson::Document doc;
    doc.Parse(content.c_str(), content.size());
    BOOST_REQUIRE(!doc.HasParseError());
    BOOST_REQUIRE(doc.IsObject() && doc.HasMember("cases") && doc["cases"].IsArray());

    std::set<std::string> covered;
    std::size_t rejected_cases = 0;
    for (const auto &c : doc["cases"].GetArray())
    {
        const std::string service = c["service"].GetString();
        const std::string method = c["method"].GetString();
        const std::string parameter = c["parameter"].GetString();
        const std::string input = c["input"].GetString();
        const bool accept = c["accept"].GetBool();
        const auto what = service + " " + method + " " + parameter + ": " + input;

        const auto result = parse(service, method, input);
        BOOST_REQUIRE_MESSAGE(result, "no parser for " + what);
        covered.insert(service + " " + method);

        if (accept)
        {
            BOOST_CHECK_MESSAGE(result->accepted, "documented value rejected by " + what);
            // The operation examples are complete requests and must also pass validation.
            if (parameter == "(operation example)")
                BOOST_CHECK_MESSAGE(result->valid, "example request is invalid: " + what);
        }
        else
        {
            ++rejected_cases;
            BOOST_CHECK_MESSAGE(!result->accepted, "undocumented value accepted by " + what);
        }
    }

    const std::set<std::string> expected = {"route get",
                                            "route post",
                                            "table get",
                                            "table post",
                                            "nearest get",
                                            "nearest post",
                                            "trip get",
                                            "match get",
                                            "match post"};
    BOOST_CHECK(covered == expected);
    BOOST_CHECK(rejected_cases > 0);
}

BOOST_AUTO_TEST_SUITE_END()
