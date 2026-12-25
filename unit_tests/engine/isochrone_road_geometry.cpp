#include "engine/isochrone/road_geometry.hpp"

#include "mocks/mock_datafacade.hpp"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace osrm::engine::isochrone
{
namespace
{

using util::Coordinate;

Coordinate point(const int lon) { return {FixedLongitude{lon}, FixedLatitude{0}}; }

class GeometryFacade final : public test::MockBaseDataFacade
{
    template <typename Vector> struct Metrics
    {
        std::array<std::uint64_t, 2> Words{};
        Vector View{util::vector_view<std::uint64_t>(Words.data(), Words.size()), 3};
    };

  public:
    GeometryFacade()
    {
        setMetrics(m_forward_weights.View, std::array<SegmentWeight, 3>{{{8}, {20}, {6}}});
        setMetrics(m_forward_durations.View, std::array<SegmentDuration, 3>{{{60}, {100}, {40}}});
        setMetrics(m_reverse_weights.View, std::array<SegmentWeight, 3>{{{9}, {30}, {7}}});
        setMetrics(m_reverse_durations.View, std::array<SegmentDuration, 3>{{{70}, {120}, {50}}});
    }

    void closeForwardSegment(const unsigned index)
    {
        m_forward_weights.View[index] = INVALID_SEGMENT_WEIGHT;
        m_forward_durations.View[index] = INVALID_SEGMENT_DURATION;
    }

    void invalidateForwardDuration(const unsigned index)
    { m_forward_durations.View[index] = INVALID_SEGMENT_DURATION; }

    Coordinate GetCoordinateOfNode(const NodeID node) const override
    { return point(static_cast<int>(node) * 12000); }

    WeightForwardRange GetUncompressedForwardWeights(const PackedGeometryID /*id*/) const override
    { return {m_forward_weights.View.begin(), m_forward_weights.View.end()}; }
    DurationForwardRange
    GetUncompressedForwardDurations(const PackedGeometryID /*id*/) const override
    { return {m_forward_durations.View.begin(), m_forward_durations.View.end()}; }
    WeightReverseRange GetUncompressedReverseWeights(const PackedGeometryID /*id*/) const override
    {
        return WeightReverseRange(
            WeightForwardRange(m_reverse_weights.View.begin(), m_reverse_weights.View.end()));
    }
    DurationReverseRange
    GetUncompressedReverseDurations(const PackedGeometryID /*id*/) const override
    {
        return DurationReverseRange(
            DurationForwardRange(m_reverse_durations.View.begin(), m_reverse_durations.View.end()));
    }

  private:
    static void setMetrics(auto &view, const auto &values)
    {
        for (std::size_t i = 0; i < values.size(); ++i)
            view[i] = values[i];
    }

    Metrics<extractor::SegmentDataView::SegmentWeightVector> m_forward_weights;
    Metrics<extractor::SegmentDataView::SegmentDurationVector> m_forward_durations;
    Metrics<extractor::SegmentDataView::SegmentWeightVector> m_reverse_weights;
    Metrics<extractor::SegmentDataView::SegmentDurationVector> m_reverse_durations;
};

void checkPoint(const RoadPoint &actual,
                const int lon,
                const double fraction,
                const double weight,
                const double duration)
{
    BOOST_CHECK_EQUAL(actual.Coordinate.lon, FixedLongitude{lon});
    BOOST_CHECK_EQUAL(actual.Coordinate.lat, FixedLatitude{0});
    BOOST_CHECK_CLOSE_FRACTION(actual.Fraction, fraction, 1e-12);
    BOOST_CHECK_CLOSE_FRACTION(actual.Weight, weight, 1e-12);
    BOOST_CHECK_CLOSE_FRACTION(actual.Duration, duration, 1e-12);
}

} // namespace

BOOST_AUTO_TEST_SUITE(isochrone_road_geometry)

BOOST_AUTO_TEST_CASE(outbound_partial_starts_at_the_snap_with_exact_prefix_costs)
{
    const GeometryFacade facade;
    const RoadLabel label{{0, true}, {2}, {4}, RoadPosition{1, .25, point(15000), {7}, {31}}};
    const auto geometry = materializeRoadGeometry(facade, {&label, 1}, Direction::Outbound, 2);
    BOOST_REQUIRE(geometry.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(geometry.Segments.size(), 2);
    const auto &first = geometry.Segments.front();
    BOOST_CHECK_EQUAL(first.SegmentIndex, 1);
    checkPoint(first.First, 15000, .25, 2, 4);
    checkPoint(first.Last, 24000, 1., 15, 73);
    checkPoint(geometry.Segments.back().Last, 36000, 1., 21, 113);

    const auto clipped = clipRoadSegment(first, EdgeDuration{27});
    BOOST_REQUIRE(clipped);
    checkPoint(clipped->First, 15000, .25, 2, 4);
    checkPoint(clipped->Last, 18000, .5, 2. + 13. / 3., 27);
}

BOOST_AUTO_TEST_CASE(outbound_reverse_snap_uses_canonical_forward_segment_index)
{
    const GeometryFacade facade;
    const RoadLabel label{{0, false}, {5}, {9}, RoadPosition{0, .75, point(9000), {3}, {15}}};
    const auto geometry = materializeRoadGeometry(facade, {&label, 1}, Direction::Outbound, 1);
    BOOST_REQUIRE(geometry.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(geometry.Segments.size(), 1);
    const auto &segment = geometry.Segments.front();
    BOOST_CHECK_EQUAL(segment.SegmentIndex, 0);
    checkPoint(segment.First, 9000, .75, 5, 9);
    checkPoint(segment.Last, 0, 0., 11, 64);
}

BOOST_AUTO_TEST_CASE(inbound_network_label_decreases_in_legal_road_order)
{
    const GeometryFacade facade;
    const RoadLabel label{{0, false}, {54}, {260}};
    const auto geometry = materializeRoadGeometry(facade, {&label, 1}, Direction::Inbound, 3);
    BOOST_REQUIRE(geometry.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(geometry.Segments.size(), 3);
    const auto &last = geometry.Segments.back();
    BOOST_CHECK_EQUAL(geometry.Segments.front().SegmentIndex, 2);
    BOOST_CHECK_EQUAL(last.SegmentIndex, 0);
    checkPoint(last.First, 12000, 1., 17, 90);
    checkPoint(last.Last, 0, 0., 8, 20);

    const auto clipped = clipRoadSegment(last, EdgeDuration{55});
    BOOST_REQUIRE(clipped);
    checkPoint(clipped->First, 6000, .5, 12.5, 55);
    checkPoint(clipped->Last, 0, 0., 8, 20);
    BOOST_CHECK(!clipRoadSegment(last, EdgeDuration{19}));
}

BOOST_AUTO_TEST_CASE(inbound_partial_trims_after_snap_not_before_it)
{
    const GeometryFacade facade;
    const RoadLabel label{{0, false}, {3}, {4}, RoadPosition{1, .25, point(15000), {23}, {91}}};
    const auto geometry = materializeRoadGeometry(facade, {&label, 1}, Direction::Inbound, 2);
    BOOST_REQUIRE(geometry.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(geometry.Segments.size(), 2);
    checkPoint(geometry.Segments.front().First, 36000, 1., 33, 145);
    checkPoint(geometry.Segments.front().Last, 24000, 0., 26, 95);
    checkPoint(geometry.Segments.back().First, 24000, 1., 26, 95);
    checkPoint(geometry.Segments.back().Last, 15000, .25, 3, 4);
}

BOOST_AUTO_TEST_CASE(reentry_keeps_the_road_before_the_initial_snap)
{
    const GeometryFacade facade;
    const std::array labels{
        RoadLabel{{0, true}, {0}, {0}, RoadPosition{1, .25, point(15000), {5}, {25}}},
        RoadLabel{{0, true}, {40}, {170}}};
    const auto geometry = materializeRoadGeometry(facade, labels, Direction::Outbound, 5);
    BOOST_REQUIRE(geometry.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(geometry.Segments.size(), 5);
    BOOST_CHECK_EQUAL(geometry.Segments[0].SegmentIndex, 1);
    BOOST_CHECK_EQUAL(geometry.Segments[2].SegmentIndex, 0);
    checkPoint(geometry.Segments[2].First, 0, 0., 40, 170);
    checkPoint(geometry.Segments[2].Last, 12000, 1., 48, 230);
    BOOST_CHECK(clipRoadSegment(geometry.Segments[2], EdgeDuration{200}));
}

BOOST_AUTO_TEST_CASE(over_cutoff_alternative_and_equal_weight_labels_keep_input_order)
{
    const GeometryFacade facade;
    const std::array labels{RoadLabel{{0, true}, {8}, {300}},
                            RoadLabel{{0, true}, {14}, {25}},
                            RoadLabel{{0, true}, {8}, {20}},
                            RoadLabel{{0, false}, {20}, {5}}};
    const auto geometry = materializeRoadGeometry(facade, labels, Direction::Outbound, 12);
    BOOST_REQUIRE(geometry.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(geometry.Segments.size(), 12);
    const auto &competitor = geometry.Segments[0];
    const auto &faster = geometry.Segments[3];
    const auto &equal_weight = geometry.Segments[6];
    const auto &opposite = geometry.Segments.back();
    BOOST_CHECK_EQUAL(competitor.Geometry, opposite.Geometry);
    BOOST_CHECK_EQUAL(competitor.SegmentIndex, opposite.SegmentIndex);
    checkPoint(competitor.First, 0, 0., 8, 300);
    checkPoint(faster.First, 0, 0., 14, 25);
    checkPoint(equal_weight.First, 0, 0., 8, 20);
    BOOST_CHECK(!clipRoadSegment(competitor, EdgeDuration{100}));
    BOOST_CHECK(clipRoadSegment(faster, EdgeDuration{100}));
}

BOOST_AUTO_TEST_CASE(clipping_includes_an_endpoint_exactly_at_the_cutoff)
{
    const RoadSegment segment{0, 0, {point(0), 0., 2., 10.}, {point(1000), 1., 4., 20.}};
    const auto at_start = clipRoadSegment(segment, EdgeDuration{10});
    BOOST_REQUIRE(at_start);
    checkPoint(at_start->Last, 0, 0., 2, 10);
    const auto at_end = clipRoadSegment(segment, EdgeDuration{20});
    BOOST_REQUIRE(at_end);
    checkPoint(at_end->Last, 1000, 1., 4, 20);
    const RoadSegment constant{0, 0, {point(0), 0., 2., 10.}, {point(1000), 1., 4., 10.}};
    const auto plateau = clipRoadSegment(constant, EdgeDuration{10});
    BOOST_REQUIRE(plateau);
    checkPoint(plateau->Last, 1000, 1., 4, 10);
}

BOOST_AUTO_TEST_CASE(clipping_crosses_the_antimeridian_not_greenwich)
{
    const RoadSegment segment{
        0, 0, {point(179000000), 0., 0., 0.}, {point(-179000000), 1., 20., 200.}};
    const auto clipped = clipRoadSegment(segment, EdgeDuration{150});
    BOOST_REQUIRE(clipped);
    checkPoint(clipped->Last, -179500000, .75, 15, 150);
}

BOOST_AUTO_TEST_CASE(outbound_does_not_cross_a_closed_segment_and_inbound_can_end_before_it)
{
    GeometryFacade facade;
    facade.closeForwardSegment(1);

    const RoadLabel network{{0, true}, {4}, {30}};
    const auto outbound = materializeRoadGeometry(facade, {&network, 1}, Direction::Outbound, 2);
    BOOST_REQUIRE(outbound.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(outbound.Segments.size(), 1);
    checkPoint(outbound.Segments[0].Last, 12000, 1., 12, 90);
    const auto over_limit = materializeRoadGeometry(facade, {&network, 1}, Direction::Outbound, 1);
    BOOST_CHECK(over_limit.Error == GeometryError::SegmentLimitReached);
    BOOST_CHECK(over_limit.Segments.empty());

    const auto inbound = materializeRoadGeometry(facade, {&network, 1}, Direction::Inbound, 2);
    BOOST_REQUIRE(inbound.Error == GeometryError::None);
    BOOST_CHECK(inbound.Segments.empty());

    const RoadLabel snap{{0, true}, {0}, {0}, RoadPosition{0, .5, point(6000), {4}, {30}}};
    const auto partial = materializeRoadGeometry(facade, {&snap, 1}, Direction::Inbound, 1);
    BOOST_REQUIRE(partial.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(partial.Segments.size(), 1);
    checkPoint(partial.Segments[0].First, 0, 0., 4, 30);
    checkPoint(partial.Segments[0].Last, 6000, .5, 0, 0);
}

BOOST_AUTO_TEST_CASE(budget_exhaustion_never_returns_partial_output)
{
    const GeometryFacade facade;
    const std::array labels{RoadLabel{{0, true}, {0}, {0}}, RoadLabel{{0, false}, {1}, {1}}};
    const auto complete = materializeRoadGeometry(facade, labels, Direction::Outbound, 6);
    BOOST_REQUIRE(complete.Error == GeometryError::None);
    BOOST_CHECK_EQUAL(complete.Segments.size(), 6);
    const auto incomplete = materializeRoadGeometry(facade, labels, Direction::Outbound, 5);
    BOOST_CHECK(incomplete.Error == GeometryError::SegmentLimitReached);
    BOOST_CHECK(incomplete.Segments.empty());
}

BOOST_AUTO_TEST_CASE(inbound_preserves_signed_costs_after_turn_penalties)
{
    const GeometryFacade facade;
    const RoadLabel label{{0, true}, {30}, {190}};
    const auto geometry = materializeRoadGeometry(facade, {&label, 1}, Direction::Inbound, 3);
    BOOST_REQUIRE(geometry.Error == GeometryError::None);
    BOOST_REQUIRE_EQUAL(geometry.Segments.size(), 3);
    checkPoint(geometry.Segments.back().Last, 36000, 1., -4, -10);
    const auto clipped = clipRoadSegment(geometry.Segments.back(), EdgeDuration{0});
    BOOST_REQUIRE(clipped);
    checkPoint(clipped->First, 33000, .75, -2.5, 0.);
}

BOOST_AUTO_TEST_CASE(invalid_segment_duration_clears_preceding_output)
{
    GeometryFacade facade;
    facade.invalidateForwardDuration(1);
    const RoadLabel label{{0, true}, {0}, {0}};
    const auto geometry = materializeRoadGeometry(facade, {&label, 1}, Direction::Outbound, 3);
    BOOST_CHECK(geometry.Error == GeometryError::InvalidGeometry);
    BOOST_CHECK(geometry.Segments.empty());
}

BOOST_AUTO_TEST_CASE(invalid_snap_is_rejected)
{
    const GeometryFacade facade;
    RoadLabel label{{0, true}, {0}, {0}, RoadPosition{1, .25, point(15000), {21}, {31}}};
    const auto bad_prefix = materializeRoadGeometry(facade, {&label, 1}, Direction::Outbound, 2);
    BOOST_CHECK(bad_prefix.Error == GeometryError::InvalidLabel);
    BOOST_CHECK(bad_prefix.Segments.empty());
    label.Position->Fraction = std::numeric_limits<double>::quiet_NaN();
    const auto bad_fraction = materializeRoadGeometry(facade, {&label, 1}, Direction::Outbound, 2);
    BOOST_CHECK(bad_fraction.Error == GeometryError::InvalidLabel);
    BOOST_CHECK(bad_fraction.Segments.empty());
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace osrm::engine::isochrone
