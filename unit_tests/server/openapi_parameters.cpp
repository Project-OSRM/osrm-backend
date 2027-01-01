// Checks the parameter values, bounds and defaults documented in docs/openapi.yaml against the real
// URL and JSON parsers and their validation. The cases are generated from the spec by
// scripts/build_openapi.js into unit_tests/fixtures/openapi_parameter_cases.json. Rules that the
// engine applies to a combination of options are not covered.

#include "server/api/json_parameters_parser.hpp"
#include "server/api/parameters_parser.hpp"
#include "server/api/url_parser.hpp"

#include "engine/api/match_parameters.hpp"
#include "engine/api/nearest_parameters.hpp"
#include "engine/api/route_parameters.hpp"
#include "engine/api/table_parameters.hpp"
#include "engine/api/tile_parameters.hpp"
#include "engine/api/trip_parameters.hpp"

#include <boost/test/unit_test.hpp>

#include <rapidjson/document.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>

BOOST_AUTO_TEST_SUITE(openapi_parameters)

namespace
{
namespace api = osrm::engine::api;

struct ParserResult
{
    bool accepted;
    bool valid;
    // the request gives the same parameters as the one without the option
    bool same_as_omitted;
};

// Every service rejects a request without coordinates or with one that is out of range.
bool isValid(const api::BaseParameters &parameters)
{
    return !parameters.coordinates.empty() &&
           std::all_of(parameters.coordinates.begin(),
                       parameters.coordinates.end(),
                       [](const auto &coordinate) { return coordinate.IsValid(); });
}

template <typename ParametersT, typename ParserT>
ParserResult check(const ParserT &parser, const std::string &input, const std::string &omitted)
{
    const std::optional<ParametersT> parameters = parser(input);
    if (!parameters)
        return {false, false, false};
    return {true,
            parameters->IsValid() && isValid(*parameters),
            !omitted.empty() && parameters == parser(omitted)};
}

// Like the server, parses the whole URL first: it allows fewer characters than the parameters do.
template <typename ParametersT> std::optional<ParametersT> parseRequest(const std::string &input)
{
    std::string url = "/service/v1/profile/" + input;
    auto iter = url.begin();
    const auto parsed = osrm::server::api::parseURL(iter, url.end());
    if (!parsed)
        return std::nullopt;
    return osrm::server::api::parseParameters<ParametersT>(parsed->query);
}

template <typename ParametersT>
ParserResult parseGet(const std::string &input, const std::string &omitted)
{ return check<ParametersT>(parseRequest<ParametersT>, input, omitted); }

template <typename ParametersT>
ParserResult parsePost(const std::string &input, const std::string &omitted)
{
    return check<ParametersT>(
        [](const std::string &request)
        {
            std::string error;
            return osrm::server::api::parseJSONParameters<ParametersT>(request, error);
        },
        input,
        omitted);
}

ParserResult parseTile(const std::string &input)
{
    const auto parameters = parseRequest<api::TileParameters>(input);
    return {parameters.has_value(), parameters && parameters->IsValid(), false};
}

std::optional<ParserResult> parse(const std::string &service,
                                  const std::string &method,
                                  const std::string &input,
                                  const std::string &omitted)
{
    if (method == "get")
    {
        if (service == "route")
            return parseGet<api::RouteParameters>(input, omitted);
        if (service == "table")
            return parseGet<api::TableParameters>(input, omitted);
        if (service == "nearest")
            return parseGet<api::NearestParameters>(input, omitted);
        if (service == "trip")
            return parseGet<api::TripParameters>(input, omitted);
        if (service == "match")
            return parseGet<api::MatchParameters>(input, omitted);
        if (service == "tile")
            return parseTile(input);
    }
    else if (method == "post")
    {
        if (service == "route")
            return parsePost<api::RouteParameters>(input, omitted);
        if (service == "table")
            return parsePost<api::TableParameters>(input, omitted);
        if (service == "nearest")
            return parsePost<api::NearestParameters>(input, omitted);
        if (service == "match")
            return parsePost<api::MatchParameters>(input, omitted);
    }
    return std::nullopt;
}
} // namespace

BOOST_AUTO_TEST_CASE(spec_matches_parsers_and_validation)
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
    std::set<std::string> outcomes;
    for (const auto &c : doc["cases"].GetArray())
    {
        const std::string service = c["service"].GetString();
        const std::string method = c["method"].GetString();
        const std::string parameter = c["parameter"].GetString();
        const std::string input = c["input"].GetString();
        const std::string expect = c["expect"].GetString();
        const std::string omitted = c.HasMember("omitted") ? c["omitted"].GetString() : "";
        const auto what = service + " " + method + " " + parameter + ": " + input;

        const auto result = parse(service, method, input, omitted);
        BOOST_REQUIRE_MESSAGE(result, "no parser for " + what);
        covered.insert(service + " " + method);
        outcomes.insert(expect);

        if (expect == "valid" || expect == "default")
        {
            BOOST_CHECK_MESSAGE(result->accepted, "documented value not parsed by " + what);
            BOOST_CHECK_MESSAGE(result->valid, "documented value is invalid for " + what);
            if (expect == "default")
                BOOST_CHECK_MESSAGE(result->same_as_omitted,
                                    "documented default differs from the actual one: " + what);
        }
        else if (expect == "unparsable")
        {
            BOOST_CHECK_MESSAGE(!result->accepted, "undocumented value parsed by " + what);
        }
        else
        {
            BOOST_REQUIRE_EQUAL(expect, "rejected");
            BOOST_CHECK_MESSAGE(!result->valid, "value out of bounds accepted by " + what);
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
                                            "match post",
                                            "tile get"};
    BOOST_CHECK(covered == expected);
    const std::set<std::string> expected_outcomes = {"default", "rejected", "unparsable", "valid"};
    BOOST_CHECK(outcomes == expected_outcomes);
}

BOOST_AUTO_TEST_SUITE_END()
