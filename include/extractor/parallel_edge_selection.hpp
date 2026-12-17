#ifndef OSRM_EXTRACTOR_PARALLEL_EDGE_SELECTION_HPP
#define OSRM_EXTRACTOR_PARALLEL_EDGE_SELECTION_HPP

#include "extractor/internal_extractor_edge.hpp"

#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

namespace osrm::extractor
{

// Select the cheapest eligible edge in each direction from an
// endpoint group already sorted by road name.
// Preserve encounter order between distinct string-table IDs.
// Advance i to the beginning of the next group.
inline std::pair<std::size_t, std::size_t>
SelectParallelEdges(const std::vector<InternalExtractorEdge> &all_edges_list,
                    const std::vector<NodeBasedEdgeAnnotation> &all_edges_annotation_data_list,
                    std::size_t &i,
                    NodeID source,
                    NodeID target)
{
    // For equal-cost candidates sharing a string-table ID, prefer
    // the higher road priority to remove encounter-order dependence
    // when their priorities differ.
    // Equal priorities and distinct string-table IDs remain unresolved.
    const auto prefer_road_priority = [&](std::size_t candidate_idx, std::size_t selected_idx)
    {
        if (selected_idx == std::numeric_limits<std::size_t>::max())
            return false;

        const auto &candidate = all_edges_list[candidate_idx].result;
        const auto &selected = all_edges_list[selected_idx].result;

        if (all_edges_annotation_data_list[candidate.annotation_data].string_view_id !=
            all_edges_annotation_data_list[selected.annotation_data].string_view_id)
            return false;

        return candidate.flags.road_classification.GetPriority() <
               selected.flags.road_classification.GetPriority();
    };

    auto min_forward = std::make_pair(MAXIMAL_EDGE_WEIGHT, MAXIMAL_EDGE_DURATION);
    auto min_backward = std::make_pair(MAXIMAL_EDGE_WEIGHT, MAXIMAL_EDGE_DURATION);
    std::size_t min_forward_idx = std::numeric_limits<std::size_t>::max();
    std::size_t min_backward_idx = std::numeric_limits<std::size_t>::max();

    // find minimal edge in both directions
    while (i < all_edges_list.size() && all_edges_list[i].result.source == source &&
           all_edges_list[i].result.target == target)
    {
        const auto &result = all_edges_list[i].result;
        const auto value = std::make_pair(result.weight, result.duration);
        if (result.flags.forward &&
            (value < min_forward ||
             (value == min_forward && prefer_road_priority(i, min_forward_idx))))
        {
            min_forward_idx = i;
            min_forward = value;
        }
        if (result.flags.backward &&
            (value < min_backward ||
             (value == min_backward && prefer_road_priority(i, min_backward_idx))))
        {
            min_backward_idx = i;
            min_backward = value;
        }

        // this also increments the outer loop counter!
        i++;
    }

    return {min_forward_idx, min_backward_idx};
}

} // namespace osrm::extractor

#endif
