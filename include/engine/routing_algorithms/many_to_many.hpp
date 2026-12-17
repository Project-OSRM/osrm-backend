#ifndef MANY_TO_MANY_ROUTING_HPP
#define MANY_TO_MANY_ROUTING_HPP

#include "engine/algorithm.hpp"
#include "engine/datafacade.hpp"
#include "engine/search_engine_data.hpp"

#include "util/typedefs.hpp"

#include <optional>
#include <vector>

namespace osrm::engine::routing_algorithms
{
namespace
{
struct NodeBucket
{
    NodeID middle_node;
    NodeID parent_node;
    unsigned column_index : 31; // a column in the weight/duration matrix
    unsigned from_clique_arc : 1;
    EdgeWeight weight;
    EdgeDuration duration;
    EdgeDistance distance;
    //! How much of @c weight is the walk into an open area rather than travel through the
    //! graph; see ManyToManyHeapData::approach, which this is copied from.
    EdgeWeight approach;

    NodeBucket(NodeID middle_node,
               NodeID parent_node,
               bool from_clique_arc,
               unsigned column_index,
               EdgeWeight weight,
               EdgeDuration duration,
               EdgeDistance distance,
               EdgeWeight approach = EdgeWeight{0})
        : middle_node(middle_node), parent_node(parent_node), column_index(column_index),
          from_clique_arc(from_clique_arc), weight(weight), duration(duration), distance(distance),
          approach(approach)
    {
    }

    NodeBucket(NodeID middle_node,
               NodeID parent_node,
               unsigned column_index,
               EdgeWeight weight,
               EdgeDuration duration,
               EdgeDistance distance,
               EdgeWeight approach = EdgeWeight{0})
        : middle_node(middle_node), parent_node(parent_node), column_index(column_index),
          from_clique_arc(false), weight(weight), duration(duration), distance(distance),
          approach(approach)
    {
    }

    // partial order comparison
    bool operator<(const NodeBucket &rhs) const
    { return std::tie(middle_node, column_index) < std::tie(rhs.middle_node, rhs.column_index); }

    // functor for equal_range
    struct Compare
    {
        bool operator()(const NodeBucket &lhs, const NodeID &rhs) const
        { return lhs.middle_node < rhs; }

        bool operator()(const NodeID &lhs, const NodeBucket &rhs) const
        { return lhs < rhs.middle_node; }
    };

    // functor for equal_range
    struct ColumnCompare
    {
        unsigned column_idx;

        ColumnCompare(unsigned column_idx) : column_idx(column_idx) {};

        bool operator()(const NodeBucket &lhs, const NodeID &rhs) const // lowerbound
        { return std::tie(lhs.middle_node, lhs.column_index) < std::tie(rhs, column_idx); }

        bool operator()(const NodeID &lhs, const NodeBucket &rhs) const // upperbound
        { return std::tie(lhs, column_idx) < std::tie(rhs.middle_node, rhs.column_index); }
    };
};
} // namespace

template <typename Algorithm>
std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>>
manyToManySearch(SearchEngineData<Algorithm> &engine_working_data,
                 const DataFacade<Algorithm> &facade,
                 const std::vector<PhantomNodeCandidates> &candidates_list,
                 const std::vector<std::size_t> &source_indices,
                 const std::vector<std::size_t> &target_indices,
                 const bool calculate_distance);

namespace ch
{
std::pair<std::vector<EdgeDuration>, std::vector<EdgeDistance>>
manyToManyTableSearch(SearchEngineData<Algorithm> &working,
                      const DataFacade<Algorithm> &facade,
                      const std::vector<PhantomNodeCandidates> &candidates,
                      const std::vector<std::size_t> &sources,
                      const std::vector<std::size_t> &targets,
                      bool calculate_distance);

#ifdef OSRM_EXPERIMENTAL_CH_DAG_RPHAST
std::optional<std::vector<EdgeDuration>>
tryBatchedTable(SearchEngineData<Algorithm> &working,
                const DataFacade<Algorithm> &facade,
                const std::vector<PhantomNodeCandidates> &candidates,
                const std::vector<std::size_t> &sources,
                const std::vector<std::size_t> &targets);
#endif
} // namespace ch

} // namespace osrm::engine::routing_algorithms

#endif
