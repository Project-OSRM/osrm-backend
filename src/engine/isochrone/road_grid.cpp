#include "engine/isochrone/road_grid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>

namespace osrm::engine::isochrone
{
namespace
{

constexpr auto INFINITY_DURATION = std::numeric_limits<double>::infinity();
constexpr auto LATITUDE_SCALE = 6'371'008.8 * std::numbers::pi / 180.;

struct Interval
{
    double Begin;
    double End;
    bool IncludeBegin = true;
    bool IncludeEnd = true;

    bool contains(const double at) const
    {
        return (at > Begin || (at == Begin && IncludeBegin)) &&
               (at < End || (at == End && IncludeEnd));
    }

    bool isNonempty() const { return Begin < End || (Begin == End && IncludeBegin && IncludeEnd); }
};

struct Line
{
    const RoadPoint *First;
    const RoadPoint *Last;

    Interval domain() const { return {First->Fraction, Last->Fraction}; }
    double fractionAt(const double at) const
    {
        const auto span = Last->Fraction - First->Fraction;
        return span == 0. ? 0. : (at - First->Fraction) / span;
    }
    double weightAt(const double at) const
    { return std::lerp(First->Weight, Last->Weight, fractionAt(at)); }
    double durationAt(const double at) const
    { return std::lerp(First->Duration, Last->Duration, fractionAt(at)); }
};

Line makeLine(const RoadPoint &first, const RoadPoint &last)
{
    if (first.Fraction == last.Fraction)
    {
        const auto *winner = last.Weight < first.Weight ? &last : &first;
        return {winner, winner};
    }
    return first.Fraction < last.Fraction ? Line{&first, &last} : Line{&last, &first};
}

bool isValid(const RoadPoint &point)
{
    // Native labels and segment metric sums fit exactly in a double. Reject values far
    // outside that domain so differences between competing weights remain finite.
    constexpr double max_cost = 0x1p53;
    return point.Coordinate.IsValid() && point.Fraction >= 0. && point.Fraction <= 1. &&
           std::abs(point.Weight) <= max_cost && std::abs(point.Duration) <= max_cost;
}

std::optional<Interval> losingInterval(const Line &line, const Line &other, const bool other_first)
{
    const auto begin = std::max(line.First->Fraction, other.First->Fraction);
    const auto end = std::min(line.Last->Fraction, other.Last->Fraction);
    if (end < begin)
        return std::nullopt;
    const auto delta_begin = line.weightAt(begin) - other.weightAt(begin);
    const auto delta_end = line.weightAt(end) - other.weightAt(end);
    const auto loses_begin = delta_begin > 0. || (delta_begin == 0. && other_first);
    const auto loses_end = delta_end > 0. || (delta_end == 0. && other_first);
    if (delta_begin >= 0. && delta_end >= 0.)
    {
        if (delta_begin > 0. || delta_end > 0. || other_first)
            return Interval{begin, end, loses_begin, loses_end};
        return std::nullopt;
    }
    if (delta_begin <= 0. && delta_end <= 0.)
    {
        if (loses_begin)
            return Interval{begin, begin};
        if (loses_end)
            return Interval{end, end};
        return std::nullopt;
    }
    const auto crossing = std::lerp(begin, end, delta_begin / (delta_begin - delta_end));
    return delta_begin > 0. ? Interval{begin, crossing, true, other_first}
                            : Interval{crossing, end, other_first, true};
}

void subtractInterval(const Interval source, const Interval excluded, std::vector<Interval> &out)
{
    if (excluded.End < source.Begin || source.End < excluded.Begin)
    {
        out.push_back(source);
        return;
    }
    const Interval left{source.Begin,
                        std::min(source.End, excluded.Begin),
                        source.IncludeBegin,
                        source.contains(excluded.Begin) && !excluded.IncludeBegin};
    const Interval right{std::max(source.Begin, excluded.End),
                         source.End,
                         source.contains(excluded.End) && !excluded.IncludeEnd,
                         source.IncludeEnd};
    if (left.isNonempty())
        out.push_back(left);
    if (right.isNonempty() &&
        (left.Begin != right.Begin || left.End != right.End || !left.isNonempty()))
        out.push_back(right);
}

struct ProjectedPoint
{
    double X;
    double Y;
    double Duration;
};

struct ProjectedLine
{
    ProjectedPoint First;
    ProjectedPoint Last;
    bool IncludeFirst;
    bool IncludeLast;
};

class Rasterizer
{
  public:
    Rasterizer(const util::Coordinate reference, const double cell_size, const RasterLimits &limits)
        : m_grid{util::FloatCoordinate(reference),
                 LATITUDE_SCALE * std::cos(from_alias<double>(util::toFloating(reference.lat)) *
                                           std::numbers::pi / 180.),
                 cell_size,
                 0,
                 0,
                 0,
                 0,
                 {}},
          m_remaining_steps(limits.MaximumSteps), m_maximum_cells(limits.MaximumCells)
    {
    }

    bool consumeStep()
    {
        if (m_remaining_steps == 0)
            return false;
        --m_remaining_steps;
        return true;
    }

    RasterError append(const Line &line, Interval interval, const double cutoff)
    {
        auto first_duration = line.durationAt(interval.Begin);
        auto last_duration = line.durationAt(interval.End);
        if (first_duration > cutoff && last_duration > cutoff)
            return RasterError::None;
        if (first_duration > cutoff || last_duration > cutoff)
        {
            const auto at = std::lerp(interval.Begin,
                                      interval.End,
                                      (cutoff - first_duration) / (last_duration - first_duration));
            const auto inclusive = interval.contains(at);
            if (first_duration > cutoff)
            {
                interval.Begin = at;
                interval.IncludeBegin = inclusive;
                first_duration = cutoff;
            }
            else
            {
                interval.End = at;
                interval.IncludeEnd = inclusive;
                last_duration = cutoff;
            }
        }
        if (!interval.isNonempty())
            return RasterError::None;
        if (!consumeStep())
            return RasterError::StepLimitReached;
        const util::FloatCoordinate first(line.First->Coordinate);
        const util::FloatCoordinate last(line.Last->Coordinate);
        if (std::abs(from_alias<double>(first.lon - last.lon)) > 180.)
            return RasterError::UnsupportedExtent;
        m_lines.push_back({project(first, last, line.fractionAt(interval.Begin), first_duration),
                           project(first, last, line.fractionAt(interval.End), last_duration),
                           interval.IncludeBegin,
                           interval.IncludeEnd});
        return RasterError::None;
    }

    RasterResult build()
    {
        if (m_lines.empty())
            return {std::move(m_grid)};
        auto min_x = m_lines.front().First.X;
        auto max_x = min_x;
        auto min_y = m_lines.front().First.Y;
        auto max_y = min_y;
        for (const auto &line : m_lines)
            for (const auto &point : {line.First, line.Last})
            {
                min_x = std::min(min_x, point.X);
                max_x = std::max(max_x, point.X);
                min_y = std::min(min_y, point.Y);
                max_y = std::max(max_y, point.Y);
            }

        // Projected input bounds are finite and cell size is >= 1 m, so indices fit.
        m_grid.OriginX = static_cast<std::int64_t>(std::floor(min_x));
        m_grid.OriginY = static_cast<std::int64_t>(std::floor(min_y));
        const auto width = static_cast<std::size_t>(static_cast<std::int64_t>(std::floor(max_x)) -
                                                    m_grid.OriginX + 1);
        const auto height = static_cast<std::size_t>(static_cast<std::int64_t>(std::floor(max_y)) -
                                                     m_grid.OriginY + 1);
        if (width > m_maximum_cells / height ||
            width > static_cast<std::size_t>(std::numeric_limits<int>::max()) / height)
            return {{}, RasterError::CellLimitReached};
        m_grid.Width = width;
        m_grid.Height = height;
        const auto minimum = m_grid.coordinateAt({0, 0});
        const auto maximum = m_grid.coordinateAt(
            {static_cast<std::int64_t>(width), static_cast<std::int64_t>(height)});
        if (!minimum.IsValid() || !maximum.IsValid() || minimum.lat <= util::FloatLatitude{-90.} ||
            maximum.lat >= util::FloatLatitude{90.})
            return {{}, RasterError::UnsupportedExtent};

        m_grid.Durations.assign(width * height, INFINITY_DURATION);
        for (const auto &line : m_lines)
            if (!draw(line))
                return {{}, RasterError::StepLimitReached};
        return {std::move(m_grid)};
    }

  private:
    ProjectedPoint project(const util::FloatCoordinate first,
                           const util::FloatCoordinate last,
                           const double ratio,
                           const double duration) const
    {
        const auto lon =
            std::lerp(from_alias<double>(first.lon), from_alias<double>(last.lon), ratio);
        const auto lat =
            std::lerp(from_alias<double>(first.lat), from_alias<double>(last.lat), ratio);
        return {(lon - from_alias<double>(m_grid.Reference.lon)) * m_grid.LongitudeScale /
                    m_grid.CellSize,
                (lat - from_alias<double>(m_grid.Reference.lat)) * LATITUDE_SCALE / m_grid.CellSize,
                duration};
    }

    bool draw(const ProjectedLine &line)
    {
        // Clamp round-off at the grid bounds before stepping through the cells.
        const auto position = [](const double value, const std::size_t limit)
        { return std::clamp(value, 0., std::nextafter(static_cast<double>(limit), 0.)); };
        const auto x0 = position(line.First.X - static_cast<double>(m_grid.OriginX), m_grid.Width);
        const auto y0 = position(line.First.Y - static_cast<double>(m_grid.OriginY), m_grid.Height);
        const auto x1 = position(line.Last.X - static_cast<double>(m_grid.OriginX), m_grid.Width);
        const auto y1 = position(line.Last.Y - static_cast<double>(m_grid.OriginY), m_grid.Height);
        const auto dx = x1 - x0;
        const auto dy = y1 - y0;
        const auto step_x = dx > 0. ? 1 : dx < 0. ? -1 : 0;
        const auto step_y = dy > 0. ? 1 : dy < 0. ? -1 : 0;
        // An excluded endpoint belongs to the cell approached by the segment interior.
        // Change the cell index only at an exact grid boundary: nudging coordinates can
        // swap the start and end cells of a short open interval.
        const auto cell = [](const double value, const int inward_direction, const bool included)
        {
            const auto lower = std::floor(value);
            return static_cast<std::int64_t>(lower) -
                   (!included && inward_direction < 0 && value == lower ? 1 : 0);
        };
        auto x = cell(x0, step_x, line.IncludeFirst);
        auto y = cell(y0, step_y, line.IncludeFirst);
        const auto end_x = cell(x1, -step_x, line.IncludeLast);
        const auto end_y = cell(y1, -step_y, line.IncludeLast);
        const auto duration = [&](const double at)
        {
            const auto value = std::lerp(line.First.Duration, line.Last.Duration, at);
            if ((at == 0. && !line.IncludeFirst && value < line.Last.Duration) ||
                (at == 1. && !line.IncludeLast && value < line.First.Duration))
                return std::nextafter(value, INFINITY_DURATION);
            return value;
        };
        const auto write = [&](const std::int64_t cx, const std::int64_t cy, const double value)
        {
            if (cx < 0 || cy < 0 || static_cast<std::size_t>(cx) >= m_grid.Width ||
                static_cast<std::size_t>(cy) >= m_grid.Height)
                return true;
            if (!consumeStep())
                return false;
            auto &current = m_grid.Durations[static_cast<std::size_t>(cy) * m_grid.Width +
                                             static_cast<std::size_t>(cx)];
            current = std::min(current, value);
            return true;
        };

        double at = 0.;
        for (;;)
        {
            const auto tx =
                x == end_x ? INFINITY_DURATION : (static_cast<double>(x + (step_x > 0)) - x0) / dx;
            const auto ty =
                y == end_y ? INFINITY_DURATION : (static_cast<double>(y + (step_y > 0)) - y0) / dy;
            const auto next = std::clamp(std::min(tx, ty), at, 1.);
            if (!write(x, y, std::min(duration(at), duration(next))))
                return false;
            if (x == end_x && y == end_y)
                return true;
            if (tx == ty &&
                (!write(x + step_x, y, duration(next)) || !write(x, y + step_y, duration(next))))
                return false;
            if (tx <= ty)
                x += step_x;
            if (ty <= tx)
                y += step_y;
            at = next;
        }
    }

    RoadGrid m_grid;
    std::size_t m_remaining_steps;
    std::size_t m_maximum_cells;
    std::vector<ProjectedLine> m_lines;
};

} // namespace

util::FloatCoordinate RoadGrid::coordinateAt(const GridPoint point) const
{
    return {util::FloatLongitude{from_alias<double>(Reference.lon) +
                                 (OriginX + point.x) * CellSize / LongitudeScale},
            util::FloatLatitude{from_alias<double>(Reference.lat) +
                                (OriginY + point.y) * CellSize / LATITUDE_SCALE}};
}

RasterResult rasterizeRoads(const std::span<const RoadSegment> roads,
                            const std::span<const ApproachSegment> approaches,
                            const util::Coordinate reference,
                            const double cell_size,
                            const EdgeDuration cutoff,
                            const RasterLimits &limits)
{
    if (!reference.IsValid() || !std::isfinite(cell_size) || cell_size < 1. ||
        cutoff < EdgeDuration{0} || cutoff == INVALID_EDGE_DURATION)
        return {{}, RasterError::InvalidInput};
    if (std::abs(from_alias<double>(util::toFloating(reference.lat))) >= 90.)
        return {{}, RasterError::UnsupportedExtent};
    if (roads.size() > limits.MaximumSteps ||
        approaches.size() > limits.MaximumSteps - roads.size())
        return {{}, RasterError::StepLimitReached};
    Rasterizer rasterizer(reference, cell_size, limits);
    for (const auto &road : roads)
    {
        if (!rasterizer.consumeStep())
            return {{}, RasterError::StepLimitReached};
        if (!isValid(road.First) || !isValid(road.Last) || road.Geometry == SPECIAL_GEOMETRYID)
            return {{}, RasterError::InvalidInput};
    }

    const auto key = [&](const std::size_t index)
    { return std::pair{roads[index].Geometry, roads[index].SegmentIndex}; };
    std::vector<std::size_t> order(roads.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(),
              order.end(),
              [&](const auto left, const auto right)
              { return std::tuple{key(left), left} < std::tuple{key(right), right}; });

    const auto maximum_duration = from_alias<double>(cutoff);
    std::vector<Interval> intervals;
    std::vector<Interval> remaining;
    for (std::size_t begin = 0; begin < order.size();)
    {
        auto end = begin + 1;
        while (end < order.size() && key(order[end]) == key(order[begin]))
            ++end;
        for (auto i = begin; i < end; ++i)
        {
            const auto &road = roads[order[i]];
            const auto line = makeLine(road.First, road.Last);
            intervals.assign(1, line.domain());
            for (auto j = begin; j < end && !intervals.empty(); ++j)
            {
                if (i == j)
                    continue;
                if (!rasterizer.consumeStep())
                    return {{}, RasterError::StepLimitReached};
                const auto &other = roads[order[j]];
                const auto losing =
                    losingInterval(line, makeLine(other.First, other.Last), order[j] < order[i]);
                if (!losing || !losing->isNonempty())
                    continue;
                remaining.clear();
                for (const auto interval : intervals)
                {
                    if (!rasterizer.consumeStep())
                        return {{}, RasterError::StepLimitReached};
                    subtractInterval(interval, *losing, remaining);
                }
                intervals.swap(remaining);
            }
            for (const auto interval : intervals)
            {
                const auto error = rasterizer.append(line, interval, maximum_duration);
                if (error != RasterError::None)
                    return {{}, error};
            }
        }
        begin = end;
    }
    for (const auto &approach : approaches)
    {
        if (!rasterizer.consumeStep())
            return {{}, RasterError::StepLimitReached};
        if (!isValid(approach.First) || !isValid(approach.Last))
            return {{}, RasterError::InvalidInput};
        const auto line = makeLine(approach.First, approach.Last);
        const auto error = rasterizer.append(line, line.domain(), maximum_duration);
        if (error != RasterError::None)
            return {{}, error};
    }
    return rasterizer.build();
}

} // namespace osrm::engine::isochrone
