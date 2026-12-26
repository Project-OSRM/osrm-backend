#ifndef OSRM_ENGINE_ROUTING_BASE_MLD_HPP
#define OSRM_ENGINE_ROUTING_BASE_MLD_HPP

#include "engine/algorithm.hpp"
#include "engine/datafacade.hpp"
#include "engine/routing_algorithms/routing_base.hpp"
#include "engine/search_engine_data.hpp"

#include "util/for_each_pair.hpp"
#include "util/typedefs.hpp"

#include <boost/assert.hpp>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace osrm::engine::routing_algorithms::mld
{

namespace
{
// Unrestricted search (Args is const PhantomNodes &):
//   * use partition.GetQueryLevel to find the node query level based on source and target phantoms
//   * allow to traverse all cells
template <typename MultiLevelPartition>
inline LevelID getNodeQueryLevel(const MultiLevelPartition &partition,
                                 NodeID node,
                                 const PhantomNode &source,
                                 const PhantomNode &target)
{
    auto level = [&partition, node](const SegmentID &source, const SegmentID &target)
    {
        if (source.enabled && target.enabled)
            return partition.GetQueryLevel(source.id, target.id, node);
        return INVALID_LEVEL_ID;
    };

    return std::min(std::min(level(source.forward_segment_id, target.forward_segment_id),
                             level(source.forward_segment_id, target.reverse_segment_id)),
                    std::min(level(source.reverse_segment_id, target.forward_segment_id),
                             level(source.reverse_segment_id, target.reverse_segment_id)));
}

template <typename MultiLevelPartition>
inline LevelID getNodeQueryLevel(const MultiLevelPartition &partition,
                                 NodeID node,
                                 const PhantomEndpoints &endpoints)
{ return getNodeQueryLevel(partition, node, endpoints.source_phantom, endpoints.target_phantom); }

template <typename MultiLevelPartition>
inline LevelID getNodeQueryLevel(const MultiLevelPartition &partition,
                                 NodeID node,
                                 const PhantomCandidatesToTarget &endpoint_candidates)
{
    auto min_level = std::accumulate(
        endpoint_candidates.source_phantoms.begin(),
        endpoint_candidates.source_phantoms.end(),
        INVALID_LEVEL_ID,
        [&](LevelID current_level, const PhantomNode &source)
        {
            return std::min(
                current_level,
                getNodeQueryLevel(partition, node, source, endpoint_candidates.target_phantom));
        });
    return min_level;
}

// The query level of a node against a source and a target is the lower of its highest
// different level with either, so over two sets of candidates the minimum over every pair
// is the minimum over the sources and the minimum over the targets, taken separately.
// Taken pairwise, the cost is quadratic in the number of candidates, and a coordinate
// snapped inside an open area carries a candidate per way on every vertex it sees,
// hundreds on a large plaza: the partition lookups per relaxed node came to outweigh
// the search itself by an order of magnitude.
template <typename MultiLevelPartition>
inline LevelID lowestDifferentLevel(const MultiLevelPartition &partition,
                                    NodeID node,
                                    const std::vector<PhantomNode> &phantoms)
{
    LevelID level = INVALID_LEVEL_ID;
    for (const auto &phantom : phantoms)
    {
        if (phantom.forward_segment_id.enabled)
        {
            level = std::min(
                level, partition.GetHighestDifferentLevel(phantom.forward_segment_id.id, node));
        }
        if (phantom.reverse_segment_id.enabled)
        {
            level = std::min(
                level, partition.GetHighestDifferentLevel(phantom.reverse_segment_id.id, node));
        }
        if (level == 0)
        {
            break;
        }
    }
    return level;
}

template <typename MultiLevelPartition>
inline LevelID getNodeQueryLevel(const MultiLevelPartition &partition,
                                 NodeID node,
                                 const PhantomEndpointCandidates &endpoint_candidates)
{
    // neither set is ever empty, or without an enabled direction, by the time a search
    // asks; a set that were would answer INVALID_LEVEL_ID, as the pairwise minimum did
    return std::min(lowestDifferentLevel(partition, node, endpoint_candidates.source_phantoms),
                    lowestDifferentLevel(partition, node, endpoint_candidates.target_phantoms));
}

template <typename MultiLevelPartition>
inline bool checkParentCellRestriction(const MultiLevelPartition &, LevelID, NodeID)
{ return true; }

template <typename MultiLevelPartition, typename PhantomCandidateT>
inline bool
checkParentCellRestriction(const MultiLevelPartition &, LevelID, NodeID, const PhantomCandidateT &)
{ return true; }

// Restricted search (Args is LevelID, CellID):
//   * use the fixed level for queries
//   * check if the node cell is the same as the specified parent
template <typename MultiLevelPartition>
inline LevelID getNodeQueryLevel(const MultiLevelPartition &, NodeID, LevelID level, CellID)
{ return level; }

template <typename MultiLevelPartition>
inline bool checkParentCellRestriction(
    const MultiLevelPartition &partition, LevelID level, NodeID node, LevelID, CellID parent)
{ return partition.GetCell(level + 1, node) == parent; }

// Unrestricted search with a single phantom node (Args is const PhantomNode &):
//   * use partition.GetQueryLevel to find the node query level
//   * allow to traverse all cells
template <typename MultiLevelPartition>
inline LevelID getNodeQueryLevel(const MultiLevelPartition &partition,
                                 const NodeID node,
                                 const PhantomNodeCandidates &candidates)
{
    auto highest_different_level = [&partition, node](const SegmentID &segment)
    {
        return segment.enabled ? partition.GetHighestDifferentLevel(segment.id, node)
                               : INVALID_LEVEL_ID;
    };

    auto node_level =
        std::accumulate(candidates.begin(),
                        candidates.end(),
                        INVALID_LEVEL_ID,
                        [&](LevelID current_level, const PhantomNode &phantom_node)
                        {
                            auto highest_level =
                                std::min(highest_different_level(phantom_node.forward_segment_id),
                                         highest_different_level(phantom_node.reverse_segment_id));
                            return std::min(current_level, highest_level);
                        });
    return node_level;
}

// Unrestricted search with a single phantom node and a vector of phantom nodes:
//   * use partition.GetQueryLevel to find the node query level
//   * allow to traverse all cells
template <typename MultiLevelPartition>
inline LevelID getNodeQueryLevel(const MultiLevelPartition &partition,
                                 NodeID node,
                                 const std::vector<PhantomNodeCandidates> &candidates_list,
                                 const std::size_t phantom_index,
                                 const std::vector<std::size_t> &phantom_indices)
{
    // Get minimum level over all phantoms of the highest different level with respect to node
    // This is equivalent to min_{∀ source, target} partition.GetQueryLevel(source, node, target)
    auto init = getNodeQueryLevel(partition, node, candidates_list[phantom_index]);
    auto result = std::accumulate(
        phantom_indices.begin(),
        phantom_indices.end(),
        init,
        [&](LevelID level, size_t index)
        { return std::min(level, getNodeQueryLevel(partition, node, candidates_list[index])); });
    return result;
}
} // namespace

// Heaps only record for each node its predecessor ("parent") on the shortest path.
// For re-constructing the actual path we need to trace back all parent "pointers".
// In contrast to the CH code MLD needs to know the edges (with clique arc property).

using PackedEdge = std::tuple</*from*/ NodeID, /*to*/ NodeID, /*from_clique_arc*/ bool>;
using PackedPath = std::vector<PackedEdge>;

template <bool DIRECTION, typename OutIter>
inline void retrievePackedPathFromSingleManyToManyHeap(
    const SearchEngineData<Algorithm>::ManyToManyQueryHeap &heap, const NodeID middle, OutIter out)
{

    NodeID current = middle;
    NodeID parent = heap.GetData(current).parent;

    while (current != parent)
    {
        const auto &data = heap.GetData(current);

        if (DIRECTION == FORWARD_DIRECTION)
        {
            *out = std::make_tuple(parent, current, data.from_clique_arc);
            ++out;
        }
        else if (DIRECTION == REVERSE_DIRECTION)
        {
            *out = std::make_tuple(current, parent, data.from_clique_arc);
            ++out;
        }

        current = parent;
        parent = heap.GetData(parent).parent;
    }
}

template <bool DIRECTION>
inline PackedPath retrievePackedPathFromSingleManyToManyHeap(
    const SearchEngineData<Algorithm>::ManyToManyQueryHeap &heap, const NodeID middle)
{

    PackedPath packed_path;
    retrievePackedPathFromSingleManyToManyHeap<DIRECTION>(
        heap, middle, std::back_inserter(packed_path));

    return packed_path;
}

template <bool DIRECTION, typename OutIter>
inline void retrievePackedPathFromSingleHeap(const SearchEngineData<Algorithm>::QueryHeap &heap,
                                             const NodeID middle,
                                             OutIter out)
{
    NodeID current = middle;
    NodeID parent = heap.GetData(current).parent;

    while (current != parent)
    {
        const auto &data = heap.GetData(current);

        if (DIRECTION == FORWARD_DIRECTION)
        {
            *out = std::make_tuple(parent, current, data.from_clique_arc);
            ++out;
        }
        else if (DIRECTION == REVERSE_DIRECTION)
        {
            *out = std::make_tuple(current, parent, data.from_clique_arc);
            ++out;
        }

        current = parent;
        parent = heap.GetData(parent).parent;
    }
}

template <bool DIRECTION>
inline PackedPath
retrievePackedPathFromSingleHeap(const SearchEngineData<Algorithm>::QueryHeap &heap,
                                 const NodeID middle)
{
    PackedPath packed_path;
    retrievePackedPathFromSingleHeap<DIRECTION>(heap, middle, std::back_inserter(packed_path));
    return packed_path;
}

// Trace path from middle to start in the forward search space (in reverse)
// and from middle to end in the reverse search space. Middle connects paths.

inline PackedPath
retrievePackedPathFromHeap(const SearchEngineData<Algorithm>::QueryHeap &forward_heap,
                           const SearchEngineData<Algorithm>::QueryHeap &reverse_heap,
                           const NodeID middle)
{
    // Retrieve start -> middle. Is in reverse order since tracing back starts from middle.
    auto packed_path = retrievePackedPathFromSingleHeap<FORWARD_DIRECTION>(forward_heap, middle);
    std::reverse(begin(packed_path), end(packed_path));

    // Retrieve middle -> end. Is already in correct order, tracing starts from middle.
    auto into = std::back_inserter(packed_path);
    retrievePackedPathFromSingleHeap<REVERSE_DIRECTION>(reverse_heap, middle, into);

    return packed_path;
}

struct TableSearchResult
{
    NodeID Middle = SPECIAL_NODEID;
    EdgeWeight Weight = INVALID_EDGE_WEIGHT;
    EdgeDuration Duration = MAXIMAL_EDGE_DURATION;
    EdgeDistance Distance = MAXIMAL_EDGE_DISTANCE;
};

template <bool TRACK_DISTANCE = true, typename Heap>
void insertOrUpdate(Heap &heap,
                    const NodeID node,
                    const EdgeWeight weight,
                    const typename Heap::DataType &data)
{
    static constexpr auto IS_MANY_TO_MANY =
        std::is_same_v<SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap, Heap>;

    const auto heapNode = heap.GetHeapNodeIfWasInserted(node);
    if (!heapNode)
    {
        heap.Insert(node, weight, data);
    }
    else if (!heapNode->WasRemoved())
    {
        if constexpr (IS_MANY_TO_MANY)
        {
            const bool is_better = [&]()
            {
                if constexpr (TRACK_DISTANCE)
                {
                    return std::tie(weight, data.duration, data.distance, data.parent) <
                           std::tie(heapNode->weight,
                                    heapNode->data.duration,
                                    heapNode->data.distance,
                                    heapNode->data.parent);
                }
                else
                {
                    return std::tie(weight, data.duration, data.parent) <
                           std::tie(
                               heapNode->weight, heapNode->data.duration, heapNode->data.parent);
                }
            }();

            if (is_better)
            {
                const bool weight_decreased = weight < heapNode->weight;
                heapNode->data = data;
                heapNode->weight = weight;
                if (weight_decreased)
                {
                    heap.DecreaseKey(*heapNode);
                }
            }
        }
        else if (weight < heapNode->weight)
        {
            heapNode->data = data;
            heapNode->weight = weight;
            heap.DecreaseKey(*heapNode);
        }
    }
}

namespace detail
{

inline bool isRepresentableTableWeight(const std::int64_t weight)
{
    return weight >= static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min()) &&
           weight < from_alias<std::int64_t>(INVALID_EDGE_WEIGHT);
}

inline bool isRepresentableTableDuration(const std::int64_t duration)
{
    return duration >= static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min()) &&
           duration < from_alias<std::int64_t>(MAXIMAL_EDGE_DURATION);
}

template <bool DIRECTION,
          bool TRACK_DISTANCE = true,
          typename Algorithm,
          typename Heap,
          typename... Args>
inline void relaxBorderEdgesImpl(const DataFacade<Algorithm> &facade,
                                 Heap &query_heap,
                                 const NodeID node,
                                 const EdgeWeight weight,
                                 [[maybe_unused]] const typename Heap::DataType &data,
                                 const LevelID level,
                                 [[maybe_unused]] bool *truncated,
                                 const Args &...args)
{
    static constexpr auto IS_MAP_MATCHING =
        std::is_same_v<SearchEngineData<mld::Algorithm>::MapMatchingQueryHeap, Heap>;
    static constexpr auto IS_MANY_TO_MANY =
        std::is_same_v<SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap, Heap>;

    const auto &partition = facade.GetMultiLevelPartition();

    for (const auto edge : facade.GetBorderEdgeRange(level, node))
    {
        const auto &edge_data = facade.GetEdgeData(edge);

        if ((DIRECTION == FORWARD_DIRECTION) ? facade.IsForwardEdge(edge)
                                             : facade.IsBackwardEdge(edge))
        {
            const NodeID to = facade.GetTarget(edge);

            if (!facade.ExcludeNode(to) &&
                checkParentCellRestriction(partition, level, to, args...))
            {
                const auto node_id = DIRECTION == FORWARD_DIRECTION ? node : to;
                const auto node_weight = facade.GetNodeWeight(node_id);
                const auto turn_penalty = facade.GetWeightPenaltyForEdgeID(edge_data.turn_id);

                if constexpr (IS_MANY_TO_MANY)
                {
                    const auto to_weight_64 = from_alias<std::int64_t>(weight) +
                                              from_alias<std::int64_t>(node_weight) +
                                              from_alias<std::int64_t>(turn_penalty);
                    if (!isRepresentableTableWeight(to_weight_64)) [[unlikely]]
                    {
                        if (truncated != nullptr)
                        {
                            *truncated = true;
                        }
                        continue;
                    }

                    const auto node_duration = facade.GetNodeDuration(node_id);
                    const auto turn_duration =
                        facade.GetDurationPenaltyForEdgeID(edge_data.turn_id);
                    const auto to_duration_64 = from_alias<std::int64_t>(data.duration) +
                                                from_alias<std::int64_t>(node_duration) +
                                                from_alias<std::int64_t>(turn_duration);
                    if (!isRepresentableTableDuration(to_duration_64)) [[unlikely]]
                    {
                        if (truncated != nullptr)
                        {
                            *truncated = true;
                        }
                        continue;
                    }

                    const EdgeWeight to_weight{static_cast<std::int32_t>(to_weight_64)};
                    const EdgeDuration to_duration{static_cast<std::int32_t>(to_duration_64)};

                    if constexpr (TRACK_DISTANCE)
                    {
                        const auto node_distance = facade.GetNodeDistance(node_id);
                        const EdgeDistance to_distance = data.distance + node_distance;
                        insertOrUpdate<TRACK_DISTANCE>(
                            query_heap,
                            to,
                            to_weight,
                            {node, false, to_duration, to_distance, data.approach});
                    }
                    else
                    {
                        insertOrUpdate<TRACK_DISTANCE>(
                            query_heap,
                            to,
                            to_weight,
                            {node, false, to_duration, EdgeDistance{0.0f}, data.approach});
                    }
                }
                else
                {
                    // TODO: BOOST_ASSERT(edge_data.weight == node_weight + turn_penalty);

                    const EdgeWeight to_weight =
                        weight + node_weight + alias_cast<EdgeWeight>(turn_penalty);

                    if constexpr (IS_MAP_MATCHING)
                    {
                        const auto node_distance = facade.GetNodeDistance(node_id);

                        const EdgeDistance to_distance = data.distance + node_distance;
                        insertOrUpdate(query_heap, to, to_weight, {node, false, to_distance});
                    }
                    else
                    {
                        insertOrUpdate(query_heap, to, to_weight, {node, false});
                    }
                }
            }
        }
    }
}

template <bool DIRECTION,
          bool TRACK_DISTANCE = true,
          typename Algorithm,
          typename Heap,
          typename... Args>
inline void relaxBorderEdges(const DataFacade<Algorithm> &facade,
                             Heap &query_heap,
                             const NodeID node,
                             const EdgeWeight weight,
                             const typename Heap::DataType &data,
                             const LevelID level,
                             const Args &...args)
{
    relaxBorderEdgesImpl<DIRECTION, TRACK_DISTANCE>(
        facade, query_heap, node, weight, data, level, nullptr, args...);
}

template <bool TRACK_DISTANCE = true>
inline bool updateTableMeeting(TableSearchResult &best,
                               const NodeID middle,
                               const EdgeWeight fwd_weight,
                               const EdgeDuration fwd_duration,
                               [[maybe_unused]] const EdgeDistance fwd_distance,
                               const EdgeWeight fwd_approach,
                               const EdgeWeight rev_weight,
                               const EdgeDuration rev_duration,
                               [[maybe_unused]] const EdgeDistance rev_distance,
                               const EdgeWeight rev_approach)
{
    BOOST_ASSERT(fwd_approach >= EdgeWeight{0});
    BOOST_ASSERT(rev_approach >= EdgeWeight{0});

    const auto path_weight_64 =
        from_alias<std::int64_t>(fwd_weight) + from_alias<std::int64_t>(rev_weight);
    if (!isRepresentableTableWeight(path_weight_64))
    {
        return false;
    }

    const auto approach_sum_64 =
        from_alias<std::int64_t>(fwd_approach) + from_alias<std::int64_t>(rev_approach);
    if (path_weight_64 < approach_sum_64)
    {
        return false;
    }

    const auto path_duration_64 =
        from_alias<std::int64_t>(fwd_duration) + from_alias<std::int64_t>(rev_duration);
    if (!isRepresentableTableDuration(path_duration_64))
    {
        return false;
    }

    const auto path_weight = EdgeWeight{static_cast<std::int32_t>(path_weight_64)};
    if (path_weight > best.Weight)
    {
        return true;
    }

    const auto path_duration = EdgeDuration{static_cast<std::int32_t>(path_duration_64)};
    if constexpr (TRACK_DISTANCE)
    {
        // std::max(+0.0f, x) returns its first argument (+0.0f) when x is negative or -0.0f,
        // guarding against -1 ULP float32 residuals and negative zero.
        const auto path_distance = std::max(EdgeDistance{0.0f}, fwd_distance + rev_distance);
        if (std::tie(path_weight, path_duration, path_distance) <
            std::tie(best.Weight, best.Duration, best.Distance))
        {
            best.Middle = middle;
            best.Weight = path_weight;
            best.Duration = path_duration;
            best.Distance = path_distance;
        }
    }
    else
    {
        if (std::tie(path_weight, path_duration) < std::tie(best.Weight, best.Duration))
        {
            best.Middle = middle;
            best.Weight = path_weight;
            best.Duration = path_duration;
        }
    }

    return true;
}

template <bool DIRECTION,
          bool TRACK_DISTANCE = true,
          typename Algorithm,
          typename Heap,
          typename... Args>
inline void relaxOutgoingEdgesImpl(const DataFacade<Algorithm> &facade,
                                   Heap &forward_heap,
                                   const typename Heap::HeapNode &heapNode,
                                   [[maybe_unused]] bool *truncated,
                                   const Args &...args)
{
    const auto &partition = facade.GetMultiLevelPartition();
    const auto &cells = facade.GetCellStorage();
    const auto &metric = facade.GetCellMetric();

    const auto level = getNodeQueryLevel(partition, heapNode.node, args...);

    static constexpr auto IS_MAP_MATCHING =
        std::is_same_v<SearchEngineData<mld::Algorithm>::MapMatchingQueryHeap, Heap>;
    static constexpr auto IS_MANY_TO_MANY =
        std::is_same_v<SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap, Heap>;

    if constexpr (IS_MANY_TO_MANY)
    {
        if (level == INVALID_LEVEL_ID)
        {
            return;
        }
    }

    if (level >= 1 && !heapNode.data.from_clique_arc)
    {
        if constexpr (DIRECTION == FORWARD_DIRECTION)
        {
            // Shortcuts in forward direction
            const auto &cell =
                cells.GetCell(metric, level, partition.GetCell(level, heapNode.node));
            auto destination = cell.GetDestinationNodes().begin();
            [[maybe_unused]] auto duration = [&]() -> auto
            {
                if constexpr (IS_MANY_TO_MANY)
                {
                    return cell.GetOutDuration(heapNode.node).begin();
                }
                else
                {
                    return 0;
                }
            }();
            [[maybe_unused]] auto distance = [&]() -> auto
            {
                if constexpr (IS_MAP_MATCHING || (IS_MANY_TO_MANY && TRACK_DISTANCE))
                {
                    return cell.GetOutDistance(heapNode.node).begin();
                }
                else
                {
                    return 0;
                }
            }();
            for (auto shortcut_weight : cell.GetOutWeight(heapNode.node))
            {
                BOOST_ASSERT(destination != cell.GetDestinationNodes().end());
                const NodeID to = *destination;

                if (shortcut_weight != INVALID_EDGE_WEIGHT && heapNode.node != to)
                {
                    if constexpr (IS_MANY_TO_MANY)
                    {
                        BOOST_ASSERT(shortcut_weight >= EdgeWeight{0});
                        const auto to_weight_64 = from_alias<std::int64_t>(heapNode.weight) +
                                                  from_alias<std::int64_t>(shortcut_weight);
                        const auto shortcut_duration = *duration;
                        const auto to_duration_64 =
                            from_alias<std::int64_t>(heapNode.data.duration) +
                            from_alias<std::int64_t>(shortcut_duration);

                        if (isRepresentableTableWeight(to_weight_64) &&
                            shortcut_duration != MAXIMAL_EDGE_DURATION &&
                            isRepresentableTableDuration(to_duration_64)) [[likely]]
                        {
                            const EdgeWeight to_weight{static_cast<std::int32_t>(to_weight_64)};
                            const EdgeDuration to_duration{
                                static_cast<std::int32_t>(to_duration_64)};

                            if constexpr (TRACK_DISTANCE)
                            {
                                const EdgeDistance to_distance = heapNode.data.distance + *distance;
                                insertOrUpdate<TRACK_DISTANCE>(forward_heap,
                                                               to,
                                                               to_weight,
                                                               {heapNode.node,
                                                                true,
                                                                to_duration,
                                                                to_distance,
                                                                heapNode.data.approach});
                            }
                            else
                            {
                                insertOrUpdate<TRACK_DISTANCE>(forward_heap,
                                                               to,
                                                               to_weight,
                                                               {heapNode.node,
                                                                true,
                                                                to_duration,
                                                                EdgeDistance{0.0f},
                                                                heapNode.data.approach});
                            }
                        }
                        else if (truncated != nullptr)
                        {
                            *truncated = true;
                        }
                    }
                    else
                    {
                        const EdgeWeight to_weight = heapNode.weight + shortcut_weight;
                        BOOST_ASSERT(to_weight >= heapNode.weight);

                        if constexpr (IS_MAP_MATCHING)
                        {
                            const EdgeDistance to_distance = heapNode.data.distance + *distance;
                            insertOrUpdate(
                                forward_heap, to, to_weight, {heapNode.node, true, to_distance});
                        }
                        else
                        {
                            insertOrUpdate(forward_heap, to, to_weight, {heapNode.node, true});
                        }
                    }
                }
                ++destination;
                if constexpr (IS_MANY_TO_MANY)
                {
                    ++duration;
                }
                if constexpr (IS_MAP_MATCHING || (IS_MANY_TO_MANY && TRACK_DISTANCE))
                {
                    ++distance;
                }
            }
        }
        else
        {
            // Shortcuts in backward direction
            const auto &cell =
                cells.GetCell(metric, level, partition.GetCell(level, heapNode.node));
            auto source = cell.GetSourceNodes().begin();
            [[maybe_unused]] auto duration = [&]() -> auto
            {
                if constexpr (IS_MANY_TO_MANY)
                {
                    return cell.GetInDuration(heapNode.node).begin();
                }
                else
                {
                    return 0;
                }
            }();
            [[maybe_unused]] auto distance = [&]() -> auto
            {
                if constexpr (IS_MAP_MATCHING || (IS_MANY_TO_MANY && TRACK_DISTANCE))
                {
                    return cell.GetInDistance(heapNode.node).begin();
                }
                else
                {
                    return 0;
                }
            }();
            for (auto shortcut_weight : cell.GetInWeight(heapNode.node))
            {
                BOOST_ASSERT(source != cell.GetSourceNodes().end());
                const NodeID to = *source;

                if (shortcut_weight != INVALID_EDGE_WEIGHT && heapNode.node != to)
                {
                    if constexpr (IS_MANY_TO_MANY)
                    {
                        BOOST_ASSERT(shortcut_weight >= EdgeWeight{0});
                        const auto to_weight_64 = from_alias<std::int64_t>(heapNode.weight) +
                                                  from_alias<std::int64_t>(shortcut_weight);
                        const auto shortcut_duration = *duration;
                        const auto to_duration_64 =
                            from_alias<std::int64_t>(heapNode.data.duration) +
                            from_alias<std::int64_t>(shortcut_duration);

                        if (isRepresentableTableWeight(to_weight_64) &&
                            shortcut_duration != MAXIMAL_EDGE_DURATION &&
                            isRepresentableTableDuration(to_duration_64)) [[likely]]
                        {
                            const EdgeWeight to_weight{static_cast<std::int32_t>(to_weight_64)};
                            const EdgeDuration to_duration{
                                static_cast<std::int32_t>(to_duration_64)};

                            if constexpr (TRACK_DISTANCE)
                            {
                                const EdgeDistance to_distance = heapNode.data.distance + *distance;
                                insertOrUpdate<TRACK_DISTANCE>(forward_heap,
                                                               to,
                                                               to_weight,
                                                               {heapNode.node,
                                                                true,
                                                                to_duration,
                                                                to_distance,
                                                                heapNode.data.approach});
                            }
                            else
                            {
                                insertOrUpdate<TRACK_DISTANCE>(forward_heap,
                                                               to,
                                                               to_weight,
                                                               {heapNode.node,
                                                                true,
                                                                to_duration,
                                                                EdgeDistance{0.0f},
                                                                heapNode.data.approach});
                            }
                        }
                        else if (truncated != nullptr)
                        {
                            *truncated = true;
                        }
                    }
                    else
                    {
                        const EdgeWeight to_weight = heapNode.weight + shortcut_weight;
                        BOOST_ASSERT(to_weight >= heapNode.weight);

                        if constexpr (IS_MAP_MATCHING)
                        {
                            const EdgeDistance to_distance = heapNode.data.distance + *distance;
                            insertOrUpdate(
                                forward_heap, to, to_weight, {heapNode.node, true, to_distance});
                        }
                        else
                        {
                            insertOrUpdate(forward_heap, to, to_weight, {heapNode.node, true});
                        }
                    }
                }
                ++source;
                if constexpr (IS_MANY_TO_MANY)
                {
                    ++duration;
                }
                if constexpr (IS_MAP_MATCHING || (IS_MANY_TO_MANY && TRACK_DISTANCE))
                {
                    ++distance;
                }
            }
        }
    }

    // Boundary edges
    relaxBorderEdgesImpl<DIRECTION, TRACK_DISTANCE>(facade,
                                                    forward_heap,
                                                    heapNode.node,
                                                    heapNode.weight,
                                                    heapNode.data,
                                                    level,
                                                    truncated,
                                                    args...);
}

template <bool DIRECTION,
          bool TRACK_DISTANCE = true,
          typename Algorithm,
          typename Heap,
          typename... Args>
    requires std::is_same_v<SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap, Heap>
inline void tableRoutingStep(const DataFacade<Algorithm> &facade,
                             Heap &forward_heap,
                             Heap &reverse_heap,
                             TableSearchResult &best,
                             bool *truncated,
                             const Args &...args)
{
    const auto heap_node = forward_heap.DeleteMinGetHeapNode();

    BOOST_ASSERT(!facade.ExcludeNode(heap_node.node));

    const auto reverse_heap_node = reverse_heap.GetHeapNodeIfWasInserted(heap_node.node);
    if (reverse_heap_node)
    {
        if constexpr (DIRECTION == FORWARD_DIRECTION)
        {
            updateTableMeeting<TRACK_DISTANCE>(best,
                                               heap_node.node,
                                               heap_node.weight,
                                               heap_node.data.duration,
                                               heap_node.data.distance,
                                               heap_node.data.approach,
                                               reverse_heap_node->weight,
                                               reverse_heap_node->data.duration,
                                               reverse_heap_node->data.distance,
                                               reverse_heap_node->data.approach);
        }
        else
        {
            updateTableMeeting<TRACK_DISTANCE>(best,
                                               heap_node.node,
                                               reverse_heap_node->weight,
                                               reverse_heap_node->data.duration,
                                               reverse_heap_node->data.distance,
                                               reverse_heap_node->data.approach,
                                               heap_node.weight,
                                               heap_node.data.duration,
                                               heap_node.data.distance,
                                               heap_node.data.approach);
        }
    }

    // Relax outgoing edges from node
    relaxOutgoingEdgesImpl<DIRECTION, TRACK_DISTANCE>(
        facade, forward_heap, heap_node, truncated, args...);
}

} // namespace detail

template <bool DIRECTION,
          bool TRACK_DISTANCE = true,
          typename Algorithm,
          typename Heap,
          typename... Args>
void relaxOutgoingEdges(const DataFacade<Algorithm> &facade,
                        Heap &forward_heap,
                        const typename Heap::HeapNode &heapNode,
                        const Args &...args)
{
    detail::relaxOutgoingEdgesImpl<DIRECTION, TRACK_DISTANCE>(
        facade, forward_heap, heapNode, nullptr, args...);
}

template <bool DIRECTION, typename Algorithm, typename Heap, typename... Args>
void routingStep(const DataFacade<Algorithm> &facade,
                 Heap &forward_heap,
                 Heap &reverse_heap,
                 NodeID &middle_node,
                 EdgeWeight &path_upper_bound,
                 const std::vector<NodeID> &force_step_nodes,
                 const Args &...args)
{
    const auto heapNode = forward_heap.DeleteMinGetHeapNode();
    const auto weight = heapNode.weight;

    BOOST_ASSERT(!facade.ExcludeNode(heapNode.node));

    // Upper bound for the path source -> target with
    // weight(source -> node) = weight weight(to -> target) ≤ reverse_weight
    // is weight + reverse_weight
    // More tighter upper bound requires additional condition reverse_heap.WasRemoved(to)
    // with weight(to -> target) = reverse_weight and all weights ≥ 0
    const auto reverseHeapNode = reverse_heap.GetHeapNodeIfWasInserted(heapNode.node);
    if (reverseHeapNode)
    {
        auto reverse_weight = reverseHeapNode->weight;
        auto path_weight = weight + reverse_weight;

        if (!shouldForceStep(force_step_nodes, heapNode, *reverseHeapNode) &&
            (path_weight >= EdgeWeight{0}) && (path_weight < path_upper_bound))
        {
            middle_node = heapNode.node;
            path_upper_bound = path_weight;
        }
    }

    // Relax outgoing edges from node
    relaxOutgoingEdges<DIRECTION>(facade, forward_heap, heapNode, args...);
}

template <bool DIRECTION,
          bool TRACK_DISTANCE = true,
          typename Algorithm,
          typename Heap,
          typename... Args>
    requires std::is_same_v<SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap, Heap>
void routingStep(const DataFacade<Algorithm> &facade,
                 Heap &forward_heap,
                 Heap &reverse_heap,
                 TableSearchResult &best,
                 const Args &...args)
{
    detail::tableRoutingStep<DIRECTION, TRACK_DISTANCE>(
        facade, forward_heap, reverse_heap, best, nullptr, args...);
}

// With (s, middle, t) we trace back the paths middle -> s and middle -> t.
// This gives us a packed path (node ids) from the base graph around s and t,
// and overlay node ids otherwise. We then have to unpack the overlay clique
// edges by recursively descending unpacking the path down to the base graph.

using UnpackedNodes = std::vector<NodeID>;
using UnpackedEdges = std::vector<EdgeID>;

struct UnpackedPath
{
    EdgeWeight weight;
    UnpackedNodes nodes;
    UnpackedEdges edges;
};

template <bool TRACK_DISTANCE = true, typename Algorithm, typename Heap, typename... Args>
std::conditional_t<std::is_same_v<SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap, Heap>,
                   std::optional<TableSearchResult>,
                   std::optional<std::pair<NodeID, EdgeWeight>>>
runSearch(const DataFacade<Algorithm> &facade,
          Heap &forward_heap,
          Heap &reverse_heap,
          const std::vector<NodeID> &force_step_nodes,
          EdgeWeight weight_upper_bound,
          const Args &...args)
{
    static constexpr auto IS_MANY_TO_MANY =
        std::is_same_v<SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap, Heap>;

    if constexpr (IS_MANY_TO_MANY)
    {
        // Table search expects forced source seeds to be pre-expanded at level 0 instead of
        // passing force_step_nodes; rejecting nonempty lists prevents stale-frontier errors.
        BOOST_ASSERT_MSG(force_step_nodes.empty(),
                         "ManyToManyQueryHeap runSearch requires pre-expanded forced source seeds "
                         "and empty force_step_nodes");
        if (!force_step_nodes.empty())
        {
            return {};
        }
    }

    if (forward_heap.Empty() || reverse_heap.Empty())
    {
        return {};
    }

    BOOST_ASSERT(!forward_heap.Empty() && forward_heap.MinKey() < INVALID_EDGE_WEIGHT);
    BOOST_ASSERT(!reverse_heap.Empty() && reverse_heap.MinKey() < INVALID_EDGE_WEIGHT);

    if constexpr (IS_MANY_TO_MANY)
    {
        TableSearchResult best;
        best.Weight = weight_upper_bound;
        EdgeWeight forward_heap_min = forward_heap.MinKey();
        EdgeWeight reverse_heap_min = reverse_heap.MinKey();
        const auto initial_forward_min = from_alias<std::int64_t>(forward_heap_min);
        const auto initial_reverse_min = from_alias<std::int64_t>(reverse_heap_min);
        bool forward_truncated = false;
        bool reverse_truncated = false;

        const auto exceeds_bound = [&](const std::int64_t bound)
        {
            // Strictly greater when best.Weight is finite: equal-weight lower bounds may still
            // yield better (duration, distance) tie-breaks.
            return best.Weight != INVALID_EDGE_WEIGHT
                       ? bound > from_alias<std::int64_t>(best.Weight)
                       : bound >= from_alias<std::int64_t>(INVALID_EDGE_WEIGHT);
        };

        while (true)
        {
            bool step_forward = false;
            if (!forward_truncated && !reverse_truncated) [[likely]]
            {
                const auto lower_bound = from_alias<std::int64_t>(forward_heap_min) +
                                         from_alias<std::int64_t>(reverse_heap_min);
                if (exceeds_bound(lower_bound))
                {
                    break;
                }
                step_forward = forward_heap.Size() <= reverse_heap.Size();
            }
            else
            {
                if ((!forward_truncated && forward_heap.Empty()) ||
                    (!reverse_truncated && reverse_heap.Empty()))
                {
                    break;
                }

                const bool forward_can_step =
                    !forward_heap.Empty() &&
                    !exceeds_bound(from_alias<std::int64_t>(forward_heap_min) +
                                   (reverse_truncated
                                        ? initial_reverse_min
                                        : from_alias<std::int64_t>(reverse_heap_min)));
                const bool reverse_can_step =
                    !reverse_heap.Empty() &&
                    !exceeds_bound((forward_truncated
                                        ? initial_forward_min
                                        : from_alias<std::int64_t>(forward_heap_min)) +
                                   from_alias<std::int64_t>(reverse_heap_min));
                if (!forward_can_step && !reverse_can_step)
                {
                    break;
                }

                step_forward = forward_can_step &&
                               (!reverse_can_step || forward_heap.Size() <= reverse_heap.Size());
            }

            if (step_forward)
            {
                detail::tableRoutingStep<FORWARD_DIRECTION, TRACK_DISTANCE>(
                    facade, forward_heap, reverse_heap, best, &forward_truncated, args...);
                if (forward_heap.Empty())
                {
                    if (!forward_truncated)
                    {
                        break;
                    }
                }
                else
                {
                    forward_heap_min = forward_heap.MinKey();
                }
            }
            else
            {
                detail::tableRoutingStep<REVERSE_DIRECTION, TRACK_DISTANCE>(
                    facade, reverse_heap, forward_heap, best, &reverse_truncated, args...);
                if (reverse_heap.Empty())
                {
                    if (!reverse_truncated)
                    {
                        break;
                    }
                }
                else
                {
                    reverse_heap_min = reverse_heap.MinKey();
                }
            }
        }

        if (best.Middle == SPECIAL_NODEID)
        {
            return {};
        }

        return best;
    }
    else
    {
        // run two-Target Dijkstra routing step.
        NodeID middle = SPECIAL_NODEID;
        EdgeWeight weight = weight_upper_bound;
        EdgeWeight forward_heap_min = forward_heap.MinKey();
        EdgeWeight reverse_heap_min = reverse_heap.MinKey();
        while (forward_heap.Size() + reverse_heap.Size() > 0 &&
               forward_heap_min + reverse_heap_min < weight)
        {
            if (!forward_heap.Empty())
            {
                routingStep<FORWARD_DIRECTION>(
                    facade, forward_heap, reverse_heap, middle, weight, force_step_nodes, args...);
                if (!forward_heap.Empty())
                    forward_heap_min = forward_heap.MinKey();
            }
            if (!reverse_heap.Empty())
            {
                routingStep<REVERSE_DIRECTION>(
                    facade, reverse_heap, forward_heap, middle, weight, force_step_nodes, args...);
                if (!reverse_heap.Empty())
                    reverse_heap_min = reverse_heap.MinKey();
            }
        };

        // No path found for both target nodes?
        if (weight >= weight_upper_bound || SPECIAL_NODEID == middle)
        {
            return {};
        }

        return {{middle, weight}};
    }
}

template <typename Algorithm, typename... Args>
UnpackedPath search(SearchEngineData<Algorithm> &engine_working_data,
                    const DataFacade<Algorithm> &facade,
                    typename SearchEngineData<Algorithm>::QueryHeap &forward_heap,
                    typename SearchEngineData<Algorithm>::QueryHeap &reverse_heap,
                    const std::vector<NodeID> &force_step_nodes,
                    EdgeWeight weight_upper_bound,
                    const Args &...args)
{
    auto searchResult = runSearch(
        facade, forward_heap, reverse_heap, force_step_nodes, weight_upper_bound, args...);
    if (!searchResult)
    {
        return {INVALID_EDGE_WEIGHT, std::vector<NodeID>(), std::vector<EdgeID>()};
    }

    auto [middle, weight] = *searchResult;

    const auto &partition = facade.GetMultiLevelPartition();

    // Get packed path as edges {from node ID, to node ID, from_clique_arc}
    auto packed_path = retrievePackedPathFromHeap(forward_heap, reverse_heap, middle);

    // Beware the edge case when start, middle, end are all the same.
    // In this case we return a single node, no edges. We also don't unpack.
    const NodeID source_node = !packed_path.empty() ? std::get<0>(packed_path.front()) : middle;

    // Unpack path
    std::vector<NodeID> unpacked_nodes;
    std::vector<EdgeID> unpacked_edges;
    unpacked_nodes.reserve(packed_path.size());
    unpacked_edges.reserve(packed_path.size());

    unpacked_nodes.push_back(source_node);

    for (auto const &packed_edge : packed_path)
    {
        auto [source, target, overlay_edge] = packed_edge;
        if (!overlay_edge)
        { // a base graph edge
            unpacked_nodes.push_back(target);
            unpacked_edges.push_back(facade.FindEdge(source, target));
        }
        else
        { // an overlay graph edge
            LevelID level = getNodeQueryLevel(partition, source, args...);
            CellID parent_cell_id = partition.GetCell(level, source);
            BOOST_ASSERT(parent_cell_id == partition.GetCell(level, target));

            LevelID sublevel = level - 1;

            constexpr bool has_cache = requires { engine_working_data.unpacking_cache; };

            bool cache_hit = false;
            if constexpr (has_cache)
            {
                if (engine_working_data.unpacking_cache)
                {
                    const MLDUnpackingCacheKey cache_key{
                        source, target, sublevel, parent_cell_id, facade.getUnpackingCacheId()};
                    auto &cache = *engine_working_data.unpacking_cache;
                    if (auto *cached = cache.get(cache_key))
                    {
                        BOOST_ASSERT(cached->nodes.size() > 1);
                        BOOST_ASSERT(cached->nodes.front() == source);
                        BOOST_ASSERT(cached->nodes.back() == target);
                        unpacked_nodes.insert(unpacked_nodes.end(),
                                              std::next(cached->nodes.begin()),
                                              cached->nodes.end());
                        unpacked_edges.insert(
                            unpacked_edges.end(), cached->edges.begin(), cached->edges.end());
                        cache_hit = true;
                    }
                }
            }

            if (!cache_hit)
            {
                forward_heap.Clear();
                reverse_heap.Clear();
                forward_heap.Insert(source, {0}, {source});
                reverse_heap.Insert(target, {0}, {target});

                auto unpacked_subpath = search(engine_working_data,
                                               facade,
                                               forward_heap,
                                               reverse_heap,
                                               force_step_nodes,
                                               INVALID_EDGE_WEIGHT,
                                               sublevel,
                                               parent_cell_id);
                BOOST_ASSERT(!unpacked_subpath.edges.empty());
                BOOST_ASSERT(unpacked_subpath.nodes.size() > 1);
                BOOST_ASSERT(unpacked_subpath.nodes.front() == source);
                BOOST_ASSERT(unpacked_subpath.nodes.back() == target);
                unpacked_nodes.insert(unpacked_nodes.end(),
                                      std::next(unpacked_subpath.nodes.begin()),
                                      unpacked_subpath.nodes.end());
                unpacked_edges.insert(unpacked_edges.end(),
                                      unpacked_subpath.edges.begin(),
                                      unpacked_subpath.edges.end());

                if constexpr (has_cache)
                {
                    if (engine_working_data.unpacking_cache)
                    {
                        const MLDUnpackingCacheKey cache_key{
                            source, target, sublevel, parent_cell_id, facade.getUnpackingCacheId()};
                        engine_working_data.unpacking_cache->insert(
                            cache_key,
                            {std::move(unpacked_subpath.nodes), std::move(unpacked_subpath.edges)});
                    }
                }
            }
        }
    }

    return {weight, std::move(unpacked_nodes), std::move(unpacked_edges)};
}

template <typename Algorithm, typename... Args>
EdgeDistance
searchDistance(SearchEngineData<Algorithm> &,
               const DataFacade<Algorithm> &facade,
               typename SearchEngineData<Algorithm>::MapMatchingQueryHeap &forward_heap,
               typename SearchEngineData<Algorithm>::MapMatchingQueryHeap &reverse_heap,
               const std::vector<NodeID> &force_step_nodes,
               EdgeWeight weight_upper_bound,
               const Args &...args)
{

    auto searchResult = runSearch(
        facade, forward_heap, reverse_heap, force_step_nodes, weight_upper_bound, args...);
    if (!searchResult)
    {
        return INVALID_EDGE_DISTANCE;
    }

    auto [middle, _] = *searchResult;

    auto distance = forward_heap.GetData(middle).distance + reverse_heap.GetData(middle).distance;

    return distance;
}

// Alias to be compatible with the CH-based search
template <typename Algorithm, typename PhantomEndpointT>
inline void search(SearchEngineData<Algorithm> &engine_working_data,
                   const DataFacade<Algorithm> &facade,
                   typename SearchEngineData<Algorithm>::QueryHeap &forward_heap,
                   typename SearchEngineData<Algorithm>::QueryHeap &reverse_heap,
                   EdgeWeight &weight,
                   std::vector<NodeID> &unpacked_nodes,
                   const std::vector<NodeID> &force_step_nodes,
                   const PhantomEndpointT &endpoints,
                   const EdgeWeight weight_upper_bound = INVALID_EDGE_WEIGHT)
{
    // TODO: change search calling interface to use unpacked_edges result
    auto unpacked_path = search(engine_working_data,
                                facade,
                                forward_heap,
                                reverse_heap,
                                force_step_nodes,
                                weight_upper_bound,
                                endpoints);
    weight = unpacked_path.weight;
    unpacked_nodes = std::move(unpacked_path.nodes);
}

// TODO: refactor CH-related stub to use unpacked_edges
template <typename RandomIter, typename FacadeT>
void unpackPath(const FacadeT &facade,
                RandomIter packed_path_begin,
                RandomIter packed_path_end,
                const PhantomEndpoints &route_endpoints,
                std::vector<PathData> &unpacked_path)
{
    const auto nodes_number = std::distance(packed_path_begin, packed_path_end);
    BOOST_ASSERT(nodes_number > 0);

    std::vector<NodeID> unpacked_nodes;
    std::vector<EdgeID> unpacked_edges;
    unpacked_nodes.reserve(nodes_number);
    unpacked_edges.reserve(nodes_number);

    unpacked_nodes.push_back(*packed_path_begin);
    if (nodes_number > 1)
    {
        util::for_each_pair(
            packed_path_begin,
            packed_path_end,
            [&facade, &unpacked_nodes, &unpacked_edges](const auto from, const auto to)
            {
                unpacked_nodes.push_back(to);
                unpacked_edges.push_back(facade.FindEdge(from, to));
            });
    }

    annotatePath(facade, route_endpoints, unpacked_nodes, unpacked_edges, unpacked_path);
}

template <typename Algorithm>
double getNetworkDistance(SearchEngineData<Algorithm> &engine_working_data,
                          const DataFacade<Algorithm> &facade,
                          typename SearchEngineData<Algorithm>::MapMatchingQueryHeap &forward_heap,
                          typename SearchEngineData<Algorithm>::MapMatchingQueryHeap &reverse_heap,
                          const PhantomNode &source_phantom,
                          const PhantomNode &target_phantom,
                          EdgeWeight weight_upper_bound = INVALID_EDGE_WEIGHT)
{
    forward_heap.Clear();
    reverse_heap.Clear();

    if (source_phantom.IsValidForwardSource())
    {
        forward_heap.Insert(source_phantom.forward_segment_id.id,
                            source_phantom.GetForwardWeightAsSource(),
                            {source_phantom.forward_segment_id.id,
                             false,
                             source_phantom.GetForwardDistanceAsSource()});
    }

    if (source_phantom.IsValidReverseSource())
    {
        forward_heap.Insert(source_phantom.reverse_segment_id.id,
                            source_phantom.GetReverseWeightAsSource(),
                            {source_phantom.reverse_segment_id.id,
                             false,
                             source_phantom.GetReverseDistanceAsSource()});
    }

    if (target_phantom.IsValidForwardTarget())
    {
        reverse_heap.Insert(target_phantom.forward_segment_id.id,
                            target_phantom.GetForwardWeightAsTarget(),
                            {target_phantom.forward_segment_id.id,
                             false,
                             target_phantom.GetForwardDistanceAsTarget()});
    }

    if (target_phantom.IsValidReverseTarget())
    {
        reverse_heap.Insert(target_phantom.reverse_segment_id.id,
                            target_phantom.GetReverseWeightAsTarget(),
                            {target_phantom.reverse_segment_id.id,
                             false,
                             target_phantom.GetReverseDistanceAsTarget()});
    }

    const PhantomEndpoints endpoints{source_phantom, target_phantom};

    auto distance = searchDistance(
        engine_working_data, facade, forward_heap, reverse_heap, {}, weight_upper_bound, endpoints);

    if (distance == INVALID_EDGE_DISTANCE)
    {
        return std::numeric_limits<double>::max();
    }
    return from_alias<double>(distance);
}

} // namespace osrm::engine::routing_algorithms::mld

#endif // OSRM_ENGINE_ROUTING_BASE_MLD_HPP
