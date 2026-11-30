#ifndef PCG_NODES_OUTPUTS_H
#define PCG_NODES_OUTPUTS_H

#include <span>

#include "../../core/sample.h"
#include "../node_types.h"

namespace PCG {

// GraphRuntime reads an output's input straight into the Sample, by the
// output's type; it runs nothing
// TODO: godot_voxel's OutputType and OutputSingleTexture
inline void RegisterOutputNodes(std::span<NodeType> types) {
  {
    NodeType& t = types[static_cast<size_t>(NodeTypeID::OutputHeight)];
    t.name = "Output Height";
    t.category = Category::OUTPUT;
    t.inputs = {{"height"}};
  }
  // How much of material layer `layer` shows (Sample::weights), as
  // godot_voxel's: the terrain blends its layers by their weights
  {
    NodeType& t = types[static_cast<size_t>(NodeTypeID::OutputWeight)];
    t.name = "Output Weight";
    t.category = Category::OUTPUT;
    t.inputs = {{"weight", 1.0f}};
    t.params = {{"layer", NodeType::Param::Type::Int, 0, 0.0f,
                 float(Sample::kLayers - 1), true}};
  }
}

}  // namespace PCG

#endif  // PCG_NODES_OUTPUTS_H
