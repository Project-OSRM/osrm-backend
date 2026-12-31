#include "engine/routing_algorithms/routing_base_ch.hpp"
#include "util/log.hpp"

#include <boost/container/small_vector.hpp>

namespace osrm::engine::routing_algorithms::ch
{

/**
 * Unpacks a single edge (NodeID->NodeID) from the CH graph down to it's original non-shortcut
 * route.
 * @param from the node the CH edge starts at
 * @param to the node the CH edge finishes at
 * @param unpacked_path the sequence of original NodeIDs that make up the expanded CH edge
 */
void unpackEdge(const DataFacade<Algorithm> &facade,
                const NodeID from,
                const NodeID to,
                std::vector<NodeID> &unpacked_path)
{
    std::array<NodeID, 2> path{{from, to}};
    unpackPath(facade,
               path.begin(),
               path.end(),
               [&unpacked_path](NodeID first, NodeID /* second */, const auto & /* data */)
               { unpacked_path.emplace_back(first); });
    unpacked_path.emplace_back(to);
}

void retrievePackedPathFromHeap(const SearchEngineData<Algorithm>::QueryHeap &forward_heap,
                                const SearchEngineData<Algorithm>::QueryHeap &reverse_heap,
                                const NodeID middle_node_id,
                                std::vector<NodeID> &packed_path)
{
    retrievePackedPathFromSingleHeap(forward_heap, middle_node_id, packed_path);
    std::reverse(packed_path.begin(), packed_path.end());
    packed_path.emplace_back(middle_node_id);
    retrievePackedPathFromSingleHeap(reverse_heap, middle_node_id, packed_path);
}

void retrievePackedPathFromSingleHeap(const SearchEngineData<Algorithm>::QueryHeap &search_heap,
                                      const NodeID middle_node_id,
                                      std::vector<NodeID> &packed_path)
{
    NodeID current_node_id = middle_node_id;
    // all initial nodes will have itself as parent, or a node not in the heap
    // in case of a core search heap. We need a distinction between core entry nodes
    // and start nodes since otherwise start node specific code that assumes
    // node == node.parent (e.g. the loop code) might get activated.
    while (current_node_id != search_heap.GetData(current_node_id).parent &&
           search_heap.WasInserted(search_heap.GetData(current_node_id).parent))
    {
        current_node_id = search_heap.GetData(current_node_id).parent;
        packed_path.emplace_back(current_node_id);
    }
}

void retrievePackedPathFromSingleManyToManyHeap(
    const SearchEngineData<Algorithm>::ManyToManyQueryHeap &search_heap,
    const NodeID middle_node_id,
    std::vector<NodeID> &packed_path)
{
    NodeID current_node_id = middle_node_id;
    // all initial nodes will have itself as parent, or a node not in the heap
    // in case of a core search heap. We need a distinction between core entry nodes
    // and start nodes since otherwise start node specific code that assumes
    // node == node.parent (e.g. the loop code) might get activated.
    while (current_node_id != search_heap.GetData(current_node_id).parent &&
           search_heap.WasInserted(search_heap.GetData(current_node_id).parent))
    {
        current_node_id = search_heap.GetData(current_node_id).parent;
        packed_path.emplace_back(current_node_id);
    }
}

namespace
{
using QueryHeap = SearchEngineData<Algorithm>::QueryHeap;

// An upward CH path may have its peak at either endpoint. Keep each initial
// label available for meetings, separately from paths that return to it.
struct Endpoints
{
    boost::container::small_vector<QueryHeap::HeapNode, 2> Seeds;
    boost::container::small_vector<QueryHeap::HeapNode, 8> FirstSteps;

    template <bool DIRECTION> void expand(const DataFacade<Algorithm> &facade, QueryHeap &heap)
    {
        takeSeeds(heap, Seeds);
        for (const auto &seed : Seeds)
            relaxOutgoingEdges<DIRECTION>(facade, seed, heap);

        // A first step can itself be a self-loop. Root the search at its
        // destination and keep the original parent for path reconstruction.
        takeSeeds(heap, FirstSteps);
        for (const auto &step : FirstSteps)
            heap.Insert(step.node, step.weight, step.node);
    }

    void appendPath(const QueryHeap &heap, NodeID middle, std::vector<NodeID> &path) const
    {
        const auto start = path.size();
        retrievePackedPathFromSingleHeap(heap, middle, path);
        const auto root = path.size() == start ? middle : path.back();
        const auto step = std::find_if(FirstSteps.begin(),
                                       FirstSteps.end(),
                                       [root](const auto &entry) { return entry.node == root; });
        BOOST_ASSERT(step != FirstSteps.end());
        path.push_back(step->data.parent);
    }
};
} // namespace

void search(SearchEngineData<Algorithm> & /*engine_working_data*/,
            const DataFacade<Algorithm> &facade,
            SearchEngineData<Algorithm>::QueryHeap &forward_heap,
            SearchEngineData<Algorithm>::QueryHeap &reverse_heap,
            EdgeWeight &weight,
            std::vector<NodeID> &packed_leg,
            const std::vector<NodeID> &force_step_nodes,
            const EdgeWeight weight_upper_bound)
{
    if (forward_heap.Empty() || reverse_heap.Empty())
    {
        weight = INVALID_EDGE_WEIGHT;
        return;
    }

    NodeID middle = SPECIAL_NODEID;
    weight = weight_upper_bound;

    // Keep the original offset for termination even when we expand the seeds.
    const auto min_edge_offset = std::min<EdgeWeight>({0}, forward_heap.MinKey());
    BOOST_ASSERT(min_edge_offset <= EdgeWeight{0});
    // Only the forward heap can have negative offsets.
    BOOST_ASSERT(reverse_heap.MinKey() >= EdgeWeight{0});

    const auto run_search = [&]
    {
        while (!forward_heap.Empty() || !reverse_heap.Empty())
        {
            if (!forward_heap.Empty())
                routingStep<FORWARD_DIRECTION>(
                    facade, forward_heap, reverse_heap, middle, weight, min_edge_offset, {});
            if (!reverse_heap.Empty())
                routingStep<REVERSE_DIRECTION>(
                    facade, reverse_heap, forward_heap, middle, weight, min_edge_offset, {});
        }
    };

    if (force_step_nodes.empty())
    {
        run_search();
        if (weight_upper_bound <= weight || middle == SPECIAL_NODEID)
        {
            weight = INVALID_EDGE_WEIGHT;
            return;
        }
        if (weight != forward_heap.GetKey(middle) + reverse_heap.GetKey(middle))
        {
            // A self-loop shortcut at the meeting node.
            packed_leg.push_back(middle);
            packed_leg.push_back(middle);
        }
        else
            retrievePackedPathFromHeap(forward_heap, reverse_heap, middle, packed_leg);
    }
    else
    {
        Endpoints sources, targets;
        sources.expand<FORWARD_DIRECTION>(facade, forward_heap);
        targets.expand<REVERSE_DIRECTION>(facade, reverse_heap);

        enum class Peak
        {
            Interior,
            Source,
            Target,
            Direct
        };
        auto peak = Peak::Interior;
        NodeID endpoint = SPECIAL_NODEID;
        const auto consider = [&](NodeID node, EdgeWeight candidate, Peak where)
        {
            if (candidate >= EdgeWeight{0} && candidate < weight)
            {
                weight = candidate;
                endpoint = node;
                peak = where;
            }
        };
        for (const auto &source : sources.Seeds)
            for (const auto &target : targets.Seeds)
                if (source.node == target.node &&
                    !shouldForceStep(force_step_nodes, source, target))
                    consider(source.node, source.weight + target.weight, Peak::Direct);

        const auto check_endpoints = [&]
        {
            for (const auto &source : sources.Seeds)
                if (const auto path = reverse_heap.GetHeapNodeIfWasInserted(source.node))
                    consider(source.node, source.weight + path->weight, Peak::Source);
            for (const auto &target : targets.Seeds)
                if (const auto path = forward_heap.GetHeapNodeIfWasInserted(target.node))
                    consider(target.node, target.weight + path->weight, Peak::Target);
        };

        // Bound the search with direct paths and single-edge turns. Longer
        // paths can also peak at an endpoint, so check the final labels too.
        check_endpoints();
        const auto endpoint_bound = weight;
        run_search();
        if (weight < endpoint_bound)
            peak = Peak::Interior;
        check_endpoints();
        if (peak != Peak::Interior)
            middle = endpoint;

        if (weight_upper_bound <= weight || middle == SPECIAL_NODEID)
        {
            weight = INVALID_EDGE_WEIGHT;
            return;
        }

        if (peak == Peak::Interior || peak == Peak::Target)
            sources.appendPath(forward_heap, middle, packed_leg);
        std::reverse(packed_leg.begin(), packed_leg.end());
        packed_leg.push_back(middle);
        if (peak == Peak::Interior || peak == Peak::Source)
            targets.appendPath(reverse_heap, middle, packed_leg);
    }

#ifndef NDEBUG
    {
        auto log = util::Log(logDEBUG);
        log << "  and packed_leg of size " << packed_leg.size() << " with nodes";
        for (auto node : packed_leg)
        {
            log << " " << node;
        }
    }
#endif
}

// Requires the heaps for be empty
// If heaps should be adjusted to be initialized outside of this function,
// the addition of force_step parameters might be required
double getNetworkDistance(SearchEngineData<Algorithm> &engine_working_data,
                          const DataFacade<Algorithm> &facade,
                          SearchEngineData<Algorithm>::QueryHeap &forward_heap,
                          SearchEngineData<Algorithm>::QueryHeap &reverse_heap,
                          const PhantomNode &source_phantom,
                          const PhantomNode &target_phantom,
                          EdgeWeight weight_upper_bound)
{
    forward_heap.Clear();
    reverse_heap.Clear();

    PhantomEndpoints endpoints{source_phantom, target_phantom};
    insertNodesInHeaps(forward_heap, reverse_heap, endpoints);

    EdgeWeight weight = INVALID_EDGE_WEIGHT;
    std::vector<NodeID> packed_path;
    search(engine_working_data,
           facade,
           forward_heap,
           reverse_heap,
           weight,
           packed_path,
           {},
           endpoints,
           weight_upper_bound);

    if (weight == INVALID_EDGE_WEIGHT)
    {
        return std::numeric_limits<double>::max();
    }

    std::vector<PathData> unpacked_path;
    unpackPath(facade,
               packed_path.begin(),
               packed_path.end(),
               {source_phantom, target_phantom},
               unpacked_path);

    return getPathDistance(facade, unpacked_path, source_phantom, target_phantom);
}
} // namespace osrm::engine::routing_algorithms::ch
