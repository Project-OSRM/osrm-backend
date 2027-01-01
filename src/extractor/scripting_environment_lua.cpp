#include "extractor/scripting_environment_lua.hpp"

#include "extractor/area/area_manager.hpp"
#include "extractor/extraction_helper_functions.hpp"
#include "extractor/extraction_node.hpp"
#include "extractor/extraction_relation.hpp"
#include "extractor/extraction_segment.hpp"
#include "extractor/extraction_turn.hpp"
#include "extractor/extraction_way.hpp"
#include "extractor/internal_extractor_edge.hpp"
#include "extractor/maneuver_override_relation_parser.hpp"
#include "extractor/profile_properties.hpp"
#include "extractor/query_node.hpp"
#include "extractor/restriction_parser.hpp"

#include "guidance/turn_instruction.hpp"

#include "util/coordinate.hpp"
#include "util/exception.hpp"
#include "util/log.hpp"
#include "util/lua_util.hpp"
#include "util/typedefs.hpp"

#include <osmium/osm.hpp>
#include <osmium/osm/entity.hpp>
#include <osmium/osm/item_type.hpp>
#include <osmium/osm/object.hpp>
#include <osmium/osm/relation.hpp>
#include <osmium/osm/way.hpp>
#include <sol/sol.hpp>

#include <algorithm>
#include <span>
#include <string_view>

namespace sol
{
template <> struct is_container<osmium::OSMObject> : std::false_type
{
};
} // namespace sol

namespace osrm::extractor
{

namespace
{
template <class T> const char *get_value_by_key(const T &object, const char *key)
{
    const char *value = object.get_value_by_key(key);
    return (value && *value) ? value : nullptr;
}

template <class T>
const char *get_value_by_key_default(const T &object, const char *key, const char *default_value)
{
    const char *value = object.get_value_by_key(key, default_value);
    return (value && *value) ? value : nullptr;
}

template <class T> bool has_key(const T &object, const char *key)
{
    const char *value = object.get_value_by_key(key);
    return value && *value;
}

bool matchesTagFilter(const osmium::OSMObject &object, std::span<const std::string> keys)
{
    if (keys.empty())
        return true;
    for (const auto &tag : object.tags())
    {
        if (std::ranges::find(keys, std::string_view(tag.key())) != keys.end())
            return true;
    }
    return false;
}

bool isFromProfileScript(const sol::protected_function &function, std::string_view source)
{
    if (!function.valid())
        return false;
    lua_Debug info{};
    function.push();
    return lua_getinfo(function.lua_state(), ">S", &info) && source == info.source;
}

template <class T> bool has_tag(const T &object, const char *key, const char *val)
{
    const char *value = object.get_value_by_key(key);
    return value && !strcmp(val, value);
}

template <class T> bool has_true_tag(const T &object, const char *key)
{ return is_true_value(object.get_value_by_key(key)); }

template <class T> bool has_false_tag(const T &object, const char *key)
{ return is_false_value(object.get_value_by_key(key)); }

template <class T> double latToDouble(T const &object)
{ return static_cast<double>(util::toFloating(object.lat)); }

template <class T> double lonToDouble(T const &object)
{ return static_cast<double>(util::toFloating(object.lon)); }

struct to_lua_object
{
    to_lua_object(sol::state &state) : state(state) {}
    template <typename T> auto operator()(T &v) const { return sol::make_object(state, v); }
    auto operator()(std::monostate) const { return sol::make_object(state, sol::lua_nil); }
    sol::state &state;
};

// Handle a lua error thrown in a protected function by printing the traceback and bubbling
// exception up to caller. Lua errors are generally unrecoverable, so this exception should not be
// caught but instead should terminate the process. The point of having this error handler rather
// than just using unprotected Lua functions which terminate the process automatically is that this
// function provides more useful error messages including Lua tracebacks and line numbers.
void handle_lua_error(const sol::protected_function_result &luares)
{
    sol::error luaerr = luares;
    const auto msg = luaerr.what();
    if (msg != nullptr)
    {
        // util::Log is thread-safe
        util::UnbufferedLog(logERROR) << msg << "\n";
    }
    else
    {
        util::UnbufferedLog(logERROR) << "unknown error\n";
    }
    throw util::exception("Lua error (see stderr for traceback)");
}
} // namespace

Sol2ScriptingEnvironment::Sol2ScriptingEnvironment(
    const std::string &file_name,
    const std::vector<std::filesystem::path> &location_dependent_data_paths,
    DrivingSideIndex::Mode driving_side_mode)
    : file_name(file_name), location_dependent_data(location_dependent_data_paths),
      driving_side_index(driving_side_mode)
{ util::Log() << "Using script " << file_name; }

void Sol2ScriptingEnvironment::InitContext(LuaScriptingContext &context)
{
    context.state.open_libraries();

    context.state["durationIsValid"] = durationIsValid;
    context.state["parseDuration"] = parseDuration;
    context.state["trimLaneString"] = trimLaneString;
    context.state["applyAccessTokens"] = applyAccessTokens;
    context.state["canonicalizeStringList"] = canonicalizeStringList;
    context.state["is_true"] = is_true_value;
    context.state["is_false"] = is_false_value;

    context.state.new_enum("mode",
                           "inaccessible",
                           extractor::TRAVEL_MODE_INACCESSIBLE,
                           "driving",
                           extractor::TRAVEL_MODE_DRIVING,
                           "cycling",
                           extractor::TRAVEL_MODE_CYCLING,
                           "walking",
                           extractor::TRAVEL_MODE_WALKING,
                           "ferry",
                           extractor::TRAVEL_MODE_FERRY,
                           "train",
                           extractor::TRAVEL_MODE_TRAIN,
                           "pushing_bike",
                           extractor::TRAVEL_MODE_PUSHING_BIKE,
                           "steps_up",
                           extractor::TRAVEL_MODE_STEPS_UP,
                           "steps_down",
                           extractor::TRAVEL_MODE_STEPS_DOWN,
                           "river_up",
                           extractor::TRAVEL_MODE_RIVER_UP,
                           "river_down",
                           extractor::TRAVEL_MODE_RIVER_DOWN,
                           "route",
                           extractor::TRAVEL_MODE_ROUTE);

    context.state.new_enum("road_priority_class",
                           "motorway",
                           extractor::RoadPriorityClass::MOTORWAY,
                           "motorway_link",
                           extractor::RoadPriorityClass::MOTORWAY_LINK,
                           "trunk",
                           extractor::RoadPriorityClass::TRUNK,
                           "trunk_link",
                           extractor::RoadPriorityClass::TRUNK_LINK,
                           "primary",
                           extractor::RoadPriorityClass::PRIMARY,
                           "primary_link",
                           extractor::RoadPriorityClass::PRIMARY_LINK,
                           "secondary",
                           extractor::RoadPriorityClass::SECONDARY,
                           "secondary_link",
                           extractor::RoadPriorityClass::SECONDARY_LINK,
                           "tertiary",
                           extractor::RoadPriorityClass::TERTIARY,
                           "tertiary_link",
                           extractor::RoadPriorityClass::TERTIARY_LINK,
                           "main_residential",
                           extractor::RoadPriorityClass::MAIN_RESIDENTIAL,
                           "side_residential",
                           extractor::RoadPriorityClass::SIDE_RESIDENTIAL,
                           "alley",
                           extractor::RoadPriorityClass::ALLEY,
                           "parking",
                           extractor::RoadPriorityClass::PARKING,
                           "link_road",
                           extractor::RoadPriorityClass::LINK_ROAD,
                           "unclassified",
                           extractor::RoadPriorityClass::UNCLASSIFIED,
                           "bike_path",
                           extractor::RoadPriorityClass::BIKE_PATH,
                           "foot_path",
                           extractor::RoadPriorityClass::FOOT_PATH,
                           "connectivity",
                           extractor::RoadPriorityClass::CONNECTIVITY);

    context.state.new_enum("item_type",
                           "node",
                           osmium::item_type::node,
                           "way",
                           osmium::item_type::way,
                           "relation",
                           osmium::item_type::relation);

    context.state.new_usertype<RasterContainer>("raster",
                                                "load",
                                                &RasterContainer::LoadRasterSource,
                                                "query",
                                                &RasterContainer::GetRasterDataFromSource,
                                                "interpolate",
                                                &RasterContainer::GetRasterInterpolateFromSource);

    // the first parameter to the LUA process_* functions
    // FIXME: shouldn't all of this be readonly?
    context.state.new_usertype<ProfileProperties>(
        "ProfileProperties",
        "traffic_signal_penalty",
        sol::property(&ProfileProperties::GetTrafficSignalPenalty,
                      &ProfileProperties::SetTrafficSignalPenalty),
        "u_turn_penalty",
        sol::property(&ProfileProperties::GetUturnPenalty, &ProfileProperties::SetUturnPenalty),
        "max_speed_for_map_matching",
        sol::property(&ProfileProperties::GetMaxSpeedForMapMatching,
                      &ProfileProperties::SetMaxSpeedForMapMatching),
        "max_collapse_distance",
        sol::property(&ProfileProperties::GetMaxCollapseDistance,
                      &ProfileProperties::SetMaxCollapseDistance),
        "continue_straight_at_waypoint",
        &ProfileProperties::continue_straight_at_waypoint,
        "use_turn_restrictions",
        &ProfileProperties::use_turn_restrictions,
        "left_hand_driving",
        &ProfileProperties::left_hand_driving,
        "weight_precision",
        &ProfileProperties::weight_precision,
        "area_walking_speed",
        &ProfileProperties::area_walking_speed,
        "area_emit_visibility_graph",
        &ProfileProperties::area_emit_visibility_graph,
        "area_simplify_threshold",
        &ProfileProperties::area_simplify_threshold,
        "weight_name",
        sol::property(&ProfileProperties::GetWeightName, &ProfileProperties::SetWeightName),
        "max_turn_weight",
        sol::property(&ProfileProperties::GetMaxTurnWeight),
        "force_split_edges",
        &ProfileProperties::force_split_edges,
        "call_tagless_node_function",
        &ProfileProperties::call_tagless_node_function);

    context.state.new_usertype<std::vector<std::string>>(
        "vector",
        "Add",
        static_cast<void (std::vector<std::string>::*)(const std::string &)>(
            &std::vector<std::string>::push_back));

    context.state.new_usertype<osmium::Location>("Location",
                                                 "lat",
                                                 &osmium::Location::lat,
                                                 "lon",
                                                 &osmium::Location::lon,
                                                 "valid",
                                                 &osmium::Location::valid);

    auto get_location_tag = [&context](const osmium::OSMObject &o, const char *key)
    {
        if (context.location_dependent_data.empty())
            return sol::object(context.state);

        osmium::Location location;

        if (o.type() == osmium::item_type::way)
        {
            // HEURISTIC: use a single node (last) of the way to localize the way
            // For more complicated scenarios a proper merging of multiple tags
            // at one or many locations must be provided
            location = static_cast<const osmium::Way &>(o).nodes().back().location();
        }
        else
        {
            location = static_cast<const osmium::Node &>(o).location();
        }

        const LocationDependentData::point_t point{location.lon(), location.lat()};
        if (!boost::geometry::equals(context.last_location_point, point))
        {
            context.last_location_point = point;
            context.last_location_indexes =
                context.location_dependent_data.GetPropertyIndexes(point);
        }

        auto value = context.location_dependent_data.FindByKey(context.last_location_indexes, key);
        return std::visit(to_lua_object(context.state), value);
    };

    context.state.new_usertype<RelationMember>("RelationMember",
                                               "ref",
                                               &RelationMember::ref,
                                               "type",
                                               &RelationMember::type,
                                               "role",
                                               &RelationMember::role);

    context.state.new_usertype<osmium::OSMObject>(
        "OSMObject",
        "id",
        &osmium::OSMObject::id,
        "type",
        &osmium::OSMObject::type,
        "version",
        &osmium::OSMObject::version,
        "has_key",
        &has_key<osmium::OSMObject>,
        "has_tag",
        &has_tag<osmium::OSMObject>,
        "has_true_tag",
        &has_true_tag<osmium::OSMObject>,
        "has_false_tag",
        &has_false_tag<osmium::OSMObject>,
        "get_value_by_key",
        sol::overload(&get_value_by_key<osmium::OSMObject>,
                      &get_value_by_key_default<osmium::OSMObject>));

    // This is the type you get from the "relations" container in functions
    // `process_way` etc.  This is a stored type not backed by an osmium::buffer.  This
    // type mimics an `osmium::Relation` so as to be indistinguishable from LUA.
    //
    // Implementation note: A different type is used because storing an
    // `osmium::Relation` in an `osmium::stash` consumed too much memory.
    context.state.new_usertype<Relation>(
        "ExtractionRelation",
        "id",
        &Relation::id,
        "type",
        &Relation::type,
        "version",
        &Relation::version,
        "has_key",
        &has_key<Relation>,
        "has_tag",
        &has_tag<Relation>,
        "has_true_tag",
        &has_true_tag<Relation>,
        "has_false_tag",
        &has_false_tag<Relation>,
        "get_value_by_key",
        sol::overload(&Relation::get_value_by_key, &Relation::get_value_by_key_default),
        "get_role",
        sol::overload(&Relation::get_member_role<Relation>,
                      &Relation::get_member_role<osmium::OSMObject>),
        "get_members",
        &Relation::members);

    // This is the type you get as argument in function `process_relation`.
    // This is backed by an osmium::buffer.
    context.state.new_usertype<osmium::Relation>("Relation",
                                                 "get_role",
                                                 get_osmium_member_role,
                                                 "get_members",
                                                 get_osmium_relation_members,
                                                 sol::base_classes,
                                                 sol::bases<osmium::OSMObject>());

    auto is_left_hand_traffic = [&context](const osmium::Way &way)
    {
        const auto side = context.driving_side_index.IsLeftHandTraffic(way);
        if (!side)
            return sol::object(context.state);
        return sol::make_object(context.state, *side);
    };

    context.state.new_usertype<osmium::Way>(
        "Way",
        "size",
        [](const osmium::Way &way) { return way.nodes().size(); },
        "is_closed",
        &osmium::Way::is_closed,
        "get_nodes",
        [](const osmium::Way &way) { return sol::as_table(&way.nodes()); },
        "snapshot_tags",
        [](const osmium::Way &way, sol::this_state state)
        {
            sol::state_view lua(state);
            auto tags = lua.create_table(0, way.tags().size());
            for (const auto &tag : way.tags())
            {
                if (tags.raw_get<sol::type>(tag.key()) == sol::type::lua_nil)
                    tags.raw_set(tag.key(), tag.value());
            }
            return tags;
        },
        "get_location_tag",
        get_location_tag,
        "is_left_hand_traffic",
        is_left_hand_traffic,
        sol::base_classes,
        sol::bases<osmium::OSMObject>());

    context.state.new_usertype<osmium::Node>("Node",
                                             "location",
                                             &osmium::Node::location,
                                             "get_location_tag",
                                             get_location_tag,
                                             sol::base_classes,
                                             sol::bases<osmium::OSMObject>());

    context.state.new_enum("traffic_lights",
                           "none",
                           Obstacle::Direction::None,
                           "direction_all",
                           Obstacle::Direction::Both,
                           "direction_forward",
                           Obstacle::Direction::Forward,
                           "direction_reverse",
                           Obstacle::Direction::Backward);

    context.state.new_enum("obstacle_type", Obstacle::enum_type_initializer_list);
    context.state.new_enum("obstacle_direction", Obstacle::enum_direction_initializer_list);

    context.state.new_usertype<Obstacle>(
        "Obstacle",
        sol::constructors<Obstacle(Obstacle::Type),
                          Obstacle(Obstacle::Type, Obstacle::Direction),
                          Obstacle(Obstacle::Type, Obstacle::Direction, float, float)>(),
        "type",
        sol::readonly(&Obstacle::type),
        "direction",
        sol::readonly(&Obstacle::direction),
        "duration",
        sol::readonly(&Obstacle::duration),
        "weight",
        sol::readonly(&Obstacle::weight));

    context.state.new_usertype<ObstacleMap>(
        "ObstacleMap",
        "add",
        [](ObstacleMap &obstacles, const osmium::Node &from, Obstacle obstacle)
        {
            OSMNodeID id = to_alias<OSMNodeID>(from.id());
            obstacles.emplace(id, obstacle);
        },
        "get",
        sol::overload([](const ObstacleMap &om, NodeID to) { return om.get(to); },
                      [](const ObstacleMap &om, NodeID from, NodeID to)
                      { return om.get(from, to); },
                      [](const ObstacleMap &om, NodeID from, NodeID to, Obstacle::Type type)
                      { return om.get(from, to, type); }),
        "any",
        sol::overload([](const ObstacleMap &om, NodeID to) { return om.any(to); },
                      [](const ObstacleMap &om, NodeID from, NodeID to)
                      { return om.any(from, to, Obstacle::Type::All); },
                      [](const ObstacleMap &om, NodeID from, NodeID to, Obstacle::Type type)
                      { return om.any(from, to, type); }));

    context.state.new_usertype<area::AreaManager>(
        "AreaManager",
        "init",
        &area::AreaManager::init,
        "get_relations",
        sol::overload(&area::AreaManager::get_relations_for_node,
                      &area::AreaManager::get_relations_for_way),
        "way",
        &area::AreaManager::way,
        "relation",
        &area::AreaManager::relation);

    context.state["obstacle_map"] = std::ref(m_obstacle_map);
    context.state["area_manager"] = std::ref(m_area_manager);

    context.state.new_usertype<ExtractionNode>(
        "ResultNode",
        "junction_ref",
        &ExtractionNode::junction_ref,
        // for API compatibility only
        "traffic_lights",
        sol::property(
            [&context, this](ExtractionNode &node, const sol::object &obj)
            {
                if (obj.is<Obstacle::Direction>())
                {
                    m_obstacle_map.emplace(
                        to_alias<OSMNodeID>(node.node->id()),
                        Obstacle{Obstacle::Type::TrafficSignals,
                                 obj.as<Obstacle::Direction>(),
                                 static_cast<float>(context.properties.GetTrafficSignalPenalty()),
                                 0});
                    return;
                }
                if (obj.is<bool>() && obj.as<bool>())
                {
                    // The old approach of assigning a boolean traffic light
                    // state to the node
                    // TODO: Make a breaking API change and remove this option.
                    m_obstacle_map.emplace(
                        to_alias<OSMNodeID>(node.node->id()),
                        Obstacle{Obstacle::Type::TrafficSignals,
                                 Obstacle::Direction::Both,
                                 static_cast<float>(context.properties.GetTrafficSignalPenalty()),
                                 0});
                }
            }),
        // for API compatibility only
        "barrier",
        sol::property(
            [this](ExtractionNode &node, const sol::object &obj)
            {
                if (obj.is<bool>() && obj.as<bool>())
                {
                    m_obstacle_map.emplace(
                        to_alias<OSMNodeID>(node.node->id()),
                        Obstacle{Obstacle::Type::Barrier, Obstacle::Direction::Both});
                }
            }));

    context.state.new_usertype<RoadClassification>(
        "RoadClassification",
        "motorway_class",
        sol::property(&RoadClassification::IsMotorwayClass, &RoadClassification::SetMotorwayFlag),
        "link_class",
        sol::property(&RoadClassification::IsLinkClass, &RoadClassification::SetLinkClass),
        "may_be_ignored",
        sol::property(&RoadClassification::IsLowPriorityRoadClass,
                      &RoadClassification::SetLowPriorityFlag),
        "road_priority_class",
        sol::property(&RoadClassification::GetClass, &RoadClassification::SetClass),
        "num_lanes",
        sol::property(&RoadClassification::GetNumberOfLanes,
                      &RoadClassification::SetNumberOfLanes));

    context.state.new_usertype<ExtractionWay>(
        "ResultWay",
        "forward_speed",
        &ExtractionWay::forward_speed,
        "backward_speed",
        &ExtractionWay::backward_speed,
        "forward_rate",
        &ExtractionWay::forward_rate,
        "backward_rate",
        &ExtractionWay::backward_rate,
        "name",
        sol::property(&ExtractionWay::GetName, &ExtractionWay::SetName),
        "ref", // backward compatibility
        sol::property(&ExtractionWay::GetForwardRef,
                      [](ExtractionWay &way, const char *ref)
                      {
                          way.SetForwardRef(ref);
                          way.SetBackwardRef(ref);
                      }),
        "forward_ref",
        sol::property(&ExtractionWay::GetForwardRef, &ExtractionWay::SetForwardRef),
        "backward_ref",
        sol::property(&ExtractionWay::GetBackwardRef, &ExtractionWay::SetBackwardRef),
        "pronunciation",
        sol::property(&ExtractionWay::GetPronunciation, &ExtractionWay::SetPronunciation),
        "destinations",
        sol::property(&ExtractionWay::GetDestinations, &ExtractionWay::SetDestinations),
        "destination_names",
        sol::property(&ExtractionWay::GetDestinationNames, &ExtractionWay::SetDestinationNames),
        "destination_refs",
        sol::property(&ExtractionWay::GetDestinationRefs, &ExtractionWay::SetDestinationRefs),
        "destination_refs_to",
        sol::property(&ExtractionWay::GetDestinationRefsTo, &ExtractionWay::SetDestinationRefsTo),
        "destination_names_to",
        sol::property(&ExtractionWay::GetDestinationNamesTo, &ExtractionWay::SetDestinationNamesTo),
        "exits",
        sol::property(&ExtractionWay::GetExits, &ExtractionWay::SetExits),
        "turn_lanes_forward",
        sol::property(&ExtractionWay::GetTurnLanesForward, &ExtractionWay::SetTurnLanesForward),
        "turn_lanes_backward",
        sol::property(&ExtractionWay::GetTurnLanesBackward, &ExtractionWay::SetTurnLanesBackward),
        "duration",
        &ExtractionWay::duration,
        "weight",
        &ExtractionWay::weight,
        "road_classification",
        &ExtractionWay::road_classification,
        "forward_classes",
        &ExtractionWay::forward_classes,
        "backward_classes",
        &ExtractionWay::backward_classes,
        "forward_mode",
        sol::property([](const ExtractionWay &way) { return way.forward_travel_mode; },
                      [](ExtractionWay &way, TravelMode mode) { way.forward_travel_mode = mode; }),
        "backward_mode",
        sol::property([](const ExtractionWay &way) { return way.backward_travel_mode; },
                      [](ExtractionWay &way, TravelMode mode) { way.backward_travel_mode = mode; }),
        "roundabout",
        sol::property([](const ExtractionWay &way) { return way.roundabout; },
                      [](ExtractionWay &way, bool flag) { way.roundabout = flag; }),
        "circular",
        sol::property([](const ExtractionWay &way) { return way.circular; },
                      [](ExtractionWay &way, bool flag) { way.circular = flag; }),
        "is_startpoint",
        sol::property([](const ExtractionWay &way) { return way.is_startpoint; },
                      [](ExtractionWay &way, bool flag) { way.is_startpoint = flag; }),
        "forward_restricted",
        sol::property([](const ExtractionWay &way) { return way.forward_restricted; },
                      [](ExtractionWay &way, bool flag) { way.forward_restricted = flag; }),
        "backward_restricted",
        sol::property([](const ExtractionWay &way) { return way.backward_restricted; },
                      [](ExtractionWay &way, bool flag) { way.backward_restricted = flag; }),
        "is_left_hand_driving",
        sol::property([](const ExtractionWay &way) { return way.is_left_hand_driving; },
                      [](ExtractionWay &way, bool flag) { way.is_left_hand_driving = flag; }),
        "highway_turn_classification",
        sol::property([](const ExtractionWay &way) { return way.highway_turn_classification; },
                      [](ExtractionWay &way, int flag) { way.highway_turn_classification = flag; }),
        "access_turn_classification",
        sol::property([](const ExtractionWay &way) { return way.access_turn_classification; },
                      [](ExtractionWay &way, int flag) { way.access_turn_classification = flag; }));

    context.state.new_usertype<ExtractionRelationContainer>(
        "ExtractionRelationContainer",
        "get_relations",
        sol::overload(&ExtractionRelationContainer::get_relations_for<osmium::OSMObject>,
                      &ExtractionRelationContainer::get_relations_for<Relation>),
        "relation",
        &ExtractionRelationContainer::get_relation);

    context.state.new_usertype<NodeBasedEdgeClassification>(
        "NodeBasedEdgeClassification",
        "forward",
        // can't just do &NodeBasedEdgeClassification::forward with bitfields
        sol::property([](NodeBasedEdgeClassification &c) -> bool { return c.forward; }),
        "backward",
        sol::property([](NodeBasedEdgeClassification &c) -> bool { return c.backward; }),
        "is_split",
        sol::property([](NodeBasedEdgeClassification &c) -> bool { return c.is_split; }),
        "roundabout",
        sol::property([](NodeBasedEdgeClassification &c) -> bool { return c.roundabout; }),
        "circular",
        sol::property([](NodeBasedEdgeClassification &c) -> bool { return c.circular; }),
        "startpoint",
        sol::property([](NodeBasedEdgeClassification &c) -> bool { return c.startpoint; }),
        "restricted",
        sol::property([](NodeBasedEdgeClassification &c) -> bool { return c.restricted; }),
        "road_classification",
        sol::property([](NodeBasedEdgeClassification &c) -> RoadClassification
                      { return c.road_classification; }),
        "highway_turn_classification",
        sol::property([](NodeBasedEdgeClassification &c) -> uint8_t
                      { return c.highway_turn_classification; }),
        "access_turn_classification",
        sol::property([](NodeBasedEdgeClassification &c) -> uint8_t
                      { return c.access_turn_classification; }));

    context.state.new_usertype<ExtractionSegment>("ExtractionSegment",
                                                  "source",
                                                  &ExtractionSegment::source,
                                                  "target",
                                                  &ExtractionSegment::target,
                                                  "distance",
                                                  &ExtractionSegment::distance,
                                                  "weight",
                                                  &ExtractionSegment::weight,
                                                  "duration",
                                                  &ExtractionSegment::duration,
                                                  "flags",
                                                  &ExtractionSegment::flags,
                                                  "osm_source_id",
                                                  &ExtractionSegment::osm_source_id,
                                                  "osm_target_id",
                                                  &ExtractionSegment::osm_target_id);

    // Keep in mind .location is available only if .pbf is preprocessed to set the location with the
    // ref using osmium command "osmium add-locations-to-ways"
    context.state.new_usertype<osmium::NodeRef>("NodeRef",
                                                "id",
                                                &osmium::NodeRef::ref,
                                                "location",
                                                [](const osmium::NodeRef &nref)
                                                { return nref.location(); });

    context.state.new_usertype<InternalExtractorEdge>("EdgeSource",
                                                      "source_coordinate",
                                                      &InternalExtractorEdge::source_coordinate,
                                                      "weight",
                                                      &InternalExtractorEdge::weight_data,
                                                      "duration",
                                                      &InternalExtractorEdge::duration_data);

    context.state.new_usertype<QueryNode>(
        "EdgeTarget", "lon", &lonToDouble<QueryNode>, "lat", &latToDouble<QueryNode>);

    context.state.new_usertype<util::Coordinate>("Coordinate",
                                                 "lon",
                                                 sol::property(&lonToDouble<util::Coordinate>),
                                                 "lat",
                                                 sol::property(&latToDouble<util::Coordinate>));

    context.state.new_usertype<RasterDatum>(
        "RasterDatum", "datum", &RasterDatum::datum, "invalid_data", &RasterDatum::get_invalid);

    // the "properties" global is only used in v1 of the api, but we don't know
    // the version until we have read the file. so we have to declare it in any case.
    // we will then clear it for v2 profiles after reading the file
    context.state["properties"] = &context.properties;

    //
    // end of register block
    //

    util::luaAddScriptFolderToLoadPath(context.state.lua_state(), file_name.c_str());

    sol::optional<sol::table> function_table = context.state.script_file(file_name);

    // Check profile API version
    auto maybe_version = context.state.get<sol::optional<int>>("api_version");
    if (maybe_version)
        context.api_version = *maybe_version;
    else
    {
        context.api_version = 0;
    }

    if (context.api_version < SUPPORTED_MIN_API_VERSION ||
        context.api_version > SUPPORTED_MAX_API_VERSION)
    {
        throw util::exception("Invalid profile API version " + std::to_string(context.api_version) +
                              " only versions from " + std::to_string(SUPPORTED_MIN_API_VERSION) +
                              " to " + std::to_string(SUPPORTED_MAX_API_VERSION) +
                              " are supported." + SOURCE_REF);
    }

    util::Log() << "Using profile api version " << context.api_version;

    // version-dependent parts of the api
    auto initV2Context = [&]()
    {
        // clear global not used in v2
        context.state["properties"] = sol::nullopt;

        // check function table
        if (function_table == sol::nullopt)
            throw util::exception("Profile must return a function table.");

        // setup helpers
        context.state["raster"] = &context.raster_sources;

        // set constants
        context.state.new_enum("constants",
                               "precision",
                               COORDINATE_PRECISION,
                               "max_turn_weight",
                               std::numeric_limits<TurnPenalty::value_type>::max());

        // call initialize function
        sol::protected_function setup_function = function_table.value()["setup"];
        if (!setup_function.valid())
            throw util::exception("Profile must have an setup() function.");

        auto setup_result = setup_function();

        if (!setup_result.valid())
            handle_lua_error(setup_result);

        sol::optional<sol::table> profile_table = setup_result;
        if (profile_table == sol::nullopt)
            throw util::exception("Profile setup() must return a table.");
        else
            context.profile_table = profile_table.value();

        // store functions
        context.turn_function = function_table.value()["process_turn"];
        context.node_function = function_table.value()["process_node"];
        context.way_function = function_table.value()["process_way"];
        context.segment_function = function_table.value()["process_segment"];

        context.has_turn_penalty_function = context.turn_function.valid();
        context.has_node_function = context.node_function.valid();
        context.has_way_function = context.way_function.valid();
        context.has_segment_function = context.segment_function.valid();

        const auto filters = function_table->raw_get<sol::optional<sol::table>>("tag_filters");
        const auto source = "@" + file_name;
        // Imported profile functions keep their original callback behavior.
        if (filters && isFromProfileScript(setup_function, source))
        {
            const auto configure = [&](sol::protected_function &callback, auto &keys)
            {
                if (!isFromProfileScript(callback, source))
                    return;
                const auto filter = filters->raw_get<sol::optional<sol::table>>(callback);
                if (!filter)
                    return;
                const auto tags = filter->raw_get<sol::optional<sol::table>>("any");
                if (!tags)
                    return;
                keys = tags->as<sol::as_table_t<std::vector<std::string>>>();
                const auto handler =
                    filter->raw_get<sol::optional<sol::protected_function>>("callback");
                if (!keys.empty() && handler)
                    callback = *handler;
            };
            configure(context.node_function, context.node_required_tags);
            configure(context.way_function, context.way_required_tags);
        }

        // read properties from 'profile.properties' table
        sol::table properties = context.profile_table["properties"];
        if (properties.valid())
        {
            sol::optional<std::string> weight_name = properties["weight_name"];
            if (weight_name != sol::nullopt)
                context.properties.SetWeightName(weight_name.value());

            sol::optional<std::int32_t> traffic_signal_penalty =
                properties["traffic_signal_penalty"];
            if (traffic_signal_penalty != sol::nullopt)
                context.properties.SetTrafficSignalPenalty(traffic_signal_penalty.value());

            sol::optional<std::int32_t> u_turn_penalty = properties["u_turn_penalty"];
            if (u_turn_penalty != sol::nullopt)
                context.properties.SetUturnPenalty(u_turn_penalty.value());

            sol::optional<double> max_speed_for_map_matching =
                properties["max_speed_for_map_matching"];
            if (max_speed_for_map_matching != sol::nullopt)
                context.properties.SetMaxSpeedForMapMatching(max_speed_for_map_matching.value());

            sol::optional<double> max_collapse_distance = properties["max_collapse_distance"];
            if (max_collapse_distance != sol::nullopt)
                context.properties.SetMaxCollapseDistance(max_collapse_distance.value());

            sol::optional<bool> continue_straight_at_waypoint =
                properties["continue_straight_at_waypoint"];
            if (continue_straight_at_waypoint != sol::nullopt)
                context.properties.continue_straight_at_waypoint =
                    continue_straight_at_waypoint.value();

            sol::optional<bool> use_turn_restrictions = properties["use_turn_restrictions"];
            if (use_turn_restrictions != sol::nullopt)
                context.properties.use_turn_restrictions = use_turn_restrictions.value();

            sol::optional<bool> left_hand_driving = properties["left_hand_driving"];
            if (left_hand_driving != sol::nullopt)
                context.properties.left_hand_driving = left_hand_driving.value();

            sol::optional<unsigned> weight_precision = properties["weight_precision"];
            if (weight_precision != sol::nullopt)
                context.properties.weight_precision = weight_precision.value();

            sol::optional<bool> force_split_edges = properties["force_split_edges"];
            if (force_split_edges != sol::nullopt)
                context.properties.force_split_edges = force_split_edges.value();

            sol::optional<double> area_walking_speed = properties["area_walking_speed"];
            if (area_walking_speed != sol::nullopt)
                context.properties.area_walking_speed = area_walking_speed.value();

            sol::optional<bool> area_emit_visibility_graph =
                properties["area_emit_visibility_graph"];
            if (area_emit_visibility_graph != sol::nullopt)
                context.properties.area_emit_visibility_graph = area_emit_visibility_graph.value();

            sol::optional<double> area_simplify_threshold = properties["area_simplify_threshold"];
            if (area_simplify_threshold != sol::nullopt)
                context.properties.area_simplify_threshold = area_simplify_threshold.value();
        }
    };

    auto initialize_V3_extraction_turn = [&]()
    {
        context.state.new_usertype<ExtractionTurn>(
            "ExtractionTurn",
            "angle",
            &ExtractionTurn::angle,
            "turn_type",
            sol::property(
                [](const ExtractionTurn &turn)
                {
                    if (turn.number_of_roads > 2 || turn.source_mode != turn.target_mode ||
                        turn.is_u_turn)
                        return osrm::guidance::TurnType::Turn;
                    else
                        return osrm::guidance::TurnType::NoTurn;
                }),
            "direction_modifier",
            sol::property(
                [](const ExtractionTurn &turn)
                {
                    if (turn.is_u_turn)
                        return osrm::guidance::DirectionModifier::UTurn;
                    else
                        return osrm::guidance::DirectionModifier::Straight;
                }),
            "has_traffic_light",
            &ExtractionTurn::has_traffic_light,
            "has_turning_facility",
            &ExtractionTurn::has_turning_facility,
            "weight",
            &ExtractionTurn::weight,
            "duration",
            &ExtractionTurn::duration,
            "source_restricted",
            &ExtractionTurn::source_restricted,
            "target_restricted",
            &ExtractionTurn::target_restricted,
            "is_left_hand_driving",
            &ExtractionTurn::is_left_hand_driving);

        context.state.new_enum("turn_type",
                               "invalid",
                               osrm::guidance::TurnType::Invalid,
                               "new_name",
                               osrm::guidance::TurnType::NewName,
                               "continue",
                               osrm::guidance::TurnType::Continue,
                               "turn",
                               osrm::guidance::TurnType::Turn,
                               "merge",
                               osrm::guidance::TurnType::Merge,
                               "on_ramp",
                               osrm::guidance::TurnType::OnRamp,
                               "off_ramp",
                               osrm::guidance::TurnType::OffRamp,
                               "fork",
                               osrm::guidance::TurnType::Fork,
                               "end_of_road",
                               osrm::guidance::TurnType::EndOfRoad,
                               "notification",
                               osrm::guidance::TurnType::Notification,
                               "enter_roundabout",
                               osrm::guidance::TurnType::EnterRoundabout,
                               "enter_and_exit_roundabout",
                               osrm::guidance::TurnType::EnterAndExitRoundabout,
                               "enter_rotary",
                               osrm::guidance::TurnType::EnterRotary,
                               "enter_and_exit_rotary",
                               osrm::guidance::TurnType::EnterAndExitRotary,
                               "enter_roundabout_intersection",
                               osrm::guidance::TurnType::EnterRoundaboutIntersection,
                               "enter_and_exit_roundabout_intersection",
                               osrm::guidance::TurnType::EnterAndExitRoundaboutIntersection,
                               "use_lane",
                               osrm::guidance::TurnType::Suppressed,
                               "no_turn",
                               osrm::guidance::TurnType::NoTurn,
                               "suppressed",
                               osrm::guidance::TurnType::Suppressed,
                               "enter_roundabout_at_exit",
                               osrm::guidance::TurnType::EnterRoundaboutAtExit,
                               "exit_roundabout",
                               osrm::guidance::TurnType::ExitRoundabout,
                               "enter_rotary_at_exit",
                               osrm::guidance::TurnType::EnterRotaryAtExit,
                               "exit_rotary",
                               osrm::guidance::TurnType::ExitRotary,
                               "enter_roundabout_intersection_at_exit",
                               osrm::guidance::TurnType::EnterRoundaboutIntersectionAtExit,
                               "exit_roundabout_intersection",
                               osrm::guidance::TurnType::ExitRoundaboutIntersection,
                               "stay_on_roundabout",
                               osrm::guidance::TurnType::StayOnRoundabout,
                               "sliproad",
                               osrm::guidance::TurnType::Sliproad);

        context.state.new_enum("direction_modifier",
                               "u_turn",
                               osrm::guidance::DirectionModifier::UTurn,
                               "sharp_right",
                               osrm::guidance::DirectionModifier::SharpRight,
                               "right",
                               osrm::guidance::DirectionModifier::Right,
                               "slight_right",
                               osrm::guidance::DirectionModifier::SlightRight,
                               "straight",
                               osrm::guidance::DirectionModifier::Straight,
                               "slight_left",
                               osrm::guidance::DirectionModifier::SlightLeft,
                               "left",
                               osrm::guidance::DirectionModifier::Left,
                               "sharp_left",
                               osrm::guidance::DirectionModifier::SharpLeft);
    };

    switch (context.api_version)
    {
    case 4:
    {
        context.state.new_usertype<ExtractionTurnLeg>(
            "ExtractionTurnLeg",
            "is_restricted",
            &ExtractionTurnLeg::is_restricted,
            "is_motorway",
            &ExtractionTurnLeg::is_motorway,
            "is_link",
            &ExtractionTurnLeg::is_link,
            "number_of_lanes",
            &ExtractionTurnLeg::number_of_lanes,
            "highway_turn_classification",
            &ExtractionTurnLeg::highway_turn_classification,
            "access_turn_classification",
            &ExtractionTurnLeg::access_turn_classification,
            "speed",
            &ExtractionTurnLeg::speed,
            "distance",
            &ExtractionTurnLeg::distance,
            "priority_class",
            &ExtractionTurnLeg::priority_class,
            "is_incoming",
            &ExtractionTurnLeg::is_incoming,
            "is_outgoing",
            &ExtractionTurnLeg::is_outgoing);

        context.state.new_usertype<ExtractionTurn>(
            "ExtractionTurn",
            "angle",
            &ExtractionTurn::angle,
            "number_of_roads",
            &ExtractionTurn::number_of_roads,
            "is_u_turn",
            &ExtractionTurn::is_u_turn,
            "has_traffic_light",
            &ExtractionTurn::has_traffic_light,
            "has_turning_facility",
            &ExtractionTurn::has_turning_facility,
            "is_left_hand_driving",
            &ExtractionTurn::is_left_hand_driving,

            "source_restricted",
            &ExtractionTurn::source_restricted,
            "source_mode",
            &ExtractionTurn::source_mode,
            "source_is_motorway",
            &ExtractionTurn::source_is_motorway,
            "source_is_link",
            &ExtractionTurn::source_is_link,
            "source_is_roundabout",
            &ExtractionTurn::source_is_roundabout,
            "source_number_of_lanes",
            &ExtractionTurn::source_number_of_lanes,
            "source_highway_turn_classification",
            &ExtractionTurn::source_highway_turn_classification,
            "source_access_turn_classification",
            &ExtractionTurn::source_access_turn_classification,
            "source_speed",
            &ExtractionTurn::source_speed,
            "source_priority_class",
            &ExtractionTurn::source_priority_class,

            "target_restricted",
            &ExtractionTurn::target_restricted,
            "target_mode",
            &ExtractionTurn::target_mode,
            "target_is_motorway",
            &ExtractionTurn::target_is_motorway,
            "target_is_link",
            &ExtractionTurn::target_is_link,
            "target_is_roundabout",
            &ExtractionTurn::target_is_roundabout,
            "target_number_of_lanes",
            &ExtractionTurn::target_number_of_lanes,
            "target_highway_turn_classification",
            &ExtractionTurn::target_highway_turn_classification,
            "target_access_turn_classification",
            &ExtractionTurn::target_access_turn_classification,
            "target_speed",
            &ExtractionTurn::target_speed,
            "target_priority_class",
            &ExtractionTurn::target_priority_class,

            "from",
            &ExtractionTurn::from,
            "via",
            &ExtractionTurn::via,
            "to",
            &ExtractionTurn::to,
            "source_road",
            &ExtractionTurn::source_road,
            "target_road",
            &ExtractionTurn::target_road,
            "roads_on_the_right",
            &ExtractionTurn::roads_on_the_right,
            "roads_on_the_left",
            &ExtractionTurn::roads_on_the_left,

            "weight",
            &ExtractionTurn::weight,
            "duration",
            &ExtractionTurn::duration);
        initV2Context();
        context.relation_function = function_table.value()["process_relation"];
        context.has_relation_function = context.relation_function.valid();
        break;
    }
    case 3:
    case 2:
    {
        initialize_V3_extraction_turn();
        initV2Context();
        break;
    }
    case 1:
    {
        initialize_V3_extraction_turn();

        // cache references to functions for faster execution
        context.turn_function = context.state["turn_function"];
        context.node_function = context.state["node_function"];
        context.way_function = context.state["way_function"];
        context.segment_function = context.state["segment_function"];

        context.has_turn_penalty_function = context.turn_function.valid();
        context.has_node_function = context.node_function.valid();
        context.has_way_function = context.way_function.valid();
        context.has_segment_function = context.segment_function.valid();

        // setup helpers
        context.state["sources"] = &context.raster_sources;

        // set constants
        context.state.new_enum("constants", "precision", COORDINATE_PRECISION);

        BOOST_ASSERT(context.properties.GetUturnPenalty() == 0);
        BOOST_ASSERT(context.properties.GetTrafficSignalPenalty() == 0);

        // call source_function if present
        sol::function source_function = context.state["source_function"];
        if (source_function.valid())
        {
            source_function();
        }

        break;
    }
    case 0:
        initialize_V3_extraction_turn();

        // cache references to functions for faster execution
        context.turn_function = context.state["turn_function"];
        context.node_function = context.state["node_function"];
        context.way_function = context.state["way_function"];
        context.segment_function = context.state["segment_function"];

        context.has_turn_penalty_function = context.turn_function.valid();
        context.has_node_function = context.node_function.valid();
        context.has_way_function = context.way_function.valid();
        context.has_segment_function = context.segment_function.valid();

        BOOST_ASSERT(context.properties.GetWeightName() == "duration");
        break;
    }
}

const ProfileProperties &Sol2ScriptingEnvironment::GetProfileProperties()
{ return GetSol2Context().properties; }

LuaScriptingContext &Sol2ScriptingEnvironment::GetSol2Context()
{
    bool initialized = false;
    auto &ref = script_contexts.local(initialized);
    if (!initialized)
    {
        std::lock_guard<std::mutex> lock(init_mutex);
        ref = std::make_unique<LuaScriptingContext>(location_dependent_data, driving_side_index);
        InitContext(*ref);
    }

    return *ref;
}

/**
 * Calls the LUA process_relation function.
 */
void Sol2ScriptingEnvironment::ProcessRelation(ScriptingResults &results)
{
    auto &local_context = this->GetSol2Context();
    if (local_context.has_relation_function)
    {
        for (const osmium::Relation &relation : results.osmium_buffer->select<osmium::Relation>())
        {
            local_context.ProcessRelation(relation, m_relations_stash);
        }
    }
}

void Sol2ScriptingEnvironment::ProcessElements(
    ScriptingResults &results,
    const RestrictionParser &restriction_parser,
    const ManeuverOverrideRelationParser &maneuver_override_parser)
{
    ExtractionNode result_node;
    ExtractionWay result_way;
    auto &local_context = this->GetSol2Context();

    for (auto entity = results.osmium_buffer->cbegin(), end = results.osmium_buffer->cend();
         entity != end;
         ++entity)
    {
        switch (entity->type())
        {
        case osmium::item_type::node:
        {
            const auto &node = static_cast<const osmium::Node &>(*entity);
            result_node.node = &node;
            if (local_context.has_node_function &&
                (!node.tags().empty() || local_context.properties.call_tagless_node_function) &&
                matchesTagFilter(node, local_context.node_required_tags))
            {
                local_context.ProcessNode(node, result_node, m_relations_stash);
            }
            result_node.node = nullptr;
            if (!result_node.junction_ref.empty())
            {
                results.junction_refs.emplace_back(to_alias<OSMNodeID>(node.id()),
                                                   std::move(result_node.junction_ref));
                result_node.junction_ref.clear();
            }
            results.resulting_nodes.push_back(&node);
        }
        break;
        case osmium::item_type::way:
        {
            const osmium::Way &way = static_cast<const osmium::Way &>(*entity);
            // NOLINTNEXTLINE(bugprone-use-after-move)
            result_way.clear();
            if (local_context.has_way_function &&
                matchesTagFilter(way, local_context.way_required_tags))
            {
                local_context.ProcessWay(way, result_way, m_relations_stash);
            }
            results.resulting_ways.push_back({way, std::move(result_way)});
        }
        break;
        case osmium::item_type::relation:
        {
            const auto &relation = static_cast<const osmium::Relation &>(*entity);
            auto restrictions = restriction_parser.TryParse(relation);
            if (!restrictions.empty())
            {
                std::move(restrictions.begin(),
                          restrictions.end(),
                          std::back_inserter(results.resulting_restrictions));
            }
            else if (auto maneuvers = maneuver_override_parser.TryParse(relation))
            {
                results.resulting_maneuver_overrides.push_back(std::move(*maneuvers));
            }
            else if (auto sign = parseDestinationSign(relation))
            {
                results.resulting_destination_signs.push_back(std::move(*sign));
            }
        }
        break;
        default:
            break;
        }
    }
    local_context.collectUnusedMemory();
}

std::vector<std::string>
Sol2ScriptingEnvironment::GetStringListFromFunction(const std::string &function_name)
{
    auto &context = GetSol2Context();
    BOOST_ASSERT(context.state.lua_state());
    std::vector<std::string> strings;
    sol::function function = context.state[function_name];
    if (function.valid())
    {
        function(strings);
    }
    return strings;
}

namespace
{

// string list can be defined either as a Set(see profiles/lua/set.lua) or as a Sequence (see
// profiles/lua/sequence.lua) `Set` is a table with keys that are actual values we are looking for
// and values that always `true`. `Sequence` is a table with keys that are indices and values that
// are actual values we are looking for.

std::string GetSetOrSequenceValue(const std::pair<sol::object, sol::object> &pair)
{
    if (pair.second.is<std::string>())
    {
        return pair.second.as<std::string>();
    }
    BOOST_ASSERT(pair.first.is<std::string>());
    return pair.first.as<std::string>();
}

} // namespace

std::vector<std::string>
Sol2ScriptingEnvironment::GetStringListFromTable(const std::string &table_name)
{
    auto &context = GetSol2Context();
    BOOST_ASSERT(context.state.lua_state() != nullptr);
    std::vector<std::string> strings;
    sol::optional<sol::table> table = context.profile_table[table_name];
    if (table && table->valid())
    {
        for (auto &&pair : *table)
        {
            strings.emplace_back(GetSetOrSequenceValue(pair));
        }
    }
    return strings;
}

std::vector<std::vector<std::string>>
Sol2ScriptingEnvironment::GetStringListsFromTable(const std::string &table_name)
{
    std::vector<std::vector<std::string>> string_lists;

    auto &context = GetSol2Context();
    BOOST_ASSERT(context.state.lua_state() != nullptr);
    sol::optional<sol::table> table = context.profile_table[table_name];
    if (!table || !table->valid())
    {
        return string_lists;
    }

    for (const auto &pair : *table)
    {
        const sol::table &inner_table = pair.second;
        if (!inner_table.valid())
        {
            throw util::exception("Expected a sub-table at " + table_name + "[" +
                                  pair.first.as<std::string>() + "]");
        }

        std::vector<std::string> inner_vector;
        for (const auto &inner_pair : inner_table)
        {
            inner_vector.emplace_back(GetSetOrSequenceValue(inner_pair));
        }
        string_lists.push_back(std::move(inner_vector));
    }

    return string_lists;
}

std::vector<std::vector<std::string>> Sol2ScriptingEnvironment::GetExcludableClasses()
{
    auto &context = GetSol2Context();
    switch (context.api_version)
    {
    case 4:
    case 3:
    case 2:
        return Sol2ScriptingEnvironment::GetStringListsFromTable("excludable");
    default:
        return {};
    }
}

std::vector<std::string> Sol2ScriptingEnvironment::GetClassNames()
{
    auto &context = GetSol2Context();
    switch (context.api_version)
    {
    case 4:
    case 3:
    case 2:
        return Sol2ScriptingEnvironment::GetStringListFromTable("classes");
    default:
        return {};
    }
}

std::vector<std::string> Sol2ScriptingEnvironment::GetNameSuffixList()
{
    auto &context = GetSol2Context();
    switch (context.api_version)
    {
    case 4:
    case 3:
    case 2:
        return Sol2ScriptingEnvironment::GetStringListFromTable("suffix_list");
    case 1:
        return Sol2ScriptingEnvironment::GetStringListFromFunction("get_name_suffix_list");
    default:
        return {};
    }
}

std::vector<std::string> Sol2ScriptingEnvironment::GetRestrictions()
{
    auto &context = GetSol2Context();
    switch (context.api_version)
    {
    case 4:
    case 3:
    case 2:
        return Sol2ScriptingEnvironment::GetStringListFromTable("restrictions");
    case 1:
        return Sol2ScriptingEnvironment::GetStringListFromFunction("get_restrictions");
    default:
        return {};
    }
}

std::vector<std::string> Sol2ScriptingEnvironment::GetRelations()
{
    auto &context = GetSol2Context();
    switch (context.api_version)
    {
    case 4:
    case 3:
        return Sol2ScriptingEnvironment::GetStringListFromTable("relation_types");
    default:
        return {};
    }
}

void LuaScriptingContext::collectUnusedMemory()
{
    constexpr std::size_t HeapGrowthLimit = 16 * 1024 * 1024;
    if (state.is_gc_on() && state.memory_used() > live_heap_bytes + HeapGrowthLimit)
    {
        state.collect_garbage();
        live_heap_bytes = state.memory_used();
    }
}

void Sol2ScriptingEnvironment::ProcessTurn(ExtractionTurn &turn)
{
    auto &context = GetSol2Context();

    switch (context.api_version)
    {
    case 4:
    case 3:
    case 2:
        if (context.has_turn_penalty_function)
        {
            auto luares = context.turn_function(context.profile_table, std::ref(turn));
            if (!luares.valid())
                handle_lua_error(luares);

            // Turn weight falls back to the duration value in deciseconds
            // or uses the extracted unit-less weight value
            if (context.properties.fallback_to_duration)
                turn.weight = turn.duration;
            else
                // cap turn weight to max turn weight, which depend on weight precision
                turn.weight = std::min(turn.weight, context.properties.GetMaxTurnWeight());
        }

        break;
    case 1:
        if (context.has_turn_penalty_function)
        {
            auto luares = context.turn_function(std::ref(turn));
            if (!luares.valid())
                handle_lua_error(luares);

            // Turn weight falls back to the duration value in deciseconds
            // or uses the extracted unit-less weight value
            if (context.properties.fallback_to_duration)
                turn.weight = turn.duration;
        }

        break;
    case 0:
        if (context.has_turn_penalty_function)
        {
            if (turn.number_of_roads > 2)
            {
                // Get turn duration and convert deci-seconds to seconds
                turn.duration = static_cast<double>(context.turn_function(turn.angle)) / 10.;
                BOOST_ASSERT(turn.weight == 0);

                // add U-turn penalty
                if (turn.is_u_turn)
                    turn.duration += context.properties.GetUturnPenalty();
            }
            else
            {
                // Use zero turn penalty if it is not an actual turn. This heuristic is necessary
                // since OSRM cannot handle looping roads/parallel roads
                turn.duration = 0.;
            }
        }

        // Add traffic light penalty, back-compatibility of api_version=0
        if (turn.has_traffic_light)
            turn.duration += context.properties.GetTrafficSignalPenalty();

        // Turn weight falls back to the duration value in deciseconds
        turn.weight = turn.duration;
        break;
    }

    constexpr unsigned HeapCheckInterval = 65536;
    if (context.has_turn_penalty_function && ++context.turns_since_heap_check == HeapCheckInterval)
    {
        context.turns_since_heap_check = 0;
        context.collectUnusedMemory();
    }

    // Cap turn duration to prevent int16_t overflow on storage (duration is always in seconds,
    // converted to deciseconds at 1/10s resolution, independent of weight_precision).
    turn.duration = std::max(turn.duration, -from_alias<double>(MAXIMAL_TURN_PENALTY) / 10.0);
}

void Sol2ScriptingEnvironment::ProcessSegment(ExtractionSegment &segment)
{
    auto &context = GetSol2Context();

    if (context.has_segment_function)
    {
        sol::protected_function_result luares;
        switch (context.api_version)
        {
        case 4:
        case 3:
        case 2:
            luares = context.segment_function(context.profile_table, std::ref(segment));
            break;
        case 1:
            luares = context.segment_function(std::ref(segment));
            break;
        case 0:
            luares = context.segment_function(std::ref(segment.source),
                                              std::ref(segment.target),
                                              segment.distance,
                                              segment.duration);
            segment.weight = segment.duration; // back-compatibility fallback to duration
            break;
        }

        if (!luares.valid())
            handle_lua_error(luares);
    }
}

void LuaScriptingContext::ProcessRelation(const osmium::Relation &relation,
                                          const ExtractionRelationContainer &relations)
{
    BOOST_ASSERT(state.lua_state() != nullptr);

    sol::protected_function_result luares;

    switch (api_version)
    {
    case 4:
        luares = relation_function(profile_table, std::ref(relation), std::cref(relations));
        break;
    }

    if (!luares.valid())
        handle_lua_error(luares);
}

void LuaScriptingContext::ProcessNode(const osmium::Node &node,
                                      ExtractionNode &result,
                                      const ExtractionRelationContainer &relations)
{
    BOOST_ASSERT(state.lua_state() != nullptr);

    sol::protected_function_result luares;

    // TODO check for api version, make sure luares is always set
    switch (api_version)
    {
    case 4:
    case 3:
        luares =
            node_function(profile_table, std::cref(node), std::ref(result), std::cref(relations));
        break;
    case 2:
        luares = node_function(profile_table, std::cref(node), std::ref(result));
        break;
    case 1:
    case 0:
        luares = node_function(std::cref(node), std::ref(result));
        break;
    }

    if (!luares.valid())
        handle_lua_error(luares);
}

void LuaScriptingContext::ProcessWay(const osmium::Way &way,
                                     ExtractionWay &result,
                                     const ExtractionRelationContainer &relations)
{
    BOOST_ASSERT(state.lua_state() != nullptr);

    sol::protected_function_result luares;

    // TODO check for api version, make sure luares is always set
    switch (api_version)
    {
    case 4:
    case 3:
        luares =
            way_function(profile_table, std::cref(way), std::ref(result), std::cref(relations));
        break;
    case 2:
        luares = way_function(profile_table, std::cref(way), std::ref(result));
        break;
    case 1:
    case 0:
        luares = way_function(std::cref(way), std::ref(result));
        break;
    }

    if (!luares.valid())
        handle_lua_error(luares);
}

} // namespace osrm::extractor
