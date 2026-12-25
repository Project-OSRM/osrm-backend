#ifndef OSRM_ENGINE_REACHABILITY_HPP
#define OSRM_ENGINE_REACHABILITY_HPP

#include "engine/algorithm.hpp"
#include "engine/phantom_node.hpp"
#include "engine/routing_algorithms/routing_base.hpp"
#include "engine/search_engine_data.hpp"

#include "util/typedefs.hpp"

#include <boost/assert.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace osrm::engine::routing_algorithms
{

enum class ReachabilitySearchStatus : std::uint8_t
{
    Complete,
    SearchNodeLimitReached,
    ArithmeticOverflow,
    UnsupportedMetric
};

// Costs at the first coordinate in the edge-based node's legal geometry direction.
// Reverse-search costs describe travel from that coordinate to the target.
struct ReachabilityNode
{
    NodeID node;
    EdgeWeight weight;
    EdgeDuration duration;

    bool operator==(const ReachabilityNode &) const = default;
};

struct ReachabilitySearchResult
{
    std::vector<ReachabilityNode> nodes;
    // Over-cutoff labels on candidate roads can suppress higher-weight alternatives.
    // The flat reference and fallback return competitors for all reachable roads.
    std::vector<ReachabilityNode> competitors;
    ReachabilitySearchStatus status = ReachabilitySearchStatus::Complete;
    std::size_t duration_settled = 0;
    std::size_t weighted_settled = 0;
    bool used_flat_search = false;

    // Labels are usable only after the entire search completes successfully.
    bool isComplete() const { return status == ReachabilitySearchStatus::Complete; }
};

namespace mld
{
namespace detail
{

using ReachabilityMetric = std::int64_t;
using ReachabilityKey = std::pair<EdgeWeight, EdgeDuration>;

struct ReachabilitySeed
{
    NodeID node;
    ReachabilityKey key;
};

template <typename Metric> bool checkedMetric(const ReachabilityMetric value, Metric &result)
{
    using Value = typename Metric::value_type;
    if (value < std::numeric_limits<Value>::min() || value >= std::numeric_limits<Value>::max())
        return false;
    result = Metric{static_cast<Value>(value)};
    return true;
}

template <bool DIRECTION, typename FacadeT>
auto makeReachabilitySeeds(const FacadeT &facade, const PhantomNodeCandidates &candidates)
{
    std::vector<ReachabilitySeed> seeds;
    const auto add_seed = [&](NodeID node, EdgeWeight weight, EdgeDuration duration)
    {
        BOOST_ASSERT(node < facade.GetNumberOfNodes());
        if (!facade.ExcludeNode(node))
            seeds.push_back({node, {weight, duration}});
    };
    for (const auto &endpoint : candidates)
    {
        if (DIRECTION ? endpoint.IsValidForwardSource() : endpoint.IsValidForwardTarget())
            add_seed(endpoint.forward_segment_id.id,
                     DIRECTION ? endpoint.GetForwardWeightAsSource()
                               : endpoint.GetForwardWeightAsTarget(),
                     DIRECTION ? endpoint.GetForwardDurationAsSource()
                               : endpoint.GetForwardDurationAsTarget());
        if (DIRECTION ? endpoint.IsValidReverseSource() : endpoint.IsValidReverseTarget())
            add_seed(endpoint.reverse_segment_id.id,
                     DIRECTION ? endpoint.GetReverseWeightAsSource()
                               : endpoint.GetReverseWeightAsTarget(),
                     DIRECTION ? endpoint.GetReverseDurationAsSource()
                               : endpoint.GetReverseDurationAsTarget());
    }
    return seeds;
}

template <bool DIRECTION, typename FacadeT, typename Visitor>
void visitReachabilityEdges(const FacadeT &facade, LevelID level, NodeID node, Visitor visit)
{
    for (const auto edge : facade.GetBorderEdgeRange(level, node))
    {
        if (!(DIRECTION ? facade.IsForwardEdge(edge) : facade.IsBackwardEdge(edge)))
            continue;
        const auto target = facade.GetTarget(edge);
        if (facade.ExcludeNode(target))
            continue;
        if (!visit(target, DIRECTION ? node : target, facade.GetEdgeData(edge).turn_id))
            break;
    }
}

} // namespace detail

// Build once per immutable MLD facade (including its exclusions), not per query. Uses only
// existing dataset data. The facade must outlive the index.
template <typename FacadeT> class ReachabilityIndex
{
  public:
    explicit ReachabilityIndex(const FacadeT &facade) : m_facade(facade)
    {
        using detail::ReachabilityMetric;
        const auto count = facade.GetNumberOfNodes();
        m_nodes_by_geometry.reserve(count);
        m_road_durations.resize(count);
        for (NodeID node = 0; node < count; ++node)
        {
            if (facade.ExcludeNode(node))
                continue;
            const auto geometry = facade.GetGeometryIndex(node);
            m_nodes_by_geometry.emplace_back(geometry.id, node);
            const auto sum_durations = [](const auto &segments) -> ReachabilityMetric
            {
                ReachabilityMetric sum = 0;
                for (const auto duration : segments)
                {
                    if (duration == INVALID_SEGMENT_DURATION)
                        return -1;
                    sum += from_alias<ReachabilityMetric>(duration);
                }
                return sum;
            };
            const auto sum =
                geometry.forward
                    ? sum_durations(facade.GetUncompressedForwardDurations(geometry.id))
                    : sum_durations(facade.GetUncompressedReverseDurations(geometry.id));
            const auto has_closed_segment = [](const auto &weights)
            { return std::ranges::find(weights, INVALID_SEGMENT_WEIGHT) != weights.end(); };
            const auto closed =
                geometry.forward
                    ? has_closed_segment(facade.GetUncompressedForwardWeights(geometry.id))
                    : has_closed_segment(facade.GetUncompressedReverseWeights(geometry.id));
            if (closed || sum < 0 || !detail::checkedMetric(sum, m_road_durations[node]))
                m_road_durations[node] = INVALID_EDGE_DURATION;
        }
        std::sort(m_nodes_by_geometry.begin(), m_nodes_by_geometry.end());

        for (NodeID node = 0; node < count; ++node)
        {
            if (facade.ExcludeNode(node))
                continue;
            detail::visitReachabilityEdges<FORWARD_DIRECTION>(
                facade,
                0,
                node,
                [&](NodeID target, NodeID, NodeID turn)
                {
                    const auto weight =
                        from_alias<ReachabilityMetric>(facade.GetNodeWeight(node)) +
                        from_alias<ReachabilityMetric>(facade.GetWeightPenaltyForEdgeID(turn));
                    const auto duration =
                        from_alias<ReachabilityMetric>(facade.GetNodeDuration(node)) +
                        from_alias<ReachabilityMetric>(facade.GetDurationPenaltyForEdgeID(turn));
                    if (m_road_durations[node] == INVALID_EDGE_DURATION ||
                        facade.GetNodeWeight(node) == INVALID_EDGE_WEIGHT || weight < 0 ||
                        (weight == 0 && duration < 0))
                        m_valid_metric = false;
                    // The customizer settles by weight. With zero-weight arcs it cannot
                    // guarantee that every equal-weight duration improvement is propagated.
                    m_use_shortcuts = m_use_shortcuts && weight > 0;
                    m_outbound_prunable = m_outbound_prunable && duration >= 0;
                    if (m_road_durations[target] != INVALID_EDGE_DURATION)
                    {
                        const auto inbound = duration - roadDuration(node) + roadDuration(target);
                        m_inbound_prunable = m_inbound_prunable && inbound >= 0;
                    }
                    return true;
                });
        }
    }

    const FacadeT &getFacade() const { return m_facade; }
    bool isValidMetric() const { return m_valid_metric; }
    bool canUseShortcuts() const { return m_use_shortcuts; }
    template <bool DIRECTION> bool canPrune() const
    { return DIRECTION ? m_outbound_prunable : m_inbound_prunable; }
    detail::ReachabilityMetric roadDuration(NodeID node) const
    { return from_alias<detail::ReachabilityMetric>(m_road_durations[node]); }
    bool isClosed(NodeID node) const { return m_road_durations[node] == INVALID_EDGE_DURATION; }

    template <typename Visitor> void visitRoadNodes(PackedGeometryID geometry, Visitor visit) const
    {
        for (auto iter = std::lower_bound(m_nodes_by_geometry.begin(),
                                          m_nodes_by_geometry.end(),
                                          std::pair{geometry, NodeID{0}});
             iter != m_nodes_by_geometry.end() && iter->first == geometry;
             ++iter)
            visit(iter->second);
    }

  private:
    const FacadeT &m_facade;
    std::vector<std::pair<PackedGeometryID, NodeID>> m_nodes_by_geometry;
    std::vector<EdgeDuration> m_road_durations;
    bool m_outbound_prunable = true;
    bool m_inbound_prunable = true;
    bool m_use_shortcuts = true;
    bool m_valid_metric = true;
};

namespace detail
{

struct ReachabilityTimeHeapData
{
};
using ReachabilityTimeHeap = util::QueryHeap<NodeID,
                                             NodeID,
                                             ReachabilityMetric,
                                             ReachabilityTimeHeapData,
                                             util::UnorderedMapStorage<NodeID, int>>;

template <bool DIRECTION, typename FacadeT>
void findReachabilityCandidates(const ReachabilityIndex<FacadeT> &index,
                                const std::vector<ReachabilitySeed> &seeds,
                                EdgeDuration cutoff,
                                std::size_t budget,
                                ReachabilityTimeHeap &heap,
                                std::unordered_set<NodeID> &targets,
                                ReachabilitySearchResult &result)
{
    const auto &facade = index.getFacade();
    std::unordered_set<PackedGeometryID> roads;
    const auto expand = [&](NodeID node, ReachabilityMetric time, bool virtual_seed)
    {
        visitReachabilityEdges<DIRECTION>(
            facade,
            0,
            node,
            [&](NodeID target, NodeID metric_node, NodeID turn)
            {
                auto delta =
                    from_alias<ReachabilityMetric>(facade.GetNodeDuration(metric_node)) +
                    from_alias<ReachabilityMetric>(facade.GetDurationPenaltyForEdgeID(turn));
                if constexpr (!DIRECTION)
                {
                    // Inbound candidate cost is anchored at the far end of the road, so a
                    // road can qualify even when its start is outside the contour. A virtual
                    // seed already ends at the snapped point, not the far end of that road.
                    delta +=
                        (virtual_seed ? 0 : index.roadDuration(node)) - index.roadDuration(target);
                }
                BOOST_ASSERT(virtual_seed || delta >= 0);
                const auto next = time + delta;
                if (next > from_alias<ReachabilityMetric>(cutoff))
                    return true;
                if (auto *old = heap.GetHeapNodeIfWasInserted(target))
                {
                    if (next < old->weight)
                    {
                        BOOST_ASSERT(!old->WasRemoved());
                        old->weight = next;
                        heap.DecreaseKey(*old);
                    }
                }
                else if (heap.Occupancy() < budget)
                    heap.Insert(target, next, {});
                else
                {
                    result.status = ReachabilitySearchStatus::SearchNodeLimitReached;
                    return false;
                }
                return true;
            });
    };

    // Seed labels are virtual. Relax their edges directly so a genuine path can re-enter them.
    for (const auto &seed : seeds)
    {
        roads.insert(facade.GetGeometryIndex(seed.node).id);
        expand(seed.node, from_alias<ReachabilityMetric>(seed.key.second), true);
        if (!result.isComplete())
            return;
    }
    while (!heap.Empty())
    {
        const auto label = heap.DeleteMinGetHeapNode();
        ++result.duration_settled;
        roads.insert(facade.GetGeometryIndex(label.node).id);
        expand(label.node, label.weight, false);
        if (!result.isComplete())
            return;
    }

    // Include every direction of each road, even if that direction was not in time.
    for (const auto road : roads)
        index.visitRoadNodes(road, [&](NodeID node) { targets.insert(node); });
}

template <bool DIRECTION, typename FacadeT, typename SelectLevel, typename VisitShortcuts>
void searchReachabilityWeights(SearchEngineData<Algorithm>::ReachabilityQueryHeap &heap,
                               const FacadeT &facade,
                               const std::vector<ReachabilitySeed> &seeds,
                               EdgeDuration cutoff,
                               std::size_t budget,
                               const ReachabilityTimeHeap *time_heap,
                               std::unordered_set<NodeID> *targets,
                               SelectLevel select_level,
                               VisitShortcuts visit_shortcuts,
                               ReachabilitySearchResult &result)
{
    auto discovered = time_heap ? time_heap->Occupancy() : 0;
    const auto relax = [&](const ReachabilityKey &key,
                           NodeID target,
                           ReachabilityMetric weight,
                           ReachabilityMetric duration,
                           bool shortcut)
    {
        if (weight < 0 || (weight == 0 && duration < 0))
        {
            result.status = ReachabilitySearchStatus::UnsupportedMetric;
            return false;
        }
        weight += from_alias<ReachabilityMetric>(key.first);
        duration += from_alias<ReachabilityMetric>(key.second);
        auto *old = heap.GetHeapNodeIfWasInserted(target);
        if (old && std::pair{weight, duration} >=
                       std::pair{from_alias<ReachabilityMetric>(old->weight.first),
                                 from_alias<ReachabilityMetric>(old->weight.second)})
            return true;
        ReachabilityKey next;
        if (!checkedMetric(weight, next.first) || !checkedMetric(duration, next.second))
        {
            result.status = ReachabilitySearchStatus::ArithmeticOverflow;
            return false;
        }
        if (old)
        {
            BOOST_ASSERT(!old->WasRemoved());
            old->weight = next;
            old->data.from_clique = shortcut;
            heap.DecreaseKey(*old);
        }
        else
        {
            if (!time_heap || !time_heap->WasInserted(target))
            {
                if (discovered >= budget)
                {
                    result.status = ReachabilitySearchStatus::SearchNodeLimitReached;
                    return false;
                }
                ++discovered;
            }
            heap.Insert(target, next, {shortcut});
        }
        return true;
    };
    const auto expand_edges = [&](NodeID node, const ReachabilityKey &key, LevelID level)
    {
        visitReachabilityEdges<DIRECTION>(
            facade,
            level,
            node,
            [&](NodeID target, NodeID metric_node, NodeID turn)
            {
                return relax(
                    key,
                    target,
                    from_alias<ReachabilityMetric>(facade.GetNodeWeight(metric_node)) +
                        from_alias<ReachabilityMetric>(facade.GetWeightPenaltyForEdgeID(turn)),
                    from_alias<ReachabilityMetric>(facade.GetNodeDuration(metric_node)) +
                        from_alias<ReachabilityMetric>(facade.GetDurationPenaltyForEdgeID(turn)),
                    false);
            });
    };
    for (const auto &seed : seeds)
    {
        expand_edges(seed.node, seed.key, 0);
        if (!result.isComplete())
            return;
    }
    while (!heap.Empty())
    {
        const auto label = heap.DeleteMinGetHeapNode();
        ++result.weighted_settled;
        if (!targets || targets->erase(label.node) != 0)
        {
            const auto [weight, duration] = label.weight;
            auto &output = duration <= cutoff ? result.nodes : result.competitors;
            output.push_back({label.node, weight, duration});
            if (targets && targets->empty())
                return;
        }
        const auto level = select_level(label.node);
        if (level != 0 && !label.data.from_clique)
            visit_shortcuts(level,
                            label.node,
                            [&](NodeID target, EdgeWeight weight, EdgeDuration duration)
                            {
                                return relax(label.weight,
                                             target,
                                             from_alias<ReachabilityMetric>(weight),
                                             from_alias<ReachabilityMetric>(duration),
                                             true);
                            });
        if (!result.isComplete())
            return;
        expand_edges(label.node, label.weight, level);
        if (!result.isComplete())
            return;
    }
}

} // namespace detail

// Exact level-0 reference and fallback. Weight is primary; duration breaks equal-weight ties.
// Signed durations are allowed when their transitions have strictly positive weight.
template <bool DIRECTION = FORWARD_DIRECTION, typename FacadeT>
ReachabilitySearchResult
flatReachabilitySearch(SearchEngineData<Algorithm> &working_data,
                       const FacadeT &facade,
                       const PhantomNodeCandidates &candidates,
                       EdgeDuration cutoff,
                       std::size_t maximum_search_nodes = std::numeric_limits<std::size_t>::max())
{
    BOOST_ASSERT(cutoff >= EdgeDuration{0});
    ReachabilitySearchResult result;
    result.used_flat_search = true;
    working_data.InitializeOrClearReachabilityThreadLocalStorage(facade.GetNumberOfNodes());
    detail::searchReachabilityWeights<DIRECTION>(
        *working_data.reachability_heap,
        facade,
        detail::makeReachabilitySeeds<DIRECTION>(facade, candidates),
        cutoff,
        maximum_search_nodes,
        nullptr,
        nullptr,
        [](NodeID) { return LevelID{0}; },
        [](LevelID, NodeID, auto) {},
        result);
    return result;
}

// The cutoff restricts targets, not weighted paths. Cells with no snap or target can be crossed
// via existing MLD shortcuts. The budget counts distinct network nodes across both passes.
template <bool DIRECTION = FORWARD_DIRECTION, typename FacadeT>
ReachabilitySearchResult reachabilitySearch(SearchEngineData<Algorithm> &working_data,
                                            const ReachabilityIndex<FacadeT> &index,
                                            const PhantomNodeCandidates &candidates,
                                            EdgeDuration cutoff,
                                            std::size_t maximum_search_nodes)
{
    BOOST_ASSERT(cutoff >= EdgeDuration{0});
    const auto &facade = index.getFacade();
    ReachabilitySearchResult result;
    if (!index.isValidMetric())
    {
        result.status = ReachabilitySearchStatus::UnsupportedMetric;
        return result;
    }
    if (!index.template canPrune<DIRECTION>())
        return flatReachabilitySearch<DIRECTION>(
            working_data, facade, candidates, cutoff, maximum_search_nodes);

    const auto seeds = detail::makeReachabilitySeeds<DIRECTION>(facade, candidates);
    if (seeds.empty())
        return result;
    detail::ReachabilityTimeHeap time_heap(facade.GetNumberOfNodes());
    std::unordered_set<NodeID> targets;
    detail::findReachabilityCandidates<DIRECTION>(
        index, seeds, cutoff, maximum_search_nodes, time_heap, targets, result);
    if (!result.isComplete() || targets.empty())
        return result;

    const auto &partition = facade.GetMultiLevelPartition();
    const auto levels = index.canUseShortcuts() ? partition.GetNumberOfLevels() : 1;
    std::vector<std::unordered_set<CellID>> active(levels);
    const auto activate = [&](NodeID node)
    {
        for (LevelID level = 1; level < levels; ++level)
            active[level].insert(partition.GetCell(level, node));
    };
    for (const auto target : targets)
        activate(target);
    for (const auto &seed : seeds)
        activate(seed.node);

    const auto select_level = [&](NodeID node)
    {
        for (auto level = static_cast<LevelID>(levels - 1); level > 0; --level)
            if (!active[level].contains(partition.GetCell(level, node)))
                return level;
        return LevelID{0};
    };
    const auto visit_shortcuts = [&](LevelID level, NodeID node, const auto &visit)
    {
        const auto cell = facade.GetCellStorage().GetCell(
            facade.GetCellMetric(), level, partition.GetCell(level, node));
        const auto scan = [&](const auto &nodes, const auto &weights, const auto &durations)
        {
            auto target = nodes.begin();
            auto duration = durations.begin();
            for (const auto weight : weights)
            {
                if (*target != node && weight != INVALID_EDGE_WEIGHT &&
                    !facade.ExcludeNode(*target) && !visit(*target, weight, *duration))
                    break;
                ++target;
                ++duration;
            }
        };
        if constexpr (DIRECTION)
            scan(cell.GetDestinationNodes(), cell.GetOutWeight(node), cell.GetOutDuration(node));
        else
            scan(cell.GetSourceNodes(), cell.GetInWeight(node), cell.GetInDuration(node));
    };
    SearchEngineData<Algorithm>::ReachabilityQueryHeap weighted_heap(facade.GetNumberOfNodes());
    detail::searchReachabilityWeights<DIRECTION>(weighted_heap,
                                                 facade,
                                                 seeds,
                                                 cutoff,
                                                 maximum_search_nodes,
                                                 &time_heap,
                                                 &targets,
                                                 select_level,
                                                 visit_shortcuts,
                                                 result);
    return result;
}

} // namespace mld
} // namespace osrm::engine::routing_algorithms

#endif // OSRM_ENGINE_REACHABILITY_HPP
