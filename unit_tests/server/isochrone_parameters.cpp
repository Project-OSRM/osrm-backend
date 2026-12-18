#include "server/api/parameters_parser.hpp"

#include "engine/api/isochrone_parameters.hpp"

#include <boost/test/unit_test.hpp>

namespace
{
using osrm::engine::api::IsochroneParameters;
using osrm::server::api::parseParameters;
} // namespace

BOOST_AUTO_TEST_SUITE(isochrone_parameters)

BOOST_AUTO_TEST_CASE(parses_direction_thresholds_and_grid_resolution)
{
    const auto params = parseParameters<IsochroneParameters>(
        "7.42,43.74.json?contours_seconds=120,60.25&direction=inbound&cell_size=75&polygons=false");
    BOOST_REQUIRE(params);
    BOOST_CHECK(params->isValid());
    BOOST_REQUIRE_EQUAL(params->contours_seconds.size(), 2);
    BOOST_CHECK_EQUAL(params->contours_seconds[0], 120.);
    BOOST_CHECK_EQUAL(params->contours_seconds[1], 60.25);
    BOOST_CHECK(params->direction == IsochroneParameters::Direction::Inbound);
    BOOST_CHECK_EQUAL(params->cell_size, 75.);
    BOOST_CHECK(!params->polygons);
}

BOOST_AUTO_TEST_CASE(rejects_malformed_and_unsupported_options)
{
    BOOST_CHECK(!parseParameters<IsochroneParameters>("0,0?contours_seconds=nan"));
    BOOST_CHECK(!parseParameters<IsochroneParameters>("0,0?contours_seconds=5,"));
    BOOST_CHECK(!parseParameters<IsochroneParameters>("0,0?contours_seconds=5&direction=reverse"));
    BOOST_CHECK(!parseParameters<IsochroneParameters>("0,0?contours_seconds=5&generalize=1"));
    const auto two_coordinates = parseParameters<IsochroneParameters>("0,0;1,1?contours_seconds=5");
    BOOST_REQUIRE(two_coordinates);
    BOOST_CHECK(!two_coordinates->isValid());
    const auto flatbuffers =
        parseParameters<IsochroneParameters>("0,0.0.flatbuffers?contours_seconds=5");
    BOOST_REQUIRE(flatbuffers);
    BOOST_CHECK(!flatbuffers->isValid());
}

BOOST_AUTO_TEST_SUITE_END()
