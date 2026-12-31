#ifndef OSRM_EXTRACTOR_DESTINATION_SIGN_HPP
#define OSRM_EXTRACTOR_DESTINATION_SIGN_HPP

#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace osrm::extractor
{

// Views into the destination entry of the string table.
struct DestinationSign
{
    std::string_view display;
    std::string_view names;
    std::string_view refs;
    std::string_view refs_to;
    std::string_view names_to{};

    // OSM tag values cannot contain NUL. Keep the existing five string-table slots
    // per record and pay for the additional fields only on ways with sign data.
    std::string pack() const
    {
        std::string result{display};
        if (!names.empty() || !refs.empty() || !refs_to.empty() || !names_to.empty())
        {
            for (const auto field : {names, refs, refs_to, names_to})
            {
                result.push_back('\0');
                result.append(field);
            }
        }
        return result;
    }

    static DestinationSign unpack(std::string_view data)
    {
        if (data.empty())
            return {};

        const auto next = [&data]()
        {
            const auto end = data.find('\0');
            const auto field = data.substr(0, end);
            data.remove_prefix(end == std::string_view::npos ? data.size() : end + 1);
            return field;
        };
        return {next(), next(), next(), next(), data};
    }

    static std::vector<std::string_view> split(std::string_view list)
    {
        std::vector<std::string_view> values;
        for (auto part : list | std::views::split(';'))
        {
            const std::string_view value{part.begin(), part.end()};
            constexpr auto whitespace = " \t\r\n";
            const auto first = value.find_first_not_of(whitespace);
            if (first != std::string_view::npos)
                values.push_back(
                    value.substr(first, value.find_last_not_of(whitespace) - first + 1));
        }
        return values;
    }
};

} // namespace osrm::extractor

#endif
