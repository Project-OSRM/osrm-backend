#ifndef OSRM_STORAGE_TRIP_COMPONENTS_HPP
#define OSRM_STORAGE_TRIP_COMPONENTS_HPP

#include "storage/shared_data_index.hpp"
#include "storage/tar.hpp"
#include "util/trip_component_view.hpp"
#include "util/typedefs.hpp"

#include <algorithm>
#include <span>
#include <string>
#include <vector>

namespace osrm::storage
{

inline std::string tripComponentBlock(const std::string &prefix, std::size_t exclude_index)
{ return prefix + "/trip_components/" + std::to_string(exclude_index); }

struct PackedTripComponents
{
    util::TripComponentHeader Header;
    std::vector<NodeID> Directory;
    std::vector<util::TripComponentBlock> Blocks;
    std::vector<NodeID> Exceptions;

    std::size_t sizeBytes() const
    {
        return sizeof(Header) + Directory.size() * sizeof(NodeID) +
               Blocks.size() * sizeof(util::TripComponentBlock) +
               Exceptions.size() * sizeof(NodeID);
    }
};

inline PackedTripComponents packTripComponents(std::span<const NodeID> labels)
{
    // A majority vote finds the common label without allocating a histogram. The
    // writer falls back to the original array when the resulting packing is larger.
    NodeID common = SPECIAL_NODEID;
    std::size_t votes = 0;
    for (const auto label : labels)
    {
        if (votes == 0)
            common = label;
        if (label == common)
            ++votes;
        else
            --votes;
    }

    PackedTripComponents packed{{static_cast<NodeID>(labels.size()), common}, {}, {}, {}};
    using Block = util::TripComponentBlock;
    for (std::size_t begin = 0; begin < labels.size(); begin += Block::Size)
    {
        Block block;
        block.FirstException = static_cast<NodeID>(packed.Exceptions.size());
        const auto length = std::min(Block::Size, labels.size() - begin);
        for (std::size_t i = 0; i < length; ++i)
        {
            const auto label = labels[begin + i];
            if (label == common)
                continue;
            packed.Exceptions.push_back(label);
            block.Bitmap[i / Block::WordBits] |= std::uint64_t{1} << (i % Block::WordBits);
        }
        if (block.FirstException == packed.Exceptions.size())
        {
            packed.Directory.push_back(SPECIAL_NODEID);
            continue;
        }
        packed.Directory.push_back(static_cast<NodeID>(packed.Blocks.size()));
        packed.Blocks.push_back(block);
    }
    return packed;
}

inline void writeTripComponents(tar::FileWriter &writer,
                                const std::string &prefix,
                                std::span<const std::vector<NodeID>> labels)
{
    for (std::size_t i = 0; i < labels.size(); ++i)
    {
        const auto block = tripComponentBlock(prefix, i);
        const auto write = [&]<typename T>(const std::string &name, std::span<const T> data)
        {
            if (!data.empty())
            {
                writer.WriteElementCount64(name, data.size());
                writer.WriteFrom(name, data.data(), data.size());
            }
        };
        const std::span<const NodeID> plain{labels[i]};
        // The additional tar entries and their padding take a few KiB.
        constexpr std::size_t extra_archive_bytes = 8192;
        if (plain.size_bytes() > extra_archive_bytes)
        {
            const auto packed = packTripComponents(plain);
            if (packed.sizeBytes() + extra_archive_bytes < plain.size_bytes())
            {
                write(block + "/header", std::span{&packed.Header, 1});
                write(block + "/directory", std::span{packed.Directory});
                write(block + "/blocks", std::span{packed.Blocks});
                write(block + "/exceptions", std::span{packed.Exceptions});
                continue;
            }
        }
        write(block, plain);
    }
}

inline util::TripComponentView readTripComponents(const SharedDataIndex &index,
                                                  const std::string &prefix,
                                                  std::size_t exclude_index)
{
    const auto block = tripComponentBlock(prefix, exclude_index);
    const auto read = [&]<typename T>(const std::string &name)
    {
        return index.HasBlock(name)
                   ? std::span<const T>{index.GetBlockPtr<T>(name), index.GetBlockEntries(name)}
                   : std::span<const T>{};
    };
    if (!index.HasBlock(block + "/header"))
        return util::TripComponentView{read.template operator()<NodeID>(block)};

    const auto headers = read.template operator()<util::TripComponentHeader>(block + "/header");
    const auto directory = read.template operator()<NodeID>(block + "/directory");
    const auto blocks = read.template operator()<util::TripComponentBlock>(block + "/blocks");
    const auto exceptions = read.template operator()<NodeID>(block + "/exceptions");

    constexpr auto block_size = util::TripComponentBlock::Size;
    if (headers.size() != 1 || headers.front().Count == 0 ||
        directory.size() !=
            (static_cast<std::size_t>(headers.front().Count) + block_size - 1) / block_size ||
        std::ranges::any_of(directory,
                            [&](auto entry)
                            { return entry != SPECIAL_NODEID && entry >= blocks.size(); }))
        throw util::exception("Invalid trip component block index");
    for (const auto &entry : blocks)
    {
        std::size_t count = 0;
        for (const auto word : entry.Bitmap)
            count += std::popcount(word);
        if (entry.FirstException > exceptions.size() ||
            count > exceptions.size() - entry.FirstException)
            throw util::exception("Invalid trip component exception range");
    }
    return {headers.front(), directory, blocks, exceptions};
}

} // namespace osrm::storage

#endif // OSRM_STORAGE_TRIP_COMPONENTS_HPP
