#include "partitioner/renumber.hpp"

#include "util/permutation.hpp"

#include <numeric>

namespace osrm::partitioner
{
std::vector<NodeID> makePermutation(const std::vector<LevelID> &border_level,
                                    const std::vector<Partition> &partitions)
{
    std::vector<NodeID> ordering(border_level.size());
    std::vector<NodeID> scratch(ordering.size());
    std::iota(ordering.begin(), ordering.end(), 0);

    // Sort the nodes by cell ID recursively:
    // Nodes in the same cell will be sorted by cell ID on the level below
    for (const auto &partition : partitions)
        util::stableOrderByKey(ordering, scratch, partition);

    // Now sort the nodes by the level at which they are a border node, descening.
    // That means nodes that are border nodes on the highest level will have a very low ID,
    // whereas nodes that are nerver border nodes are sorted to the end of the array.
    // Note: Since we use a stable sort that preserves the cell sorting within each level
    util::stableOrderByKey(ordering, scratch, border_level, true);

    for (const auto rank : util::irange<NodeID>(0, border_level.size()))
        scratch[ordering[rank]] = rank;
    return scratch;
}
} // namespace osrm::partitioner
