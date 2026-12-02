#include "engine/isochrone/search_geometry.hpp"

#include "engine/routing_algorithms/reachability.hpp"

#include "util/integer_range.hpp"

#include "mocks/mock_datafacade.hpp"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>

namespace osrm::engine::isochrone
{
namespace
{

using routing_algorithms::ReachabilitySearchResult;
using routing_algorithms::ReachabilitySearchStatus;
using util::Coordinate;

constexpr SearchGeometryLimits LIMITS{100, 100, 100};

Coordinate point(const int lon) { return {FixedLongitude{lon}, FixedLatitude{0}}; }

class AdapterFacade final : public test::MockBaseDataFacade
{
  public:
    AdapterFacade()
    {
        for (unsigned segment = 0; segment < 3; ++segment)
        {
            m_weights[segment] = SegmentWeight{10};
            m_durations[segment] = SegmentDuration{100};
            m_reverse_weights[segment] = SegmentWeight{12};
            m_reverse_durations[segment] = SegmentDuration{120};
        }
    }

    bool ExcludeNode(const NodeID node) const override { return node == ExcludedNode; }

    GeometryID GetGeometryIndex(const NodeID node) const override
    {
        ++GeometryLookups;
        return {node / 2, node % 2 == 0};
    }

    Coordinate GetCoordinateOfNode(const NodeID node) const override
    { return point(static_cast<int>(node) * 10000); }

    WeightForwardRange GetUncompressedForwardWeights(const PackedGeometryID /*id*/) const override
    { return {m_weights.begin(), m_weights.end()}; }
    DurationForwardRange
    GetUncompressedForwardDurations(const PackedGeometryID /*id*/) const override
    { return {m_durations.begin(), m_durations.end()}; }
    WeightReverseRange GetUncompressedReverseWeights(const PackedGeometryID /*id*/) const override
    {
        return WeightReverseRange(
            WeightForwardRange(m_reverse_weights.begin(), m_reverse_weights.end()));
    }
    DurationReverseRange
    GetUncompressedReverseDurations(const PackedGeometryID /*id*/) const override
    {
        return DurationReverseRange(
            DurationForwardRange(m_reverse_durations.begin(), m_reverse_durations.end()));
    }

    unsigned GetNumberOfNodes() const { return 1; }
    auto GetBorderEdgeRange(const LevelID level, const NodeID node) const
    {
        BOOST_CHECK_EQUAL(level, 0);
        BOOST_CHECK_EQUAL(node, 0);
        return util::irange<EdgeID>(0, 1);
    }
    bool IsForwardEdge(EdgeID) const { return true; }
    bool IsBackwardEdge(EdgeID) const { return true; }
    NodeID GetTarget(EdgeID) const { return 0; }
    customizer::EdgeBasedGraphEdgeData GetEdgeData(EdgeID) const { return {0}; }
    EdgeWeight GetNodeWeight(NodeID) const { return {30}; }
    EdgeDuration GetNodeDuration(NodeID) const { return {300}; }

    NodeID ExcludedNode = SPECIAL_NODEID;
    mutable unsigned GeometryLookups = 0;

  private:
    std::array<std::uint64_t, 2> m_weight_storage{};
    std::array<std::uint64_t, 2> m_duration_storage{};
    std::array<std::uint64_t, 2> m_reverse_weight_storage{};
    std::array<std::uint64_t, 2> m_reverse_duration_storage{};
    extractor::SegmentDataView::SegmentWeightVector m_weights{
        util::vector_view<std::uint64_t>(m_weight_storage.data(), m_weight_storage.size()), 3};
    extractor::SegmentDataView::SegmentDurationVector m_durations{
        util::vector_view<std::uint64_t>(m_duration_storage.data(), m_duration_storage.size()), 3};
    extractor::SegmentDataView::SegmentWeightVector m_reverse_weights{
        util::vector_view<std::uint64_t>(m_reverse_weight_storage.data(),
                                         m_reverse_weight_storage.size()),
        3};
    extractor::SegmentDataView::SegmentDurationVector m_reverse_durations{
        util::vector_view<std::uint64_t>(m_reverse_duration_storage.data(),
                                         m_reverse_duration_storage.size()),
        3};
};

PhantomNode makeSnap(const bool forward_source = true,
                     const bool forward_target = true,
                     const bool reverse_source = false,
                     const bool reverse_target = false)
{
    const extractor::EdgeBasedNodeSegment segment{{0, true}, {1, true}, 1, 2, 1, true};
    return PhantomNode{segment,
                       {1, false},
                       {4},
                       {9},
                       {10},
                       {12},
                       {0},
                       {0},
                       {0},
                       {0},
                       {27},
                       {92},
                       {100},
                       {120},
                       forward_source,
                       forward_target,
                       reverse_source,
                       reverse_target,
                       point(12500),
                       point(12500),
                       0};
}

void checkError(const SearchGeometry &result, const SearchGeometryError error)
{
    BOOST_CHECK(result.Error == error);
    BOOST_CHECK(result.Segments.empty());
    BOOST_CHECK(result.Approaches.empty());
}

} // namespace

BOOST_AUTO_TEST_SUITE(isochrone_search_geometry)

BOOST_AUTO_TEST_CASE(incomplete_search_is_rejected_before_touching_the_facade)
{
    const AdapterFacade facade;
    const auto snap = makeSnap();
    ReachabilitySearchResult search{
        {{0, {2}, {10}}}, {}, ReachabilitySearchStatus::SearchNodeLimitReached};
    checkError(
        materializeSearchGeometry(facade, search, {&snap, 1}, Direction::Outbound, {100}, LIMITS),
        SearchGeometryError::SearchNodeLimitReached);
    search.status = ReachabilitySearchStatus::ArithmeticOverflow;
    checkError(
        materializeSearchGeometry(facade, search, {&snap, 1}, Direction::Inbound, {100}, LIMITS),
        SearchGeometryError::SearchArithmeticOverflow);
    BOOST_CHECK_EQUAL(facade.GeometryLookups, 0);
}

BOOST_AUTO_TEST_CASE(outbound_partials_cover_only_the_legal_side_and_preserve_network_reentry)
{
    const AdapterFacade facade;
    const auto snap = makeSnap();
    const ReachabilitySearchResult search{{{0, {50}, {150}}}, {}};
    const auto result =
        materializeSearchGeometry(facade, search, {&snap, 1}, Direction::Outbound, {200}, LIMITS);
    BOOST_REQUIRE(result.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(result.Segments.size(), 5);
    BOOST_CHECK_EQUAL(result.Segments[0].SegmentIndex, 0);
    BOOST_CHECK_EQUAL(result.Segments[0].First.Duration, 150.);
    BOOST_CHECK_EQUAL(result.Segments[3].SegmentIndex, 1);
    BOOST_CHECK_EQUAL(result.Segments[3].First.Coordinate.lon, FixedLongitude{12500});
    BOOST_CHECK_CLOSE_FRACTION(result.Segments[3].First.Fraction, .25, 1e-12);
    BOOST_CHECK_EQUAL(result.Segments[3].First.Duration, 0.);
    BOOST_CHECK_EQUAL(result.Segments[3].Last.Duration, 73.);
    BOOST_CHECK_EQUAL(result.Segments[3].Last.Weight, 6.);
    BOOST_CHECK_EQUAL(result.Segments.back().Last.Duration, 173.);
    BOOST_CHECK(result.Approaches.empty());
}

BOOST_AUTO_TEST_CASE(inbound_reverse_target_uses_its_own_prefix_and_keeps_legal_order)
{
    const AdapterFacade facade;
    const auto snap = makeSnap(false, false, false, true);
    const auto result =
        materializeSearchGeometry(facade, {}, {&snap, 1}, Direction::Inbound, {150}, LIMITS);
    BOOST_REQUIRE(result.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(result.Segments.size(), 2);
    BOOST_CHECK_EQUAL(result.Segments.front().SegmentIndex, 2);
    BOOST_CHECK_EQUAL(result.Segments.front().First.Coordinate.lon, FixedLongitude{30000});
    BOOST_CHECK_EQUAL(result.Segments.front().First.Duration, 212.);
    BOOST_CHECK_EQUAL(result.Segments.back().SegmentIndex, 1);
    BOOST_CHECK_EQUAL(result.Segments.back().First.Duration, 92.);
    BOOST_CHECK_EQUAL(result.Segments.back().First.Weight, 9.);
    BOOST_CHECK_EQUAL(result.Segments.back().Last.Coordinate.lon, FixedLongitude{12500});
    BOOST_CHECK_CLOSE_FRACTION(result.Segments.back().Last.Fraction, .25, 1e-12);
    BOOST_CHECK_EQUAL(result.Segments.back().Last.Duration, 0.);
}

BOOST_AUTO_TEST_CASE(native_search_seeds_and_reentry_reach_the_adapter_in_both_directions)
{
    const AdapterFacade facade;
    const PhantomNodeCandidates endpoints{makeSnap()};
    SearchEngineData<routing_algorithms::mld::Algorithm> working_data;
    constexpr EdgeDuration cutoff{100};
    const auto outbound = routing_algorithms::mld::reachabilitySearch<true>(
        working_data, facade, endpoints, cutoff, 1);
    BOOST_REQUIRE(outbound.isComplete());
    BOOST_CHECK(outbound.nodes.empty());
    BOOST_REQUIRE_EQUAL(outbound.competitors.size(), 1);
    const auto outbound_geometry =
        materializeSearchGeometry(facade, outbound, endpoints, Direction::Outbound, cutoff, LIMITS);
    BOOST_REQUIRE(outbound_geometry.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(outbound_geometry.Segments.size(), 5);
    BOOST_CHECK_EQUAL(outbound_geometry.Segments[0].First.Duration, 173.);
    BOOST_CHECK_EQUAL(outbound_geometry.Segments[0].First.Weight, 16.);
    BOOST_CHECK_EQUAL(outbound_geometry.Segments[3].First.Duration, 0.);

    const auto inbound = routing_algorithms::mld::reachabilitySearch<false>(
        working_data, facade, endpoints, cutoff, 1);
    BOOST_REQUIRE(inbound.isComplete());
    BOOST_CHECK(inbound.nodes.empty());
    BOOST_REQUIRE_EQUAL(inbound.competitors.size(), 1);
    const auto inbound_geometry =
        materializeSearchGeometry(facade, inbound, endpoints, Direction::Inbound, cutoff, LIMITS);
    BOOST_REQUIRE(inbound_geometry.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(inbound_geometry.Segments.size(), 5);
    BOOST_CHECK_EQUAL(inbound_geometry.Segments[0].First.Duration, 427.);
    BOOST_CHECK_EQUAL(inbound_geometry.Segments[2].Last.Duration, 127.);
    BOOST_CHECK_EQUAL(inbound_geometry.Segments[2].Last.Weight, 14.);
    BOOST_CHECK_EQUAL(inbound_geometry.Segments.back().Last.Duration, 0.);
}

BOOST_AUTO_TEST_CASE(outbound_keeps_over_cutoff_competitors_for_the_same_physical_road)
{
    const AdapterFacade facade;
    const ReachabilitySearchResult search{{{0, {50}, {10}}}, {{1, {1}, {500}}, {2, {1}, {500}}}};
    const auto result =
        materializeSearchGeometry(facade, search, {}, Direction::Outbound, {50}, LIMITS);
    BOOST_REQUIRE(result.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(result.Segments.size(), 6);
    for (const auto &segment : result.Segments)
        BOOST_CHECK_EQUAL(segment.Geometry, 0);
    BOOST_CHECK_EQUAL(result.Segments[0].First.Weight, 50.);
    BOOST_CHECK_EQUAL(result.Segments[3].First.Weight, 1.);
    BOOST_CHECK_EQUAL(result.Segments[3].First.Duration, 500.);
}

BOOST_AUTO_TEST_CASE(inbound_suffix_can_reach_the_cutoff_when_all_network_starts_are_outside)
{
    const AdapterFacade facade;
    const ReachabilitySearchResult search{{}, {{0, {50}, {350}}, {1, {1}, {500}}, {2, {1}, {501}}}};
    const auto result =
        materializeSearchGeometry(facade, search, {}, Direction::Inbound, {100}, LIMITS);
    BOOST_REQUIRE(result.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(result.Segments.size(), 6);
    BOOST_CHECK_EQUAL(result.Segments[0].First.Duration, 350.);
    BOOST_CHECK_EQUAL(result.Segments[2].Last.Duration, 50.);
    BOOST_CHECK_EQUAL(result.Segments[3].First.Duration, 500.);
    BOOST_CHECK_EQUAL(result.Segments[5].Last.Duration, 140.);
}

BOOST_AUTO_TEST_CASE(inbound_includes_a_suffix_exactly_at_the_cutoff)
{
    const AdapterFacade facade;
    const ReachabilitySearchResult search{{}, {{0, {50}, {400}}}};
    const auto result =
        materializeSearchGeometry(facade, search, {}, Direction::Inbound, {100}, {1, 3, 3});
    BOOST_REQUIRE(result.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(result.Segments.size(), 3);
    BOOST_CHECK_EQUAL(result.Segments.back().Last.Duration, 100.);
}

BOOST_AUTO_TEST_CASE(approach_cost_is_kept_separately_and_applied_at_the_snap)
{
    const AdapterFacade facade;
    auto snap = makeSnap(true, true, true, true);
    snap.input_location = point(12000);
    snap.approach_duration = {60};
    snap.approach_weight = {9};
    snap.approach_distance = {10};
    const auto outbound =
        materializeSearchGeometry(facade, {}, {&snap, 1}, Direction::Outbound, {20}, LIMITS);
    BOOST_REQUIRE(outbound.Error == SearchGeometryError::None);
    BOOST_CHECK(outbound.Segments.empty());
    BOOST_REQUIRE_EQUAL(outbound.Approaches.size(), 1);
    BOOST_CHECK_EQUAL(outbound.Approaches[0].First.Coordinate.lon, FixedLongitude{12000});
    BOOST_CHECK_EQUAL(outbound.Approaches[0].Last.Duration, 60.);

    const auto inbound =
        materializeSearchGeometry(facade, {}, {&snap, 1}, Direction::Inbound, {65}, LIMITS);
    BOOST_REQUIRE(inbound.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(inbound.Approaches.size(), 1);
    BOOST_REQUIRE_EQUAL(inbound.Segments.size(), 4);
    BOOST_CHECK_EQUAL(inbound.Approaches[0].First.Coordinate.lon, FixedLongitude{12500});
    BOOST_CHECK_EQUAL(inbound.Approaches[0].First.Duration, 60.);
    BOOST_CHECK_EQUAL(inbound.Approaches[0].Last.Duration, 0.);
    BOOST_CHECK_EQUAL(inbound.Segments[1].Last.Duration, 60.);
    BOOST_CHECK_EQUAL(inbound.Segments[1].Last.Weight, 9.);
}

BOOST_AUTO_TEST_CASE(over_cutoff_snap_remains_a_competitor_on_a_reachable_road)
{
    const AdapterFacade facade;
    auto snap = makeSnap();
    snap.approach_duration = {60};
    const ReachabilitySearchResult search{{{0, {40}, {10}}}, {}};
    const auto result =
        materializeSearchGeometry(facade, search, {&snap, 1}, Direction::Outbound, {20}, LIMITS);
    BOOST_REQUIRE(result.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(result.Segments.size(), 5);
    BOOST_CHECK_EQUAL(result.Segments[3].First.Duration, 60.);
    BOOST_CHECK_EQUAL(result.Segments[3].First.Weight, 0.);
}

BOOST_AUTO_TEST_CASE(snap_validity_and_exclusion_match_the_search_direction)
{
    AdapterFacade facade;
    const auto snap = makeSnap(false, true, true, false);
    facade.ExcludedNode = 1;
    const auto outbound =
        materializeSearchGeometry(facade, {}, {&snap, 1}, Direction::Outbound, {100}, LIMITS);
    BOOST_REQUIRE(outbound.Error == SearchGeometryError::None);
    BOOST_CHECK(outbound.Segments.empty());
    BOOST_CHECK(outbound.Approaches.empty());
    const auto inbound =
        materializeSearchGeometry(facade, {}, {&snap, 1}, Direction::Inbound, {100}, LIMITS);
    BOOST_REQUIRE(inbound.Error == SearchGeometryError::None);
    BOOST_REQUIRE_EQUAL(inbound.Segments.size(), 2);
    BOOST_CHECK_EQUAL(inbound.Segments.back().Last.Duration, 0.);
}

BOOST_AUTO_TEST_CASE(each_limit_is_inclusive_and_exhaustion_returns_no_partial_output)
{
    const AdapterFacade facade;
    auto snap = makeSnap();
    snap.approach_duration = {10};
    const ReachabilitySearchResult search{{}, {{2, {50}, {400}}}};
    const auto materialize = [&](const SearchGeometryLimits &limits)
    {
        return materializeSearchGeometry(
            facade, search, {&snap, 1}, Direction::Inbound, {100}, limits);
    };
    checkError(materialize({1, 3, 5}), SearchGeometryError::InputLimitReached);
    BOOST_CHECK_EQUAL(facade.GeometryLookups, 0);
    checkError(materialize({2, 2, 5}), SearchGeometryError::ProbeLimitReached);
    checkError(materialize({2, 3, 4}), SearchGeometryError::MaterializationLimitReached);
    const auto result = materialize({2, 3, 5});
    BOOST_REQUIRE(result.Error == SearchGeometryError::None);
    BOOST_CHECK_EQUAL(result.Segments.size(), 5);
    BOOST_CHECK_EQUAL(result.Approaches.size(), 1);
}

BOOST_AUTO_TEST_CASE(invalid_cutoff_or_snap_is_not_a_success)
{
    const AdapterFacade facade;
    auto snap = makeSnap();
    checkError(materializeSearchGeometry(facade, {}, {&snap, 1}, Direction::Outbound, {-1}, LIMITS),
               SearchGeometryError::InvalidCutoff);
    snap.fwd_segment_position = 3;
    checkError(
        materializeSearchGeometry(facade, {}, {&snap, 1}, Direction::Outbound, {100}, LIMITS),
        SearchGeometryError::InvalidGeometry);
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace osrm::engine::isochrone
