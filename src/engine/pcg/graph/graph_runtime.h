#ifndef GRAPH_RUNTIME_H
#define GRAPH_RUNTIME_H

#include <array>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include <glm/glm.hpp>

#include "engine/pcg/core/sample.h"
#include "program_graph.h"

/*******************************************************************************
 * GRAPH RUNTIME
 * Runs a compiled graph over samples in batches: each node once per batch,
 * over every sample of it (godot_voxel's buffer processing), each output
 * node into its Sample field
 ******************************************************************************/

namespace PCG {

struct CompilationResult {
  bool success = false;
  int node_id = -1;
  std::string message;

  static CompilationResult MakeSuccess() {
    CompilationResult result;
    result.success = true;
    return result;
  }

  static CompilationResult MakeError(const char* message, int node_id = -1) {
    CompilationResult result;
    result.success = false;
    result.node_id = node_id;
    result.message = message;
    return result;
  }
};

class GraphRuntime {
public:
  static const unsigned int MAX_OUTPUTS = 24;

  // Where the positions a graph reads live, as the graph's owner says
  // (Substance's and Filter Forge's tiling, Unreal's Noise Repeat Size):
  // period > 0, they repeat every period along x and y (a tileable
  // texture's UV square), and each node reading positions (noise) repeats
  // with them; 0, unbounded (a terrain's metres)
  struct Domain {
    float period = 0.0f;
  };
  // static const unsigned int MAX_INPUTS = 8;

  // Owns float data for one buffer slot
  struct BufferData {
    float* data = nullptr;
    unsigned int capacity = 0;
  };

  // Consists of values of a node output
  struct Buffer {
    float* data = nullptr;
    float constant_value = 0.0f;
    bool is_constant = false;
    bool is_binding = false;
  };

  struct BufferSpec {
    uint16_t address = 0;
    uint16_t data_index = 0;
    uint16_t users_count = 0;
    float constant_value = 0;
    bool is_constant = false;
    bool is_binding = false;
  };

  // Contains a list of adresses to the operations to exectute in a query
  struct ExecutionMap {
    struct OperationInfo {
      uint16_t address = 0;
    };

    std::vector<OperationInfo> operations;

    void Clear() { operations.clear(); }
  };

  struct InputInfo {
    // ? The buffer are allocated by the user and is mapped temporarily
    unsigned int buffer_address = 0;
    uint32_t type_id = 0;  // the input node: what the binding holds
  };

  struct OutputInfo {
    unsigned int buffer_address;
    unsigned int dependency_graph_node_index;
    unsigned int node_id;
    uint32_t type_id = 0;  // which Sample field it fills
    int layer = 0;         // Output Weight's
    // Where its input's lanes are (a colour's four; a float's first)
    std::array<uint16_t, 4> lanes{};
  };

  // Contains the data the program will modify while it runs
  // TODO: same state should be re-used with multiple programs
  class State {
  public:
    ~State() { Clear(); }

    const Buffer& GetBuffer(uint16_t address) const {
      return buffers_[address];
    }
    uint32_t GetBufferSize() const { return buffer_size_; }

    void Clear();

    // Resource cache: expensive objects (e.g. FastNoise2 instances) persist
    // here across Execute() calls. Owned by State, not by ProcessContext.
    std::unordered_map<std::string, std::shared_ptr<void>> resources;

  private:
    friend class GraphRuntime;

    std::vector<Buffer> buffers_;
    std::vector<BufferData> buffer_datas_;
    unsigned int buffer_size_ = 0;
    unsigned int buffer_capacity_ = 0;
  };

  GraphRuntime();
  ~GraphRuntime();

  void Clear();
  // `debug`: every node runs, unfolded, and OutputAddress finds its values
  // (an editor's node previews); else only what the outputs need
  CompilationResult Compile(const ProgramGraph& graph, bool debug = false,
                            Domain domain = {});
  // Where a node's output port holds its values after a run (an output
  // node's port 0: what it outputs); -1 when the compile wasn't debug or
  // the node isn't in it
  int OutputAddress(uint32_t node_id, uint32_t port) const;
  // The material layers its Output Weight nodes fill, a bit each
  uint32_t WeightLayers() const;

  // Sizes the state's buffers for batches of up to `buffer_size` samples
  void PrepareState(State& state, unsigned int buffer_size) const;
  void GenerateSingle(State& state, glm::vec2 position,
                      Sample& out_sample) const;
  // Each position's sample, in batches of the state's buffer size
  void GenerateSet(State& state, std::span<const glm::vec2> positions,
                   std::span<Sample> out_samples) const;

  // Runs over `positions` in batches of the state's buffer size, handing
  // each batch to `take(first, count)` to read its outputs (OutputLane)
  void Run(State& state, std::span<const glm::vec2> positions,
           const std::function<void(size_t first, uint32_t count)>& take)
      const;
  unsigned int OutputCount() const { return program_.outputs_count; }
  // Output `o`'s node
  uint32_t OutputNode(unsigned int o) const {
    return program_.outputs[o].node_id;
  }
  // Output `o`'s node type (what it outputs)
  uint32_t OutputType(unsigned int o) const {
    return program_.outputs[o].type_id;
  }
  // The batch's values of output `o`'s lane (a colour's 0 to 3)
  const float* OutputLane(const State& state, unsigned int o,
                          int lane) const {
    return state.buffers_[program_.outputs[o].lanes[lane]].data;
  }

  struct HeapResource {
    void* ptr;
    void (*deleter)(void*);

    void Free() {
      if (deleter && ptr) {
        deleter(ptr);
        ptr = nullptr;
      }
    }
  };

  static inline std::span<const uint8_t> ReadParams(
      std::span<const uint16_t> operations, unsigned int& pc) {
    // As CompileContext::SetParams writes them
    const uint16_t params_size_in_words = operations[pc++];
    if (params_size_in_words == 0) {
      return {};
    }
    pc += operations[pc];  // to the aligned params
    const uint8_t* params_ptr =
        reinterpret_cast<const uint8_t*>(&operations[pc]);
    pc += params_size_in_words;
    return {params_ptr, params_size_in_words * sizeof(uint16_t)};
  }

  // Holds buffer address lists and params
  // Constructed on the stack once per node and batch
  class _ProcessContext {
  public:
    _ProcessContext(std::span<const uint16_t> input_addresses,
                    std::span<const uint16_t> output_addresses,
                    std::span<const uint8_t> params)
        : input_addresses_(input_addresses),
          output_addresses_(output_addresses),
          params_(params) {}

    template <typename T>
    const T& GetParams() const {
      assert(sizeof(T) <= params_.size());
      return *reinterpret_cast<const T*>(params_.data());
    }

    uint32_t GetInputAddress(uint32_t i) const { return input_addresses_[i]; }

  protected:
    uint32_t GetOutputAddress(uint32_t i) const { return output_addresses_[i]; }

  private:
    std::span<const uint16_t> input_addresses_;
    std::span<const uint16_t> output_addresses_;
    std::span<const uint8_t> params_;
  };

  // Adds buffer read/write and resource access
  // Includes functions usable by node implementation: a node runs once per
  // batch, over Count() samples
  class ProcessContext : public _ProcessContext {
  public:
    ProcessContext(
        std::span<const uint16_t> input_addresses,
        std::span<const uint16_t> output_addresses,
        std::span<const uint8_t> params, std::vector<Buffer>& buffers,
        std::unordered_map<std::string, std::shared_ptr<void>>& resources,
        uint32_t count)
        : _ProcessContext(input_addresses, output_addresses, params),
          buffers_(buffers),
          resources_(resources),
          count_(count) {}

    uint32_t Count() const { return count_; }
    // An input's values, one per sample (a constant's too)
    const float* Input(uint32_t i) const {
      return buffers_[GetInputAddress(i)].data;
    }
    float* Output(uint32_t i) { return buffers_[GetOutputAddress(i)].data; }

    // Output 0 as `f` of the first N inputs, sample by sample: the loop of
    // the nodes that are one expression
    template <size_t N, typename F>
    void Map(F f) {
      Map(f, std::make_index_sequence<N>{});
    }

    template <typename T, typename... Args>
    T* GetOrCreateResource(const std::string& key, Args&&... args) {
      auto it = resources_.find(key);
      if (it != resources_.end())
        return static_cast<T*>(it->second.get());
      auto pointer = std::make_shared<T>(std::forward<Args>(args)...);
      T* raw = pointer.get();
      resources_[key] = pointer;
      return raw;
    }

  private:
    template <typename F, size_t... I>
    void Map(F& f, std::index_sequence<I...>) {
      const float* inputs[] = {Input(I)...};
      float* out = Output(0);
      for (uint32_t s = 0; s < count_; ++s)
        out[s] = f(inputs[I][s]...);
    }

    std::vector<Buffer>& buffers_;
    std::unordered_map<std::string, std::shared_ptr<void>>& resources_;
    uint32_t count_;
  };

  // Functions usable by node implementations during range analysis
  // ! This is a stub for now
  class RangeAnalysisContext : public _ProcessContext {
  public:
    using _ProcessContext::_ProcessContext;
  };

  // Function pointer types
  typedef void (*ProcessBufferFunc)(ProcessContext&);
  typedef void (*RangeAnalysisFunc)(RangeAnalysisContext&);

private:
  // Compiled program data
  // TODO: should remain read-only and constant after compilation
  struct Program {
    std::vector<uint16_t> operations;
    std::vector<BufferSpec> buffer_specs;
    std::vector<HeapResource> heap_resources;
    ExecutionMap default_execution_map;

    std::vector<InputInfo> inputs;
    std::array<OutputInfo, MAX_OUTPUTS> outputs;
    unsigned int outputs_count = 0;

    unsigned int buffer_count = 0;

    // Debug compiles: by (user node id << 32 | port)
    std::unordered_map<uint64_t, uint16_t> debug_addresses;

    void Clear() {
      operations.clear();
      buffer_specs.clear();
      inputs.clear();
      default_execution_map.Clear();
      outputs_count = 0;

      for (HeapResource& hr : heap_resources) {
        hr.Free();
      }
      heap_resources.clear();
      buffer_count = 0;
      debug_addresses.clear();
    }
  };

  Program program_;
};

}  // namespace PCG

#endif  // GRAPH_RUNTIME_H