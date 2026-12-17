#ifndef OSRM_UTIL_TRIP_COMPONENT_VIEW_HPP
#define OSRM_UTIL_TRIP_COMPONENT_VIEW_HPP

#include "util/typedefs.hpp"

#include <array>
#include <bit>
#include <boost/assert.hpp>
#include <cstddef>
#include <cstdint>
#include <span>

namespace osrm::util
{

struct TripComponentHeader
{
    NodeID Count;
    NodeID DefaultLabel;
};

struct TripComponentBlock
{
    static constexpr std::size_t Size = 256;
    static constexpr std::size_t WordBits = 64;

    std::array<std::uint64_t, Size / WordBits> Bitmap{};
    NodeID FirstException{};
    std::uint32_t Reserved{};
};
static_assert(sizeof(TripComponentBlock) == 40);

class TripComponentView
{
  public:
    TripComponentView() = default;
    explicit TripComponentView(std::span<const NodeID> labels) : m_labels(labels) {}
    TripComponentView(TripComponentHeader header,
                      std::span<const NodeID> directory,
                      std::span<const TripComponentBlock> blocks,
                      std::span<const NodeID> exceptions)
        : m_directory(directory), m_blocks(blocks), m_exceptions(exceptions), m_header(header)
    {
    }

    std::size_t size() const { return m_labels.empty() ? m_header.Count : m_labels.size(); }
    bool empty() const { return size() == 0; }

    NodeID operator[](std::size_t index) const
    {
        BOOST_ASSERT(index < size());
        if (!m_labels.empty())
            return m_labels[index];

        const auto block = m_directory[index / TripComponentBlock::Size];
        if (block == SPECIAL_NODEID)
            return m_header.DefaultLabel;

        const auto &entry = m_blocks[block];
        const auto within_block = index % TripComponentBlock::Size;
        const auto word = within_block / TripComponentBlock::WordBits;
        const auto bit = std::uint64_t{1} << (within_block % TripComponentBlock::WordBits);
        if ((entry.Bitmap[word] & bit) == 0)
            return m_header.DefaultLabel;

        // The exception's rank is relative to this block, so lookup reads at most four words.
        auto rank = std::popcount(entry.Bitmap[word] & (bit - 1));
        for (std::size_t previous = 0; previous < word; ++previous)
            rank += std::popcount(entry.Bitmap[previous]);
        return m_exceptions[entry.FirstException + rank];
    }

  private:
    std::span<const NodeID> m_labels;
    std::span<const NodeID> m_directory;
    std::span<const TripComponentBlock> m_blocks;
    std::span<const NodeID> m_exceptions;
    TripComponentHeader m_header{};
};

} // namespace osrm::util

#endif // OSRM_UTIL_TRIP_COMPONENT_VIEW_HPP
