#ifndef GENERATOR_GRAPH_H
#define GENERATOR_GRAPH_H

#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "../core/sample.h"
#include "../generator_base.h"
#include "graph_runtime.h"
#include "program_graph.h"

/*******************************************************************************
 * GENERATOR GRAPH
 * TODO:
 * - Implement range analysis for optimization
 * - Create a Cache struct
 ******************************************************************************/
namespace PCG {

class NodeTypeDB;

class GeneratorGraph : public FieldGenerator {
public:
  GeneratorGraph();
  ~GeneratorGraph();

  // Graph editing
  void Clear();

  // Its graph asset (.pcggraph), project-relative; empty: none
  std::string graph_path;

  // How a volume running it makes terrain (GraphVolumes), as godot_voxel's
  // VoxelLodTerrain: blocks of `block_size` metres a side with
  // `block_samples` samples a side at the finest level, each of the
  // `levels` coarser ones twice the size, loaded within `view_distance` of
  // the viewer. Endless: around the viewer everywhere, else only inside the
  // volume's bounds. `material`: a .material asset (project-relative) the
  // blocks draw with; empty: the default material. `layers`: when the
  // graph has Output Weight nodes, the material each layer shows (as UE's
  // landscape layers), blended by the weights; `tiling` metres per repeat
  // of its textures
  struct Layer {
    std::string material;
    float tiling = 4.0f;

    bool operator==(const Layer&) const = default;
  };
  struct Terrain {
    float block_size = 64.0f;
    int block_samples = 33;
    int levels = 6;
    float view_distance = 4000.0f;
    bool endless = false;
    std::string material;
    std::vector<Layer> layers;

    bool operator==(const Terrain&) const = default;
  };
  Terrain terrain;
  // Reads the graph asset at `file` and compiles it; false (and an empty
  // graph) when it can't be read
  bool Load(const std::string& file);

  //
  // Graph access
  //
  ProgramGraph* GetGraph() override { return &graph_; }
  const ProgramGraph* GetGraph() const override { return &graph_; }

  //
  // Compilation
  //
  CompilationResult Compile();
  bool IsCompiled() const;
  // The material layers its Output Weight nodes fill, a bit each; 0 when it
  // has none (or doesn't compile)
  uint32_t WeightLayers() const;

  //
  // Generation
  //

  // Single point query
  Sample GenerateSingle(glm::vec2 position) const;

  // Batch query
  void GenerateSeries(const std::vector<glm::vec2>& positions,
                      std::vector<Sample>& out_samples) const;

  // Grid query for heightmap generation
  void GenerateGrid(glm::vec2 origin, glm::vec2 size, glm::ivec2 resolution,
                    std::vector<Sample>& out_samples) const;

  //
  // Generator Interface
  //
  GeneratorType GetType() const override { return GeneratorType::Graph; }
  std::string GetDisplayName() const override { return "Generator Graph"; }
  Sample Eval(float x, float y) const override;

  // Clone for thread-local usage
  std::unique_ptr<Generator> Clone() const override;

private:
  // Samples per batch: a node's buffers stay in the cache
  static constexpr unsigned int kBatch = 256;

  // Cache for runtime state
  struct Cache {
    GraphRuntime::State state;
  };
  static Cache& GetTLSCache();

  struct Runtime {
    GraphRuntime runtime;
  };

  ProgramGraph graph_;
  std::shared_ptr<Runtime> runtime_;
  mutable std::shared_mutex runtime_mutex_;
};
}  // namespace PCG

#endif  // GENERATOR_GRAPH_H