#ifndef OSRM_EXTRACTOR_CLASSES_DATA_HPP
#define OSRM_EXTRACTOR_CLASSES_DATA_HPP

#include "util/bit_range.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace osrm::extractor
{

using ClassData = std::uint8_t;
constexpr ClassData INVALID_CLASS_DATA = std::numeric_limits<ClassData>::max();
constexpr std::size_t CLASS_DATA_BITS = sizeof(ClassData) * 8;
// Valid masks use the low CLASS_DATA_BITS - 1 bits; all bits set means INVALID_CLASS_DATA.
static constexpr std::uint8_t MAX_EXCLUDABLE_CLASSES = CLASS_DATA_BITS - 1;
static constexpr std::uint8_t MAX_CLASS_INDEX = MAX_EXCLUDABLE_CLASSES - 1;

inline bool isSubset(const ClassData lhs, const ClassData rhs) { return (lhs & rhs) == lhs; }

inline auto getClassIndexes(const ClassData data) { return util::makeBitRange<ClassData>(data); }

inline auto getClassData(const std::size_t index)
{
    BOOST_ASSERT(index <= MAX_CLASS_INDEX);
    return ClassData{1} << index;
}

inline bool isValidClassName(const std::string &name)
{
    return std::find_if_not(name.begin(),
                            name.end(),
                            [](const auto c) { return std::isalnum(c); }) == name.end();
}
} // namespace osrm::extractor

#endif
