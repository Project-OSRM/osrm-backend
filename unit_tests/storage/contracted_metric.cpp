#include "contractor/serialization.hpp"
#include "storage/storage.hpp"
#include "storage/view_factory.hpp"
#include "util/mmap_file.hpp"

#include "../common/temporary_file.hpp"

#include <boost/test/unit_test.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

BOOST_AUTO_TEST_CASE(contracted_metric_filters_follow_numeric_exclusion_indices)
{
    constexpr NodeID exclude_count = 12;
    const std::string name = "/ch/metrics/duration";
    std::vector<osrm::contractor::QueryEdge> edges;
    std::vector<std::vector<bool>> filters(exclude_count, std::vector<bool>(exclude_count));
    for (NodeID i = 0; i < exclude_count; ++i)
    {
        edges.emplace_back(0, i + 1, osrm::contractor::QueryEdge::EdgeData{});
        filters[i][i] = true;
    }
    const osrm::contractor::ContractedMetric metric{
        osrm::contractor::QueryGraph{exclude_count + 1, edges}, std::move(filters)};
    TemporaryFile file;
    {
        osrm::storage::tar::FileWriter writer(file.path,
                                              osrm::storage::tar::FileWriter::GenerateFingerprint);
        osrm::contractor::serialization::write(writer, name, metric);
    }

    auto layout = std::make_unique<osrm::storage::TarDataLayout>();
    osrm::storage::populateLayoutFromFile(file.path, *layout);
    boost::iostreams::mapped_file_source mapped;
    const auto bytes = osrm::util::mmapFile<char>(file.path, mapped);
    std::vector<osrm::storage::SharedDataIndex::AllocatedRegion> regions;
    regions.push_back({const_cast<char *>(bytes.data()), std::move(layout)});
    const osrm::storage::SharedDataIndex index{std::move(regions)};

    const auto view = osrm::storage::make_contracted_metric_view(index, name);
    BOOST_REQUIRE_EQUAL(view.edge_filter.size(), exclude_count);
    for (NodeID i = 0; i < exclude_count; ++i)
    {
        BOOST_TEST_CONTEXT("Exclusion index " << i)
        {
            const auto &filter = view.edge_filter[i];
            BOOST_REQUIRE_EQUAL(filter.size(), exclude_count);
            for (NodeID edge = 0; edge < exclude_count; ++edge)
                BOOST_CHECK_EQUAL(filter[edge], (edge == i));
        }
    }
}
