#include "graph_runtime.h"

#include <algorithm>
#include <cassert>
#include <unordered_set>

#include "graph_compiler.h"
#include "node_types.h"

namespace PCG {

GraphRuntime::GraphRuntime() = default;

GraphRuntime::~GraphRuntime() {
  Clear();
}

void GraphRuntime::Clear() {
  program_.Clear();
}

void GraphRuntime::State::Clear() {
  for (BufferData& bd : buffer_datas_) {
    delete[] bd.data;
    bd.data = nullptr;
    bd.capacity = 0;
  }
  buffer_datas_.clear();
  buffers_.clear();
  buffer_size_ = 0;
  buffer_capacity_ = 0;
  resources.clear();
}

CompilationResult GraphRuntime::Compile(const ProgramGraph& graph,
                                        bool debug, Domain domain) {
  Clear();

  const NodeTypeDB& type_db = NodeTypeDB::Instance();

  // Expand and optimize graph
  ProgramGraph expanded_graph;
  GraphRemappingInfo remap_info;

  CompilationResult expand_result =
      ExpandGraph(graph, expanded_graph, type_db, &remap_info, debug);
  if (!expand_result.success) {
    return expand_result;
  }

  // Compute execution order using topological sort
  std::vector<uint32_t> order;
  std::unordered_set<uint32_t> visited;
  std::unordered_set<uint32_t> in_stack;

  // Find output nodes as terminals (every node, debugging)
  std::vector<uint32_t> terminal_ids;
  expanded_graph.ForEachNode([&](const ProgramGraph::Node& node) {
    const NodeType& type = type_db.Get(static_cast<NodeTypeID>(node.type_id));
    if (debug || type.category == Category::OUTPUT) {
      terminal_ids.push_back(node.id);
    }
  });

  if (terminal_ids.empty() && !debug) {
    return CompilationResult::MakeError("Graph has no output nodes");
  }

  // Topological sort helper (DFS post-order)
  std::function<bool(uint32_t)> visit = [&](uint32_t node_id) -> bool {
    if (in_stack.count(node_id)) {
      return false;  // Cycle detected
    }
    if (visited.count(node_id)) {
      return true;
    }

    in_stack.insert(node_id);

    const ProgramGraph::Node& node = expanded_graph.GetNode(node_id);
    for (const ProgramGraph::Port& input : node.inputs) {
      for (const ProgramGraph::PortLocation& src : input.connections) {
        if (!visit(src.node_id)) {
          return false;
        }
      }
    }

    in_stack.erase(node_id);
    visited.insert(node_id);
    order.push_back(node_id);
    return true;
  };

  for (uint32_t terminal_id : terminal_ids) {
    if (!visit(terminal_id)) {
      return CompilationResult::MakeError("Graph contains a cycle");
    }
  }

  // Memory allocation helper
  struct MemoryHelper {
    std::vector<BufferSpec>& specs;
    uint16_t next_address = 0;

    uint16_t AddBinding() {
      uint16_t addr = next_address++;
      BufferSpec bs;
      bs.address = addr;
      bs.is_binding = true;
      bs.is_constant = false;
      bs.users_count = 0;
      specs.push_back(bs);
      return addr;
    }

    uint16_t AddVar() {
      uint16_t addr = next_address++;
      BufferSpec bs;
      bs.address = addr;
      bs.is_binding = false;
      bs.is_constant = false;
      bs.users_count = 0;
      specs.push_back(bs);
      return addr;
    }

    uint16_t AddConstant(float value) {
      uint16_t addr = next_address++;
      BufferSpec bs;
      bs.address = addr;
      bs.is_binding = false;
      bs.is_constant = true;
      bs.constant_value = value;
      bs.users_count = 0;
      specs.push_back(bs);
      return addr;
    }
  };

  MemoryHelper mem{program_.buffer_specs};

  // Maps node output ports to buffer addresses
  std::unordered_map<uint64_t, uint16_t> port_to_address;

  auto MakePortKey = [](uint32_t node_id, uint32_t port_index) -> uint64_t {
    return (static_cast<uint64_t>(node_id) << 32) | port_index;
  };

  // Track input bindings by type
  std::unordered_map<uint32_t, uint16_t> input_type_to_address;

  // Process nodes in execution order
  for (uint32_t node_id : order) {
    const ProgramGraph::Node& node = expanded_graph.GetNode(node_id);
    const NodeType& type = type_db.Get(static_cast<NodeTypeID>(node.type_id));

    // Handle input nodes - allocate bindings
    if (type.category == Category::INPUT) {
      uint16_t addr;

      if (node.type_id == static_cast<uint32_t>(NodeTypeID::Constant)) {
        assert(!node.params.empty());
        float value = std::get<float>(node.params[0]);
        addr = mem.AddConstant(value);
      } else if (node.type_id ==
                 static_cast<uint32_t>(NodeTypeID::ValueInput)) {
        // Its value, set by whoever fills the graph's inputs
        addr = mem.AddConstant(std::get<float>(node.params.at(1)));
      } else if (node.type_id ==
                 static_cast<uint32_t>(NodeTypeID::ColourInput)) {
        const glm::vec4 colour = std::get<glm::vec4>(node.params.at(1));
        addr = mem.AddConstant(colour.r);
        for (int lane = 1; lane < 4; ++lane)
          mem.AddConstant(colour[lane]);
      } else {
        // Check if there is a binding for this input type
        auto it = input_type_to_address.find(node.type_id);
        if (it != input_type_to_address.end()) {
          addr = it->second;
        } else {
          addr = mem.AddBinding();
          input_type_to_address[node.type_id] = addr;
          program_.inputs.push_back({addr, node.type_id});
        }
      }

      port_to_address[MakePortKey(node_id, 0)] = addr;
      continue;
    }

    // Each input's lane addresses: linked, converted, or its default
    std::vector<uint16_t> input_addresses;
    for (size_t i = 0; i < node.inputs.size(); ++i) {
      const ProgramGraph::Port& input = node.inputs[i];
      const NodeType::PortType want = type.inputs[i].type;
      if (input.connections.empty()) {
        if (want == NodeType::PortType::Colour) {
          const glm::vec4 colour = InputColour(node, type, i);
          for (int lane = 0; lane < 4; ++lane)
            input_addresses.push_back(mem.AddConstant(colour[lane]));
        } else {
          input_addresses.push_back(mem.AddConstant(node.default_inputs[i]));
        }
        continue;
      }
      const ProgramGraph::PortLocation& src = input.connections[0];
      const auto it = port_to_address.find(MakePortKey(src.node_id, src.port_index));
      assert(it != port_to_address.end());
      const uint16_t from = it->second;
      const ProgramGraph::Node& src_node = expanded_graph.GetNode(src.node_id);
      const NodeType& src_type =
          type_db.Get(static_cast<NodeTypeID>(src_node.type_id));
      // An input node's port, else an output's
      const NodeType::PortType have =
          src.port_index < src_type.outputs.size()
              ? src_type.outputs[src.port_index].type
              : NodeType::PortType::Float;
      if (want == have) {
        for (uint32_t lane = 0; lane < type.inputs[i].Lanes(); ++lane)
          input_addresses.push_back(static_cast<uint16_t>(from + lane));
      } else if (want == NodeType::PortType::Colour) {
        // Grey, opaque
        input_addresses.insert(input_addresses.end(), {from, from, from});
        input_addresses.push_back(mem.AddConstant(1.0f));
      } else {
        // Its luminance, worked out first
        const uint16_t value = mem.AddVar();
        ExecutionMap::OperationInfo convert;
        convert.address = static_cast<uint16_t>(program_.operations.size());
        program_.default_execution_map.operations.push_back(convert);
        program_.operations.push_back(
            static_cast<uint16_t>(NodeTypeID::ColourToValue));
        for (uint16_t lane = 0; lane < 4; ++lane) {
          program_.operations.push_back(static_cast<uint16_t>(from + lane));
          program_.buffer_specs[from + lane].users_count++;
        }
        program_.operations.push_back(value);
        program_.operations.push_back(0);  // no params
        input_addresses.push_back(value);
      }
    }

    // Build operation entry
    ExecutionMap::OperationInfo op_info;
    op_info.address = static_cast<uint16_t>(program_.operations.size());
    program_.default_execution_map.operations.push_back(op_info);

    // Encode: [type_id, input lanes..., output lanes..., params]
    program_.operations.push_back(static_cast<uint16_t>(node.type_id));
    const size_t inputs_at = program_.operations.size();
    for (const uint16_t addr : input_addresses) {
      program_.operations.push_back(addr);
      program_.buffer_specs[addr].users_count++;
    }

    // Allocate and encode output lanes, each port's side by side
    for (size_t i = 0; i < node.outputs.size(); ++i) {
      const uint32_t lanes =
          i < type.outputs.size() ? type.outputs[i].Lanes() : 1;
      uint16_t addr = mem.AddVar();
      port_to_address[MakePortKey(node_id, static_cast<uint32_t>(i))] = addr;
      program_.operations.push_back(addr);
      for (uint32_t lane = 1; lane < lanes; ++lane)
        program_.operations.push_back(mem.AddVar());
    }

    // Compile params into operations array
    const size_t params_at = program_.operations.size();
    if (type.compile_func != nullptr) {
      CompileContext ctx(program_.operations, program_.heap_resources,
                         node.params, domain);
      type.compile_func(ctx);

      if (ctx.HasError()) {
        return CompilationResult::MakeError(ctx.GetErrorMessage().c_str(),
                                            node.id);
      }
    }
    if (program_.operations.size() == params_at) {
      program_.operations.push_back(0);  // no params
    }

    // Track output nodes
    if (type.category == Category::OUTPUT) {
      if (program_.outputs_count == MAX_OUTPUTS) {
        return CompilationResult::MakeError("Too many output nodes", node.id);
      }

      OutputInfo& out_info = program_.outputs[program_.outputs_count];
      out_info = {};
      out_info.node_id = node_id;
      out_info.type_id = node.type_id;
      if (node.type_id == static_cast<uint32_t>(NodeTypeID::OutputWeight))
        out_info.layer = std::clamp(std::get<int>(node.params.at(0)), 0,
                                    Sample::kLayers - 1);

      // Output reads its first input: linked, or its default value
      assert(!node.inputs.empty());
      out_info.buffer_address = program_.operations[inputs_at];
      for (uint32_t lane = 0; lane < type.inputs[0].Lanes(); ++lane)
        out_info.lanes[lane] = program_.operations[inputs_at + lane];
      program_.outputs_count++;
      // It has no outputs of its own: its port 0 is what it outputs
      port_to_address[MakePortKey(node_id, 0)] = out_info.buffer_address;
    }
  }

  program_.buffer_count = mem.next_address;

  // Each user node's ports, where merging moved them
  if (debug) {
    graph.ForEachNode([&](const ProgramGraph::Node& node) {
      const size_t ports = std::max<size_t>(node.outputs.size(), 1);
      for (uint32_t port = 0; port < ports; ++port) {
        ProgramGraph::PortLocation at{node.id, port};
        for (const PortRemap& remap : remap_info.user_to_expanded_ports)
          if (remap.original.node_id == node.id &&
              remap.original.port_index == port)
            at = remap.expanded;
        const auto it =
            port_to_address.find(MakePortKey(at.node_id, at.port_index));
        if (it != port_to_address.end())
          program_.debug_addresses[MakePortKey(node.id, port)] = it->second;
      }
    });
  }

  return CompilationResult::MakeSuccess();
}

void GraphRuntime::PrepareState(State& state, unsigned int buffer_size) const {
  state.buffer_size_ = buffer_size;

  // Resize buffers array
  state.buffers_.resize(program_.buffer_count);

  // Allocate buffer data
  // ? For now, allocate one float per buffer for single-point queries
  if (state.buffer_datas_.size() < program_.buffer_count) {
    state.buffer_datas_.resize(program_.buffer_count);
  }

  for (size_t i = 0; i < program_.buffer_specs.size(); ++i) {
    const BufferSpec& spec = program_.buffer_specs[i];
    Buffer& buf = state.buffers_[spec.address];
    BufferData& data = state.buffer_datas_[i];

    if (spec.is_constant) {
      buf.is_constant = true;
      buf.constant_value = spec.constant_value;
      // Constant buffers need data pointer for uniform access
      if (data.capacity < buffer_size) {
        delete[] data.data;
        data.data = new float[buffer_size];
        data.capacity = buffer_size;
      }
      std::fill(data.data, data.data + buffer_size, spec.constant_value);
      buf.data = data.data;
    } else if (spec.is_binding) {
      buf.is_binding = true;
      buf.is_constant = false;
      // Bindings are set externally
      if (data.capacity < buffer_size) {
        delete[] data.data;
        data.data = new float[buffer_size];
        data.capacity = buffer_size;
      }
      buf.data = data.data;
    } else {
      buf.is_constant = false;
      buf.is_binding = false;
      if (data.capacity < buffer_size) {
        delete[] data.data;
        data.data = new float[buffer_size];
        data.capacity = buffer_size;
      }
      buf.data = data.data;
    }
  }
}

int GraphRuntime::OutputAddress(uint32_t node_id, uint32_t port) const {
  const auto it = program_.debug_addresses.find(
      (static_cast<uint64_t>(node_id) << 32) | port);
  return it != program_.debug_addresses.end() ? it->second : -1;
}

uint32_t GraphRuntime::WeightLayers() const {
  uint32_t layers = 0;
  for (unsigned int o = 0; o < program_.outputs_count; ++o)
    if (program_.outputs[o].type_id ==
        static_cast<uint32_t>(NodeTypeID::OutputWeight))
      layers |= 1u << program_.outputs[o].layer;
  return layers;
}

void GraphRuntime::GenerateSingle(State& state, glm::vec2 position,
                                  Sample& out_sample) const {
  GenerateSet(state, {&position, 1}, {&out_sample, 1});
}

void GraphRuntime::GenerateSet(State& state,
                               std::span<const glm::vec2> positions,
                               std::span<Sample> out_samples) const {
  Run(state, positions, [&](size_t first, uint32_t count) {
    // Each output into its field of the samples
    for (unsigned int o = 0; o < program_.outputs_count; ++o) {
      const OutputInfo& output = program_.outputs[o];
      if (output.buffer_address >= state.buffers_.size())
        continue;
      const float* data = state.buffers_[output.buffer_address].data;
      const auto type = static_cast<NodeTypeID>(output.type_id);
      for (uint32_t s = 0; s < count; ++s) {
        Sample& sample = out_samples[first + s];
        if (type == NodeTypeID::OutputHeight)
          sample.height = data[s];
        else if (type == NodeTypeID::OutputSlope)
          sample.slope = data[s];
        else if (type == NodeTypeID::OutputWeight)
          sample.weights[output.layer] = data[s];
      }
    }
  });
}

void GraphRuntime::Run(
    State& state, std::span<const glm::vec2> positions,
    const std::function<void(size_t first, uint32_t count)>& take) const {
  const NodeTypeDB& type_db = NodeTypeDB::Instance();
  const std::span<const uint16_t> operations(program_.operations);
  const size_t batch = std::max(state.buffer_size_, 1u);
  for (size_t first = 0; first < positions.size(); first += batch) {
    const uint32_t count =
        static_cast<uint32_t>(std::min(batch, positions.size() - first));

    // Set input bindings by what they hold
    for (const InputInfo& input : program_.inputs) {
      const bool y =
          input.type_id == static_cast<uint32_t>(NodeTypeID::InputY);
      float* data = state.buffers_[input.buffer_address].data;
      for (uint32_t s = 0; s < count; ++s)
        data[s] = y ? positions[first + s].y : positions[first + s].x;
    }

    // Each operation over the batch: [type, input lanes..., output
    // lanes..., params]
    for (const auto& op_info : program_.default_execution_map.operations) {
      unsigned int pc = op_info.address;
      const NodeType& type =
          type_db.Get(static_cast<NodeTypeID>(operations[pc++]));
      const auto inputs = operations.subspan(pc, type.input_lanes);
      pc += type.input_lanes;
      const auto outputs = operations.subspan(pc, type.output_lanes);
      pc += type.output_lanes;
      const std::span<const uint8_t> params = ReadParams(operations, pc);
      if (type.process_buffer_func != nullptr) {
        ProcessContext ctx(inputs, outputs, params, state.buffers_,
                           state.resources, count);
        type.process_buffer_func(ctx);
      }
    }

    take(first, count);
  }
}

}  // namespace PCG
