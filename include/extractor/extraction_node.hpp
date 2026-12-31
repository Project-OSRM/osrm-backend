#ifndef EXTRACTION_NODE_HPP
#define EXTRACTION_NODE_HPP

#include "util/typedefs.hpp"

#include <osmium/osm/node.hpp>

#include <string>

namespace osrm::extractor
{

struct ExtractionNode
{
    // the current node
    const osmium::Node *node = nullptr;
    std::string junction_ref;
};

// A possible exit to resolve once the directed graph is available.
struct JunctionExit
{
    NodeID via;
    AnnotationID annotation;
    StringViewID signage;
};
} // namespace osrm::extractor

#endif // EXTRACTION_NODE_HPP
