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

struct SearchResult
{
    NodeID Middle = SPECIAL_NODEID;
    EdgeWeight Weight = INVALID_EDGE_WEIGHT;
    EdgeDuration Duration = MAXIMAL_EDGE_DURATION;
    EdgeDistance Distance = MAXIMAL_EDGE_DISTANCE;

    auto metrics() const { return std::tie(Weight, Duration, Distance); }
};

template <typename Heap>
inline constexpr bool IS_TABLE_HEAP =
    std::is_same_v<SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap, Heap>;

template <typename Heap>
inline constexpr bool IS_MAP_MATCHING_HEAP =
    std::is_same_v<SearchEngineData<mld::Algorithm>::MapMatchingQueryHeap, Heap>;

template <typename Heap>
void insertOrUpdate(Heap &heap,
                    const NodeID node,
                    const EdgeWeight weight,
                    const typename Heap::DataType &data)
{
    auto *entry = heap.GetHeapNodeIfWasInserted(node);
    if (!entry)
    {
        heap.Insert(node, weight, data);
        return;
    }
    if (entry->WasRemoved())
        return;

    if (weight < entry->weight)
    {
        entry->data = data;
        entry->weight = weight;
        heap.DecreaseKey(*entry);
    }
    else if constexpr (IS_TABLE_HEAP<Heap>)
    {
        const auto &old = entry->data;
        if (weight == entry->weight && std::tie(data.duration, data.distance, data.parent) <
                                           std::tie(old.duration, old.distance, old.parent))
            entry->data = data;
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

inline std::int64_t addTableShortcutDuration(const EdgeDuration base, const EdgeDuration shortcut)
{
    // Preserve MAXIMAL_EDGE_DURATION as invalid even if a negative source offset would pull
    // the sum back into range.
    const auto lhs = shortcut == MAXIMAL_EDGE_DURATION ? EdgeDuration{0} : base;
    return from_alias<std::int64_t>(lhs) + from_alias<std::int64_t>(shortcut);
}

inline void relaxTableEdge(SearchEngineData<mld::Algorithm>::ManyToManyQueryHeap &heap,
                           NodeID from,
                           NodeID to,
                           bool shortcut,
                           std::int64_t weight,
                           std::int64_t duration,
                           EdgeDistance distance,
                           EdgeWeight approach,
                           bool *truncated)
{
    if (!isRepresentableTableWeight(weight) || !isRepresentableTableDuration(duration)) [[unlikely]]
    {
        if (truncated)
            *truncated = true;
        return;
    }
    insertOrUpdate(heap,
                   to,
                   to_alias<EdgeWeight>(weight),
                   {from, shortcut, to_alias<EdgeDuration>(duration), distance, approach});
}

inline bool updateTableMeeting(SearchResult &best,
                               NodeID middle,
                               EdgeWeight lhs_weight,
                               const ManyToManyMultiLayerDijkstraHeapData &lhs,
                               EdgeWeight rhs_weight,
                               const ManyToManyMultiLayerDijkstraHeapData &rhs)
{
    BOOST_ASSERT(lhs.approach >= EdgeWeight{0} && rhs.approach >= EdgeWeight{0});
    const auto weight = from_alias<std::int64_t>(lhs_weight) + from_alias<std::int64_t>(rhs_weight);
    const auto duration =
        from_alias<std::int64_t>(lhs.duration) + from_alias<std::int64_t>(rhs.duration);
    const auto approach =
        from_alias<std::int64_t>(lhs.approach) + from_alias<std::int64_t>(rhs.approach);
    if (weight < approach || !isRepresentableTableWeight(weight) ||
        !isRepresentableTableDuration(duration))
        return false;

    // Clamp negative zero and rounding error when subtracting partial edges.
    const SearchResult candidate{middle,
                                 to_alias<EdgeWeight>(weight),
                                 to_alias<EdgeDuration>(duration),
                                 std::max(EdgeDistance{0.0f}, lhs.distance + rhs.distance)};
    if (candidate.metrics() < best.metrics())
        best = candidate;
    return true;
}

template <bool DIRECTION, typename Algorithm, typename Heap, typename... Args>
inline void relaxBorderEdges(const DataFacade<Algorithm> &facade,
                             Heap &heap,
                             const NodeID node,
                             const EdgeWeight weight,
                             [[maybe_unused]] const typename Heap::DataType &data,
                             const LevelID level,
                             [[maybe_unused]] bool *truncated,
                             const Args &...args)
{
    const auto &partition = facade.GetMultiLevelPartition();
    for (const auto edge : facade.GetBorderEdgeRange(level, node))
    {
        if (DIRECTION == FORWARD_DIRECTION ? !facade.IsForwardEdge(edge)
                                           : !facade.IsBackwardEdge(edge))
            continue;

        const auto to = facade.GetTarget(edge);
        if (facade.ExcludeNode(to) || !checkParentCellRestriction(partition, level, to, args...))
            continue;

        const auto node_id = DIRECTION == FORWARD_DIRECTION ? node : to;
        const auto turn = facade.GetEdgeData(edge).turn_id;
        const auto node_weight = facade.GetNodeWeight(node_id);
        const auto turn_penalty = facade.GetWeightPenaltyForEdgeID(turn);
        if constexpr (IS_TABLE_HEAP<Heap>)
        {
            const auto next_weight = from_alias<std::int64_t>(weight) +
                                     from_alias<std::int64_t>(node_weight) +
                                     from_alias<std::int64_t>(turn_penalty);
            const auto next_duration =
                from_alias<std::int64_t>(data.duration) +
                from_alias<std::int64_t>(facade.GetNodeDuration(node_id)) +
                from_alias<std::int64_t>(facade.GetDurationPenaltyForEdgeID(turn));
            relaxTableEdge(heap,
                           node,
                           to,
                           false,
                           next_weight,
                           next_duration,
                           data.distance + facade.GetNodeDistance(node_id),
                           data.approach,
                           truncated);
        }
        else
        {
            const auto next_weight = weight + node_weight + alias_cast<EdgeWeight>(turn_penalty);
            if constexpr (IS_MAP_MATCHING_HEAP<Heap>)
                insertOrUpdate(heap,
                               to,
                               next_weight,
                               {node, false, data.distance + facade.GetNodeDistance(node_id)});
            else
                insertOrUpdate(heap, to, next_weight, {node, false});
        }
    }
}
} // namespace detail

template <bool DIRECTION, typename Algorithm, typename Heap, typename... Args>
void relaxOutgoingEdges(const DataFacade<Algorithm> &facade,
                        Heap &heap,
                        const typename Heap::HeapNode &entry,
                        bool *truncated,
                        const Args &...args)
{
    constexpr bool FORWARD = DIRECTION == FORWARD_DIRECTION;
    const auto &partition = facade.GetMultiLevelPartition();
    const auto node = entry.node;
    const auto level = getNodeQueryLevel(partition, node, args...);
    if constexpr (IS_TABLE_HEAP<Heap>)
        if (level == INVALID_LEVEL_ID)
            return;

    if (level >= 1 && !entry.data.from_clique_arc)
    {
        const auto &cell = facade.GetCellStorage().GetCell(
            facade.GetCellMetric(), level, partition.GetCell(level, node));
        const auto nodes = FORWARD ? cell.GetDestinationNodes() : cell.GetSourceNodes();
        auto next = nodes.begin();

        // Forward searches read rows, reverse searches read columns. Fetch only the
        // metrics used by the current heap.
        const auto weights = [&]
        {
            if constexpr (FORWARD)
                return cell.GetOutWeight(node);
            else
                return cell.GetInWeight(node);
        }();
        [[maybe_unused]] auto duration = [&]
        {
            if constexpr (!IS_TABLE_HEAP<Heap>)
                return nullptr;
            else if constexpr (FORWARD)
                return cell.GetOutDuration(node).begin();
            else
                return cell.GetInDuration(node).begin();
        }();
        [[maybe_unused]] auto distance = [&]
        {
            if constexpr (!IS_TABLE_HEAP<Heap> && !IS_MAP_MATCHING_HEAP<Heap>)
                return nullptr;
            else if constexpr (FORWARD)
                return cell.GetOutDistance(node).begin();
            else
                return cell.GetInDistance(node).begin();
        }();

        for (const auto weight : weights)
        {
            BOOST_ASSERT(next != nodes.end());
            const NodeID to = *next++;
            if (weight != INVALID_EDGE_WEIGHT && node != to)
            {
                BOOST_ASSERT(weight >= EdgeWeight{0});
                if constexpr (IS_TABLE_HEAP<Heap>)
                {
                    const auto next_weight =
                        from_alias<std::int64_t>(entry.weight) + from_alias<std::int64_t>(weight);
                    const auto next_duration =
                        detail::addTableShortcutDuration(entry.data.duration, *duration);
                    detail::relaxTableEdge(heap,
                                           node,
                                           to,
                                           true,
                                           next_weight,
                                           next_duration,
                                           entry.data.distance + *distance,
                                           entry.data.approach,
                                           truncated);
                }
                else
                {
                    BOOST_ASSERT(from_alias<std::int64_t>(entry.weight) +
                                     from_alias<std::int64_t>(weight) <=
                                 std::numeric_limits<std::int32_t>::max());
                    if constexpr (IS_MAP_MATCHING_HEAP<Heap>)
                        insertOrUpdate(heap,
                                       to,
                                       entry.weight + weight,
                                       {node, true, entry.data.distance + *distance});
                    else
                        insertOrUpdate(heap, to, entry.weight + weight, {node, true});
                }
            }
            if constexpr (IS_TABLE_HEAP<Heap>)
                ++duration;
            if constexpr (IS_TABLE_HEAP<Heap> || IS_MAP_MATCHING_HEAP<Heap>)
                ++distance;
        }
    }
    detail::relaxBorderEdges<DIRECTION>(
        facade, heap, node, entry.weight, entry.data, level, truncated, args...);
}

template <bool DIRECTION, typename Algorithm, typename Heap, typename... Args>
void routingStep(const DataFacade<Algorithm> &facade,
                 Heap &heap,
                 Heap &other,
                 SearchResult &best,
                 const std::vector<NodeID> &force_step_nodes,
                 bool &truncated,
                 const Args &...args)
{
    const auto entry = heap.DeleteMinGetHeapNode();
    BOOST_ASSERT(!facade.ExcludeNode(entry.node));

    if (const auto *opposite = other.GetHeapNodeIfWasInserted(entry.node))
    {
        if constexpr (IS_TABLE_HEAP<Heap>)
            detail::updateTableMeeting(
                best, entry.node, entry.weight, entry.data, opposite->weight, opposite->data);
        else
        {
            const auto weight = entry.weight + opposite->weight;
            if (weight >= EdgeWeight{0} && weight < best.Weight &&
                !shouldForceStep(force_step_nodes, entry, *opposite))
            {
                best.Middle = entry.node;
                best.Weight = weight;
            }
        }
    }
    relaxOutgoingEdges<DIRECTION>(facade, heap, entry, &truncated, args...);
}

// Alternative path search also takes individual weight-only steps.
template <bool DIRECTION, typename Algorithm, typename Heap, typename... Args>
void routingStep(const DataFacade<Algorithm> &facade,
                 Heap &heap,
                 Heap &other,
                 NodeID &middle,
                 EdgeWeight &weight,
                 const std::vector<NodeID> &force_step_nodes,
                 const Args &...args)
{
    SearchResult best{middle, weight};
    bool truncated = false;
    routingStep<DIRECTION>(facade, heap, other, best, force_step_nodes, truncated, args...);
    middle = best.Middle;
    weight = best.Weight;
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

template <typename Algorithm, typename Heap, typename... Args>
std::conditional_t<IS_TABLE_HEAP<Heap>,
                   std::optional<SearchResult>,
                   std::optional<std::pair<NodeID, EdgeWeight>>>
runSearch(const DataFacade<Algorithm> &facade,
          Heap &forward_heap,
          Heap &reverse_heap,
          const std::vector<NodeID> &force_step_nodes,
          EdgeWeight weight_upper_bound,
          const Args &...args)
{
    if constexpr (IS_TABLE_HEAP<Heap>)
    {
        // Tables expand forced sources before entering the search.
        BOOST_ASSERT(force_step_nodes.empty());
    }
    if (forward_heap.Empty() || reverse_heap.Empty())
        return {};

    SearchResult best{SPECIAL_NODEID, weight_upper_bound};
    auto forward_min = from_alias<std::int64_t>(forward_heap.MinKey());
    auto reverse_min = from_alias<std::int64_t>(reverse_heap.MinKey());
    BOOST_ASSERT(forward_heap.MinKey() < INVALID_EDGE_WEIGHT);
    BOOST_ASSERT(reverse_heap.MinKey() < INVALID_EDGE_WEIGHT);
    [[maybe_unused]] const auto initial_forward = forward_min;
    [[maybe_unused]] const auto initial_reverse = reverse_min;
    bool forward_truncated = false;
    bool reverse_truncated = false;

    while (!forward_heap.Empty() || !reverse_heap.Empty())
    {
        bool forward = !forward_heap.Empty();
        bool reverse = !reverse_heap.Empty();
        const auto limit = from_alias<std::int64_t>(best.Weight);
        if constexpr (IS_TABLE_HEAP<Heap>)
        {
            // A truncated frontier can no longer bound the opposite search.
            // Fall back to its initial minimum and allow ties on finite weights.
            if ((!forward && !forward_truncated) || (!reverse && !reverse_truncated))
                break;
            const auto bound = limit - (best.Weight == INVALID_EDGE_WEIGHT);
            forward = forward &&
                      forward_min + (reverse_truncated ? initial_reverse : reverse_min) <= bound;
            reverse = reverse &&
                      reverse_min + (forward_truncated ? initial_forward : forward_min) <= bound;
            if (!forward && !reverse)
                break;
            if (forward && reverse)
            {
                forward = forward_heap.Size() <= reverse_heap.Size();
                reverse = !forward;
            }
        }
        else if (forward_min + reverse_min >= limit)
            break;

        if (forward)
        {
            routingStep<FORWARD_DIRECTION>(facade,
                                           forward_heap,
                                           reverse_heap,
                                           best,
                                           force_step_nodes,
                                           forward_truncated,
                                           args...);
            if (!forward_heap.Empty())
                forward_min = from_alias<std::int64_t>(forward_heap.MinKey());
        }
        if (reverse)
        {
            routingStep<REVERSE_DIRECTION>(facade,
                                           reverse_heap,
                                           forward_heap,
                                           best,
                                           force_step_nodes,
                                           reverse_truncated,
                                           args...);
            if (!reverse_heap.Empty())
                reverse_min = from_alias<std::int64_t>(reverse_heap.MinKey());
        }
    }
    if (best.Middle == SPECIAL_NODEID)
        return {};
    if constexpr (IS_TABLE_HEAP<Heap>)
        return best;
    else
        return {{best.Middle, best.Weight}};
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
