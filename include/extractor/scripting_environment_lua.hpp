#ifndef SCRIPTING_ENVIRONMENT_LUA_HPP
#define SCRIPTING_ENVIRONMENT_LUA_HPP

#include "extractor/driving_side_index.hpp"
#include "extractor/location_dependent_data.hpp"
#include "extractor/raster_source.hpp"
#include "extractor/scripting_environment.hpp"

#include <tbb/enumerable_thread_specific.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

// TODO(themarex): array-bounds check is disabled because of a false-positive in sol2
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#include <sol/sol.hpp>
#pragma GCC diagnostic pop

namespace osrm::extractor
{

struct LuaScriptingContext final
{
    LuaScriptingContext(const LocationDependentData &location_dependent_data,
                        const DrivingSideIndex &driving_side_index)
        : location_dependent_data(location_dependent_data), driving_side_index(driving_side_index),
          last_location_point(0., 180.) // assume (0,180) is invalid coordinate
    {
    }

    void ProcessNode(const osmium::Node &,
                     ExtractionNode &result,
                     const ExtractionRelationContainer &relations);
    void ProcessWay(const osmium::Way &,
                    ExtractionWay &result,
                    const ExtractionRelationContainer &relations);
    void ProcessRelation(const osmium::Relation &, const ExtractionRelationContainer &relations);
    void collectUnusedMemory();

    ProfileProperties properties;
    RasterContainer raster_sources;
    sol::state state;

    bool has_turn_penalty_function = false;
    bool has_node_function = false;
    bool has_way_function = false;
    bool has_segment_function = false;
    bool has_relation_function = false;

    sol::protected_function turn_function;
    sol::protected_function way_function;
    sol::protected_function node_function;
    sol::protected_function segment_function;
    sol::protected_function relation_function;

    int api_version = 4;
    unsigned turns_since_heap_check = 0;
    std::size_t live_heap_bytes = 0;
    std::vector<std::string> node_required_tags;
    std::vector<std::string> way_required_tags;
    sol::table profile_table;

    // Reference to immutable location dependent data and locations memo
    const LocationDependentData &location_dependent_data;
    const DrivingSideIndex &driving_side_index;
    LocationDependentData::point_t last_location_point;
    std::vector<std::size_t> last_location_indexes;
};

/**
 * Creates a lua context and binds osmium way, node and relation objects and
 * ExtractionWay and ExtractionNode to lua objects.
 *
 * Each thread has its own lua state which is implemented with thread specific
 * storage from TBB.
 */
class Sol2ScriptingEnvironment final : public ScriptingEnvironment
{
  public:
    static const constexpr int SUPPORTED_MIN_API_VERSION = 0;
    static const constexpr int SUPPORTED_MAX_API_VERSION = 4;

    explicit Sol2ScriptingEnvironment(
        const std::string &file_name,
        const std::vector<std::filesystem::path> &location_dependent_data_paths,
        DrivingSideIndex::Mode driving_side_mode = DrivingSideIndex::Mode::Off);
    ~Sol2ScriptingEnvironment() override = default;

    const ProfileProperties &GetProfileProperties() override;

    std::vector<std::vector<std::string>> GetExcludableClasses() override;
    std::vector<std::string> GetNameSuffixList() override;
    std::vector<std::string> GetClassNames() override;
    std::vector<std::string> GetRestrictions() override;
    std::vector<std::string> GetRelations() override;
    bool HasRouteRelations() override;
    void ProcessTurn(ExtractionTurn &turn) override;
    void ProcessSegment(ExtractionSegment &segment) override;

    void ProcessRelation(ScriptingResults &result_buffer) override;
    void ProcessElements(ScriptingResults &result_buffer,
                         const RestrictionParser &restriction_parser,
                         const ManeuverOverrideRelationParser &maneuver_override_parser) override;

    bool HasLocationDependentData() const override { return !location_dependent_data.empty(); }

    bool NeedsWayLocations() const override
    { return HasLocationDependentData() || driving_side_index.NeedsWayLookups(); }

    bool ObservesNodesForDrivingSide() const override { return driving_side_index.ObservesNodes(); }

    void ObserveNodesForDrivingSide(const osmium::memory::Buffer &buffer) override
    { driving_side_index.ObserveNodes(buffer); }

  private:
    LuaScriptingContext &GetSol2Context();

    std::vector<std::string> GetStringListFromTable(const std::string &table_name);
    std::vector<std::vector<std::string>> GetStringListsFromTable(const std::string &table_name);
    std::vector<std::string> GetStringListFromFunction(const std::string &function_name);

    void InitContext(LuaScriptingContext &context);
    std::mutex init_mutex;
    std::string file_name;
    tbb::enumerable_thread_specific<std::unique_ptr<LuaScriptingContext>> script_contexts;
    const LocationDependentData location_dependent_data;
    DrivingSideIndex driving_side_index;
};
} // namespace osrm::extractor

#endif /* SCRIPTING_ENVIRONMENT_LUA_HPP */
