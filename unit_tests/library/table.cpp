#include <boost/test/unit_test.hpp>

#include "coordinates.hpp"
#include "fixture.hpp"
#include "waypoint_check.hpp"

#include "osrm/table_parameters.hpp"

#include "storage/storage_config.hpp"
#include "engine/api/table_parameters.hpp"
#include "engine/datafacade_provider.hpp"
#include "engine/routing_algorithms/many_to_many.hpp"
#include "engine/routing_algorithms/routing_base_mld.hpp"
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
#include <optional>
#include <string>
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

namespace
{
osrm::engine::PhantomNode makeForwardPhantom(const osrm::engine::PhantomNode &template_phantom,
                                             const NodeID node,
                                             const EdgeWeight weight,
                                             const EdgeDuration duration,
                                             const EdgeDistance distance,
                                             const double order_ratio,
                                             const EdgeWeight approach_weight,
                                             const EdgeDuration approach_duration,
                                             const EdgeDistance approach_distance)
{
    BOOST_REQUIRE(template_phantom.IsValidForwardSource());
    BOOST_REQUIRE(template_phantom.IsValidForwardTarget());

    auto p = template_phantom;
    p.forward_segment_id = SegmentID{node, true};
    p.reverse_segment_id = SegmentID{SPECIAL_SEGMENTID, false};
    p.forward_weight = weight;
    p.forward_weight_offset = EdgeWeight{0};
    p.forward_duration = duration;
    p.forward_duration_offset = EdgeDuration{0};
    p.forward_distance = distance;
    p.forward_distance_offset = EdgeDistance{0.0f};
    p.forward_order_segment = 0;
    p.order_ratio = order_ratio;
    p.approach_weight = approach_weight;
    p.approach_duration = approach_duration;
    p.approach_distance = approach_distance;
    return p;
}

osrm::engine::PhantomNode makeForwardPhantom(const osrm::engine::PhantomNode &template_phantom,
                                             const NodeID node,
                                             const EdgeWeight weight,
                                             const EdgeDuration duration,
                                             const EdgeDistance distance,
                                             const double order_ratio,
                                             const EdgeWeight approach_weight = EdgeWeight{0})
{
    return makeForwardPhantom(
        template_phantom,
        node,
        weight,
        duration,
        distance,
        order_ratio,
        approach_weight,
        osrm::to_alias<EdgeDuration>(osrm::from_alias<int>(approach_weight)),
        EdgeDistance{static_cast<float>(osrm::from_alias<int>(approach_weight))});
}
} // namespace

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_isolated_two_node_component)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;

    struct DirEdge
    {
        NodeID To;
        EdgeWeight Weight;
        EdgeDuration Duration;
        EdgeDistance Distance;
    };

    auto get_out_edges = [&](const NodeID u)
    {
        std::vector<DirEdge> edges;
        const auto nw = facade->GetNodeWeight(u);
        const auto nd = facade->GetNodeDuration(u);
        const auto ndist = facade->GetNodeDistance(u);
        for (const auto edge : facade->GetBorderEdgeRange(0, u))
        {
            if (!facade->IsForwardEdge(edge))
                continue;
            const NodeID v = facade->GetTarget(edge);
            if (facade->ExcludeNode(v))
                continue;
            const auto &data = facade->GetEdgeData(edge);
            const auto tw =
                nw + osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            const auto td = nd + osrm::alias_cast<EdgeDuration>(
                                     facade->GetDurationPenaltyForEdgeID(data.turn_id));
            edges.push_back({v, tw, td, ndist});
        }
        return edges;
    };

    auto get_in_neighbors = [&](const NodeID u)
    {
        std::vector<NodeID> neighbors;
        for (const auto edge : facade->GetBorderEdgeRange(0, u))
        {
            if (!facade->IsBackwardEdge(edge))
                continue;
            const NodeID v = facade->GetTarget(edge);
            if (!facade->ExcludeNode(v))
                neighbors.push_back(v);
        }
        return neighbors;
    };

    // Find a strictly isolated 2-node directed cycle N <-> A (out=1, in=1 for both nodes)
    // and a strictly isolated 1-node component S (out=0, in=0).
    NodeID node_n = SPECIAL_NODEID;
    NodeID node_a = SPECIAL_NODEID;
    DirEdge edge_na{};
    DirEdge edge_an{};
    NodeID isolated_single = SPECIAL_NODEID;

    const auto num_nodes = facade->GetNumberOfNodes();
    for (NodeID u = 0; u < num_nodes; ++u)
    {
        if (facade->ExcludeNode(u))
            continue;
        const auto out_u = get_out_edges(u);
        const auto in_u = get_in_neighbors(u);

        if (isolated_single == SPECIAL_NODEID && out_u.empty() && in_u.empty() &&
            facade->GetNodeWeight(u) >= EdgeWeight{4})
        {
            isolated_single = u;
        }

        if (node_n == SPECIAL_NODEID && out_u.size() == 1 && in_u.size() == 1 &&
            out_u[0].To == in_u[0] && out_u[0].To != u && out_u[0].Weight > EdgeWeight{0} &&
            facade->GetNodeWeight(u) >= EdgeWeight{4})
        {
            const NodeID a = out_u[0].To;
            const auto out_a = get_out_edges(a);
            const auto in_a = get_in_neighbors(a);
            if (out_a.size() == 1 && in_a.size() == 1 && out_a[0].To == u && in_a[0] == u &&
                out_a[0].Weight > EdgeWeight{0})
            {
                node_n = u;
                node_a = a;
                edge_na = out_u[0];
                edge_an = out_a[0];
            }
        }
    }
    BOOST_REQUIRE_NE(node_n, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(node_a, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(isolated_single, SPECIAL_NODEID);

    const auto template_phantom =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]).front();

    const auto w_n = facade->GetNodeWeight(node_n);
    const auto d_n = facade->GetNodeDuration(node_n);
    const float dist_n = osrm::from_alias<float>(facade->GetNodeDistance(node_n));

    const auto w_lo = EdgeWeight{osrm::from_alias<int>(w_n) / 4};
    const auto w_mid = EdgeWeight{osrm::from_alias<int>(w_n) / 2};
    const auto w_hi = EdgeWeight{(osrm::from_alias<int>(w_n) * 3) / 4};
    const auto d_lo = EdgeDuration{osrm::from_alias<int>(d_n) / 4};
    const auto d_mid = EdgeDuration{osrm::from_alias<int>(d_n) / 2};
    const auto d_hi = EdgeDuration{(osrm::from_alias<int>(d_n) * 3) / 4};
    const auto dist_lo = EdgeDistance{dist_n * 0.25f};
    const auto dist_mid = EdgeDistance{dist_n * 0.50f};
    const auto dist_hi = EdgeDistance{dist_n * 0.75f};

    for (const auto approach_w : {EdgeWeight{0}, w_n + EdgeWeight{500}})
    {
        const auto app_d = osrm::to_alias<EdgeDuration>(osrm::from_alias<int>(approach_w));
        const float app_dist = static_cast<float>(osrm::from_alias<int>(approach_w));

        // 1) Source strictly downstream of target (negative graph weight -> forced loop N->A->N).
        {
            const auto src =
                makeForwardPhantom(template_phantom, node_n, w_hi, d_hi, dist_hi, 0.75, approach_w);
            const auto tgt =
                makeForwardPhantom(template_phantom, node_n, w_lo, d_lo, dist_lo, 0.25, approach_w);
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{src}, {tgt}};

            const auto expected_dur =
                (app_d - d_hi) + edge_na.Duration + edge_an.Duration + (app_d + d_lo);
            const float expected_dist = std::max(0.0f,
                                                 (app_dist - osrm::from_alias<float>(dist_hi)) +
                                                     osrm::from_alias<float>(edge_na.Distance) +
                                                     osrm::from_alias<float>(edge_an.Distance) +
                                                     (app_dist + osrm::from_alias<float>(dist_lo)));

            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

            const auto res_dist = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
            const auto res_nodist =
                ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, false);
            BOOST_REQUIRE_EQUAL(res_dist.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(res_dist.second.size(), 1u);
            BOOST_REQUIRE_EQUAL(res_nodist.first.size(), 1u);
            BOOST_CHECK_EQUAL(res_dist.first[0], expected_dur);
            BOOST_CHECK_EQUAL(res_nodist.first[0], expected_dur);
            BOOST_CHECK(res_nodist.second.empty());
            BOOST_CHECK_SMALL(osrm::from_alias<float>(res_dist.second[0]) - expected_dist, 1e-2f);
        }

        // 2) Zero graph weight tie with source downstream via order_ratio -> forced loop N->A->N.
        {
            const auto src = makeForwardPhantom(
                template_phantom, node_n, w_mid, d_mid, dist_mid, 0.70, approach_w);
            const auto tgt = makeForwardPhantom(
                template_phantom, node_n, w_mid, d_mid, dist_mid, 0.30, approach_w);
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{src}, {tgt}};

            const auto expected_dur =
                (app_d - d_mid) + edge_na.Duration + edge_an.Duration + (app_d + d_mid);
            const float expected_dist =
                std::max(0.0f,
                         (app_dist - osrm::from_alias<float>(dist_mid)) +
                             osrm::from_alias<float>(edge_na.Distance) +
                             osrm::from_alias<float>(edge_an.Distance) +
                             (app_dist + osrm::from_alias<float>(dist_mid)));

            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

            const auto res_dist = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
            const auto res_nodist =
                ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, false);
            BOOST_REQUIRE_EQUAL(res_dist.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(res_dist.second.size(), 1u);
            BOOST_REQUIRE_EQUAL(res_nodist.first.size(), 1u);
            BOOST_CHECK_EQUAL(res_dist.first[0], expected_dur);
            BOOST_CHECK_EQUAL(res_nodist.first[0], expected_dur);
            BOOST_CHECK(res_nodist.second.empty());
            BOOST_CHECK_GE(osrm::from_alias<float>(res_dist.second[0]), 0.0f);
            BOOST_CHECK_SMALL(osrm::from_alias<float>(res_dist.second[0]) - expected_dist, 1e-2f);
        }

        // 3) Source upstream of target on the same 2-node island -> direct path accepted.
        {
            const auto src =
                makeForwardPhantom(template_phantom, node_n, w_lo, d_lo, dist_lo, 0.25, approach_w);
            const auto tgt =
                makeForwardPhantom(template_phantom, node_n, w_hi, d_hi, dist_hi, 0.75, approach_w);
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{src}, {tgt}};

            const auto expected_dur = (app_d - d_lo) + (app_d + d_hi);
            const float expected_dist = std::max(0.0f,
                                                 (app_dist - osrm::from_alias<float>(dist_lo)) +
                                                     (app_dist + osrm::from_alias<float>(dist_hi)));

            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

            const auto res_dist = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
            const auto res_nodist =
                ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, false);
            BOOST_REQUIRE_EQUAL(res_dist.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(res_dist.second.size(), 1u);
            BOOST_REQUIRE_EQUAL(res_nodist.first.size(), 1u);
            BOOST_CHECK_EQUAL(res_dist.first[0], expected_dur);
            BOOST_CHECK_EQUAL(res_nodist.first[0], expected_dur);
            BOOST_CHECK(res_nodist.second.empty());
            BOOST_CHECK_SMALL(osrm::from_alias<float>(res_dist.second[0]) - expected_dist, 1e-2f);
        }
    }

    // 4) Isolated 1-node component (no outgoing/incoming edges) with source downstream ->
    //    unreachable without stalling or overflowing.
    {
        const auto ws = facade->GetNodeWeight(isolated_single);
        const auto ds = facade->GetNodeDuration(isolated_single);
        const auto src = makeForwardPhantom(template_phantom,
                                            isolated_single,
                                            EdgeWeight{(osrm::from_alias<int>(ws) * 3) / 4},
                                            EdgeDuration{(osrm::from_alias<int>(ds) * 3) / 4},
                                            EdgeDistance{0.0f},
                                            0.75);
        const auto tgt = makeForwardPhantom(template_phantom,
                                            isolated_single,
                                            EdgeWeight{osrm::from_alias<int>(ws) / 4},
                                            EdgeDuration{osrm::from_alias<int>(ds) / 4},
                                            EdgeDistance{0.0f},
                                            0.25);
        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{src}, {tgt}};

        check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
        check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

        const auto res_dist = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
        const auto res_nodist = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, false);
        BOOST_REQUIRE_EQUAL(res_dist.first.size(), 1u);
        BOOST_REQUIRE_EQUAL(res_dist.second.size(), 1u);
        BOOST_REQUIRE_EQUAL(res_nodist.first.size(), 1u);
        BOOST_CHECK_EQUAL(res_dist.first[0], MAXIMAL_EDGE_DURATION);
        BOOST_CHECK_EQUAL(res_dist.second[0], MAXIMAL_EDGE_DISTANCE);
        BOOST_CHECK_EQUAL(res_nodist.first[0], MAXIMAL_EDGE_DURATION);
        BOOST_CHECK(res_nodist.second.empty());
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_multi_forced_and_mixed_candidates)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;
    const auto template_phantom =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]).front();

    // Find a 2-edge chain N1 -> N2 -> N3 of distinct non-excluded nodes with zero weight/duration
    // turn penalty on N1 -> N2 where single-pair reference queries confirm all intended winners
    // (direct 1-hop N1 -> N2 in subcase 1, finite return loop on N2 strictly costlier than
    // non-forced crossings in subcase 3, and approach switching winners cleanly).
    constexpr EdgeWeight high_approach = EdgeWeight{500000};

    NodeID n1 = SPECIAL_NODEID;
    NodeID n2 = SPECIAL_NODEID;
    NodeID n3 = SPECIAL_NODEID;
    EdgeWeight w_12{};
    EdgeDuration d_12{};
    EdgeDuration expected_n2_loop_dur = MAXIMAL_EDGE_DURATION;
    float expected_n2_loop_dist = 0.0f;
    EdgeDuration expected_12_nf_dur = MAXIMAL_EDGE_DURATION;
    float expected_12_nf_dist = 0.0f;
    EdgeDuration expected_23_nf_dur = MAXIMAL_EDGE_DURATION;
    float expected_23_nf_dist = 0.0f;
    EdgeDuration expected_3c_low_dur = MAXIMAL_EDGE_DURATION;
    float expected_3c_low_dist = 0.0f;

    auto ref_one_to_many = [&](const std::vector<osrm::engine::PhantomNodeCandidates> &cands)
    {
        const auto r = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1, 1}, true);
        BOOST_REQUIRE_EQUAL(r.first.size(), 2u);
        BOOST_REQUIRE_EQUAL(r.second.size(), 2u);
        return std::make_pair(r.first[0], osrm::from_alias<float>(r.second[0]));
    };

    const auto num_nodes = facade->GetNumberOfNodes();
    for (NodeID u = 0; u < num_nodes && n1 == SPECIAL_NODEID; ++u)
    {
        if (facade->ExcludeNode(u) || facade->GetNodeWeight(u) < EdgeWeight{4})
            continue;
        for (const auto e12 : facade->GetBorderEdgeRange(0, u))
        {
            if (!facade->IsForwardEdge(e12))
                continue;
            const NodeID v = facade->GetTarget(e12);
            if (v == u || facade->ExcludeNode(v) || facade->GetNodeWeight(v) < EdgeWeight{4})
                continue;
            const auto &data12 = facade->GetEdgeData(e12);
            const auto turn_w12 = facade->GetWeightPenaltyForEdgeID(data12.turn_id);
            const auto turn_d12 = facade->GetDurationPenaltyForEdgeID(data12.turn_id);
            if (turn_w12 != TurnPenalty{0} || turn_d12 != TurnPenalty{0})
                continue;
            const auto edge_w12 = facade->GetNodeWeight(u) + osrm::alias_cast<EdgeWeight>(turn_w12);
            const auto edge_d12 =
                facade->GetNodeDuration(u) + osrm::alias_cast<EdgeDuration>(turn_d12);
            if (edge_w12 <= EdgeWeight{0})
                continue;

            const auto wu = facade->GetNodeWeight(u);
            const auto du = facade->GetNodeDuration(u);
            const float distu = osrm::from_alias<float>(facade->GetNodeDistance(u));
            const auto wv = facade->GetNodeWeight(v);
            const auto dv = facade->GetNodeDuration(v);
            const float distv = osrm::from_alias<float>(facade->GetNodeDistance(v));

            const auto s1_f = makeForwardPhantom(template_phantom,
                                                 u,
                                                 EdgeWeight{(osrm::from_alias<int>(wu) * 3) / 4},
                                                 EdgeDuration{(osrm::from_alias<int>(du) * 3) / 4},
                                                 EdgeDistance{distu * 0.75f},
                                                 0.75);
            const auto t1_f = makeForwardPhantom(template_phantom,
                                                 u,
                                                 EdgeWeight{osrm::from_alias<int>(wu) / 4},
                                                 EdgeDuration{osrm::from_alias<int>(du) / 4},
                                                 EdgeDistance{distu * 0.25f},
                                                 0.25);
            const auto s2_f = makeForwardPhantom(template_phantom,
                                                 v,
                                                 EdgeWeight{(osrm::from_alias<int>(wv) * 3) / 4},
                                                 EdgeDuration{(osrm::from_alias<int>(dv) * 3) / 4},
                                                 EdgeDistance{distv * 0.75f},
                                                 0.75);
            const auto t2_f = makeForwardPhantom(template_phantom,
                                                 v,
                                                 EdgeWeight{osrm::from_alias<int>(wv) / 4},
                                                 EdgeDuration{osrm::from_alias<int>(dv) / 4},
                                                 EdgeDistance{distv * 0.25f},
                                                 0.25);

            // Confirm the 1-hop N1 -> N2 crossing is the exact winner among {{s1, s2}, {t1, t2}}.
            const auto direct_12_dur =
                s1_f.GetForwardDurationAsSource() + edge_d12 + t2_f.GetForwardDurationAsTarget();
            const auto [sub1_dur, sub1_dist] = ref_one_to_many({{s1_f, s2_f}, {t1_f, t2_f}});
            const float direct_12_dist =
                std::max(0.0f,
                         osrm::from_alias<float>(s1_f.GetForwardDistanceAsSource()) + distu +
                             osrm::from_alias<float>(t2_f.GetForwardDistanceAsTarget()));
            if (sub1_dur != direct_12_dur || std::abs(sub1_dist - direct_12_dist) > 1e-2f)
                continue;

            // Confirm N2 has a finite return loop strictly cheaper than high_approach.
            const auto [loop_v_dur, loop_v_dist] = ref_one_to_many({{s2_f}, {t2_f}});
            if (loop_v_dur == MAXIMAL_EDGE_DURATION ||
                loop_v_dur >= osrm::to_alias<EdgeDuration>(osrm::from_alias<int>(high_approach)))
            {
                continue;
            }

            const auto s1_nf = makeForwardPhantom(template_phantom,
                                                  u,
                                                  EdgeWeight{osrm::from_alias<int>(wu) / 2},
                                                  EdgeDuration{osrm::from_alias<int>(du) / 2},
                                                  EdgeDistance{distu * 0.5f},
                                                  0.5);
            const auto [nf12_dur, nf12_dist] = ref_one_to_many({{s1_nf}, {t2_f}});
            if (nf12_dur == MAXIMAL_EDGE_DURATION || nf12_dur >= loop_v_dur)
                continue;

            const auto s1_dir = t1_f;
            const auto t1_dir = s1_f;
            const auto direct_u_dur =
                s1_dir.GetForwardDurationAsSource() + t1_dir.GetForwardDurationAsTarget();
            if (direct_u_dur >= loop_v_dur)
                continue;

            for (const auto e23 : facade->GetBorderEdgeRange(0, v))
            {
                if (!facade->IsForwardEdge(e23))
                    continue;
                const NodeID w = facade->GetTarget(e23);
                if (w == u || w == v || facade->ExcludeNode(w) ||
                    facade->GetNodeWeight(w) < EdgeWeight{4})
                    continue;

                const auto ww = facade->GetNodeWeight(w);
                const auto dw = facade->GetNodeDuration(w);
                const float distw = osrm::from_alias<float>(facade->GetNodeDistance(w));
                const auto t3_nf = makeForwardPhantom(template_phantom,
                                                      w,
                                                      EdgeWeight{osrm::from_alias<int>(ww) / 2},
                                                      EdgeDuration{osrm::from_alias<int>(dw) / 2},
                                                      EdgeDistance{distw * 0.5f},
                                                      0.5);

                const auto [nf23_dur, nf23_dist] = ref_one_to_many({{s2_f}, {t3_nf}});
                if (nf23_dur == MAXIMAL_EDGE_DURATION || nf23_dur >= loop_v_dur)
                    continue;

                const auto [low3c_dur, low3c_dist] =
                    ref_one_to_many({{s1_nf, s2_f}, {t2_f, t3_nf}});
                if (low3c_dur == MAXIMAL_EDGE_DURATION || low3c_dur >= loop_v_dur)
                    continue;

                // Confirm high approach on non-forced endpoints makes the N2 loop win.
                const auto s1_hi = makeForwardPhantom(template_phantom,
                                                      u,
                                                      EdgeWeight{osrm::from_alias<int>(wu) / 2},
                                                      EdgeDuration{osrm::from_alias<int>(du) / 2},
                                                      EdgeDistance{distu * 0.5f},
                                                      0.5,
                                                      high_approach);
                const auto t3_hi = makeForwardPhantom(template_phantom,
                                                      w,
                                                      EdgeWeight{osrm::from_alias<int>(ww) / 2},
                                                      EdgeDuration{osrm::from_alias<int>(dw) / 2},
                                                      EdgeDistance{distw * 0.5f},
                                                      0.5,
                                                      high_approach);
                const auto [hi3c_dur, hi3c_dist] = ref_one_to_many({{s1_hi, s2_f}, {t2_f, t3_hi}});
                if (hi3c_dur != loop_v_dur || std::abs(hi3c_dist - loop_v_dist) > 1e-2f)
                    continue;

                n1 = u;
                n2 = v;
                n3 = w;
                w_12 = edge_w12;
                d_12 = edge_d12;
                expected_n2_loop_dur = loop_v_dur;
                expected_n2_loop_dist = loop_v_dist;
                expected_12_nf_dur = nf12_dur;
                expected_12_nf_dist = nf12_dist;
                expected_23_nf_dur = nf23_dur;
                expected_23_nf_dist = nf23_dist;
                expected_3c_low_dur = low3c_dur;
                expected_3c_low_dist = low3c_dist;
                break;
            }
            if (n1 != SPECIAL_NODEID)
                break;
        }
    }
    BOOST_REQUIRE_NE(n1, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(n2, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(n3, SPECIAL_NODEID);

    const auto wn1 = facade->GetNodeWeight(n1);
    const auto dn1 = facade->GetNodeDuration(n1);
    const float distn1 = osrm::from_alias<float>(facade->GetNodeDistance(n1));

    const auto wn2 = facade->GetNodeWeight(n2);
    const auto dn2 = facade->GetNodeDuration(n2);
    const float distn2 = osrm::from_alias<float>(facade->GetNodeDistance(n2));

    const auto wn3 = facade->GetNodeWeight(n3);
    const auto dn3 = facade->GetNodeDuration(n3);
    const float distn3 = osrm::from_alias<float>(facade->GetNodeDistance(n3));

    // 1) Multiple forced candidates (both N1 and N2 forced) with legal 1-hop path N1 -> N2.
    {
        const auto s1 = makeForwardPhantom(template_phantom,
                                           n1,
                                           EdgeWeight{(osrm::from_alias<int>(wn1) * 3) / 4},
                                           EdgeDuration{(osrm::from_alias<int>(dn1) * 3) / 4},
                                           EdgeDistance{distn1 * 0.75f},
                                           0.75);
        const auto t1 = makeForwardPhantom(template_phantom,
                                           n1,
                                           EdgeWeight{osrm::from_alias<int>(wn1) / 4},
                                           EdgeDuration{osrm::from_alias<int>(dn1) / 4},
                                           EdgeDistance{distn1 * 0.25f},
                                           0.25);
        const auto s2 = makeForwardPhantom(template_phantom,
                                           n2,
                                           EdgeWeight{(osrm::from_alias<int>(wn2) * 3) / 4},
                                           EdgeDuration{(osrm::from_alias<int>(dn2) * 3) / 4},
                                           EdgeDistance{distn2 * 0.75f},
                                           0.75);
        const auto t2 = makeForwardPhantom(template_phantom,
                                           n2,
                                           EdgeWeight{osrm::from_alias<int>(wn2) / 4},
                                           EdgeDuration{osrm::from_alias<int>(dn2) / 4},
                                           EdgeDistance{distn2 * 0.25f},
                                           0.25);

        const auto expected_12_dur =
            s1.GetForwardDurationAsSource() + d_12 + t2.GetForwardDurationAsTarget();
        const float expected_12_dist =
            std::max(0.0f,
                     osrm::from_alias<float>(s1.GetForwardDistanceAsSource()) + distn1 +
                         osrm::from_alias<float>(t2.GetForwardDistanceAsTarget()));

        for (const auto &[src_cands, tgt_cands] :
             std::vector<std::pair<osrm::engine::PhantomNodeCandidates,
                                   osrm::engine::PhantomNodeCandidates>>{
                 {{s1, s2}, {t1, t2}},
                 {{s2, s1}, {t2, t1}},
                 {{s1, s2}, {t2, t1}},
                 {{s2, s1}, {t1, t2}},
             })
        {
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {src_cands, tgt_cands};
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
            BOOST_CHECK_EQUAL(res.first[0], expected_12_dur);
            BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - expected_12_dist, 1e-2f);
        }
    }

    // 2) Multiple forced candidates (both N1 and N2 forced) where N1 -> N2 has zero graph_weight
    //    (end of N1 to start of N2 across zero-penalty turn), with and without approach_weight.
    for (const auto approach_w : {EdgeWeight{0}, EdgeWeight{77}})
    {
        const auto s1 = makeForwardPhantom(
            template_phantom, n1, wn1, dn1, EdgeDistance{distn1}, 1.0, approach_w);
        const auto t1 = makeForwardPhantom(template_phantom,
                                           n1,
                                           EdgeWeight{0},
                                           EdgeDuration{0},
                                           EdgeDistance{0.0f},
                                           0.0,
                                           approach_w);
        const auto s2 = makeForwardPhantom(
            template_phantom, n2, wn2, dn2, EdgeDistance{distn2}, 1.0, approach_w);
        const auto t2 = makeForwardPhantom(template_phantom,
                                           n2,
                                           EdgeWeight{0},
                                           EdgeDuration{0},
                                           EdgeDistance{0.0f},
                                           0.0,
                                           approach_w);

        // Confirm zero graph weight across the N1 -> N2 boundary.
        BOOST_REQUIRE_EQUAL(s1.GetForwardWeightAsSource() + w_12 + t2.GetForwardWeightAsTarget(),
                            approach_w + approach_w);

        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{s1, s2}, {t1, t2}};
        check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
        check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

        const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
        const auto res_nodist = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, false);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_REQUIRE_EQUAL(res_nodist.first.size(), 1u);

        const auto expected_dur =
            s1.GetForwardDurationAsSource() + d_12 + t2.GetForwardDurationAsTarget();
        const float expected_dist = 2.0f * static_cast<float>(osrm::from_alias<int>(approach_w));
        BOOST_CHECK_EQUAL(res.first[0], expected_dur);
        BOOST_CHECK_EQUAL(res_nodist.first[0], expected_dur);
        BOOST_CHECK(res_nodist.second.empty());
        const float result_dist = osrm::from_alias<float>(res.second[0]);
        BOOST_CHECK_GE(result_dist, 0.0f);
        BOOST_CHECK(!std::signbit(result_dist));
        if (approach_w == EdgeWeight{0})
        {
            BOOST_CHECK_EQUAL(result_dist, 0.0f);
        }
        else
        {
            BOOST_CHECK_SMALL(result_dist - expected_dist, 1e-2f);
        }
    }

    // 3) Mixed forced + non-forced candidates:
    //    (a) non-forced source N1 + forced N2 -> forced N2 (N1 -> N2 wins)
    //    (b) forced N2 -> forced N2 + non-forced target N3 (N2 -> N3 wins)
    //    (c) non-forced N1 + forced N2 -> forced N2 + non-forced N3 with high approach on N1/N3
    //        (loop on forced N2 wins) vs low approach on N1/N3 (non-forced edge wins)
    //    (d) overlapping non-forced N1 (direct legal) + overlapping forced N2 (direct illegal):
    //        low approach on N1 (direct N1->N1 wins) vs high approach on N1 (loop on N2 wins)
    {
        const auto s2_forced =
            makeForwardPhantom(template_phantom,
                               n2,
                               EdgeWeight{(osrm::from_alias<int>(wn2) * 3) / 4},
                               EdgeDuration{(osrm::from_alias<int>(dn2) * 3) / 4},
                               EdgeDistance{distn2 * 0.75f},
                               0.75);
        const auto t2_forced = makeForwardPhantom(template_phantom,
                                                  n2,
                                                  EdgeWeight{osrm::from_alias<int>(wn2) / 4},
                                                  EdgeDuration{osrm::from_alias<int>(dn2) / 4},
                                                  EdgeDistance{distn2 * 0.25f},
                                                  0.25);

        const auto s1_nonforced = makeForwardPhantom(template_phantom,
                                                     n1,
                                                     EdgeWeight{osrm::from_alias<int>(wn1) / 2},
                                                     EdgeDuration{osrm::from_alias<int>(dn1) / 2},
                                                     EdgeDistance{distn1 * 0.5f},
                                                     0.5);
        const auto t3_nonforced = makeForwardPhantom(template_phantom,
                                                     n3,
                                                     EdgeWeight{osrm::from_alias<int>(wn3) / 2},
                                                     EdgeDuration{osrm::from_alias<int>(dn3) / 2},
                                                     EdgeDistance{distn3 * 0.5f},
                                                     0.5);

        // (a) non-forced source + forced candidate -> forced target
        for (const auto &src_cands : {osrm::engine::PhantomNodeCandidates{s1_nonforced, s2_forced},
                                      osrm::engine::PhantomNodeCandidates{s2_forced, s1_nonforced}})
        {
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {src_cands, {t2_forced}};
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
            BOOST_CHECK_EQUAL(res.first[0], expected_12_nf_dur);
            BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - expected_12_nf_dist, 1e-2f);
        }

        // (b) forced source -> forced + non-forced target
        for (const auto &tgt_cands : {osrm::engine::PhantomNodeCandidates{t2_forced, t3_nonforced},
                                      osrm::engine::PhantomNodeCandidates{t3_nonforced, t2_forced}})
        {
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{s2_forced}, tgt_cands};
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
            BOOST_CHECK_EQUAL(res.first[0], expected_23_nf_dur);
            BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - expected_23_nf_dist, 1e-2f);
        }

        // (c) both ends mix forced + non-forced (low vs high approach on non-forced ends)
        for (const auto nf_approach : {EdgeWeight{0}, high_approach})
        {
            const auto s1_mix = makeForwardPhantom(template_phantom,
                                                   n1,
                                                   EdgeWeight{osrm::from_alias<int>(wn1) / 2},
                                                   EdgeDuration{osrm::from_alias<int>(dn1) / 2},
                                                   EdgeDistance{distn1 * 0.5f},
                                                   0.5,
                                                   nf_approach);
            const auto t3_mix = makeForwardPhantom(template_phantom,
                                                   n3,
                                                   EdgeWeight{osrm::from_alias<int>(wn3) / 2},
                                                   EdgeDuration{osrm::from_alias<int>(dn3) / 2},
                                                   EdgeDistance{distn3 * 0.5f},
                                                   0.5,
                                                   nf_approach);

            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{s1_mix, s2_forced},
                                                                            {t2_forced, t3_mix}};
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
            if (nf_approach == EdgeWeight{0})
            {
                BOOST_CHECK_EQUAL(res.first[0], expected_3c_low_dur);
                BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - expected_3c_low_dist,
                                  1e-2f);
            }
            else
            {
                BOOST_CHECK_EQUAL(res.first[0], expected_n2_loop_dur);
                BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - expected_n2_loop_dist,
                                  1e-2f);
            }
        }

        // (d) overlapping non-forced N1 (direct legal) + overlapping forced N2 (direct illegal):
        //     test both low approach on N1 (direct N1->N1 wins) and high approach on N1
        //     (detour via N2 wins).
        for (const auto n1_approach : {EdgeWeight{0}, high_approach})
        {
            const auto s1_direct = makeForwardPhantom(template_phantom,
                                                      n1,
                                                      EdgeWeight{osrm::from_alias<int>(wn1) / 4},
                                                      EdgeDuration{osrm::from_alias<int>(dn1) / 4},
                                                      EdgeDistance{distn1 * 0.25f},
                                                      0.25,
                                                      n1_approach);
            const auto t1_direct =
                makeForwardPhantom(template_phantom,
                                   n1,
                                   EdgeWeight{(osrm::from_alias<int>(wn1) * 3) / 4},
                                   EdgeDuration{(osrm::from_alias<int>(dn1) * 3) / 4},
                                   EdgeDistance{distn1 * 0.75f},
                                   0.75,
                                   n1_approach);

            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{s1_direct, s2_forced},
                                                                            {t1_direct, t2_forced}};
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
            if (n1_approach == EdgeWeight{0})
            {
                const auto direct_n1_dur =
                    s1_direct.GetForwardDurationAsSource() + t1_direct.GetForwardDurationAsTarget();
                const float direct_n1_dist =
                    osrm::from_alias<float>(s1_direct.GetForwardDistanceAsSource()) +
                    osrm::from_alias<float>(t1_direct.GetForwardDistanceAsTarget());
                BOOST_CHECK_EQUAL(res.first[0], direct_n1_dur);
                BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - direct_n1_dist, 1e-2f);
            }
            else
            {
                BOOST_CHECK_EQUAL(res.first[0], expected_n2_loop_dur);
                BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - expected_n2_loop_dist,
                                  1e-2f);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_equal_weight_termination)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;
    const auto &partition = facade->GetMultiLevelPartition();

    // Find a target node v and two distinct incoming level-0 edges u1 -> v (weight w1) and
    // u2 -> v (weight w2) in the same level-1 cell such that:
    //   1) u2 -> v is the minimum-weight incoming edge of v (w2 == min_in(v) > 0),
    //   2) w1 > w2,
    //   3) every outgoing level-0 edge from u1 has weight >= w1 - w2.
    // Seeding forward with {(u1, 0), (u2, w1 - w2)} and reverse with {(v, 0)} guarantees that
    // the worse-duration path u1 -> v sets best_weight = w1 first, at which point
    // forward_min = w1 - w2 (at u2) and reverse_min = w2 (at u2), so
    // lower_bound = forward_min + reverse_min == w1 == best_weight BEFORE u2 is popped in either
    // heap (under both heap-size balancing and strict alternation). Stopping on
    // lower_bound >= best_weight would return the worse duration/distance; only
    // lower_bound > best_weight finds the better equal-weight path via u2.
    struct EdgeInfo
    {
        NodeID From;
        EdgeWeight Weight;
        EdgeDuration Duration;
        EdgeDistance Distance;
    };

    NodeID target_node = SPECIAL_NODEID;
    EdgeInfo e_heavy{};
    EdgeInfo e_light{};

    const auto num_nodes = facade->GetNumberOfNodes();
    for (NodeID v = 0; v < num_nodes && target_node == SPECIAL_NODEID; ++v)
    {
        if (facade->ExcludeNode(v))
            continue;
        const auto cell_v = partition.GetCell(1, v);

        std::vector<EdgeInfo> incoming;
        EdgeWeight min_in = INVALID_EDGE_WEIGHT;
        for (const auto edge : facade->GetBorderEdgeRange(0, v))
        {
            if (!facade->IsBackwardEdge(edge))
                continue;
            const NodeID u = facade->GetTarget(edge);
            if (u == v || facade->ExcludeNode(u))
                continue;
            const auto &data = facade->GetEdgeData(edge);
            const auto tw =
                facade->GetNodeWeight(u) +
                osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            const auto td =
                facade->GetNodeDuration(u) +
                osrm::alias_cast<EdgeDuration>(facade->GetDurationPenaltyForEdgeID(data.turn_id));
            const auto ndist = facade->GetNodeDistance(u);
            if (tw <= EdgeWeight{0})
                continue;
            min_in = std::min(min_in, tw);
            if (std::none_of(incoming.begin(),
                             incoming.end(),
                             [u](const EdgeInfo &e) { return e.From == u; }))
            {
                incoming.push_back({u, tw, td, ndist});
            }
        }
        if (incoming.size() < 2 || min_in == INVALID_EDGE_WEIGHT)
            continue;

        // Pick light edge with weight == min_in and same L1 cell as v.
        auto light_it =
            std::find_if(incoming.begin(),
                         incoming.end(),
                         [&](const EdgeInfo &e)
                         { return e.Weight == min_in && partition.GetCell(1, e.From) == cell_v; });
        if (light_it == incoming.end())
            continue;

        // Pick heavy edge with w1 > w2, same L1 cell, and min_out(u1) >= w1 - w2.
        for (const auto &cand : incoming)
        {
            if (cand.From == light_it->From || cand.Weight <= light_it->Weight ||
                partition.GetCell(1, cand.From) != cell_v)
                continue;

            const auto delta = cand.Weight - light_it->Weight;
            bool all_out_ge_delta = true;
            for (const auto oe : facade->GetBorderEdgeRange(0, cand.From))
            {
                if (!facade->IsForwardEdge(oe))
                    continue;
                const NodeID nxt = facade->GetTarget(oe);
                if (facade->ExcludeNode(nxt))
                    continue;
                const auto &odata = facade->GetEdgeData(oe);
                const auto otw =
                    facade->GetNodeWeight(cand.From) +
                    osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(odata.turn_id));
                if (otw < delta || (nxt == light_it->From && otw == delta))
                {
                    all_out_ge_delta = false;
                    break;
                }
            }
            if (!all_out_ge_delta)
                continue;

            target_node = v;
            e_light = *light_it;
            e_heavy = cand;
            break;
        }
    }
    BOOST_REQUIRE_NE(target_node, SPECIAL_NODEID);
    BOOST_REQUIRE_GT(e_heavy.Weight, e_light.Weight);

    const auto template_phantom =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]).front();

    const auto tgt = makeForwardPhantom(template_phantom,
                                        target_node,
                                        EdgeWeight{0},
                                        EdgeDuration{0},
                                        EdgeDistance{0.0f},
                                        0.0,
                                        EdgeWeight{0},
                                        EdgeDuration{0},
                                        EdgeDistance{0.0f});
    const auto delta_w = e_heavy.Weight - e_light.Weight;

    // 1) Better duration appears only at lower_bound == best_weight (with worse distance on the
    //    better-duration path so both calculate_distance=true and false must pick better_d).
    {
        const auto better_d = std::max(e_heavy.Duration, e_light.Duration) + EdgeDuration{100};
        const auto worse_d = better_d + EdgeDuration{75};
        const float worse_dist = std::max(osrm::from_alias<float>(e_heavy.Distance),
                                          osrm::from_alias<float>(e_light.Distance)) +
                                 200.0f;
        const float better_dist = std::max(osrm::from_alias<float>(e_heavy.Distance),
                                           osrm::from_alias<float>(e_light.Distance)) +
                                  10.0f;

        const auto p_heavy_worse = makeForwardPhantom(
            template_phantom,
            e_heavy.From,
            EdgeWeight{0},
            EdgeDuration{0},
            EdgeDistance{0.0f},
            0.0,
            EdgeWeight{0},
            worse_d - e_heavy.Duration,
            EdgeDistance{better_dist - osrm::from_alias<float>(e_heavy.Distance)});
        const auto p_light_better = makeForwardPhantom(
            template_phantom,
            e_light.From,
            EdgeWeight{0},
            EdgeDuration{0},
            EdgeDistance{0.0f},
            0.0,
            delta_w,
            better_d - e_light.Duration,
            EdgeDistance{worse_dist - osrm::from_alias<float>(e_light.Distance)});

        // Verify no alternate path from u1 -> v beats weight w1.
        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {
            {p_heavy_worse, p_light_better}, {tgt}};
        const auto ref = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1, 1}, true);
        BOOST_REQUIRE_EQUAL(ref.first.size(), 2u);
        BOOST_REQUIRE_EQUAL(ref.first[0], better_d);

        for (const bool calc_dist : {true, false})
        {
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, calc_dist);
            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_CHECK_EQUAL(res.first[0], better_d);
            if (calc_dist)
            {
                BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
                BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - worse_dist, 1e-2f);
            }
            else
            {
                BOOST_CHECK(res.second.empty());
            }
        }
    }

    // 2) Equal weight + equal duration, better distance appears only at lower_bound == best_weight.
    {
        const auto tie_d = std::max(e_heavy.Duration, e_light.Duration) + EdgeDuration{100};
        const float better_dist = std::max(osrm::from_alias<float>(e_heavy.Distance),
                                           osrm::from_alias<float>(e_light.Distance)) +
                                  50.0f;
        const float worse_dist = better_dist + 25.0f;

        const auto p_heavy_worse = makeForwardPhantom(
            template_phantom,
            e_heavy.From,
            EdgeWeight{0},
            EdgeDuration{0},
            EdgeDistance{0.0f},
            0.0,
            EdgeWeight{0},
            tie_d - e_heavy.Duration,
            EdgeDistance{worse_dist - osrm::from_alias<float>(e_heavy.Distance)});
        const auto p_light_better = makeForwardPhantom(
            template_phantom,
            e_light.From,
            EdgeWeight{0},
            EdgeDuration{0},
            EdgeDistance{0.0f},
            0.0,
            delta_w,
            tie_d - e_light.Duration,
            EdgeDistance{better_dist - osrm::from_alias<float>(e_light.Distance)});

        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {
            {p_heavy_worse, p_light_better}, {tgt}};

        check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, true);
        check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, false);

        const auto res_dist = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, true);
        const auto res_nodist = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, false);
        BOOST_REQUIRE_EQUAL(res_dist.first.size(), 1u);
        BOOST_REQUIRE_EQUAL(res_dist.second.size(), 1u);
        BOOST_REQUIRE_EQUAL(res_nodist.first.size(), 1u);
        BOOST_CHECK_EQUAL(res_dist.first[0], tie_d);
        BOOST_CHECK_EQUAL(res_nodist.first[0], tie_d);
        BOOST_CHECK_SMALL(osrm::from_alias<float>(res_dist.second[0]) - better_dist, 1e-2f);
        BOOST_CHECK(res_nodist.second.empty());
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_distance_flag_strict_parity)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;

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

    // Strict duration equality between calculate_distance=false and calculate_distance=true
    // across all real coordinate pairs (same-coord, short, long).
    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        for (std::size_t j = 0; j < candidates.size(); ++j)
        {
            const auto with_dist =
                ra::manyToManySearch(engine_data, *facade, candidates, {i}, {j}, true);
            const auto without_dist =
                ra::manyToManySearch(engine_data, *facade, candidates, {i}, {j}, false);

            BOOST_REQUIRE_EQUAL(with_dist.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(without_dist.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(with_dist.second.size(), 1u);
            BOOST_CHECK(without_dist.second.empty());
            BOOST_CHECK_EQUAL(with_dist.first[0], without_dist.first[0]);

            const float dist = osrm::from_alias<float>(with_dist.second[0]);
            if (with_dist.first[0] == MAXIMAL_EDGE_DURATION)
            {
                BOOST_CHECK_EQUAL(with_dist.second[0], MAXIMAL_EDGE_DISTANCE);
            }
            else
            {
                BOOST_CHECK_GE(dist, 0.0f);
                BOOST_CHECK(!std::signbit(dist));
            }
        }
    }

    // Deliberately graph-disconnected valid-node pair (isolated 2-node cycle paired with a main
    // component node) so non-empty heaps run to exhaustion in both directions and both
    // calculate_distance modes, explicitly exercising the unreachable sentinel branch.
    {
        auto get_neighbors = [&](const NodeID u, const bool forward)
        {
            std::vector<NodeID> neighbors;
            for (const auto edge : facade->GetBorderEdgeRange(0, u))
            {
                if (forward ? !facade->IsForwardEdge(edge) : !facade->IsBackwardEdge(edge))
                    continue;
                const NodeID v = facade->GetTarget(edge);
                if (!facade->ExcludeNode(v))
                    neighbors.push_back(v);
            }
            return neighbors;
        };

        const auto &main_phantom = candidates[0].front();
        NodeID isolated_node = SPECIAL_NODEID;
        const auto num_nodes = facade->GetNumberOfNodes();
        for (NodeID u = 0; u < num_nodes; ++u)
        {
            if (facade->ExcludeNode(u))
                continue;
            const auto out_u = get_neighbors(u, true);
            const auto in_u = get_neighbors(u, false);
            if (out_u.size() != 1 || in_u.size() != 1 || out_u[0] != in_u[0] || out_u[0] == u)
                continue;
            const NodeID a = out_u[0];
            const auto out_a = get_neighbors(a, true);
            const auto in_a = get_neighbors(a, false);
            if (out_a.size() != 1 || in_a.size() != 1 || out_a[0] != u || in_a[0] != u)
                continue;
            if ((main_phantom.forward_segment_id.enabled &&
                 (main_phantom.forward_segment_id.id == u ||
                  main_phantom.forward_segment_id.id == a)) ||
                (main_phantom.reverse_segment_id.enabled &&
                 (main_phantom.reverse_segment_id.id == u ||
                  main_phantom.reverse_segment_id.id == a)))
            {
                continue;
            }
            isolated_node = u;
            break;
        }
        BOOST_REQUIRE_NE(isolated_node, SPECIAL_NODEID);

        const auto iso_phantom = makeForwardPhantom(
            main_phantom, isolated_node, EdgeWeight{0}, EdgeDuration{0}, EdgeDistance{0.0f}, 0.0);
        const std::vector<osrm::engine::PhantomNodeCandidates> disconnected = {candidates[0],
                                                                               {iso_phantom}};

        for (const auto &[src_idx, dst_idx] :
             std::vector<std::pair<std::size_t, std::size_t>>{{0, 1}, {1, 0}})
        {
            check_mld_one_to_one_parity(engine_data, *facade, disconnected, src_idx, dst_idx, true);
            check_mld_one_to_one_parity(
                engine_data, *facade, disconnected, src_idx, dst_idx, false);

            const auto with_dist = ra::manyToManySearch(
                engine_data, *facade, disconnected, {src_idx}, {dst_idx}, true);
            const auto without_dist = ra::manyToManySearch(
                engine_data, *facade, disconnected, {src_idx}, {dst_idx}, false);

            BOOST_REQUIRE_EQUAL(with_dist.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(without_dist.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(with_dist.second.size(), 1u);
            BOOST_CHECK(without_dist.second.empty());
            BOOST_REQUIRE_EQUAL(with_dist.first[0], MAXIMAL_EDGE_DURATION);
            BOOST_REQUIRE_EQUAL(without_dist.first[0], MAXIMAL_EDGE_DURATION);
            BOOST_CHECK_EQUAL(with_dist.second[0], MAXIMAL_EDGE_DISTANCE);
        }
    }

    // Strict parity through public OSRM::Table API: Duration-only vs All vs Distance-only.
    auto get_single_table_cell = [](const osrm::json::Object &obj,
                                    const std::string &key) -> const osrm::json::Value &
    {
        const auto it = obj.values.find(key);
        BOOST_REQUIRE(it != obj.values.end());
        BOOST_REQUIRE(std::holds_alternative<osrm::json::Array>(it->second));
        const auto &rows = std::get<osrm::json::Array>(it->second).values;
        BOOST_REQUIRE_EQUAL(rows.size(), 1u);
        BOOST_REQUIRE(std::holds_alternative<osrm::json::Array>(rows[0]));
        const auto &cols = std::get<osrm::json::Array>(rows[0]).values;
        BOOST_REQUIRE_EQUAL(cols.size(), 1u);
        return cols[0];
    };

    auto osrm = getOSRM(OSRM_TEST_DATA_DIR "/mld/monaco.osrm", osrm::EngineConfig::Algorithm::MLD);
    for (const auto &[src_idx, dst_idx] :
         std::vector<std::pair<std::size_t, std::size_t>>{{0, 0}, {0, 2}, {2, 1}, {0, 3}})
    {
        osrm::TableParameters p_all;
        p_all.coordinates = {coords[0], coords[1], coords[2], coords[3]};
        p_all.sources = {src_idx};
        p_all.destinations = {dst_idx};
        p_all.annotations = osrm::TableParameters::AnnotationsType::All;

        osrm::TableParameters p_dur = p_all;
        p_dur.annotations = osrm::TableParameters::AnnotationsType::Duration;

        osrm::TableParameters p_dist = p_all;
        p_dist.annotations = osrm::TableParameters::AnnotationsType::Distance;

        osrm::json::Object r_all;
        osrm::json::Object r_dur;
        osrm::json::Object r_dist;
        BOOST_REQUIRE(osrm.Table(p_all, r_all) == osrm::Status::Ok);
        BOOST_REQUIRE(osrm.Table(p_dur, r_dur) == osrm::Status::Ok);
        BOOST_REQUIRE(osrm.Table(p_dist, r_dist) == osrm::Status::Ok);

        const auto &all_dur_val = get_single_table_cell(r_all, "durations");
        const auto &dur_only_val = get_single_table_cell(r_dur, "durations");
        const auto &all_dist_val = get_single_table_cell(r_all, "distances");
        const auto &dist_only_val = get_single_table_cell(r_dist, "distances");

        BOOST_REQUIRE_EQUAL(all_dur_val.index(), dur_only_val.index());
        BOOST_REQUIRE_EQUAL(all_dist_val.index(), dist_only_val.index());
        BOOST_REQUIRE_EQUAL(all_dur_val.index(), all_dist_val.index());
        BOOST_REQUIRE(std::holds_alternative<osrm::json::Number>(all_dur_val));

        BOOST_CHECK_EQUAL(std::get<osrm::json::Number>(all_dur_val).value,
                          std::get<osrm::json::Number>(dur_only_val).value);
        const double all_dist = std::get<osrm::json::Number>(all_dist_val).value;
        BOOST_CHECK_EQUAL(all_dist, std::get<osrm::json::Number>(dist_only_val).value);
        BOOST_CHECK_GE(all_dist, 0.0);
        BOOST_CHECK(!std::signbit(all_dist));

        BOOST_CHECK(r_dur.values.find("distances") == r_dur.values.end());
        BOOST_CHECK(r_dist.values.find("durations") == r_dist.values.end());
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_seed_range_validation)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;

    // Pick a non-excluded directed edge u -> v with positive weight and distance.
    NodeID from_node = SPECIAL_NODEID;
    NodeID to_node = SPECIAL_NODEID;
    const auto num_nodes = facade->GetNumberOfNodes();
    for (NodeID u = 0; u < num_nodes && from_node == SPECIAL_NODEID; ++u)
    {
        if (facade->ExcludeNode(u) || osrm::from_alias<float>(facade->GetNodeDistance(u)) <= 0.0f)
        {
            continue;
        }
        for (const auto edge : facade->GetBorderEdgeRange(0, u))
        {
            if (!facade->IsForwardEdge(edge))
            {
                continue;
            }
            const NodeID v = facade->GetTarget(edge);
            if (v == u || facade->ExcludeNode(v))
            {
                continue;
            }
            const auto &data = facade->GetEdgeData(edge);
            const auto tw =
                facade->GetNodeWeight(u) +
                osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            if (tw > EdgeWeight{0})
            {
                from_node = u;
                to_node = v;
                break;
            }
        }
    }
    BOOST_REQUIRE_NE(from_node, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(to_node, SPECIAL_NODEID);

    const auto template_phantom =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]).front();

    const auto src_valid = makeForwardPhantom(template_phantom,
                                              from_node,
                                              EdgeWeight{0},
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f},
                                              0.0,
                                              EdgeWeight{0},
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f});
    const auto tgt_valid = makeForwardPhantom(template_phantom,
                                              to_node,
                                              EdgeWeight{0},
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f},
                                              0.0,
                                              EdgeWeight{0},
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f});

    const auto baseline =
        ra::manyToManySearch(engine_data, *facade, {{src_valid}, {tgt_valid}}, {0}, {1}, true);
    BOOST_REQUIRE_EQUAL(baseline.first.size(), 1u);
    BOOST_REQUIRE_EQUAL(baseline.second.size(), 1u);
    BOOST_REQUIRE_NE(baseline.first[0], MAXIMAL_EDGE_DURATION);
    BOOST_REQUIRE_NE(baseline.second[0], MAXIMAL_EDGE_DISTANCE);

    const auto max_valid_w = EdgeWeight{std::numeric_limits<std::int32_t>::max() - 1};
    const auto max_valid_d = EdgeDuration{std::numeric_limits<std::int32_t>::max() - 1};

    // 1) Exact sentinel target seed: offset + partial + approach == INVALID_EDGE_WEIGHT.
    const auto tgt_sentinel_w = makeForwardPhantom(template_phantom,
                                                   to_node,
                                                   EdgeWeight{1},
                                                   EdgeDuration{0},
                                                   EdgeDistance{0.0f},
                                                   0.0,
                                                   max_valid_w,
                                                   EdgeDuration{0},
                                                   EdgeDistance{0.0f});

    // 2) Exact sentinel source seeds (both via approach == INVALID_EDGE_WEIGHT and via
    //    approach - partial == INVALID_EDGE_WEIGHT).
    const auto src_sentinel_w_approach = makeForwardPhantom(template_phantom,
                                                            from_node,
                                                            EdgeWeight{0},
                                                            EdgeDuration{0},
                                                            EdgeDistance{0.0f},
                                                            0.0,
                                                            INVALID_EDGE_WEIGHT,
                                                            EdgeDuration{0},
                                                            EdgeDistance{0.0f});
    const auto src_sentinel_w_sum = makeForwardPhantom(template_phantom,
                                                       from_node,
                                                       EdgeWeight{-1},
                                                       EdgeDuration{0},
                                                       EdgeDistance{0.0f},
                                                       0.0,
                                                       max_valid_w,
                                                       EdgeDuration{0},
                                                       EdgeDistance{0.0f});

    // 3) Above-limit target weight (> INT32_MAX), exact-sentinel and above-limit duration
    //    (>= MAXIMAL_EDGE_DURATION), and below-INT32_MIN source weight underflow.
    auto tgt_overflow_w = makeForwardPhantom(template_phantom,
                                             to_node,
                                             EdgeWeight{10},
                                             EdgeDuration{0},
                                             EdgeDistance{0.0f},
                                             0.0,
                                             max_valid_w,
                                             EdgeDuration{0},
                                             EdgeDistance{0.0f});
    tgt_overflow_w.forward_weight_offset = EdgeWeight{5};

    const auto tgt_sentinel_d = makeForwardPhantom(template_phantom,
                                                   to_node,
                                                   EdgeWeight{0},
                                                   EdgeDuration{1},
                                                   EdgeDistance{0.0f},
                                                   0.0,
                                                   EdgeWeight{0},
                                                   max_valid_d,
                                                   EdgeDistance{0.0f});

    auto tgt_overflow_d = makeForwardPhantom(template_phantom,
                                             to_node,
                                             EdgeWeight{0},
                                             EdgeDuration{10},
                                             EdgeDistance{0.0f},
                                             0.0,
                                             EdgeWeight{0},
                                             max_valid_d,
                                             EdgeDistance{0.0f});
    tgt_overflow_d.forward_duration_offset = EdgeDuration{5};

    auto src_underflow_w = makeForwardPhantom(template_phantom,
                                              from_node,
                                              EdgeWeight{1500000000},
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f},
                                              0.0,
                                              EdgeWeight{0},
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f});
    src_underflow_w.forward_weight_offset = EdgeWeight{1500000000};

    // Reverse-segment sentinel/overflow checks (exercising IsValidReverseSource/Target paths).
    osrm::engine::PhantomNode rev_template = template_phantom;
    if (!rev_template.IsValidReverseSource() || !rev_template.IsValidReverseTarget())
    {
        for (const auto &loc : get_locations_in_big_component())
        {
            const auto cand = get_single_phantom_candidates(*facade, loc).front();
            if (cand.IsValidReverseSource() && cand.IsValidReverseTarget())
            {
                rev_template = cand;
                break;
            }
        }
    }
    const bool has_rev_template =
        rev_template.IsValidReverseSource() && rev_template.IsValidReverseTarget();
    BOOST_REQUIRE(has_rev_template);
    auto tgt_rev_sentinel_w = rev_template;
    auto src_rev_sentinel_w = rev_template;
    if (has_rev_template)
    {
        tgt_rev_sentinel_w.forward_segment_id = SegmentID{SPECIAL_SEGMENTID, false};
        tgt_rev_sentinel_w.reverse_segment_id = SegmentID{to_node, true};
        tgt_rev_sentinel_w.reverse_weight = EdgeWeight{1};
        tgt_rev_sentinel_w.reverse_weight_offset = EdgeWeight{0};
        tgt_rev_sentinel_w.reverse_duration = EdgeDuration{0};
        tgt_rev_sentinel_w.reverse_duration_offset = EdgeDuration{0};
        tgt_rev_sentinel_w.reverse_distance = EdgeDistance{0.0f};
        tgt_rev_sentinel_w.reverse_distance_offset = EdgeDistance{0.0f};
        tgt_rev_sentinel_w.approach_weight = max_valid_w;
        tgt_rev_sentinel_w.approach_duration = EdgeDuration{0};
        tgt_rev_sentinel_w.approach_distance = EdgeDistance{0.0f};

        src_rev_sentinel_w = tgt_rev_sentinel_w;
        src_rev_sentinel_w.reverse_segment_id = SegmentID{from_node, true};
        src_rev_sentinel_w.reverse_weight = EdgeWeight{-1};
        src_rev_sentinel_w.approach_weight = max_valid_w;
    }

    auto check_unreachable = [&](const osrm::engine::PhantomNodeCandidates &src_cands,
                                 const osrm::engine::PhantomNodeCandidates &tgt_cands,
                                 const bool calc_dist)
    {
        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {src_cands, tgt_cands};
        const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], MAXIMAL_EDGE_DURATION);
        if (calc_dist)
        {
            BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
            BOOST_CHECK_EQUAL(res.second[0], MAXIMAL_EDGE_DISTANCE);
        }
        else
        {
            BOOST_CHECK(res.second.empty());
        }
    };

    for (const bool calc_dist : {true, false})
    {
        check_unreachable({src_valid}, {tgt_sentinel_w}, calc_dist);
        check_unreachable({src_sentinel_w_approach}, {tgt_valid}, calc_dist);
        check_unreachable({src_sentinel_w_sum}, {tgt_valid}, calc_dist);
        check_unreachable({src_valid}, {tgt_overflow_w}, calc_dist);
        check_unreachable({src_valid}, {tgt_sentinel_d}, calc_dist);
        check_unreachable({src_valid}, {tgt_overflow_d}, calc_dist);
        check_unreachable({src_underflow_w}, {tgt_valid}, calc_dist);
        if (has_rev_template)
        {
            check_unreachable({src_valid}, {tgt_rev_sentinel_w}, calc_dist);
            check_unreachable({src_rev_sentinel_w}, {tgt_valid}, calc_dist);
        }

        // 4) Mixed valid + invalid/sentinel seeds on either side: invalid seeds are dropped and
        //    routing succeeds via the valid seed regardless of candidate order.
        for (const auto &[src_cands, tgt_cands] :
             std::vector<std::pair<osrm::engine::PhantomNodeCandidates,
                                   osrm::engine::PhantomNodeCandidates>>{
                 {{src_valid}, {tgt_sentinel_w, tgt_overflow_w, tgt_overflow_d, tgt_valid}},
                 {{src_valid}, {tgt_valid, tgt_sentinel_w, tgt_sentinel_d}},
                 {{src_sentinel_w_approach, src_sentinel_w_sum, src_underflow_w, src_valid},
                  {tgt_valid}},
                 {{src_valid, src_sentinel_w_approach, src_underflow_w}, {tgt_valid}},
             })
        {
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {src_cands, tgt_cands};
            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_CHECK_EQUAL(res.first[0], baseline.first[0]);
            if (calc_dist)
            {
                BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
                BOOST_CHECK_EQUAL(res.second[0], baseline.second[0]);
            }
            else
            {
                BOOST_CHECK(res.second.empty());
            }
        }

        // 5) Empty-after-filter on a fresh thread returns unreachable without touching TLS heaps.
        bool fwd_heap_null = false;
        bool rev_heap_null = false;
        std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>> fresh_res;
        const std::vector<osrm::engine::PhantomNodeCandidates> empty_after_filter_cands = {
            {src_sentinel_w_approach, src_underflow_w}, {tgt_sentinel_w, tgt_overflow_w}};
        std::thread worker(
            [&]()
            {
                osrm::engine::SearchEngineData<MLD> thread_engine_data;
                fresh_res = ra::manyToManySearch(
                    thread_engine_data, *facade, empty_after_filter_cands, {0}, {1}, calc_dist);
                fwd_heap_null = (thread_engine_data.many_to_many_heap == nullptr);
                rev_heap_null = (thread_engine_data.many_to_many_reverse_heap == nullptr);
            });
        worker.join();

        BOOST_CHECK(fwd_heap_null);
        BOOST_CHECK(rev_heap_null);
        BOOST_REQUIRE_EQUAL(fresh_res.first.size(), 1u);
        BOOST_CHECK_EQUAL(fresh_res.first[0], MAXIMAL_EDGE_DURATION);
        if (calc_dist)
        {
            BOOST_REQUIRE_EQUAL(fresh_res.second.size(), 1u);
            BOOST_CHECK_EQUAL(fresh_res.second[0], MAXIMAL_EDGE_DISTANCE);
        }
        else
        {
            BOOST_CHECK(fresh_res.second.empty());
        }
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_direct_vs_graph_equal_weight_tie)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;
    const auto template_phantom =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]).front();

    // Find an isolated 1-node component (out=0, in=0) for an exact direct overlapping incumbent
    // with zero cross-edges, plus a directed edge u -> v whose 1-hop path is the exact shortest
    // path from u to v (verified via 1-to-many reference and 2x2 many-to-many).
    NodeID iso_node = SPECIAL_NODEID;
    NodeID u_node = SPECIAL_NODEID;
    NodeID v_node = SPECIAL_NODEID;
    EdgeWeight edge_w{};
    EdgeDuration edge_d{};
    float edge_dist = 0.0f;

    const auto num_nodes = facade->GetNumberOfNodes();
    for (NodeID u = 0; u < num_nodes && (iso_node == SPECIAL_NODEID || u_node == SPECIAL_NODEID);
         ++u)
    {
        if (facade->ExcludeNode(u))
        {
            continue;
        }

        bool has_out = false;
        bool has_in = false;
        for (const auto edge : facade->GetBorderEdgeRange(0, u))
        {
            const NodeID nbr = facade->GetTarget(edge);
            if (facade->ExcludeNode(nbr))
            {
                continue;
            }
            if (facade->IsForwardEdge(edge))
            {
                has_out = true;
            }
            if (facade->IsBackwardEdge(edge))
            {
                has_in = true;
            }
        }
        if (iso_node == SPECIAL_NODEID && !has_out && !has_in)
        {
            iso_node = u;
            continue;
        }

        if (u_node != SPECIAL_NODEID)
        {
            continue;
        }
        const float dist_u = osrm::from_alias<float>(facade->GetNodeDistance(u));
        if (dist_u <= 0.0f)
        {
            continue;
        }
        for (const auto edge : facade->GetBorderEdgeRange(0, u))
        {
            if (!facade->IsForwardEdge(edge))
            {
                continue;
            }
            const NodeID v = facade->GetTarget(edge);
            if (v == u || v == iso_node || facade->ExcludeNode(v))
            {
                continue;
            }
            const auto &data = facade->GetEdgeData(edge);
            const auto tw =
                facade->GetNodeWeight(u) +
                osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            const auto td =
                facade->GetNodeDuration(u) +
                osrm::alias_cast<EdgeDuration>(facade->GetDurationPenaltyForEdgeID(data.turn_id));
            if (tw <= EdgeWeight{0} || td <= EdgeDuration{0})
            {
                continue;
            }

            // Confirm via 1-to-many reference on {u} -> {v} that the 1-hop edge u -> v is the
            // exact shortest path (duration td, distance dist_u) and via 2x2 many-to-many that no
            // path u -> v has weight < tw.
            const auto src_u_probe = makeForwardPhantom(template_phantom,
                                                        u,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f},
                                                        0.0,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f});
            const auto tgt_v_probe = makeForwardPhantom(template_phantom,
                                                        v,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f},
                                                        0.0,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f});
            const auto ref_uv = ra::manyToManySearch(
                engine_data, *facade, {{src_u_probe}, {tgt_v_probe}}, {0}, {1, 1}, true);
            if (ref_uv.first.size() != 2u || ref_uv.first[0] != td ||
                std::abs(osrm::from_alias<float>(ref_uv.second[0]) - dist_u) > 1e-2f)
            {
                continue;
            }

            // Also verify no detour beats weight tw by pitting direct v (weight tw, better
            // duration) against u -> v via 2x2 MLD manyToManySearch.
            const auto probe_dur_lo = td + EdgeDuration{100};
            const auto probe_dur_hi = td + EdgeDuration{200};
            const auto src_v_probe = makeForwardPhantom(template_phantom,
                                                        v,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f},
                                                        0.0,
                                                        tw,
                                                        probe_dur_lo,
                                                        EdgeDistance{dist_u + 100.0f});
            const auto src_u_hi = makeForwardPhantom(template_phantom,
                                                     u,
                                                     EdgeWeight{0},
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f},
                                                     0.0,
                                                     EdgeWeight{0},
                                                     probe_dur_hi - td,
                                                     EdgeDistance{10.0f});
            const auto ref_2x2 = ra::manyToManySearch(engine_data,
                                                      *facade,
                                                      {{src_v_probe, src_u_hi}, {tgt_v_probe}},
                                                      {0, 0},
                                                      {1, 1},
                                                      true);
            if (ref_2x2.first.size() == 4u && ref_2x2.first[0] == probe_dur_lo)
            {
                u_node = u;
                v_node = v;
                edge_w = tw;
                edge_d = td;
                edge_dist = dist_u;
                break;
            }
        }
    }
    BOOST_REQUIRE_NE(iso_node, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(u_node, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(v_node, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(iso_node, u_node);
    BOOST_REQUIRE_NE(iso_node, v_node);

    const auto tgt_iso = makeForwardPhantom(template_phantom,
                                            iso_node,
                                            EdgeWeight{0},
                                            EdgeDuration{0},
                                            EdgeDistance{0.0f},
                                            0.0,
                                            EdgeWeight{0},
                                            EdgeDuration{0},
                                            EdgeDistance{0.0f});
    const auto tgt_v = makeForwardPhantom(template_phantom,
                                          v_node,
                                          EdgeWeight{0},
                                          EdgeDuration{0},
                                          EdgeDistance{0.0f},
                                          0.0,
                                          EdgeWeight{0},
                                          EdgeDuration{0},
                                          EdgeDistance{0.0f});

    auto verify_case = [&](const EdgeDuration direct_dur,
                           const float direct_dist,
                           const EdgeDuration graph_dur,
                           const float graph_dist,
                           const EdgeDuration expected_dur,
                           const float expected_dist)
    {
        const auto src_direct_iso = makeForwardPhantom(template_phantom,
                                                       iso_node,
                                                       EdgeWeight{0},
                                                       EdgeDuration{0},
                                                       EdgeDistance{0.0f},
                                                       0.0,
                                                       edge_w,
                                                       direct_dur,
                                                       EdgeDistance{direct_dist});
        const auto src_direct_v = makeForwardPhantom(template_phantom,
                                                     v_node,
                                                     EdgeWeight{0},
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f},
                                                     0.0,
                                                     edge_w,
                                                     direct_dur,
                                                     EdgeDistance{direct_dist});
        const auto src_graph = makeForwardPhantom(template_phantom,
                                                  u_node,
                                                  EdgeWeight{0},
                                                  EdgeDuration{0},
                                                  EdgeDistance{0.0f},
                                                  0.0,
                                                  EdgeWeight{0},
                                                  graph_dur - edge_d,
                                                  EdgeDistance{graph_dist - edge_dist});

        // (A) Disjoint-target case ({iso_node, u_node} -> {iso_node, v_node}): direct_best on
        //     iso_node ties 1-hop graph path u_node -> v_node at weight edge_w; full 1-to-many /
        //     many-to-1 parity verified alongside exact values.
        for (const auto &src_cands :
             {osrm::engine::PhantomNodeCandidates{src_direct_iso, src_graph},
              osrm::engine::PhantomNodeCandidates{src_graph, src_direct_iso}})
        {
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {src_cands,
                                                                            {tgt_iso, tgt_v}};
            for (const bool calc_dist : {true, false})
            {
                check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, calc_dist);
                const auto res =
                    ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
                BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
                BOOST_CHECK_EQUAL(res.first[0], expected_dur);
                if (calc_dist)
                {
                    BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
                    BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - expected_dist,
                                      1e-2f);
                }
                else
                {
                    BOOST_CHECK(res.second.empty());
                }
            }
        }

        // (B) Shared-target-node case ({v_node, u_node} -> {v_node}): direct_best and runSearch
        //     both land on v_node with exact weight edge_w; verified against exact values and 2x2
        //     MLD manyToManySearch.
        for (const auto &src_cands : {osrm::engine::PhantomNodeCandidates{src_direct_v, src_graph},
                                      osrm::engine::PhantomNodeCandidates{src_graph, src_direct_v}})
        {
            const std::vector<osrm::engine::PhantomNodeCandidates> cands = {src_cands, {tgt_v}};
            for (const bool calc_dist : {true, false})
            {
                const auto res =
                    ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
                const auto ref_2x2 =
                    ra::manyToManySearch(engine_data, *facade, cands, {0, 0}, {1, 1}, calc_dist);
                BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
                BOOST_REQUIRE_EQUAL(ref_2x2.first.size(), 4u);
                BOOST_CHECK_EQUAL(res.first[0], expected_dur);
                BOOST_CHECK_EQUAL(res.first[0], ref_2x2.first[0]);
                if (calc_dist)
                {
                    BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
                    BOOST_REQUIRE_EQUAL(ref_2x2.second.size(), 4u);
                    BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - expected_dist,
                                      1e-2f);
                    BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) -
                                          osrm::from_alias<float>(ref_2x2.second[0]),
                                      1e-2f);
                }
                else
                {
                    BOOST_CHECK(res.second.empty());
                    BOOST_CHECK(ref_2x2.second.empty());
                }
            }
        }
    };

    const auto base_dur = edge_d + EdgeDuration{100};
    const float base_dist = edge_dist + 100.0f;

    // 1) Equal weight, direct overlapping incumbent has strictly better duration (and worse
    //    distance): direct incumbent must beat the equal-weight graph candidate returned by
    //    runSearch.
    verify_case(base_dur,
                base_dist + 50.0f,
                base_dur + EdgeDuration{75},
                base_dist,
                base_dur,
                base_dist + 50.0f);

    // 2) Equal weight, graph candidate has strictly better duration (and worse distance):
    //    graph candidate must beat direct_best.
    verify_case(base_dur + EdgeDuration{75},
                base_dist,
                base_dur,
                base_dist + 50.0f,
                base_dur,
                base_dist + 50.0f);

    // 3) Equal weight AND equal duration, distance tie-breaking in both winning directions.
    verify_case(base_dur, base_dist, base_dur, base_dist + 25.0f, base_dur, base_dist);
    verify_case(base_dur, base_dist + 25.0f, base_dur, base_dist, base_dur, base_dist);
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_partial_target_overlap)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;
    const auto template_phantom =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]).front();

    // Find a directed edge u -> v with positive weight, duration, and distance.
    NodeID u_node = SPECIAL_NODEID;
    NodeID v_node = SPECIAL_NODEID;
    EdgeWeight edge_w{};
    EdgeDuration edge_d{};
    float edge_dist = 0.0f;

    const auto num_nodes = facade->GetNumberOfNodes();
    for (NodeID u = 0; u < num_nodes && u_node == SPECIAL_NODEID; ++u)
    {
        if (facade->ExcludeNode(u))
        {
            continue;
        }
        const float dist_u = osrm::from_alias<float>(facade->GetNodeDistance(u));
        if (dist_u <= 0.0f)
        {
            continue;
        }
        for (const auto edge : facade->GetBorderEdgeRange(0, u))
        {
            if (!facade->IsForwardEdge(edge))
            {
                continue;
            }
            const NodeID v = facade->GetTarget(edge);
            if (v == u || facade->ExcludeNode(v))
            {
                continue;
            }
            const auto &data = facade->GetEdgeData(edge);
            const auto tw =
                facade->GetNodeWeight(u) +
                osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            const auto td =
                facade->GetNodeDuration(u) +
                osrm::alias_cast<EdgeDuration>(facade->GetDurationPenaltyForEdgeID(data.turn_id));
            if (tw > EdgeWeight{0} && td > EdgeDuration{0})
            {
                u_node = u;
                v_node = v;
                edge_w = tw;
                edge_d = td;
                edge_dist = dist_u;
                break;
            }
        }
    }
    BOOST_REQUIRE_NE(u_node, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(v_node, SPECIAL_NODEID);

    // Source has only {u} (so non_overlapping_source_seeds is empty and direct u -> u is accepted),
    // while target has {u, v} (an extra non-overlapping target seed). The direct-return fast path
    // must bail out and search the graph, finding u -> v when it beats the high-approach u target.
    const auto src_u = makeForwardPhantom(template_phantom,
                                          u_node,
                                          EdgeWeight{0},
                                          EdgeDuration{0},
                                          EdgeDistance{0.0f},
                                          0.0,
                                          EdgeWeight{0},
                                          EdgeDuration{0},
                                          EdgeDistance{0.0f});
    const auto tgt_u_expensive = makeForwardPhantom(template_phantom,
                                                    u_node,
                                                    EdgeWeight{0},
                                                    EdgeDuration{0},
                                                    EdgeDistance{0.0f},
                                                    0.0,
                                                    edge_w + EdgeWeight{100},
                                                    edge_d + EdgeDuration{100},
                                                    EdgeDistance{edge_dist + 100.0f});
    const auto tgt_v_cheap = makeForwardPhantom(template_phantom,
                                                v_node,
                                                EdgeWeight{0},
                                                EdgeDuration{0},
                                                EdgeDistance{0.0f},
                                                0.0,
                                                EdgeWeight{0},
                                                EdgeDuration{0},
                                                EdgeDistance{0.0f});

    for (const auto &tgt_cands :
         {osrm::engine::PhantomNodeCandidates{tgt_u_expensive, tgt_v_cheap},
          osrm::engine::PhantomNodeCandidates{tgt_v_cheap, tgt_u_expensive}})
    {
        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{src_u}, tgt_cands};
        for (const bool calc_dist : {true, false})
        {
            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
            const auto ref_1to2 =
                ra::manyToManySearch(engine_data, *facade, cands, {0}, {1, 1}, calc_dist);
            const auto ref_2x2 =
                ra::manyToManySearch(engine_data, *facade, cands, {0, 0}, {1, 1}, calc_dist);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_REQUIRE_EQUAL(ref_1to2.first.size(), 2u);
            BOOST_REQUIRE_EQUAL(ref_2x2.first.size(), 4u);
            BOOST_CHECK_LE(res.first[0], edge_d);
            BOOST_CHECK_EQUAL(res.first[0], ref_1to2.first[0]);
            BOOST_CHECK_EQUAL(res.first[0], ref_2x2.first[0]);
            if (calc_dist)
            {
                BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
                BOOST_REQUIRE_EQUAL(ref_1to2.second.size(), 2u);
                BOOST_REQUIRE_EQUAL(ref_2x2.second.size(), 4u);
                BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) -
                                      osrm::from_alias<float>(ref_1to2.second[0]),
                                  0.005f);
                BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) -
                                      osrm::from_alias<float>(ref_2x2.second[0]),
                                  0.005f);
            }
            else
            {
                BOOST_CHECK(res.second.empty());
                BOOST_CHECK(ref_1to2.second.empty());
                BOOST_CHECK(ref_2x2.second.empty());
            }
        }
    }

    // Conversely, when the overlapping target seed u has weight 0 and the extra target seed v is
    // strictly more expensive, the fast path still bails out cleanly and direct u -> u wins.
    const auto tgt_u_free = makeForwardPhantom(template_phantom,
                                               u_node,
                                               EdgeWeight{0},
                                               EdgeDuration{0},
                                               EdgeDistance{0.0f},
                                               0.0,
                                               EdgeWeight{0},
                                               EdgeDuration{0},
                                               EdgeDistance{0.0f});
    const auto tgt_v_expensive = makeForwardPhantom(template_phantom,
                                                    v_node,
                                                    EdgeWeight{0},
                                                    EdgeDuration{0},
                                                    EdgeDistance{0.0f},
                                                    0.0,
                                                    edge_w + EdgeWeight{100},
                                                    edge_d + EdgeDuration{100},
                                                    EdgeDistance{edge_dist + 100.0f});

    for (const auto &tgt_cands : {osrm::engine::PhantomNodeCandidates{tgt_u_free, tgt_v_expensive},
                                  osrm::engine::PhantomNodeCandidates{tgt_v_expensive, tgt_u_free}})
    {
        const std::vector<osrm::engine::PhantomNodeCandidates> cands = {{src_u}, tgt_cands};
        for (const bool calc_dist : {true, false})
        {
            check_mld_one_to_one_parity(engine_data, *facade, cands, 0, 1, calc_dist);
            const auto res = ra::manyToManySearch(engine_data, *facade, cands, {0}, {1}, calc_dist);
            BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
            BOOST_CHECK_EQUAL(res.first[0], EdgeDuration{0});
            if (calc_dist)
            {
                BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
                BOOST_CHECK_EQUAL(res.second[0], EdgeDistance{0.0f});
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(test_table_mld_one_to_one_overflow_and_truncation)
{
    namespace ra = osrm::engine::routing_algorithms;
    using MLD = ra::mld::Algorithm;

    osrm::engine::ImmutableProvider<MLD> provider(
        osrm::storage::StorageConfig(OSRM_TEST_DATA_DIR "/mld/monaco.osrm"));
    osrm::engine::api::BaseParameters params;
    const auto facade = provider.Get(params);
    BOOST_REQUIRE(facade);

    osrm::engine::SearchEngineData<MLD> engine_data;
    const auto template_phantom =
        get_single_phantom_candidates(*facade, get_locations_in_big_component()[0]).front();

    const auto &partition = facade->GetMultiLevelPartition();
    const auto &cells = facade->GetCellStorage();
    const auto &metric = facade->GetCellMetric();
    const auto num_nodes = facade->GetNumberOfNodes();

    const auto max_valid_w = EdgeWeight{std::numeric_limits<std::int32_t>::max() - 1};
    const auto max_valid_d = EdgeDuration{std::numeric_limits<std::int32_t>::max() - 1};
    const auto half_over_w = EdgeWeight{std::numeric_limits<std::int32_t>::max() / 2 + 100};
    const auto half_over_d = EdgeDuration{std::numeric_limits<std::int32_t>::max() / 2 + 100};

    // Locate:
    //  - iso_node: isolated 1-node component (out=0, in=0)
    //  - u0 -> v0: directed level-0 edge with positive weight, duration, and distance
    NodeID iso_node = SPECIAL_NODEID;
    NodeID u0 = SPECIAL_NODEID;
    NodeID v0 = SPECIAL_NODEID;
    EdgeWeight u0_v0_w{};
    EdgeDuration u0_v0_d{};

    for (NodeID u = 0; u < num_nodes && (iso_node == SPECIAL_NODEID || u0 == SPECIAL_NODEID); ++u)
    {
        if (facade->ExcludeNode(u))
        {
            continue;
        }
        bool has_out = false;
        bool has_in = false;
        for (const auto edge : facade->GetBorderEdgeRange(0, u))
        {
            if (facade->ExcludeNode(facade->GetTarget(edge)))
            {
                continue;
            }
            has_out = has_out || facade->IsForwardEdge(edge);
            has_in = has_in || facade->IsBackwardEdge(edge);
        }
        if (iso_node == SPECIAL_NODEID && !has_out && !has_in)
        {
            iso_node = u;
            continue;
        }
        if (u0 != SPECIAL_NODEID)
        {
            continue;
        }
        const float dist_u = osrm::from_alias<float>(facade->GetNodeDistance(u));
        if (dist_u <= 0.0f)
        {
            continue;
        }
        for (const auto edge : facade->GetBorderEdgeRange(0, u))
        {
            if (!facade->IsForwardEdge(edge))
            {
                continue;
            }
            const NodeID v = facade->GetTarget(edge);
            if (v == u || v == iso_node || facade->ExcludeNode(v))
            {
                continue;
            }
            const auto &data = facade->GetEdgeData(edge);
            const auto tw =
                facade->GetNodeWeight(u) +
                osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            const auto td =
                facade->GetNodeDuration(u) +
                osrm::alias_cast<EdgeDuration>(facade->GetDurationPenaltyForEdgeID(data.turn_id));
            if (tw > EdgeWeight{0} && td > EdgeDuration{0})
            {
                u0 = u;
                v0 = v;
                u0_v0_w = tw;
                u0_v0_d = td;
                break;
            }
        }
    }
    BOOST_REQUIRE_NE(iso_node, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(u0, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(v0, SPECIAL_NODEID);

    // 1) Meeting-point weight overflow and duration overflow in updateTableMeeting.
    {
        const auto src_w = makeForwardPhantom(template_phantom,
                                              iso_node,
                                              EdgeWeight{0},
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f},
                                              0.0,
                                              half_over_w,
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f});
        const auto res_w =
            ra::manyToManySearch(engine_data, *facade, {{src_w}, {src_w}}, {0}, {1}, true);
        BOOST_REQUIRE_EQUAL(res_w.first.size(), 1u);
        BOOST_CHECK_EQUAL(res_w.first[0], MAXIMAL_EDGE_DURATION);
        BOOST_REQUIRE_EQUAL(res_w.second.size(), 1u);
        BOOST_CHECK_EQUAL(res_w.second[0], MAXIMAL_EDGE_DISTANCE);

        const auto src_d = makeForwardPhantom(template_phantom,
                                              iso_node,
                                              EdgeWeight{0},
                                              EdgeDuration{0},
                                              EdgeDistance{0.0f},
                                              0.0,
                                              EdgeWeight{0},
                                              half_over_d,
                                              EdgeDistance{0.0f});
        const auto res_d =
            ra::manyToManySearch(engine_data, *facade, {{src_d}, {src_d}}, {0}, {1}, true);
        BOOST_REQUIRE_EQUAL(res_d.first.size(), 1u);
        BOOST_CHECK_EQUAL(res_d.first[0], MAXIMAL_EDGE_DURATION);
        BOOST_REQUIRE_EQUAL(res_d.second.size(), 1u);
        BOOST_CHECK_EQUAL(res_d.second[0], MAXIMAL_EDGE_DISTANCE);
    }

    // 2) Level-0 border edge weight overflow on reverse relaxation with truncation:
    //    Forward heap has size 2 ({u0: -u0_v0_w, iso_node: 0}), reverse heap has size 1
    //    ({v0: max_valid_w}), so reverse steps first and overflows to_weight_64 on v0 -> u0.
    //    Forward search must still complete and find the exact representable meeting of weight
    //    max_valid_w at v0.
    {
        const auto src_u0_neg = makeForwardPhantom(template_phantom,
                                                   u0,
                                                   u0_v0_w,
                                                   EdgeDuration{0},
                                                   EdgeDistance{0.0f},
                                                   0.0,
                                                   EdgeWeight{0},
                                                   EdgeDuration{0},
                                                   EdgeDistance{0.0f});
        const auto src_iso_pad = makeForwardPhantom(template_phantom,
                                                    iso_node,
                                                    EdgeWeight{0},
                                                    EdgeDuration{0},
                                                    EdgeDistance{0.0f},
                                                    0.0,
                                                    EdgeWeight{0},
                                                    EdgeDuration{0},
                                                    EdgeDistance{0.0f});
        const auto tgt_v0_max_w = makeForwardPhantom(template_phantom,
                                                     v0,
                                                     EdgeWeight{0},
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f},
                                                     0.0,
                                                     max_valid_w,
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f});

        const auto res = ra::manyToManySearch(
            engine_data, *facade, {{src_u0_neg, src_iso_pad}, {tgt_v0_max_w}}, {0}, {1}, true);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_CHECK_NE(res.first[0], MAXIMAL_EDGE_DURATION);
        BOOST_CHECK_LE(res.first[0], u0_v0_d);
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_NE(res.second[0], MAXIMAL_EDGE_DISTANCE);
    }

    // 3) Level-0 border edge duration overflow on forward relaxation with truncation:
    //    u0 starts at max_valid_d so every positive-duration outgoing level-0 edge overflows and
    //    sets forward_truncated = true; target is reachable via v0 only if un-truncated.
    {
        const auto src_u0_max_d = makeForwardPhantom(template_phantom,
                                                     u0,
                                                     EdgeWeight{0},
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f},
                                                     0.0,
                                                     EdgeWeight{0},
                                                     max_valid_d,
                                                     EdgeDistance{0.0f});
        const auto tgt_v0_zero = makeForwardPhantom(template_phantom,
                                                    v0,
                                                    EdgeWeight{0},
                                                    EdgeDuration{0},
                                                    EdgeDistance{0.0f},
                                                    0.0,
                                                    EdgeWeight{0},
                                                    EdgeDuration{0},
                                                    EdgeDistance{0.0f});

        const auto res = ra::manyToManySearch(
            engine_data, *facade, {{src_u0_max_d}, {tgt_v0_zero}}, {0}, {1}, true);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], MAXIMAL_EDGE_DURATION);
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_EQUAL(res.second[0], MAXIMAL_EDGE_DISTANCE);
    }

    // Collect a few distinct target/source anchors in the big component for cross-cell shortcut
    // truncation tests.
    std::vector<NodeID> big_nodes;
    for (const auto &loc : get_locations_in_big_component())
    {
        const auto p = get_single_phantom_candidates(*facade, loc).front();
        if (p.IsValidForwardSource() && p.IsValidForwardTarget() &&
            !facade->ExcludeNode(p.forward_segment_id.id))
        {
            big_nodes.push_back(p.forward_segment_id.id);
        }
    }
    BOOST_REQUIRE(!big_nodes.empty());

    // 4) Forward shortcut duration overflow (level >= 1) + truncated runSearch loop with both
    //    heaps non-empty:
    //    Find a minimum-weight outgoing edge s_fwd -> b_fwd crossing a cell boundary where b_fwd
    //    has a positive-duration outgoing shortcut at query_level >= 1 relative to (s_fwd, t_fwd).
    NodeID s_fwd = SPECIAL_NODEID;
    NodeID b_fwd = SPECIAL_NODEID;
    NodeID t_fwd = SPECIAL_NODEID;
    EdgeDuration d_s_b{};

    for (NodeID s = 0; s < num_nodes && s_fwd == SPECIAL_NODEID; ++s)
    {
        if (facade->ExcludeNode(s))
        {
            continue;
        }
        NodeID best_b = SPECIAL_NODEID;
        EdgeWeight best_w = INVALID_EDGE_WEIGHT;
        EdgeDuration best_d{};
        for (const auto edge : facade->GetBorderEdgeRange(0, s))
        {
            if (!facade->IsForwardEdge(edge))
            {
                continue;
            }
            const NodeID b = facade->GetTarget(edge);
            if (b == s || facade->ExcludeNode(b))
            {
                continue;
            }
            const auto &data = facade->GetEdgeData(edge);
            const auto tw =
                facade->GetNodeWeight(s) +
                osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            const auto td =
                facade->GetNodeDuration(s) +
                osrm::alias_cast<EdgeDuration>(facade->GetDurationPenaltyForEdgeID(data.turn_id));
            if (tw < best_w)
            {
                best_w = tw;
                best_b = b;
                best_d = td;
            }
        }
        if (best_b == SPECIAL_NODEID || best_d <= EdgeDuration{0})
        {
            continue;
        }
        const auto lvl_sb = partition.GetHighestDifferentLevel(s, best_b);
        if (lvl_sb < 1)
        {
            continue;
        }

        for (const NodeID t : big_nodes)
        {
            if (t == s || t == best_b)
            {
                continue;
            }
            const auto lvl_tb = partition.GetHighestDifferentLevel(t, best_b);
            if (lvl_tb < 1)
            {
                continue;
            }
            const auto q_level = std::min(lvl_sb, lvl_tb);
            const auto &cell = cells.GetCell(metric, q_level, partition.GetCell(q_level, best_b));
            auto dest_it = cell.GetDestinationNodes().begin();
            auto dur_it = cell.GetOutDuration(best_b).begin();
            bool has_pos_shortcut = false;
            for (const auto sw : cell.GetOutWeight(best_b))
            {
                if (sw != INVALID_EDGE_WEIGHT && *dest_it != best_b &&
                    *dur_it != MAXIMAL_EDGE_DURATION && *dur_it > EdgeDuration{0})
                {
                    has_pos_shortcut = true;
                    break;
                }
                ++dest_it;
                ++dur_it;
            }
            if (has_pos_shortcut)
            {
                // Ensure every path s -> t has duration strictly greater than best_d so
                // src_overflow cannot reach t without overflowing duration.
                const auto s_probe = makeForwardPhantom(template_phantom,
                                                        s,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f},
                                                        0.0,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f});
                const auto t_probe = makeForwardPhantom(template_phantom,
                                                        t,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f},
                                                        0.0,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f});
                const auto base = ra::manyToManySearch(
                    engine_data, *facade, {{s_probe}, {t_probe}}, {0}, {1}, false);
                if (base.first.size() == 1u && base.first[0] > best_d)
                {
                    s_fwd = s;
                    b_fwd = best_b;
                    t_fwd = t;
                    d_s_b = best_d;
                    break;
                }
            }
        }
    }
    BOOST_REQUIRE_NE(s_fwd, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(b_fwd, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(t_fwd, SPECIAL_NODEID);

    {
        // Reach b_fwd with exact duration max_valid_d so level-0 s_fwd -> b_fwd succeeds, then
        // b_fwd's level >= 1 outgoing shortcuts overflow and trigger forward_truncated = true.
        // Including a higher-weight valid candidate at t_fwd (same level-1 diff as t_fwd) keeps
        // a valid finite incumbent/fallback while ensuring forward_heap stays non-empty.
        const auto src_overflow = makeForwardPhantom(template_phantom,
                                                     s_fwd,
                                                     EdgeWeight{0},
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f},
                                                     0.0,
                                                     EdgeWeight{0},
                                                     max_valid_d - d_s_b,
                                                     EdgeDistance{0.0f});
        const auto tgt_main = makeForwardPhantom(template_phantom,
                                                 t_fwd,
                                                 EdgeWeight{0},
                                                 EdgeDuration{0},
                                                 EdgeDistance{0.0f},
                                                 0.0,
                                                 EdgeWeight{0},
                                                 EdgeDuration{0},
                                                 EdgeDistance{0.0f});
        // Add a second valid target on a reachable fallback node (with higher approach weight) so
        // the truncated search runs multiple iterations with both heaps non-empty and terminates
        // via bound exceeded rather than early empty-heap exit.
        const auto src_fallback = makeForwardPhantom(template_phantom,
                                                     t_fwd,
                                                     EdgeWeight{0},
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f},
                                                     0.0,
                                                     EdgeWeight{500000},
                                                     EdgeDuration{1234},
                                                     EdgeDistance{56.0f});

        const auto res = ra::manyToManySearch(
            engine_data, *facade, {{src_overflow, src_fallback}, {tgt_main}}, {0}, {1}, true);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], EdgeDuration{1234});
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - 56.0f, 1e-2f);
    }

    // 5) Backward shortcut duration overflow (level >= 1) + reverse-truncated runSearch loop:
    //    Find a minimum-weight incoming edge b_rev -> t_rev crossing a cell boundary where b_rev
    //    has a positive-duration incoming shortcut at query_level >= 1 relative to (s_rev, t_rev).
    NodeID s_rev = SPECIAL_NODEID;
    NodeID b_rev = SPECIAL_NODEID;
    NodeID t_rev = SPECIAL_NODEID;
    EdgeDuration d_b_t{};

    for (NodeID t = 0; t < num_nodes && t_rev == SPECIAL_NODEID; ++t)
    {
        if (facade->ExcludeNode(t))
        {
            continue;
        }
        NodeID best_b = SPECIAL_NODEID;
        EdgeWeight best_w = INVALID_EDGE_WEIGHT;
        EdgeDuration best_d{};
        for (const auto edge : facade->GetBorderEdgeRange(0, t))
        {
            if (!facade->IsBackwardEdge(edge))
            {
                continue;
            }
            const NodeID b = facade->GetTarget(edge);
            if (b == t || facade->ExcludeNode(b))
            {
                continue;
            }
            const auto &data = facade->GetEdgeData(edge);
            const auto tw =
                facade->GetNodeWeight(b) +
                osrm::alias_cast<EdgeWeight>(facade->GetWeightPenaltyForEdgeID(data.turn_id));
            const auto td =
                facade->GetNodeDuration(b) +
                osrm::alias_cast<EdgeDuration>(facade->GetDurationPenaltyForEdgeID(data.turn_id));
            if (tw < best_w)
            {
                best_w = tw;
                best_b = b;
                best_d = td;
            }
        }
        if (best_b == SPECIAL_NODEID || best_d <= EdgeDuration{0})
        {
            continue;
        }
        const auto lvl_bt = partition.GetHighestDifferentLevel(t, best_b);
        if (lvl_bt < 1)
        {
            continue;
        }

        for (const NodeID s : big_nodes)
        {
            if (s == t || s == best_b)
            {
                continue;
            }
            const auto lvl_sb = partition.GetHighestDifferentLevel(s, best_b);
            if (lvl_sb < 1)
            {
                continue;
            }
            const auto q_level = std::min(lvl_bt, lvl_sb);
            const auto &cell = cells.GetCell(metric, q_level, partition.GetCell(q_level, best_b));
            auto src_it = cell.GetSourceNodes().begin();
            auto dur_it = cell.GetInDuration(best_b).begin();
            bool has_pos_shortcut = false;
            for (const auto sw : cell.GetInWeight(best_b))
            {
                if (sw != INVALID_EDGE_WEIGHT && *src_it != best_b &&
                    *dur_it != MAXIMAL_EDGE_DURATION && *dur_it > EdgeDuration{0})
                {
                    has_pos_shortcut = true;
                    break;
                }
                ++src_it;
                ++dur_it;
            }
            if (has_pos_shortcut)
            {
                const auto s_probe = makeForwardPhantom(template_phantom,
                                                        s,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f},
                                                        0.0,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f});
                const auto t_probe = makeForwardPhantom(template_phantom,
                                                        t,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f},
                                                        0.0,
                                                        EdgeWeight{0},
                                                        EdgeDuration{0},
                                                        EdgeDistance{0.0f});
                const auto base = ra::manyToManySearch(
                    engine_data, *facade, {{s_probe}, {t_probe}}, {0}, {1}, false);
                if (base.first.size() == 1u && base.first[0] > best_d)
                {
                    s_rev = s;
                    b_rev = best_b;
                    t_rev = t;
                    d_b_t = best_d;
                    break;
                }
            }
        }
    }
    BOOST_REQUIRE_NE(s_rev, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(b_rev, SPECIAL_NODEID);
    BOOST_REQUIRE_NE(t_rev, SPECIAL_NODEID);

    {
        const auto src_main = makeForwardPhantom(template_phantom,
                                                 s_rev,
                                                 EdgeWeight{0},
                                                 EdgeDuration{0},
                                                 EdgeDistance{0.0f},
                                                 0.0,
                                                 EdgeWeight{0},
                                                 EdgeDuration{0},
                                                 EdgeDistance{0.0f});
        const auto tgt_overflow = makeForwardPhantom(template_phantom,
                                                     t_rev,
                                                     EdgeWeight{0},
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f},
                                                     0.0,
                                                     EdgeWeight{0},
                                                     max_valid_d - d_b_t,
                                                     EdgeDistance{0.0f});
        const auto tgt_fallback = makeForwardPhantom(template_phantom,
                                                     s_rev,
                                                     EdgeWeight{0},
                                                     EdgeDuration{0},
                                                     EdgeDistance{0.0f},
                                                     0.0,
                                                     EdgeWeight{500000},
                                                     EdgeDuration{4321},
                                                     EdgeDistance{78.0f});

        const auto res = ra::manyToManySearch(
            engine_data, *facade, {{src_main}, {tgt_overflow, tgt_fallback}}, {0}, {1}, true);
        BOOST_REQUIRE_EQUAL(res.first.size(), 1u);
        BOOST_CHECK_EQUAL(res.first[0], EdgeDuration{4321});
        BOOST_REQUIRE_EQUAL(res.second.size(), 1u);
        BOOST_CHECK_SMALL(osrm::from_alias<float>(res.second[0]) - 78.0f, 1e-2f);
    }

    // 6) Direct table-search guards:
    //    - MAXIMAL_EDGE_DURATION shortcut stays invalid and truncates even with a negative
    //      source duration offset.
    //    - Empty endpoint candidates yield INVALID_LEVEL_ID in relaxOutgoingEdges and terminate
    //      cleanly without out-of-bounds cell lookups.
    {
        engine_data.InitializeOrClearManyToManyBiDirectionalThreadLocalStorage(
            facade->GetNumberOfNodes(), facade->GetMaxBorderNodeID() + 1);
        auto &forward = *engine_data.many_to_many_heap;
        auto &reverse = *engine_data.many_to_many_reverse_heap;

        const auto neg_base = EdgeDuration{-500};
        const auto sentinel_sum =
            ra::mld::detail::addTableShortcutDuration(neg_base, MAXIMAL_EDGE_DURATION);
        BOOST_CHECK_EQUAL(sentinel_sum, osrm::from_alias<std::int64_t>(MAXIMAL_EDGE_DURATION));

        bool truncated = false;
        ra::mld::detail::relaxTableEdge(
            forward, u0, v0, true, 10, sentinel_sum, EdgeDistance{1.0f}, EdgeWeight{0}, &truncated);
        BOOST_CHECK(truncated);
        BOOST_CHECK(!forward.WasInserted(v0));

        forward.Clear();
        reverse.Clear();
        forward.Insert(u0, EdgeWeight{0}, {u0, EdgeDuration{0}, EdgeDistance{0.0f}});
        reverse.Insert(v0, EdgeWeight{0}, {v0, EdgeDuration{0}, EdgeDistance{0.0f}});

        const osrm::engine::PhantomNodeCandidates empty_sources;
        const osrm::engine::PhantomNodeCandidates empty_targets;
        const osrm::engine::PhantomEndpointCandidates empty_endpoints{empty_sources, empty_targets};
        const auto empty_res =
            ra::mld::runSearch(*facade, forward, reverse, {}, INVALID_EDGE_WEIGHT, empty_endpoints);
        BOOST_CHECK(!empty_res.has_value());
    }
}

// An infinite scale factor is only reachable through the C++ API: the HTTP parsers reject it.
void test_table_zero_fallback_estimate_infinite_scale_factor(
    const std::string &base_path, osrm::EngineConfig::Algorithm algorithm)
{
    using namespace osrm;

    auto osrm = getOSRM(base_path, algorithm);

    TableParameters params;
    // On a disconnected segment. The radius keeps it from snapping to the rest of the network.
    params.coordinates.push_back({Longitude{7.425969}, Latitude{43.739904}});
    params.coordinates.push_back(get_locations_in_big_component().at(1));
    params.radiuses = {1., std::nullopt};
    params.sources = {0};
    params.destinations = {1};
    // Fast enough for the estimate to truncate to zero deciseconds
    params.fallback_speed = 1e6;
    params.scale_factor = std::numeric_limits<double>::infinity();

    json::Object json_result;
    const auto rc = run_table_json(osrm, params, json_result, true);
    BOOST_REQUIRE(rc == Status::Ok);

    const auto &fallback_cells =
        std::get<json::Array>(json_result.values.at("fallback_speed_cells")).values;
    BOOST_REQUIRE_EQUAL(fallback_cells.size(), 1);

    const auto &durations = std::get<json::Array>(json_result.values.at("durations")).values;
    const auto &row = std::get<json::Array>(durations.at(0)).values;
    BOOST_CHECK_EQUAL(std::get<json::Number>(row.at(0)).value, 0);
}
BOOST_AUTO_TEST_CASE(test_table_zero_fallback_estimate_infinite_scale_factor_ch)
{
    test_table_zero_fallback_estimate_infinite_scale_factor(OSRM_TEST_DATA_DIR "/ch/monaco.osrm",
                                                            osrm::EngineConfig::Algorithm::CH);
}
BOOST_AUTO_TEST_CASE(test_table_zero_fallback_estimate_infinite_scale_factor_mld)
{
    test_table_zero_fallback_estimate_infinite_scale_factor(OSRM_TEST_DATA_DIR "/mld/monaco.osrm",
                                                            osrm::EngineConfig::Algorithm::MLD);
}

BOOST_AUTO_TEST_SUITE_END()
