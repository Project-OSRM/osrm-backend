#include "engine/api/base_parameters.hpp"
#include "engine/datafacade_provider.hpp"
#include "engine/routing_algorithms/reachability.hpp"

#include "storage/storage_config.hpp"

#include "util/meminfo.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace
{

using osrm::from_alias;
using osrm::engine::DataFacade;
using osrm::engine::PhantomNodeCandidates;
using osrm::engine::SearchEngineData;
using osrm::engine::routing_algorithms::ReachabilityNode;
using osrm::engine::routing_algorithms::ReachabilitySearchResult;
using osrm::engine::routing_algorithms::mld::Algorithm;
using osrm::engine::routing_algorithms::mld::flatReachabilitySearch;
using osrm::engine::routing_algorithms::mld::ReachabilityIndex;
using osrm::engine::routing_algorithms::mld::reachabilitySearch;

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;
using Facade = DataFacade<Algorithm>;

std::optional<double> parseCoordinate(const char *text, const double bound)
{
    std::istringstream input{text};
    input.imbue(std::locale::classic());
    double value;
    if (!(input >> value) || !input.eof() || !std::isfinite(value) || std::abs(value) > bound)
        return std::nullopt;
    return value;
}

template <bool Outbound>
bool verify(const ReachabilityIndex<Facade> &index,
            const PhantomNodeCandidates &phantoms,
            EdgeDuration cutoff,
            const ReachabilitySearchResult &flat,
            const ReachabilitySearchResult &two_pass)
{
    const auto &facade = index.getFacade();
    std::unordered_set<PackedGeometryID> candidate_roads;
    const auto add_road = [&](const auto node)
    { candidate_roads.insert(facade.GetGeometryIndex(node).id); };
    for (const auto &phantom : phantoms)
    {
        if (Outbound ? phantom.IsValidForwardSource() : phantom.IsValidForwardTarget())
            add_road(phantom.forward_segment_id.id);
        if (Outbound ? phantom.IsValidReverseSource() : phantom.IsValidReverseTarget())
            add_road(phantom.reverse_segment_id.id);
    }
    for (const auto &label : flat.nodes)
        add_road(label.node);
    if constexpr (!Outbound)
    {
        // A road with only its far end within the cutoff must still have its labels compared.
        for (const auto &label : flat.competitors)
            if (!index.isClosed(label.node) &&
                from_alias<std::int64_t>(label.duration) - index.roadDuration(label.node) <=
                    from_alias<std::int64_t>(cutoff))
                add_road(label.node);
    }
    if (!two_pass.used_flat_search)
    {
        // Verify every duration-pass target against the flat weighted reference, even if the
        // weighted pass emitted no label for it. This extra enumeration is not timed.
        namespace detail = osrm::engine::routing_algorithms::mld::detail;
        const auto seeds = detail::makeReachabilitySeeds<Outbound>(facade, phantoms);
        detail::ReachabilityTimeHeap heap(facade.GetNumberOfNodes());
        std::unordered_set<NodeID> targets;
        ReachabilitySearchResult discovery;
        detail::findReachabilityCandidates<Outbound>(
            index, seeds, cutoff, facade.GetNumberOfNodes(), heap, targets, discovery);
        if (!discovery.isComplete())
            return false;
        for (const auto target : targets)
            add_road(target);
    }

    const auto sort_labels = [](auto &labels)
    { std::ranges::sort(labels, {}, &ReachabilityNode::node); };
    auto actual_nodes = two_pass.nodes;
    auto expected_nodes = flat.nodes;
    sort_labels(actual_nodes);
    sort_labels(expected_nodes);
    if (actual_nodes != expected_nodes)
        return false;

    std::vector<ReachabilityNode> expected_competitors;
    for (const auto &label : flat.competitors)
        if (two_pass.used_flat_search ||
            candidate_roads.contains(facade.GetGeometryIndex(label.node).id))
            expected_competitors.push_back(label);
    auto actual_competitors = two_pass.competitors;
    sort_labels(expected_competitors);
    sort_labels(actual_competitors);
    return expected_competitors == actual_competitors;
}

template <bool Outbound>
bool benchmark(const ReachabilityIndex<Facade> &index,
               const PhantomNodeCandidates &phantoms,
               unsigned samples)
{
    constexpr auto direction = Outbound ? "outbound" : "inbound";
    const auto &facade = index.getFacade();
    // The production request cap is not appropriate for a reference expected to visit the
    // entire component. The graph's state count is a finite budget for either search.
    const auto budget = facade.GetNumberOfNodes();
    SearchEngineData<Algorithm> heaps;
    for (const auto seconds : {60, 300, 600})
    {
        const EdgeDuration cutoff{seconds * 10};
        std::array<std::vector<double>, 2> timings;
        const auto run_flat = [&]()
        { return flatReachabilitySearch<Outbound>(heaps, facade, phantoms, cutoff, budget); };
        const auto run_two_pass = [&]()
        { return reachabilitySearch<Outbound>(heaps, index, phantoms, cutoff, budget); };
        std::size_t flat_settled = 0;
        std::size_t duration_settled = 0;
        std::size_t weighted_settled = 0;
        std::size_t within_cutoff = 0;
        std::size_t competitors = 0;
        bool fallback = false;
        for (unsigned sample = 0; sample <= samples; ++sample)
        {
            auto start = Clock::now();
            const auto flat = run_flat();
            const auto flat_time = Milliseconds(Clock::now() - start).count();
            start = Clock::now();
            const auto two_pass = run_two_pass();
            const auto two_pass_time = Milliseconds(Clock::now() - start).count();
            if (!flat.isComplete() || !two_pass.isComplete())
            {
                std::cerr << direction << ' ' << seconds << "s: incomplete search (flat status "
                          << static_cast<int>(flat.status) << ", two-pass status "
                          << static_cast<int>(two_pass.status) << ")\n";
                return false;
            }
            if (sample == 0)
            {
                if (!verify<Outbound>(index, phantoms, cutoff, flat, two_pass))
                {
                    std::cerr << direction << ' ' << seconds << "s: selected labels differ\n";
                    return false;
                }
                flat_settled = flat.weighted_settled;
                duration_settled = two_pass.duration_settled;
                weighted_settled = two_pass.weighted_settled;
                within_cutoff = two_pass.nodes.size();
                competitors = two_pass.competitors.size();
                fallback = two_pass.used_flat_search;
            }
            else
            {
                timings[0].push_back(flat_time);
                timings[1].push_back(two_pass_time);
            }
        }
        const auto median = [](auto &values)
        {
            std::ranges::sort(values);
            const auto n = values.size();
            return (values[n / 2] + values[(n - 1) / 2]) / 2;
        };
        std::cout << direction << ',' << seconds << ',' << median(timings[0]) << ','
                  << median(timings[1]) << ',' << flat_settled << ',' << duration_settled << ','
                  << weighted_settled << ',' << within_cutoff << ',' << competitors << ','
                  << fallback << ",true\n"
                  << std::flush;
    }
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 5 && argc != 6)
    {
        std::cerr << "Usage: isochrone-reachability-bench DATA.osrm LON LAT "
                     "{outbound|inbound|both} [warm_samples=5]\n";
        return 1;
    }
    const auto lon = parseCoordinate(argv[2], 180.);
    const auto lat = parseCoordinate(argv[3], 90.);
    const std::string_view direction{argv[4]};
    unsigned samples = 5;
    if (argc == 6)
    {
        const std::string_view count{argv[5]};
        const auto [end, error] =
            std::from_chars(count.data(), count.data() + count.size(), samples);
        if (error != std::errc{} || end != count.data() + count.size() || samples == 0 ||
            samples == std::numeric_limits<unsigned>::max())
        {
            std::cerr << "Invalid sample count\n";
            return 1;
        }
    }
    if (!lon || !lat || (direction != "outbound" && direction != "inbound" && direction != "both"))
    {
        std::cerr << "Invalid coordinates or direction\n";
        return 1;
    }
    const osrm::util::Coordinate coordinate{osrm::FloatLongitude{*lon}, osrm::FloatLatitude{*lat}};
    const osrm::engine::detail::ExternalProvider<Algorithm, DataFacade> provider{
        osrm::storage::StorageConfig{argv[1]}};
    const auto facade = provider.Get(osrm::engine::api::BaseParameters{});
    if (!facade)
        return 1;
    const auto nearest = facade->NearestCandidatesWithAlternativeFromBigComponent(
        coordinate, {}, {}, osrm::engine::Approach::UNRESTRICTED, false);
    if (nearest.first.empty())
    {
        std::cerr << "No snap found\n";
        return 1;
    }
    const auto index_start = Clock::now();
    const ReachabilityIndex index(*facade);
    std::cerr << "graph_states=" << facade->GetNumberOfNodes()
              << ",index_ms=" << Milliseconds(Clock::now() - index_start).count()
              << ",shortcuts=" << index.canUseShortcuts() << '\n';
    std::cout << "direction,cutoff_s,flat_median_ms,two_pass_median_ms,flat_settled,"
                 "duration_settled,weighted_settled,within_cutoff,over_cutoff_competitors,"
                 "fallback,equivalent\n";
    const auto ok = (direction == "inbound" || benchmark<true>(index, nearest.first, samples)) &&
                    (direction == "outbound" || benchmark<false>(index, nearest.first, samples));
    std::cerr << "combined_peak_rss_bytes=" << osrm::util::PeakRAMUsedInBytes() << '\n';
    return ok ? 0 : 1;
}
