#include <boost/test/unit_test.hpp>

#include "coordinates.hpp"
#include "fixture.hpp"
#include "waypoint_check.hpp"

#include "osrm/table_parameters.hpp"

#include "storage/storage_config.hpp"
#include "engine/api/table_parameters.hpp"
#include "engine/datafacade_provider.hpp"
#include "engine/routing_algorithms/many_to_many.hpp"
#include "engine/search_engine_data.hpp"
#include "osrm/coordinate.hpp"
#include "osrm/json_container.hpp"
#include "osrm/osrm.hpp"
#include "osrm/status.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

osrm::Status run_table_json(const osrm::OSRM &osrm,
                            const osrm::TableParameters &params,
                            osrm::json::Object &json_result,
                            bool use_json_only_api)
{
    if (use_json_only_api)
    {
        return osrm.Table(params, json_result);
    }
    osrm::engine::api::ResultT result = osrm::json::Object();
    auto rc = osrm.Table(params, result);
    json_result = std::get<osrm::json::Object>(result);
    return rc;
}

BOOST_AUTO_TEST_SUITE(table)

void test_table_three_coords_one_source_one_dest_matrix(bool use_json_only_api)
{
    using namespace osrm;

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/ch/monaco.osrm");

    TableParameters params;
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.sources.push_back(0);
    params.destinations.push_back(2);
    params.annotations = TableParameters::AnnotationsType::All;

    json::Object json_result;
    const auto rc = run_table_json(osrm, params, json_result, use_json_only_api);

    BOOST_CHECK(rc == Status::Ok || rc == Status::Error);
    const auto code = std::get<json::String>(json_result.values.at("code")).value;
    BOOST_CHECK_EQUAL(code, "Ok");

    // check that returned durations error is expected size and proportions
    // this test expects a 1x1 matrix
    const auto &durations_array = std::get<json::Array>(json_result.values.at("durations")).values;
    BOOST_CHECK_EQUAL(durations_array.size(), params.sources.size());
    for (unsigned int i = 0; i < durations_array.size(); i++)
    {
        const auto durations_matrix = std::get<json::Array>(durations_array[i]).values;
        BOOST_CHECK_EQUAL(durations_matrix.size(),
                          params.sources.size() * params.destinations.size());
    }

    // check that returned distances error is expected size and proportions
    // this test expects a 1x1 matrix
    const auto &distances_array = std::get<json::Array>(json_result.values.at("distances")).values;
    BOOST_CHECK_EQUAL(distances_array.size(), params.sources.size());
    for (unsigned int i = 0; i < distances_array.size(); i++)
    {
        const auto distances_matrix = std::get<json::Array>(distances_array[i]).values;
        BOOST_CHECK_EQUAL(distances_matrix.size(),
                          params.sources.size() * params.destinations.size());
    }

    // check destinations array of waypoint objects
    const auto &destinations_array =
        std::get<json::Array>(json_result.values.at("destinations")).values;
    BOOST_CHECK_EQUAL(destinations_array.size(), params.destinations.size());
    for (const auto &destination : destinations_array)
    {
        BOOST_CHECK(waypoint_check(destination));
    }
    // check sources array of waypoint objects
    const auto &sources_array = std::get<json::Array>(json_result.values.at("sources")).values;
    BOOST_CHECK_EQUAL(sources_array.size(), params.sources.size());
    for (const auto &source : sources_array)
    {
        BOOST_CHECK(waypoint_check(source));
    }
}
BOOST_AUTO_TEST_CASE(test_table_three_coords_one_source_one_dest_matrix_old_api)
{ test_table_three_coords_one_source_one_dest_matrix(true); }
BOOST_AUTO_TEST_CASE(test_table_three_coords_one_source_one_dest_matrix_new_api)
{ test_table_three_coords_one_source_one_dest_matrix(false); }

void test_table_three_coords_one_source_one_dest_matrix_no_waypoints(bool use_json_only_api)
{
    using namespace osrm;

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/ch/monaco.osrm");

    TableParameters params;
    params.skip_waypoints = true;
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.sources.push_back(0);
    params.destinations.push_back(2);
    params.annotations = TableParameters::AnnotationsType::All;

    json::Object json_result;
    const auto rc = run_table_json(osrm, params, json_result, use_json_only_api);

    BOOST_CHECK(rc == Status::Ok || rc == Status::Error);
    const auto code = std::get<json::String>(json_result.values.at("code")).value;
    BOOST_CHECK_EQUAL(code, "Ok");

    // check that returned durations error is expected size and proportions
    // this test expects a 1x1 matrix
    const auto &durations_array = std::get<json::Array>(json_result.values.at("durations")).values;
    BOOST_CHECK_EQUAL(durations_array.size(), params.sources.size());
    for (unsigned int i = 0; i < durations_array.size(); i++)
    {
        const auto durations_matrix = std::get<json::Array>(durations_array[i]).values;
        BOOST_CHECK_EQUAL(durations_matrix.size(),
                          params.sources.size() * params.destinations.size());
    }

    // check that returned distances error is expected size and proportions
    // this test expects a 1x1 matrix
    const auto &distances_array = std::get<json::Array>(json_result.values.at("distances")).values;
    BOOST_CHECK_EQUAL(distances_array.size(), params.sources.size());
    for (unsigned int i = 0; i < distances_array.size(); i++)
    {
        const auto distances_matrix = std::get<json::Array>(distances_array[i]).values;
        BOOST_CHECK_EQUAL(distances_matrix.size(),
                          params.sources.size() * params.destinations.size());
    }

    // waypoint arrays should be missing
    BOOST_CHECK(!json_result.values.contains("destinations"));
    BOOST_CHECK(!json_result.values.contains("sources"));
}
BOOST_AUTO_TEST_CASE(test_table_three_coords_one_source_one_dest_matrix_no_waypoints_old_api)
{ test_table_three_coords_one_source_one_dest_matrix_no_waypoints(true); }
BOOST_AUTO_TEST_CASE(test_table_three_coords_one_source_one_dest_matrix_no_waypoints_new_api)
{ test_table_three_coords_one_source_one_dest_matrix_no_waypoints(false); }

void test_table_three_coords_one_source_matrix(bool use_json_only_api)
{
    using namespace osrm;

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/ch/monaco.osrm");

    TableParameters params;
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.sources.push_back(0);
    engine::api::ResultT result = json::Object();

    json::Object json_result;
    const auto rc = run_table_json(osrm, params, json_result, use_json_only_api);

    BOOST_CHECK(rc == Status::Ok || rc == Status::Error);
    const auto code = std::get<json::String>(json_result.values.at("code")).value;
    BOOST_CHECK_EQUAL(code, "Ok");

    // check that returned durations error is expected size and proportions
    // this test expects a 1x3 matrix
    const auto &durations_array = std::get<json::Array>(json_result.values.at("durations")).values;
    BOOST_CHECK_EQUAL(durations_array.size(), params.sources.size());
    for (unsigned int i = 0; i < durations_array.size(); i++)
    {
        const auto durations_matrix = std::get<json::Array>(durations_array[i]).values;
        BOOST_CHECK_EQUAL(std::get<json::Number>(durations_matrix[i]).value, 0);
        BOOST_CHECK_EQUAL(durations_matrix.size(),
                          params.sources.size() * params.coordinates.size());
    }
    // check destinations array of waypoint objects
    const auto &destinations_array =
        std::get<json::Array>(json_result.values.at("destinations")).values;
    BOOST_CHECK_EQUAL(destinations_array.size(), params.coordinates.size());
    for (const auto &destination : destinations_array)
    {
        BOOST_CHECK(waypoint_check(destination));
    }
    // check sources array of waypoint objects
    const auto &sources_array = std::get<json::Array>(json_result.values.at("sources")).values;
    BOOST_CHECK_EQUAL(sources_array.size(), params.sources.size());
    for (const auto &source : sources_array)
    {
        BOOST_CHECK(waypoint_check(source));
    }
}
BOOST_AUTO_TEST_CASE(test_table_three_coords_one_source_matrix_old_api)
{ test_table_three_coords_one_source_matrix(true); }
BOOST_AUTO_TEST_CASE(test_table_three_coords_one_source_matrix_new_api)
{ test_table_three_coords_one_source_matrix(false); }

void test_table_three_coordinates_matrix(bool use_json_only_api)
{
    using namespace osrm;

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/ch/monaco.osrm");

    TableParameters params;
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.annotations = TableParameters::AnnotationsType::Duration;

    json::Object json_result;
    const auto rc = run_table_json(osrm, params, json_result, use_json_only_api);

    BOOST_CHECK(rc == Status::Ok || rc == Status::Error);
    const auto code = std::get<json::String>(json_result.values.at("code")).value;
    BOOST_CHECK_EQUAL(code, "Ok");

    // check that returned durations error is expected size and proportions
    // this test expects a 3x3 matrix
    const auto &durations_array = std::get<json::Array>(json_result.values.at("durations")).values;
    BOOST_CHECK_EQUAL(durations_array.size(), params.coordinates.size());
    for (unsigned int i = 0; i < durations_array.size(); i++)
    {
        const auto durations_matrix = std::get<json::Array>(durations_array[i]).values;
        BOOST_CHECK_EQUAL(std::get<json::Number>(durations_matrix[i]).value, 0);
        BOOST_CHECK_EQUAL(durations_matrix.size(), params.coordinates.size());
    }
    const auto &destinations_array =
        std::get<json::Array>(json_result.values.at("destinations")).values;
    for (const auto &destination : destinations_array)
    {
        BOOST_CHECK(waypoint_check(destination));
    }
    const auto &sources_array = std::get<json::Array>(json_result.values.at("sources")).values;
    BOOST_CHECK_EQUAL(sources_array.size(), params.coordinates.size());
    for (const auto &source : sources_array)
    {
        BOOST_CHECK(waypoint_check(source));
    }
}
BOOST_AUTO_TEST_CASE(test_table_three_coordinates_matrix_old_api)
{ test_table_three_coordinates_matrix(true); }
BOOST_AUTO_TEST_CASE(test_table_three_coordinates_matrix_new_api)
{ test_table_three_coordinates_matrix(false); }

// See https://github.com/Project-OSRM/osrm-backend/pull/3992
void test_table_no_segment_for_some_coordinates(bool use_json_only_api)
{
    using namespace osrm;

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/ch/monaco.osrm");

    TableParameters params;
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    // resembles query option: `&radiuses=0;`
    params.radiuses.push_back(std::make_optional(0.));
    params.radiuses.push_back(std::nullopt);

    json::Object json_result;
    const auto rc = run_table_json(osrm, params, json_result, use_json_only_api);

    BOOST_CHECK(rc == Status::Error);
    const auto code = std::get<json::String>(json_result.values.at("code")).value;
    BOOST_CHECK_EQUAL(code, "NoSegment");
    const auto message = std::get<json::String>(json_result.values.at("message")).value;
    BOOST_CHECK_EQUAL(message, "Could not find a matching segment for coordinate 0");
}
BOOST_AUTO_TEST_CASE(test_table_no_segment_for_some_coordinates_old_api)
{ test_table_no_segment_for_some_coordinates(true); }
BOOST_AUTO_TEST_CASE(test_table_no_segment_for_some_coordinates_new_api)
{ test_table_no_segment_for_some_coordinates(false); }

BOOST_AUTO_TEST_CASE(test_table_serialiaze_fb)
{
    using namespace osrm;

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/ch/monaco.osrm");

    TableParameters params;
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.sources.push_back(0);
    params.destinations.push_back(2);
    params.annotations = TableParameters::AnnotationsType::All;

    engine::api::ResultT result = flatbuffers::FlatBufferBuilder();

    const auto rc = osrm.Table(params, result);

    BOOST_CHECK(rc == Status::Ok || rc == Status::Error);

    auto &fb_result = std::get<flatbuffers::FlatBufferBuilder>(result);
    auto fb = engine::api::fbresult::GetFBResult(fb_result.GetBufferPointer());
    BOOST_CHECK(!fb->error());
    BOOST_CHECK(fb->table() != nullptr);

    // check that returned durations error is expected size and proportions
    // this test expects a 1x1 matrix
    BOOST_CHECK(fb->table()->durations() != nullptr);
    auto durations_array = fb->table()->durations();
    BOOST_CHECK_EQUAL(durations_array->size(), params.sources.size() * params.destinations.size());

    // check that returned distances error is expected size and proportions
    // this test expects a 1x1 matrix
    BOOST_CHECK(fb->table()->distances() != nullptr);
    auto distances_array = fb->table()->distances();
    BOOST_CHECK_EQUAL(distances_array->size(), params.sources.size() * params.destinations.size());

    // check destinations array of waypoint objects
    const auto &destinations_array = fb->table()->destinations();
    BOOST_CHECK_EQUAL(destinations_array->size(), params.destinations.size());
    for (const auto destination : *destinations_array)
    {
        BOOST_CHECK(waypoint_check(destination));
    }
    // check sources array of waypoint objects
    const auto &sources_array = fb->waypoints();
    BOOST_CHECK_EQUAL(sources_array->size(), params.sources.size());
    for (const auto source : *sources_array)
    {
        BOOST_CHECK(waypoint_check(source));
    }
}

BOOST_AUTO_TEST_CASE(test_table_serialiaze_fb_no_waypoints)
{
    using namespace osrm;

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/ch/monaco.osrm");

    TableParameters params;
    params.skip_waypoints = true;
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.coordinates.push_back(get_dummy_location());
    params.sources.push_back(0);
    params.destinations.push_back(2);
    params.annotations = TableParameters::AnnotationsType::All;

    engine::api::ResultT result = flatbuffers::FlatBufferBuilder();

    const auto rc = osrm.Table(params, result);

    BOOST_CHECK(rc == Status::Ok || rc == Status::Error);

    auto &fb_result = std::get<flatbuffers::FlatBufferBuilder>(result);
    auto fb = engine::api::fbresult::GetFBResult(fb_result.GetBufferPointer());
    BOOST_CHECK(!fb->error());
    BOOST_CHECK(fb->table() != nullptr);

    // check that returned durations error is expected size and proportions
    // this test expects a 1x1 matrix
    BOOST_CHECK(fb->table()->durations() != nullptr);
    auto durations_array = fb->table()->durations();
    BOOST_CHECK_EQUAL(durations_array->size(), params.sources.size() * params.destinations.size());

    // check that returned distances error is expected size and proportions
    // this test expects a 1x1 matrix
    BOOST_CHECK(fb->table()->distances() != nullptr);
    auto distances_array = fb->table()->distances();
    BOOST_CHECK_EQUAL(distances_array->size(), params.sources.size() * params.destinations.size());

    BOOST_CHECK(fb->table()->destinations() == nullptr);
    BOOST_CHECK(fb->waypoints() == nullptr);
}

namespace
{
osrm::engine::PhantomNodeCandidates get_single_phantom_candidates(
    const osrm::engine::DataFacade<osrm::engine::routing_algorithms::mld::Algorithm> &facade,
    const osrm::util::Coordinate &coord)
{
    const auto nearest = facade.NearestPhantomNodes(
        coord, 1, std::nullopt, std::nullopt, osrm::engine::Approach::UNRESTRICTED);
    BOOST_REQUIRE(!nearest.empty());
    return osrm::engine::PhantomNodeCandidates{nearest.front().phantom_node};
}

void check_mld_one_to_one_parity(
    osrm::engine::SearchEngineData<osrm::engine::routing_algorithms::mld::Algorithm> &engine_data,
    const osrm::engine::DataFacade<osrm::engine::routing_algorithms::mld::Algorithm> &facade,
    const std::vector<osrm::engine::PhantomNodeCandidates> &candidates,
    std::size_t source_index,
    std::size_t target_index,
    bool calculate_distance)
{
    namespace ra = osrm::engine::routing_algorithms;

    const auto one_to_one = ra::manyToManySearch(
        engine_data, facade, candidates, {source_index}, {target_index}, calculate_distance);
    // Passing the same target twice keeps getNodeQueryLevel identical while dispatching to
    // mld::oneToManySearch<FORWARD_DIRECTION>.
    const auto one_to_many = ra::manyToManySearch(engine_data,
                                                  facade,
                                                  candidates,
                                                  {source_index},
                                                  {target_index, target_index},
                                                  calculate_distance);

    BOOST_REQUIRE_EQUAL(one_to_one.first.size(), 1u);
    BOOST_REQUIRE_EQUAL(one_to_many.first.size(), 2u);
    BOOST_CHECK_EQUAL(one_to_one.first[0], one_to_many.first[0]);
    BOOST_CHECK_EQUAL(one_to_one.first[0], one_to_many.first[1]);

    if (calculate_distance)
    {
        BOOST_REQUIRE_EQUAL(one_to_one.second.size(), 1u);
        BOOST_REQUIRE_EQUAL(one_to_many.second.size(), 2u);
        const auto f1 = osrm::from_alias<float>(one_to_one.second[0]);
        const auto f2 = osrm::from_alias<float>(one_to_many.second[0]);
        if (one_to_many.first[0] == MAXIMAL_EDGE_DURATION || f1 == 0.0f || f2 == 0.0f)
        {
            BOOST_CHECK_EQUAL(std::bit_cast<std::uint32_t>(f1), std::bit_cast<std::uint32_t>(f2));
        }
        else
        {
            // Bidirectional search sums float EdgeDistance from both ends rather than one
            // left-to-right chain, so IEEE-754 non-associativity can differ by a few ULPs
            // (sub-millimeter on Monaco; the HTTP API rounds to 0.1 m).
            BOOST_CHECK_SMALL(f1 - f2, 0.005f);
        }
    }
    else
    {
        BOOST_CHECK(one_to_one.second.empty());
        BOOST_CHECK(one_to_many.second.empty());
    }

    // Also verify parity against oneToManySearch<REVERSE_DIRECTION>.
    const auto many_to_one = ra::manyToManySearch(engine_data,
                                                  facade,
                                                  candidates,
                                                  {source_index, source_index},
                                                  {target_index},
                                                  calculate_distance);
    BOOST_REQUIRE_EQUAL(many_to_one.first.size(), 2u);
    BOOST_CHECK_EQUAL(one_to_one.first[0], many_to_one.first[0]);
    if (calculate_distance)
    {
        BOOST_REQUIRE_EQUAL(many_to_one.second.size(), 2u);
        const auto f1 = osrm::from_alias<float>(one_to_one.second[0]);
        const auto fr = osrm::from_alias<float>(many_to_one.second[0]);
        if (many_to_one.first[0] == MAXIMAL_EDGE_DURATION || f1 == 0.0f || fr == 0.0f)
        {
            BOOST_CHECK_EQUAL(std::bit_cast<std::uint32_t>(f1), std::bit_cast<std::uint32_t>(fr));
        }
        else
        {
            BOOST_CHECK_SMALL(f1 - fr, 0.005f);
        }
    }
    else
    {
        BOOST_CHECK(many_to_one.second.empty());
    }
}
} // namespace

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_lazy_heap_allocation)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    const auto big = get_locations_in_big_component();
    const std::vector<osrm::engine::PhantomNodeCandidates> candidates = {
        get_single_phantom_candidates(*facade, big[0]),
        get_single_phantom_candidates(*facade, big[1]),
        get_single_phantom_candidates(*facade, big[2])};

    bool initially_null = false;
    bool null_after_one_to_many = false;
    bool null_after_many_to_many = false;
    bool non_null_after_one_to_one = false;

    std::thread worker(
        [&]()
        {
            osrm::engine::SearchEngineData<MLD> engine_data;
            initially_null = (engine_data.many_to_many_reverse_heap == nullptr);

            (void)ra::manyToManySearch(engine_data, *facade, candidates, {0}, {1, 2}, true);
            null_after_one_to_many = (engine_data.many_to_many_reverse_heap == nullptr);

            (void)ra::manyToManySearch(engine_data, *facade, candidates, {0, 1}, {1, 2}, true);
            null_after_many_to_many = (engine_data.many_to_many_reverse_heap == nullptr);

            (void)ra::manyToManySearch(engine_data, *facade, candidates, {0}, {1}, true);
            non_null_after_one_to_one = (engine_data.many_to_many_reverse_heap != nullptr);
        });
    worker.join();

    BOOST_CHECK(initially_null);
    BOOST_CHECK(null_after_one_to_many);
    BOOST_CHECK(null_after_many_to_many);
    BOOST_CHECK(non_null_after_one_to_one);
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_edge_cases_and_parity)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;

    // Gather base real-world candidates across big & small components and split trace.
    std::vector<Location> coords = get_locations_in_big_component();
    const auto small = get_locations_in_small_component();
    const auto split = get_split_trace_locations();
    coords.insert(coords.end(), small.begin(), small.end());
    coords.insert(coords.end(), split.begin(), split.end());
    coords.push_back(get_dummy_location());

    std::vector<osrm::engine::PhantomNodeCandidates> candidates;
    for (const auto &coord : coords)
    {
        candidates.push_back(get_single_phantom_candidates(*facade, coord));
    }

    // All pairs among real coordinates (includes same-coordinate, short, medium, long, and
    // cross-component pairs), both with and without distance calculation.
    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        for (std::size_t j = 0; j < candidates.size(); ++j)
        {
            check_mld_one_to_one_parity(engine_data, *facade, candidates, i, j, true);
            check_mld_one_to_one_parity(engine_data, *facade, candidates, i, j, false);
        }
    }

    // Same-coordinate with non-zero approach_weight (area-walk semantics, must not short-circuit
    // to 0).
    {
        auto with_approach = candidates[0];
        BOOST_REQUIRE(!with_approach.empty());
        with_approach.front().approach_weight = EdgeWeight{123};
        with_approach.front().approach_duration = EdgeDuration{123};
        with_approach.front().approach_distance = EdgeDistance{15.5f};

        const std::vector<osrm::engine::PhantomNodeCandidates> approach_candidates = {
            with_approach};
        check_mld_one_to_one_parity(engine_data, *facade, approach_candidates, 0, 0, true);
        check_mld_one_to_one_parity(engine_data, *facade, approach_candidates, 0, 0, false);

        const auto res =
            ra::manyToManySearch(engine_data, *facade, approach_candidates, {0}, {0}, true);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], EdgeDuration{246});
        BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - 31.0f, 1e-4f);
    }

    // PR #7766: Same edge-based node with target behind source (both negative graph weight and
    // zero graph weight tie resolved by order_ratio / forward_order_segment), with and without
    // non-zero approach_weight lifting path_weight above zero.
    {
        const auto base = candidates[0].front();
        BOOST_REQUIRE(base.IsValidForwardSource() || base.IsValidReverseSource());
        const bool use_forward = base.IsValidForwardSource() && base.IsValidForwardTarget();

        auto make_same_node = [&](const EdgeWeight delta_weight,
                                  const std::uint16_t order_seg,
                                  const double order_ratio,
                                  const EdgeWeight approach)
        {
            auto p = base;
            if (use_forward)
            {
                p.reverse_segment_id.enabled = false;
                p.forward_weight = EdgeWeight{50} + delta_weight;
                p.forward_weight_offset = EdgeWeight{0};
                p.forward_duration = EdgeDuration{50} + osrm::to_alias<EdgeDuration>(
                                                            osrm::from_alias<int>(delta_weight));
                p.forward_duration_offset = EdgeDuration{0};
                p.forward_order_segment = order_seg;
            }
            else
            {
                p.forward_segment_id.enabled = false;
                p.reverse_weight = EdgeWeight{50} + delta_weight;
                p.reverse_weight_offset = EdgeWeight{0};
                p.reverse_duration = EdgeDuration{50} + osrm::to_alias<EdgeDuration>(
                                                            osrm::from_alias<int>(delta_weight));
                p.reverse_duration_offset = EdgeDuration{0};
                p.reverse_order_segment = order_seg;
            }
            p.order_ratio = order_ratio;
            p.approach_weight = approach;
            p.approach_duration = osrm::to_alias<EdgeDuration>(osrm::from_alias<int>(approach));
            p.approach_distance = EdgeDistance{static_cast<float>(osrm::from_alias<int>(approach))};
            return osrm::engine::PhantomNodeCandidates{p};
        };

        // 1) Target ahead (graph_weight > 0)
        // 2) Target behind (graph_weight < 0)
        // 3) Zero graph_weight tie with target behind (order_ratio forces loop)
        // 4) Zero graph_weight tie with target ahead (direct accepted)
        // 5) Target behind with large approach_weight lifting total path_weight > 0
        const std::vector<osrm::engine::PhantomNodeCandidates> same_node_cases = {
            make_same_node(EdgeWeight{0}, 0, 0.5, EdgeWeight{0}),
            make_same_node(EdgeWeight{10}, 0, 0.6, EdgeWeight{0}),
            make_same_node(EdgeWeight{-10}, 0, 0.4, EdgeWeight{0}),
            make_same_node(EdgeWeight{0}, 0, use_forward ? 0.3 : 0.7, EdgeWeight{0}),
            make_same_node(EdgeWeight{0}, 0, use_forward ? 0.7 : 0.3, EdgeWeight{0}),
            make_same_node(EdgeWeight{-10}, 0, 0.4, EdgeWeight{100})};

        for (std::size_t i = 0; i < same_node_cases.size(); ++i)
        {
            for (std::size_t j = 0; j < same_node_cases.size(); ++j)
            {
                check_mld_one_to_one_parity(engine_data, *facade, same_node_cases, i, j, true);
                check_mld_one_to_one_parity(engine_data, *facade, same_node_cases, i, j, false);
            }
        }
    }

    // Multiple PhantomNodeCandidates per endpoint (at most one phantom per edge-based node,
    // matching OSRM's contract in isSourceDownstream).
    {
        auto gather_distinct_candidates = [&](const Location &coord)
        {
            const auto raw = facade->NearestPhantomNodes(
                coord, 10, std::nullopt, std::nullopt, osrm::engine::Approach::UNRESTRICTED);
            osrm::engine::PhantomNodeCandidates out;
            std::vector<NodeID> seen_nodes;
            auto has_node = [&](const NodeID id)
            { return std::find(seen_nodes.begin(), seen_nodes.end(), id) != seen_nodes.end(); };
            for (const auto &entry : raw)
            {
                const auto &p = entry.phantom_node;
                const bool dup_fwd =
                    p.forward_segment_id.enabled && has_node(p.forward_segment_id.id);
                const bool dup_rev =
                    p.reverse_segment_id.enabled && has_node(p.reverse_segment_id.id);
                if (dup_fwd || dup_rev)
                    continue;
                if (p.forward_segment_id.enabled)
                    seen_nodes.push_back(p.forward_segment_id.id);
                if (p.reverse_segment_id.enabled)
                    seen_nodes.push_back(p.reverse_segment_id.id);
                out.push_back(p);
                if (out.size() == 3)
                    break;
            }
            return out;
        };
        const auto multi_src = gather_distinct_candidates(coords[0]);
        const auto multi_tgt = gather_distinct_candidates(coords[2]);
        BOOST_REQUIRE_GE(multi_src.size(), 2u);
        BOOST_REQUIRE_GE(multi_tgt.size(), 2u);
        const std::vector<osrm::engine::PhantomNodeCandidates> multi_candidates = {multi_src,
                                                                                   multi_tgt};
        check_mld_one_to_one_parity(engine_data, *facade, multi_candidates, 0, 1, true);
        check_mld_one_to_one_parity(engine_data, *facade, multi_candidates, 1, 0, true);
        check_mld_one_to_one_parity(engine_data, *facade, multi_candidates, 0, 0, true);
    }

    // Unreachable / invalid-segment candidate.
    {
        osrm::engine::PhantomNodeCandidates invalid_candidate;
        const std::vector<osrm::engine::PhantomNodeCandidates> unreach_candidates = {
            candidates[0], invalid_candidate};
        check_mld_one_to_one_parity(engine_data, *facade, unreach_candidates, 0, 1, true);
        check_mld_one_to_one_parity(engine_data, *facade, unreach_candidates, 0, 1, false);
        check_mld_one_to_one_parity(engine_data, *facade, unreach_candidates, 1, 0, true);
        check_mld_one_to_one_parity(engine_data, *facade, unreach_candidates, 1, 1, true);

        const auto res =
            ra::manyToManySearch(engine_data, *facade, unreach_candidates, {0}, {1}, true);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], MAXIMAL_EDGE_DURATION);
        BOOST_CHECK_EQUAL(res.second[0], MAXIMAL_EDGE_DISTANCE);
    }

    // Verify 1-to-1 through the public JSON Table API matches 1-to-2 MLD table.
    {
        auto osrm =
            getOSRM(OSRM_TEST_DATA_DIR "/mld/monaco.osrm", osrm::EngineConfig::Algorithm::MLD);
        osrm::TableParameters p1;
        p1.coordinates = {coords[0], coords[2], coords[1]};
        p1.sources = {0};
        p1.destinations = {1};
        p1.annotations = osrm::TableParameters::AnnotationsType::All;

        osrm::TableParameters p2 = p1;
        p2.destinations = {1, 2};

        osrm::json::Object r1;
        osrm::json::Object r2;
        BOOST_CHECK(osrm.Table(p1, r1) == osrm::Status::Ok);
        BOOST_CHECK(osrm.Table(p2, r2) == osrm::Status::Ok);

        const auto d1 = std::get<osrm::json::Number>(
                            std::get<osrm::json::Array>(
                                std::get<osrm::json::Array>(r1.values.at("durations")).values[0])
                                .values[0])
                            .value;
        const auto d2 = std::get<osrm::json::Number>(
                            std::get<osrm::json::Array>(
                                std::get<osrm::json::Array>(r2.values.at("durations")).values[0])
                                .values[0])
                            .value;
        const auto dist1 = std::get<osrm::json::Number>(
                               std::get<osrm::json::Array>(
                                   std::get<osrm::json::Array>(r1.values.at("distances")).values[0])
                                   .values[0])
                               .value;
        const auto dist2 = std::get<osrm::json::Number>(
                               std::get<osrm::json::Array>(
                                   std::get<osrm::json::Array>(r2.values.at("distances")).values[0])
                                   .values[0])
                               .value;
        BOOST_CHECK_EQUAL(d1, d2);
        BOOST_CHECK_EQUAL(dist1, dist2);
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_equal_weight_ties)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;

    // Find a node `v` with two distinct incoming level-0 border edges u1 -> v and u2 -> v so we
    // can construct non-overlapping multi-candidate sources with provably identical total
    // EdgeWeight (adjusted via approach_weight) and controlled duration / distance ties.
    struct EdgeInfo
    {
        NodeID from;
        EdgeWeight weight;
        EdgeDuration duration;
        EdgeDistance distance;
    };

    NodeID target_node = SPECIAL_NODEID;
    EdgeInfo edge1{};
    EdgeInfo edge2{};
    const auto num_nodes = facade->GetNumberOfNodes();
    for (NodeID v = 0; v < num_nodes; ++v)
    {
        if (facade->ExcludeNode(v))
            continue;
        std::vector<EdgeInfo> incoming;
        for (const auto edge : facade->GetBorderEdgeRange(0, v))
        {
            if (!facade->IsBackwardEdge(edge))
                continue;
            const NodeID u = facade->GetTarget(edge);
            if (u == v || facade->ExcludeNode(u))
                continue;
            if (std::any_of(incoming.begin(),
                            incoming.end(),
                            [u](const EdgeInfo &e) { return e.from == u; }))
            {
                continue;
            }
            const auto &data = facade->GetEdgeData(edge);
            const auto node_weight = facade->GetNodeWeight(u);
            const auto node_duration = facade->GetNodeDuration(u);
            const auto node_distance = facade->GetNodeDistance(u);
            const auto turn_weight =
                node_weight +
                osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            const auto turn_duration =
                node_duration +
                osrm::alias_cast<EdgeDuration>(facade->GetDurationPenaltyForEdgeID(data.turn_id));
            incoming.push_back({u, turn_weight, turn_duration, node_distance});
            if (incoming.size() == 2)
                break;
        }
        if (incoming.size() == 2)
        {
            target_node = v;
            edge1 = incoming[0];
            edge2 = incoming[1];
            break;
        }
    }
    BOOST_REQUIRE_NE(target_node, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(edge1.from, edge2.from);
    BOOST_REQUIRE_NE(edge1.from, target_node);
    BOOST_REQUIRE_NE(edge2.from, target_node);

    // Use a valid snapped phantom as a template (for component id / valid location).
    const auto template_phantom =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]).front();
    BOOST_REQUIRE(template_phantom.IsValidForwardSource() &&
                  template_phantom.IsValidForwardTarget());

    auto make_forward_phantom = [&](const NodeID node,
                                    const EdgeWeight approach_weight,
                                    const EdgeDuration approach_duration,
                                    const EdgeDistance approach_distance)
    {
        auto p = template_phantom;
        p.forward_segment_id = SegmentID{node, true};
        p.reverse_segment_id = SegmentID{SPECIAL_SEGMENTID, false};
        p.forward_weight = EdgeWeight{0};
        p.forward_weight_offset = EdgeWeight{0};
        p.forward_duration = EdgeDuration{0};
        p.forward_duration_offset = EdgeDuration{0};
        p.forward_distance = EdgeDistance{0.0f};
        p.forward_distance_offset = EdgeDistance{0.0f};
        p.approach_weight = approach_weight;
        p.approach_duration = approach_duration;
        p.approach_distance = approach_distance;
        p.forward_order_segment = 0;
        p.order_ratio = 0.0;
        return p;
    };

    const auto target_phantom =
        make_forward_phantom(target_node, EdgeWeight{0}, EdgeDuration{0}, EdgeDistance{0.0f});
    const auto max_w = std::max(edge1.weight, edge2.weight);
    const auto app_w1 = max_w - edge1.weight;
    const auto app_w2 = max_w - edge2.weight;

    // 1) Equal-weight duration tie (test both candidate orderings and calc_distance true/false).
    {
        const auto base_d = std::max(edge1.duration, edge2.duration) + EdgeDuration{100};
        const auto better_d = base_d;
        const auto worse_d = base_d + EdgeDuration{50};

        const auto p1_better = make_forward_phantom(
            edge1.from, app_w1, better_d - edge1.duration, EdgeDistance{10.0f});
        const auto p2_worse =
            make_forward_phantom(edge2.from, app_w2, worse_d - edge2.duration, EdgeDistance{1.0f});

        for (const auto &src_cands : {osrm::engine::PhantomNodeCandidates{p2_worse, p1_better},
                                      osrm::engine::PhantomNodeCandidates{p1_better, p2_worse}})
        {
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {src_cands,
                                                                            {target_phantom}};
            for (const bool calc_dist : {true, false})
            {
                check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, calc_dist);
                const auto res =
                    ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
                BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
                BOOST_CHECK_EQUAL(res.first[0], better_d);
                if (calc_dist)
                {
                    BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
                    BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) -
                                          (osrm::from_alias<float>(edge1.distance) + 10.0f),
                                      1e-2f);
                }
                else
                {
                    BOOST_CHECK(res.second.empty());
                }
            }
        }
    }

    // 2) Equal-weight, equal-duration distance tie (test both candidate orderings and
    // calc_distance true/false).
    {
        const auto tie_d = std::max(edge1.duration, edge2.duration) + EdgeDuration{100};
        const float base_dist = std::max(osrm::from_alias<float>(edge1.distance),
                                         osrm::from_alias<float>(edge2.distance)) +
                                50.0f;
        const float better_dist = base_dist;
        const float worse_dist = base_dist + 12.5f;

        const auto p1_better = make_forward_phantom(
            edge1.from,
            app_w1,
            tie_d - edge1.duration,
            EdgeDistance{better_dist - osrm::from_alias<float>(edge1.distance)});
        const auto p2_worse = make_forward_phantom(
            edge2.from,
            app_w2,
            tie_d - edge2.duration,
            EdgeDistance{worse_dist - osrm::from_alias<float>(edge2.distance)});

        for (const auto &src_cands : {osrm::engine::PhantomNodeCandidates{p2_worse, p1_better},
                                      osrm::engine::PhantomNodeCandidates{p1_better, p2_worse}})
        {
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {src_cands,
                                                                            {target_phantom}};
            for (const bool calc_dist : {true, false})
            {
                check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, calc_dist);
                const auto res =
                    ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
                BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
                BOOST_CHECK_EQUAL(res.first[0], tie_d);
                if (calc_dist)
                {
                    BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
                    BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - better_dist, 1e-2f);
                }
                else
                {
                    BOOST_CHECK(res.second.empty());
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_exclude_classes)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::SearchEngineData<MLD> engine_data;

    std::vector<Location> coords = get_locations_in_big_component();
    const auto split = get_split_trace_locations();
    coords.insert(coords.end(), split.begin(), split.end());
    coords.push_back(get_dummy_location());

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/mld/monaco.osrm", osrm::EngineConfig::Algorithm::MLD);

    // Excludable classes configured in profiles/car.lua.
    for (const std::string cls : {"toll", "motorway", "ferry"})
    {
        osrm::engine::api::BaseParameters excl_params;
        excl_params.exclude.push_back(cls);
        const auto excl_facade = provider.Get(excl_params);
        BOOST_REQUIRE(excl_facade);

        std::vector<osrm::engine::PhantomNodeCandidates> excl_cands;
        for (const auto &coord : coords)
        {
            const auto nearest = excl_facade->NearestPhantomNodes(
                coord, 1, std::nullopt, std::nullopt, osrm::engine::Approach::UNRESTRICTED);
            if (!nearest.empty())
            {
                excl_cands.push_back({nearest.front().phantom_node});
            }
        }
        BOOST_REQUIRE_GE(excl_cands.size(), 2u);

        for (std::size_t i = 0; i < excl_cands.size(); ++i)
        {
            for (std::size_t j = 0; j < excl_cands.size(); ++j)
            {
                check_mld_one_to_one_parity(engine_data, *excl_facade, excl_cands, i, j, true);
                check_mld_one_to_one_parity(engine_data, *excl_facade, excl_cands, i, j, false);
            }
        }

        // Verify parity through the public JSON Table API with exclude set.
        osrm::TableParameters p1;
        p1.coordinates = {coords[0], coords[2], coords[1]};
        p1.sources = {0};
        p1.destinations = {1};
        p1.exclude = {cls};
        p1.annotations = osrm::TableParameters::AnnotationsType::All;

        osrm::TableParameters p2 = p1;
        p2.destinations = {1, 2};

        osrm::json::Object r1;
        osrm::json::Object r2;
        BOOST_CHECK(osrm.Table(p1, r1) == osrm::Status::Ok);
        BOOST_CHECK(osrm.Table(p2, r2) == osrm::Status::Ok);

        const auto d1 = std::get<osrm::json::Number>(
                            std::get<osrm::json::Array>(
                                std::get<osrm::json::Array>(r1.values.at("durations")).values[0])
                                .values[0])
                            .value;
        const auto d2 = std::get<osrm::json::Number>(
                            std::get<osrm::json::Array>(
                                std::get<osrm::json::Array>(r2.values.at("durations")).values[0])
                                .values[0])
                            .value;
        const auto dist1 = std::get<osrm::json::Number>(
                               std::get<osrm::json::Array>(
                                   std::get<osrm::json::Array>(r1.values.at("distances")).values[0])
                                   .values[0])
                               .value;
        const auto dist2 = std::get<osrm::json::Number>(
                               std::get<osrm::json::Array>(
                                   std::get<osrm::json::Array>(r2.values.at("distances")).values[0])
                                   .values[0])
                               .value;
        BOOST_CHECK_EQUAL(d1, d2);
        BOOST_CHECK_EQUAL(dist1, dist2);
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_same_coord_and_non_negative_distance)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    const auto base_candidates =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]);
    BOOST_REQUIRE(!base_candidates.empty());

    // 1) same_coord with approach = 0 exits early on a fresh thread without allocating TLS heaps
    //    and returns exact +0.0f distance.
    {
        bool rev_heap_null = false;
        bool fwd_heap_null = false;
        std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>> res;
        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {base_candidates};

        std::thread worker(
            [&]()
            {
                osrm::engine::SearchEngineData<MLD> thread_engine_data;
                res = ra::manyToManySearch(thread_engine_data, *facade, cands, {0}, {0}, true);
                fwd_heap_null = (thread_engine_data.many_to_many_heap == nullptr);
                rev_heap_null = (thread_engine_data.many_to_many_reverse_heap == nullptr);
            });
        worker.join();

        BOOST_CHECK(fwd_heap_null);
        BOOST_CHECK(rev_heap_null);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], EdgeDuration{0});
        const float dist = osrm::from_alias<float>(res.second[0]);
        BOOST_CHECK_EQUAL(dist, 0.0f);
        BOOST_CHECK(!std::signbit(dist));
    }

    // 2) same_coord with non-zero approach_weight still returns 2 * approach and avoids allocating
    //    the reverse heap on a fresh thread.
    {
        auto with_approach = base_candidates;
        with_approach.front().approach_weight = EdgeWeight{123};
        with_approach.front().approach_duration = EdgeDuration{123};
        with_approach.front().approach_distance = EdgeDistance{15.5f};
        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {with_approach};

        bool rev_heap_null = false;
        std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>> res;
        std::thread worker(
            [&]()
            {
                osrm::engine::SearchEngineData<MLD> thread_engine_data;
                res = ra::manyToManySearch(thread_engine_data, *facade, cands, {0}, {0}, true);
                rev_heap_null = (thread_engine_data.many_to_many_reverse_heap == nullptr);
            });
        worker.join();

        BOOST_CHECK(rev_heap_null);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], EdgeDuration{246});
        BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - 31.0f, 1e-4f);
    }

    // 3) Clamping guard: when a segment-endpoint crossing accumulates a -1 ULP float32 residual
    //    in fwd_distance + rev_distance, oneToOneSearch must clamp EdgeDistance to +0.0f and never
    //    return a negative distance or let a negative residual beat 0.0f.
    {
        NodeID from_node = SPECIAL_NODEID;
        NodeID to_node = SPECIAL_NODEID;
        EdgeWeight edge_weight{};
        EdgeDuration edge_duration{};
        EdgeDistance node_dist{};
        const auto num_nodes = facade->GetNumberOfNodes();
        for (NodeID u = 0; u < num_nodes && from_node == SPECIAL_NODEID; ++u)
        {
            if (facade->ExcludeNode(u))
                continue;
            const auto nw = facade->GetNodeWeight(u);
            const auto nd = facade->GetNodeDuration(u);
            const auto ndist = facade->GetNodeDistance(u);
            if (osrm::from_alias<float>(ndist) <= 0.0f)
                continue;
            for (const auto edge : facade->GetBorderEdgeRange(0, u))
            {
                if (!facade->IsForwardEdge(edge))
                    continue;
                const NodeID v = facade->GetTarget(edge);
                if (v == u || facade->ExcludeNode(v))
                    continue;
                const auto &data = facade->GetEdgeData(edge);
                const auto tw = nw + osrm::alias_cast<EdgeWeight>(
                                         facade->GetWeightPenaltyForEdgeID(data.turn_id));
                const auto td = nd + osrm::alias_cast<EdgeDuration>(
                                         facade->GetDurationPenaltyForEdgeID(data.turn_id));
                if (tw > EdgeWeight{0})
                {
                    from_node = u;
                    to_node = v;
                    edge_weight = tw;
                    edge_duration = td;
                    node_dist = ndist;
                    break;
                }
            }
        }
        BOOST_REQUIRE_NE(from_node, SPECIAL_NODEID);
        BOOST_REQUIRE_NE(to_node, SPECIAL_NODEID);

        const auto tmpl = base_candidates.front();
        auto make_fwd = [&](const NodeID node,
                            const EdgeWeight w,
                            const EdgeDuration d,
                            const EdgeDistance dist)
        {
            auto p = tmpl;
            p.forward_segment_id = SegmentID{node, true};
            p.reverse_segment_id = SegmentID{SPECIAL_SEGMENTID, false};
            p.forward_weight = w;
            p.forward_weight_offset = EdgeWeight{0};
            p.forward_duration = d;
            p.forward_duration_offset = EdgeDuration{0};
            p.forward_distance = dist;
            p.forward_distance_offset = EdgeDistance{0.0f};
            p.approach_weight = EdgeWeight{0};
            p.approach_duration = EdgeDuration{0};
            p.approach_distance = EdgeDistance{0.0f};
            p.forward_order_segment = 0;
            p.order_ratio = 0.0;
            return p;
        };

        // -1 ULP residual: (-nextafter(node_dist, +inf)) + node_dist < 0.0f
        const float raw_node_dist = osrm::from_alias<float>(node_dist);
        const float over_dist =
            std::nextafter(raw_node_dist, std::numeric_limits<float>::infinity());
        BOOST_REQUIRE_LT((-over_dist) + raw_node_dist, 0.0f);

        const auto src_p = make_fwd(from_node, edge_weight, edge_duration, EdgeDistance{over_dist});
        const auto tgt_p = make_fwd(to_node, EdgeWeight{0}, EdgeDuration{0}, EdgeDistance{0.0f});
        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{src_p}, {tgt_p}};

        osrm::engine::SearchEngineData<MLD> engine_data;
        const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
        const auto ref = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1, 1}, true);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], ref.first[0]);
        const float result_dist = osrm::from_alias<float>(res.second[0]);
        BOOST_CHECK_GE(result_dist, 0.0f);
        BOOST_CHECK(!std::signbit(result_dist));
        BOOST_CHECK_EQUAL(result_dist, 0.0f);
    }
}

BOOST_AUTO_TEST_SUITE_END()
