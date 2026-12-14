#include "node_types.h"

#include "nodes/curves.h"
#include "nodes/erosion.h"
#include "nodes/filters.h"
#include "nodes/inputs.h"
#include "nodes/math_funcs.h"
#include "nodes/math_ops.h"
#include "nodes/noise.h"
#include "nodes/outputs.h"
#include "nodes/sdf.h"
#include "nodes/shapes.h"
#include "nodes/texture.h"

/*******************************************************************************
 * NODE TYPES
 * Serves as a registry for node definitions
 * Includes the inputs/outputs/parameters for node type
 ******************************************************************************/
namespace PCG {

NodeTypeDB& NodeTypeDB::Instance() {
  static NodeTypeDB db;
  return db;
}

NodeTypeDB::NodeTypeDB() {
  RegisterAllNodes();
  BuildLookupIndices();
}

const NodeType& NodeTypeDB::Get(NodeTypeID id) const {
  return _types[static_cast<size_t>(id)];
}

const NodeType& NodeTypeDB::Get(uint32_t id) const {
  return _types[id];
}

bool NodeTypeDB::TryGetId(const std::string& name, NodeTypeID& out_id) const {
  auto it = _name_to_id.find(name);
  if (it == _name_to_id.end()) {
    return false;
  }
  out_id = it->second;
  return true;
}

void NodeTypeDB::ForEachType(
    const std::function<void(uint32_t, const NodeType&)>& func) const {
  for (size_t i = 0; i < _types.size(); ++i) {
    if (!_types[i].name.empty() && !_types[i].internal) {
      func(static_cast<uint32_t>(i), _types[i]);
    }
  }
}

ProgramGraph::Node& NodeTypeDB::AddNode(ProgramGraph& graph,
                                        uint32_t type_id) const {
  const NodeType& type = Get(type_id);
  ProgramGraph::Node& node = *graph.CreateNode(type_id);
  node.inputs.resize(type.inputs.size());
  node.outputs.resize(type.outputs.size());
  node.default_inputs.resize(type.inputs.size());
  node.default_colours.resize(type.inputs.size());
  node.params.resize(type.params.size());
  for (size_t i = 0; i < type.inputs.size(); ++i) {
    node.default_inputs[i] = type.inputs[i].default_value;
    node.default_colours[i] = type.inputs[i].default_colour;
  }
  for (size_t i = 0; i < type.params.size(); ++i)
    node.params[i] = type.params[i].default_value;
  return node;
}

void NodeTypeDB::BuildLookupIndices() {
  for (size_t i = 0; i < _types.size(); ++i) {
    NodeType& t = _types[i];

    if (t.name.empty()) {
      continue;
    }

    // Name -> ID lookup
    _name_to_id[t.name] = static_cast<NodeTypeID>(i);

    // Param name -> index lookup + set param indices
    for (uint32_t param_idx = 0; param_idx < t.params.size(); ++param_idx) {
      NodeType::Param& p = t.params[param_idx];
      t.param_name_to_index[p.name] = param_idx;
      p.index = param_idx;
    }

    // Input name -> index lookup
    for (uint32_t input_idx = 0; input_idx < t.inputs.size(); ++input_idx) {
      t.input_name_to_index[t.inputs[input_idx].name] = input_idx;
    }
    for (const NodeType::Port& port : t.inputs)
      t.input_lanes += port.Lanes();
    for (const NodeType::Port& port : t.outputs)
      t.output_lanes += port.Lanes();
  }
}

bool NodeTypeDB::TryGetParamIndex(uint32_t type_id, const std::string& name,
                                  uint32_t& out_index) const {
  if (type_id >= _types.size()) {
    return false;
  }
  const NodeType& t = _types[type_id];
  auto it = t.param_name_to_index.find(name);
  if (it == t.param_name_to_index.end()) {
    return false;
  }
  out_index = it->second;
  return true;
}

bool NodeTypeDB::TryGetInputIndex(uint32_t type_id, const std::string& name,
                                  uint32_t& out_index) const {
  if (type_id >= _types.size()) {
    return false;
  }
  const NodeType& t = _types[type_id];
  auto it = t.input_name_to_index.find(name);
  if (it == t.input_name_to_index.end()) {
    return false;
  }
  out_index = it->second;
  return true;
}

bool NodeTypeDB::TryGetOutputIndex(uint32_t type_id, const std::string& name,
                                   uint32_t& out_index) const {
  if (type_id >= _types.size()) {
    return false;
  }
  const NodeType& t = _types[type_id];

  // use linear search
  for (uint32_t i = 0; i < t.outputs.size(); ++i) {
    if (t.outputs[i].name == name) {
      out_index = i;
      return true;
    }
  }
  return false;
}

// ? We need to check where processing functions should be assigned
// e.g. ProcessContext
void NodeTypeDB::RegisterAllNodes() {

  std::span<NodeType> types(_types);

  RegisterInputNodes(types);
  RegisterOutputNodes(types);
  RegisterMathOpsNodes(types);
  RegisterMathFuncsNodes(types);
  RegisterNoiseNodes(types);
  RegisterFilterNodes(types);
  RegisterCurveNodes(types);
  RegisterErosionNodes(types);
  RegisterTextureNodes(types);
  RegisterShapeNodes(types);
  // RegisterSdfNodes();

  // Patterns' coordinates read the sample's position while unlinked
  for (NodeType& type : types)
    if (type.category == Category::NOISE ||
        type.category == Category::TEXTURE ||
        type.category == Category::SHAPE)
      for (NodeType::Port& port : type.inputs)
        if (port.type == NodeType::PortType::Float)
          port.position = port.name == "x"   ? NodeType::Port::Position::X
                          : port.name == "y" ? NodeType::Port::Position::Y
                                             : port.position;
}

}  // namespace PCG