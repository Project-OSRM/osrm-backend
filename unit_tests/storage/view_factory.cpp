#include "storage/view_factory.hpp"
#include "storage/block.hpp"

#include <boost/test/unit_test.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

BOOST_AUTO_TEST_SUITE(view_factory)

BOOST_AUTO_TEST_CASE(ch_exclude_slots_are_loaded_in_numeric_order)
{
    const std::string metric_name = "/ch/metrics/test_weight";
    constexpr std::size_t slot_count = 12;
    constexpr std::size_t filter_size = 4;

    auto layout = std::make_unique<osrm::storage::ContiguousDataLayout>();

    const auto node_array_name = metric_name + "/contracted_graph/node_array";
    const auto edge_array_name = metric_name + "/contracted_graph/edge_array";

    layout->SetBlock(
        node_array_name,
        osrm::storage::make_block<osrm::contractor::QueryGraphView::NodeArrayEntry>(2));
    layout->SetBlock(
        edge_array_name,
        osrm::storage::make_block<osrm::contractor::QueryGraphView::EdgeArrayEntry>(1));

    for (std::size_t slot = 0; slot < slot_count; ++slot)
    {
        const auto edge_filter_name =
            metric_name + "/exclude/" + std::to_string(slot) + "/edge_filter";
        layout->SetBlock(edge_filter_name,
                         osrm::storage::Block{filter_size, sizeof(std::uint64_t)});
    }

    std::vector<char> memory(layout->GetSizeOfLayout(), 0);

    auto *node_array = reinterpret_cast<osrm::contractor::QueryGraphView::NodeArrayEntry *>(
        layout->GetBlockPtr(memory.data(), node_array_name));
    node_array[0].first_edge = 0;
    node_array[1].first_edge = 1;

    auto *edge_array = reinterpret_cast<osrm::contractor::QueryGraphView::EdgeArrayEntry *>(
        layout->GetBlockPtr(memory.data(), edge_array_name));
    edge_array[0].target = 0;
    edge_array[0].data = osrm::contractor::QueryEdge::EdgeData{};

    for (std::size_t slot = 0; slot < slot_count; ++slot)
    {
        const auto edge_filter_name =
            metric_name + "/exclude/" + std::to_string(slot) + "/edge_filter";
        auto *edge_filter_word =
            reinterpret_cast<std::uint64_t *>(layout->GetBlockPtr(memory.data(), edge_filter_name));
        *edge_filter_word = slot;
    }

    std::vector<osrm::storage::SharedDataIndex::AllocatedRegion> regions;
    regions.push_back({memory.data(), std::move(layout)});
    const osrm::storage::SharedDataIndex index{std::move(regions)};

    const auto contracted_metric = osrm::storage::make_contracted_metric_view(index, metric_name);

    BOOST_REQUIRE_EQUAL(contracted_metric.edge_filter.size(), slot_count);
    for (std::size_t slot = 0; slot < slot_count; ++slot)
    {
        BOOST_REQUIRE_EQUAL(contracted_metric.edge_filter[slot].size(), filter_size);
        for (std::size_t bit = 0; bit < filter_size; ++bit)
        {
            const bool expected = ((slot >> bit) & 1U) != 0U;
            BOOST_CHECK_EQUAL(contracted_metric.edge_filter[slot][bit], expected);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()
