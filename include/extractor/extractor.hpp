/*

Copyright (c) 2017, Project OSRM contributors
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

Redistributions of source code must retain the above copyright notice, this list
of conditions and the following disclaimer.
Redistributions in binary form must reproduce the above copyright notice, this
list of conditions and the following disclaimer in the documentation and/or
other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/

#ifndef EXTRACTOR_HPP
#define EXTRACTOR_HPP

#include "extractor/area/area_data_collector.hpp"
#include "extractor/destination_sign_relation.hpp"
#include "extractor/edge_based_edge.hpp"
#include "extractor/edge_based_graph_factory.hpp"
#include "extractor/extractor_config.hpp"
#include "extractor/graph_compressor.hpp"
#include "extractor/maneuver_override.hpp"
#include "extractor/record_spool.hpp"

#include "restriction_graph.hpp"
#include "util/typedefs.hpp"

namespace osrm::extractor
{

class NodeBasedGraphFactory;
class ScriptingEnvironment;
struct ProfileProperties;

class Extractor
{
  public:
    Extractor(ExtractorConfig extractor_config) : config(std::move(extractor_config)) {}
    int run(ScriptingEnvironment &scripting_environment);

  private:
    struct ParsedOSMData
    {
        LaneDescriptionMap turn_lane_map;
        std::vector<TurnRestriction> turn_restrictions;
        std::vector<UnresolvedManeuverOverride> unresolved_maneuver_overrides;
        DestinationSignMap destination_signs;
        std::vector<util::Coordinate> osm_coordinates;
        std::vector<NodeBasedEdgeAnnotation> annotation_data;
        std::vector<std::uint16_t> annotation_road_widths;
        std::vector<JunctionExit> junction_exits;
    };

  private:
    ExtractorConfig config;

    ParsedOSMData ParseOSMData(ScriptingEnvironment &scripting_environment,
                               unsigned number_of_threads,
                               RecordSpool<NodeBasedEdge> &prepared_edges);

    EdgeID BuildEdgeExpandedGraph(
        // input data
        const util::NodeBasedDynamicGraph &node_based_graph,
        const std::vector<util::Coordinate> &coordinates,
        const CompressedEdgeContainer &compressed_edge_container,
        const RestrictionGraph &restriction_graph,
        const std::unordered_set<EdgeID> &segregated_edges,
        const StringTable &string_table,
        const std::vector<UnresolvedManeuverOverride> &maneuver_overrides,
        const LaneDescriptionMap &turn_lane_map,
        // for calculating turn penalties
        ScriptingEnvironment &scripting_environment,
        // output data
        EdgeBasedNodeDataContainer &edge_based_nodes_container,
        RecordSpool<EdgeBasedNodeSegment> &edge_based_node_segments,
        std::vector<EdgeWeight> &edge_based_node_weights,
        std::vector<EdgeDuration> &edge_based_node_durations,
        std::vector<EdgeDistance> &edge_based_node_distances,
        RecordSpool<EdgeBasedEdge> &edge_based_edge_list,
        std::uint32_t &connectivity_checksum);

    bool FindComponents(unsigned max_edge_id,
                        const RecordSpool<EdgeBasedEdge> &input_edge_list,
                        const RecordSpool<EdgeBasedNodeSegment> &input_node_segments,
                        EdgeBasedNodeDataContainer &nodes_container) const;
    void BuildRTree(const std::vector<EdgeBasedNodeSegment> &edge_based_node_segments,
                    const std::vector<util::Coordinate> &coordinates,
                    const EdgeBasedNodeDataContainer &edge_based_node_data);

    /**
     * Write what the engine needs to snap a coordinate that falls inside a meshed area:
     * the polygons themselves, and an r-tree over their bounding boxes to find them.
     */
    void WriteOpenAreas(const std::vector<area::PolygonRecord> &polygons);

    void ProcessGuidanceTurns(NodeBasedGraphFactory &node_based_graph_factory,
                              const EdgeBasedNodeDataContainer &edge_based_node_container,
                              const RestrictionGraph &restriction_graph,
                              const StringTable &string_table,
                              const DestinationSignMap &destination_signs,
                              LaneDescriptionMap lane_description_map,
                              ScriptingEnvironment &scripting_environment);
};
} // namespace osrm::extractor

#endif /* EXTRACTOR_HPP */
