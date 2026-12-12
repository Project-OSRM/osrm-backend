#ifndef OSRM_SERVER_ISOCHRONE_PARAMETER_GRAMMAR_HPP
#define OSRM_SERVER_ISOCHRONE_PARAMETER_GRAMMAR_HPP

#include "server/api/base_parameters_grammar.hpp"
#include "engine/api/isochrone_parameters.hpp"

namespace osrm::server::api::isochrone_grammar
{

inline const auto directions = []()
{
    using Direction = engine::api::IsochroneParameters::Direction;
    x3::symbols<Direction> symbols;
    symbols.add("outbound", Direction::Outbound)("inbound", Direction::Inbound);
    return symbols;
}();

inline const auto contour_option =
    x3::lit("contours_seconds=") >
    (base_grammar::json_double %
     ',')[([](auto &ctx) { x3::get<params_tag>(ctx).get().contours_seconds = x3::_attr(ctx); })];

inline const auto direction_option =
    x3::lit("direction=") >
    directions[([](auto &ctx) { x3::get<params_tag>(ctx).get().direction = x3::_attr(ctx); })];

inline const auto cell_size_option =
    x3::lit("cell_size=") >
    base_grammar::json_double[([](auto &ctx)
                               { x3::get<params_tag>(ctx).get().cell_size = x3::_attr(ctx); })];

inline const auto polygons_option =
    x3::lit("polygons=") >
    x3::bool_[([](auto &ctx) { x3::get<params_tag>(ctx).get().polygons = x3::_attr(ctx); })];

inline const auto root_rule = x3::rule<struct isochrone_root_tag>{"isochrone_root"} =
    base_grammar::query_rule > base_grammar::format_rule >
    -('?' >
      (contour_option | direction_option | cell_size_option | polygons_option |
       base_grammar::radiuses_rule | base_grammar::bearings_rule | base_grammar::approach_rule |
       base_grammar::exclude_rule | base_grammar::snapping_rule) %
          '&');

} // namespace osrm::server::api::isochrone_grammar

#endif
