#include "osrm/isochrone_parameters.hpp"

#include "osrm/engine_config.hpp"
#include "osrm/json_container.hpp"
#include "osrm/osrm.hpp"

#include <boost/test/unit_test.hpp>

#include <cmath>
#include <cstddef>
#include <limits>

namespace
{

osrm::EngineConfig makeConfig(const bool mmap = true)
{
    osrm::EngineConfig config;
    config.storage_config = {OSRM_TEST_DATA_DIR "/mld/monaco.osrm"};
    config.algorithm = osrm::EngineConfig::Algorithm::MLD;
    config.use_shared_memory = false;
    config.use_mmap = mmap;
    return config;
}

osrm::IsochroneParameters makeParams()
{
    osrm::IsochroneParameters params;
    params.coordinates.emplace_back(osrm::util::FloatLongitude{7.421315},
                                    osrm::util::FloatLatitude{43.738814});
    params.contours_seconds = {60.25, 120.};
    return params;
}

const auto &object(const osrm::json::Value &value) { return std::get<osrm::json::Object>(value); }
const auto &array(const osrm::json::Value &value)
{ return std::get<osrm::json::Array>(value).values; }
const auto &text(const osrm::json::Value &value)
{ return std::get<osrm::json::String>(value).value; }

double number(const osrm::json::Value &value) { return std::get<osrm::json::Number>(value).value; }

void checkError(const osrm::OSRM &router, const osrm::IsochroneParameters &params, const char *code)
{
    osrm::json::Object output{{{"features", osrm::json::Array{}}}};
    BOOST_CHECK(router.Isochrone(params, output) == osrm::Status::Error);
    BOOST_CHECK_EQUAL(text(output.values.at("code")), code);
    BOOST_CHECK(!output.values.contains("features"));
}

void checkRing(const osrm::json::Value &value)
{
    const auto &ring = array(value);
    BOOST_REQUIRE_GE(ring.size(), 5);
    const auto &first = array(ring.front());
    const auto &last = array(ring.back());
    BOOST_CHECK_EQUAL(number(first.at(0)), number(last.at(0)));
    BOOST_CHECK_EQUAL(number(first.at(1)), number(last.at(1)));
}

std::size_t countCoordinates(const osrm::json::Object &response)
{
    std::size_t count = 0;
    for (const auto &feature : array(response.values.at("features")))
    {
        const auto &geometry = object(object(feature).values.at("geometry"));
        for (const auto &polygon : array(geometry.values.at("coordinates")))
            for (const auto &ring : array(polygon))
                count += array(ring).size();
    }
    return count;
}

} // namespace

BOOST_AUTO_TEST_SUITE(isochrone_library)

BOOST_AUTO_TEST_CASE(standard_mld_data_supports_mmap_and_direct_polygon_queries)
{
    for (const bool mmap : {true, false})
    {
        auto config = makeConfig(mmap);
        const osrm::OSRM router(config);
        const auto params = makeParams();
        osrm::json::Object result;
        BOOST_REQUIRE(router.Isochrone(params, result) == osrm::Status::Ok);
        BOOST_CHECK_EQUAL(text(result.values.at("code")), "Ok");
        BOOST_CHECK_EQUAL(text(result.values.at("type")), "FeatureCollection");
        const auto &features = array(result.values.at("features"));
        BOOST_REQUIRE_EQUAL(features.size(), 2);
        for (std::size_t index = 0; index < features.size(); ++index)
        {
            const auto &feature = object(features[index]);
            const auto &properties = object(feature.values.at("properties"));
            const auto &geometry = object(feature.values.at("geometry"));
            BOOST_CHECK_EQUAL(text(geometry.values.at("type")), "MultiPolygon");
            BOOST_CHECK_EQUAL(number(properties.values.at("contour_seconds")),
                              params.contours_seconds[index]);
            BOOST_CHECK_EQUAL(number(properties.values.at("effective_contour_seconds")),
                              index == 0 ? 60.2 : 120.);
            const auto &polygons = array(geometry.values.at("coordinates"));
            BOOST_REQUIRE(!polygons.empty());
            for (const auto &polygon : polygons)
                for (const auto &ring : array(polygon))
                    checkRing(ring);
        }
    }
}

BOOST_AUTO_TEST_CASE(inbound_line_contours_are_closed)
{
    auto config = makeConfig();
    const osrm::OSRM router(config);
    auto params = makeParams();
    params.direction = osrm::IsochroneParameters::Direction::Inbound;
    params.polygons = false;
    osrm::json::Object result;
    BOOST_REQUIRE(router.Isochrone(params, result) == osrm::Status::Ok);
    for (const auto &feature : array(result.values.at("features")))
    {
        const auto &geometry = object(object(feature).values.at("geometry"));
        BOOST_CHECK_EQUAL(text(geometry.values.at("type")), "MultiLineString");
        const auto &rings = array(geometry.values.at("coordinates"));
        BOOST_REQUIRE(!rings.empty());
        for (const auto &ring : rings)
            checkRing(ring);
    }
}

BOOST_AUTO_TEST_CASE(search_and_grid_limits_do_not_publish_partial_contours)
{
    auto config = makeConfig();
    config.max_isochrone_search_nodes = 1;
    const auto params = makeParams();
    const osrm::OSRM search_limited(config);
    checkError(search_limited, params, "TooBig");

    config = makeConfig();
    config.max_isochrone_grid_cells = 1;
    const osrm::OSRM grid_limited(config);
    checkError(grid_limited, params, "TooBig");
}

BOOST_AUTO_TEST_CASE(search_limit_is_inclusive_and_does_not_poison_the_next_request)
{
    auto config = makeConfig();
    const auto params = makeParams();
    const auto succeeds_at = [&](const int limit)
    {
        config.max_isochrone_search_nodes = limit;
        const osrm::OSRM router(config);
        osrm::json::Object result;
        return router.Isochrone(params, result) == osrm::Status::Ok;
    };
    int low = 1;
    int high = 20'000;
    BOOST_REQUIRE(!succeeds_at(low));
    BOOST_REQUIRE(succeeds_at(high));
    while (high - low > 1)
    {
        const auto midpoint = low + (high - low) / 2;
        if (succeeds_at(midpoint))
            high = midpoint;
        else
            low = midpoint;
    }
    config.max_isochrone_search_nodes = low;
    const osrm::OSRM limited(config);
    checkError(limited, params, "TooBig");
    BOOST_CHECK(succeeds_at(high));
}

BOOST_AUTO_TEST_CASE(coordinate_limit_is_inclusive_across_all_contours)
{
    auto config = makeConfig();
    const osrm::OSRM unlimited(config);
    const auto params = makeParams();
    osrm::json::Object result;
    BOOST_REQUIRE(unlimited.Isochrone(params, result) == osrm::Status::Ok);
    const auto coordinates = countCoordinates(result);
    BOOST_REQUIRE_GT(coordinates, 1);
    config.max_isochrone_output_coordinates = static_cast<int>(coordinates);
    const osrm::OSRM exact(config);
    BOOST_CHECK(exact.Isochrone(params, result) == osrm::Status::Ok);
    --config.max_isochrone_output_coordinates;
    const osrm::OSRM smaller(config);
    checkError(smaller, params, "TooBig");
}

BOOST_AUTO_TEST_CASE(rejects_unsupported_engine_invalid_parameters_and_missing_snap)
{
    auto config = makeConfig();
    const osrm::OSRM router(config);
    auto params = makeParams();
    params.contours_seconds = {std::numeric_limits<double>::infinity()};
    checkError(router, params, "InvalidOptions");
    params.contours_seconds = {3600.1};
    checkError(router, params, "TooBig");
    params.contours_seconds.assign(9, 60.);
    checkError(router, params, "TooBig");
    params = makeParams();
    params.cell_size = 0.;
    checkError(router, params, "InvalidOptions");
    params = makeParams();
    params.coordinates.front() = {osrm::util::FloatLongitude{0.}, osrm::util::FloatLatitude{0.}};
    params.radiuses = {1.};
    checkError(router, params, "NoSegment");

    config.storage_config = {OSRM_TEST_DATA_DIR "/ch/monaco.osrm"};
    config.algorithm = osrm::EngineConfig::Algorithm::CH;
    const osrm::OSRM ch(config);
    checkError(ch, makeParams(), "NotImplemented");
}

BOOST_AUTO_TEST_SUITE_END()
