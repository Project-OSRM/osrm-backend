#ifndef OSRM_STORAGE_TRIP_COMPONENTS_HPP
#define OSRM_STORAGE_TRIP_COMPONENTS_HPP

#include "storage/tar.hpp"
#include "util/typedefs.hpp"

#include <span>
#include <string>
#include <vector>

namespace osrm::storage
{

inline std::string tripComponentBlock(const std::string &prefix, std::size_t exclude_index)
{ return prefix + "/trip_components/" + std::to_string(exclude_index); }

inline void writeTripComponents(tar::FileWriter &writer,
                                const std::string &prefix,
                                std::span<const std::vector<NodeID>> labels)
{
    for (std::size_t i = 0; i < labels.size(); ++i)
    {
        const auto block = tripComponentBlock(prefix, i);
        writer.WriteElementCount64(block, labels[i].size());
        writer.WriteFrom(block, labels[i].data(), labels[i].size());
    }
}

} // namespace osrm::storage

#endif // OSRM_STORAGE_TRIP_COMPONENTS_HPP
