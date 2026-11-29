#include "generator_graph.h"

#include "graph_serializer.h"
#include "node_types.h"

namespace PCG {

GeneratorGraph::GeneratorGraph() = default;

GeneratorGraph::~GeneratorGraph() {
  Clear();
}

GeneratorGraph::Cache& GeneratorGraph::GetTLSCache() {
  thread_local Cache cache;
  return cache;
}

void GeneratorGraph::Clear() {
  graph_.Clear();

  std::unique_lock lock(runtime_mutex_);
  runtime_.reset();
}

bool GeneratorGraph::Load(const std::string& file) {
  Clear();
  if (!GraphSerializer::LoadFromFile(file, graph_)) {
    graph_.Clear();
    return false;
  }
  Compile();
  return true;
}

CompilationResult GeneratorGraph::Compile() {
  auto new_runtime = std::make_shared<Runtime>();

  CompilationResult result = new_runtime->runtime.Compile(graph_);
  if (!result.success) {
    // The old program no longer matches the graph: generate nothing
    std::unique_lock lock(runtime_mutex_);
    runtime_.reset();
    return result;
  }

  // TODO: Extract output indices from compiled runtime
  // This requires iterating output nodes and mapping to buffer addresses
  // ! For now, we assume first output as height
  new_runtime->height_output_index = 0;

  std::unique_lock lock(runtime_mutex_);
  runtime_ = new_runtime;

  return result;
}

bool GeneratorGraph::IsCompiled() const {
  std::shared_lock lock(runtime_mutex_);
  return runtime_ != nullptr;
}

Sample GeneratorGraph::GenerateSingle(glm::vec2 position) const {
  std::shared_ptr<Runtime> runtime_ptr;
  {
    std::shared_lock lock(runtime_mutex_);
    runtime_ptr = runtime_;
  }

  Sample sample;
  if (!runtime_ptr) {
    return sample;
  }

  Cache& cache = GetTLSCache();
  runtime_ptr->runtime.PrepareState(cache.state, 1);
  runtime_ptr->runtime.GenerateSingle(cache.state, position, sample);

  return sample;
}

void GeneratorGraph::GenerateSeries(const std::vector<glm::vec2>& positions,
                                    std::vector<Sample>& out_samples) const {
  std::shared_ptr<Runtime> runtime_ptr;
  {
    std::shared_lock lock(runtime_mutex_);
    runtime_ptr = runtime_;
  }

  out_samples.resize(positions.size());
  if (!runtime_ptr || positions.empty()) {
    return;
  }

  Cache& cache = GetTLSCache();
  runtime_ptr->runtime.PrepareState(cache.state, kBatch);
  runtime_ptr->runtime.GenerateSet(cache.state, positions, out_samples);
}

void GeneratorGraph::GenerateGrid(glm::vec2 origin, glm::vec2 size,
                                  glm::ivec2 resolution,
                                  std::vector<Sample>& out_samples) const {
  std::shared_ptr<Runtime> runtime_ptr;
  {
    std::shared_lock lock(runtime_mutex_);
    runtime_ptr = runtime_;
  }

  const size_t total_samples = resolution.x * resolution.y;
  out_samples.resize(total_samples);

  if (!runtime_ptr || total_samples == 0) {
    return;
  }

  const glm::vec2 step = size / glm::vec2(resolution - 1);
  std::vector<glm::vec2> positions;
  positions.reserve(total_samples);
  for (int y = 0; y < resolution.y; ++y)
    for (int x = 0; x < resolution.x; ++x)
      positions.push_back(origin + glm::vec2(x, y) * step);

  Cache& cache = GetTLSCache();
  runtime_ptr->runtime.PrepareState(cache.state, kBatch);
  runtime_ptr->runtime.GenerateSet(cache.state, positions, out_samples);
}

Sample GeneratorGraph::Eval(float x, float y) const {
  return GenerateSingle({x, y});
}

std::unique_ptr<Generator> GeneratorGraph::Clone() const {
  auto clone = std::make_unique<GeneratorGraph>();
  clone->graph_path = graph_path;

  // A deep copy: the graph owns its nodes
  clone->graph_.CopyFrom(graph_);

  // Recompile for the clone - each instance needs its own runtime state
  clone->Compile();

  return clone;
}

}  // namespace PCG