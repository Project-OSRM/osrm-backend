#include "engine/isochrone/road_grid.hpp"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace osrm::engine::isochrone
{
namespace
{

util::Coordinate point(const int x, const int y = 0)
{ return {util::FixedLongitude{x}, util::FixedLatitude{y}}; }

RoadPoint label(const int x, const double fraction, const double weight, const double duration)
{ return {point(x), fraction, weight, duration}; }

constexpr RasterLimits LIMITS{10'000, 10'000};

} // namespace

BOOST_AUTO_TEST_SUITE(isochrone_road_grid)

BOOST_AUTO_TEST_CASE(interpolates_duration_and_clips_before_allocating_cells)
{
    const RoadSegment road{0, 0, label(0, 0., 0., 0.), label(10'000, 1., 100., 1000.)};
    const auto result = rasterizeRoads({&road, 1}, {}, point(0), 100., {200}, {3, 10});
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_CHECK_EQUAL(result.Grid.Width, 3);
    BOOST_CHECK_EQUAL(result.Grid.Height, 1);
    BOOST_REQUIRE_EQUAL(result.Grid.Durations.size(), 3);
    BOOST_CHECK_EQUAL(result.Grid.Durations[0], 0.);
    BOOST_CHECK_CLOSE(result.Grid.Durations[1], 89.932, .001);
    BOOST_CHECK_CLOSE(result.Grid.Durations[2], 179.864, .001);
}

BOOST_AUTO_TEST_CASE(over_cutoff_lower_weight_and_first_equal_weight_both_suppress_faster_roads)
{
    std::array roads{RoadSegment{0, 0, label(0, 0., 0., 500.), label(3000, 1., 30., 600.)},
                     RoadSegment{0, 0, label(3000, 1., 40., 10.), label(0, 0., 10., 20.)}};
    const auto run = [&] { return rasterizeRoads(roads, {}, point(0), 100., {100}, LIMITS); };
    auto result = run();
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_CHECK(result.Grid.Durations.empty());
    roads[1].First.Weight = 30.;
    roads[1].Last.Weight = 0.;
    result = run();
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_CHECK(result.Grid.Durations.empty());
    std::swap(roads[0], roads[1]);
    result = run();
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_CHECK_EQUAL(result.Grid.Width, 4);
}

BOOST_AUTO_TEST_CASE(competing_partial_road_only_suppresses_its_overlapping_interval)
{
    const std::array roads{
        RoadSegment{0, 0, label(0, 0., 20., 10.), label(9000, 1., 30., 30.)},
        RoadSegment{0, 0, label(6000, 2. / 3., 1., 200.), label(3000, 1. / 3., 1., 200.)}};
    const auto result = rasterizeRoads(roads, {}, point(0), 100., {100}, LIMITS);
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_REQUIRE_EQUAL(result.Grid.Width, 11);
    BOOST_CHECK(std::isfinite(result.Grid.Durations[0]));
    BOOST_CHECK(!std::isfinite(result.Grid.Durations[5]));
    BOOST_CHECK(std::isfinite(result.Grid.Durations[10]));
    const auto contours = buildCellContours(result.Grid.Durations, 11, 1, 100.);
    BOOST_CHECK_EQUAL(contours.size(), 2);
}

BOOST_AUTO_TEST_CASE(competing_affine_weights_can_switch_winner_mid_segment)
{
    const std::array roads{RoadSegment{0, 0, label(0, 0., 0., 150.), label(10'000, 1., 100., 250.)},
                           RoadSegment{0, 0, label(10'000, 1., 0., 15.), label(0, 0., 100., 15.)}};
    const auto result = rasterizeRoads(roads, {}, point(0), 100., {100}, LIMITS);
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_CHECK_EQUAL(result.Grid.OriginX, 5);
    BOOST_CHECK_EQUAL(result.Grid.Width, 7);
}

BOOST_AUTO_TEST_CASE(a_weight_tie_at_the_only_reachable_point_keeps_the_first_label)
{
    std::array roads{RoadSegment{0, 0, label(0, 0., 0., 200.), label(10'000, 1., 100., 200.)},
                     RoadSegment{0, 0, label(0, 0., 0., 100.), label(10'000, 1., 0., 200.)}};
    auto result = rasterizeRoads(roads, {}, point(0), 100., {100}, LIMITS);
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_CHECK(result.Grid.Durations.empty());
    std::swap(roads[0], roads[1]);
    result = rasterizeRoads(roads, {}, point(0), 100., {100}, LIMITS);
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_REQUIRE_EQUAL(result.Grid.Durations.size(), 1);
    BOOST_CHECK_EQUAL(result.Grid.Durations.front(), 100.);
}

BOOST_AUTO_TEST_CASE(short_open_interval_does_not_reverse_cell_traversal_at_a_boundary)
{
    // At the equator, x=1000 (one millidegree) is exactly on the boundary of cell 1.
    constexpr auto cell_size = .001 * (6'371'008.8 * std::numbers::pi / 180.);
    const auto begin = std::nextafter(.5, 0.);
    const std::array roads{RoadSegment{0, 0, label(0, 0., 10., 0.), label(2000, 1., 10., 0.)},
                           RoadSegment{0, 0, label(0, 0., 0., 20.), label(1000, begin, 0., 20.)},
                           RoadSegment{0, 0, label(1000, .5, 0., 20.), label(2000, 1., 0., 20.)}};
    const auto result = rasterizeRoads(roads, {}, point(0), cell_size, {10}, LIMITS);
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_REQUIRE_EQUAL(result.Grid.Durations.size(), 2);
    BOOST_CHECK_EQUAL(result.Grid.OriginX, 0);
    BOOST_CHECK_EQUAL(result.Grid.Durations[0], 0.);
    BOOST_CHECK(!std::isfinite(result.Grid.Durations[1]));
}

BOOST_AUTO_TEST_CASE(rectangular_roads_preserve_a_hole_and_a_disconnected_component)
{
    const auto at = [](int x, int y, double fraction)
    { return RoadPoint{point(x, y), fraction, 0., 0.}; };
    const std::array roads{RoadSegment{0, 0, at(0, 0, 0.), at(4000, 0, 1.)},
                           RoadSegment{0, 1, at(4000, 0, 0.), at(4000, 4000, 1.)},
                           RoadSegment{0, 2, at(4000, 4000, 0.), at(0, 4000, 1.)},
                           RoadSegment{0, 3, at(0, 4000, 0.), at(0, 0, 1.)},
                           RoadSegment{1, 0, at(6000, 0, 0.), at(7000, 0, 1.)}};
    const auto result = rasterizeRoads(roads, {}, point(0), 100., {0}, LIMITS);
    BOOST_REQUIRE(result.Error == RasterError::None);
    const auto &grid = result.Grid;
    const auto contours = buildCellContours(grid.Durations, grid.Width, grid.Height, 0.);
    BOOST_REQUIRE_EQUAL(contours.size(), 2);
    BOOST_CHECK_EQUAL(contours[0].holes.size(), 1);
    BOOST_CHECK(contours[1].holes.empty());
    BOOST_CHECK(grid.coordinateAt({0, 0}) == util::FloatCoordinate(point(0)));
}

BOOST_AUTO_TEST_CASE(exact_corner_crossing_keeps_a_road_four_connected)
{
    const RoadSegment road{0, 0, {point(0, 0), 0., 0., 0.}, {point(3000, 3000), 1., 0., 0.}};
    const auto result = rasterizeRoads({&road, 1}, {}, point(0), 100., {0}, LIMITS);
    BOOST_REQUIRE(result.Error == RasterError::None);
    const auto &grid = result.Grid;
    BOOST_CHECK_EQUAL(buildCellContours(grid.Durations, grid.Width, grid.Height, 0.).size(), 1);
}

BOOST_AUTO_TEST_CASE(approach_is_rasterized_independently_of_the_road_weights)
{
    const ApproachSegment approach{label(2000, 0., 10., 100.), label(0, 1., 0., 0.)};
    const auto result = rasterizeRoads({}, {&approach, 1}, point(0), 100., {50}, LIMITS);
    BOOST_REQUIRE(result.Error == RasterError::None);
    BOOST_REQUIRE_EQUAL(result.Grid.Durations.size(), 2);
    BOOST_CHECK_EQUAL(result.Grid.Durations.front(), 0.);
}

BOOST_AUTO_TEST_CASE(rejects_over_budget_grids_and_work_without_partial_output)
{
    const RoadSegment road{0, 0, label(0, 0., 0., 0.), label(1000, 1., 2., 20.)};
    const auto cell_error = rasterizeRoads({&road, 1}, {}, point(0), 100., {20}, {1, 4});
    BOOST_CHECK(cell_error.Error == RasterError::CellLimitReached);
    BOOST_CHECK(cell_error.Grid.Durations.empty());
    const auto step_error = rasterizeRoads({&road, 1}, {}, point(0), 100., {20}, {2, 3});
    BOOST_CHECK(step_error.Error == RasterError::StepLimitReached);
    BOOST_CHECK(step_error.Grid.Durations.empty());
    BOOST_CHECK(rasterizeRoads({&road, 1}, {}, point(0), 100., {20}, {2, 4}).Error ==
                RasterError::None);
}

BOOST_AUTO_TEST_CASE(rejects_invalid_input_and_unsupported_geographic_extent)
{
    RoadSegment road{0, 0, label(179'999'000, 0., 0., 0.), label(-179'999'000, 1., 0., 0.)};
    BOOST_CHECK(rasterizeRoads({&road, 1}, {}, point(0), 100., {20}, LIMITS).Error ==
                RasterError::UnsupportedExtent);
    BOOST_CHECK(rasterizeRoads({}, {}, point(0), 0., {20}, LIMITS).Error ==
                RasterError::InvalidInput);
    BOOST_CHECK(rasterizeRoads({}, {}, point(0, 90'000'000), 100., {20}, LIMITS).Error ==
                RasterError::UnsupportedExtent);
    road.Last.Duration = std::numeric_limits<double>::quiet_NaN();
    BOOST_CHECK(rasterizeRoads({&road, 1}, {}, point(0), 100., {20}, LIMITS).Error ==
                RasterError::InvalidInput);
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace osrm::engine::isochrone
