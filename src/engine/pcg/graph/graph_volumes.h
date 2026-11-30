#ifndef GRAPH_VOLUMES_H
#define GRAPH_VOLUMES_H

#include <cstdint>
#include <future>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "engine/core/types/geometry_data.h"
#include "engine/ecs/world.h"
#include "engine/renderer/material/splat_material.h"
#include "engine/renderer/model/mesh.h"
#include "generator_graph.h"

namespace PCG {

// Graph generators' volumes (VolumeComponent): each one's graph evaluated
// into heightfield blocks around the viewer, Input X and Input Y its x and
// z (volume space), as godot_voxel's VoxelLodTerrain: a quadtree of blocks
// per GeneratorGraph::Terrain, finer near the viewer, each made on the
// workers and shown as a "Block" child of the volume. A block in a coarser
// one's place waits, hidden, until all of that one's place is made, then
// replaces it: no holes, no overlaps. Skirts round each block hide the
// cracks between levels. A graph with Output Weight nodes draws with its
// layers' materials (SplatMaterial), else with its one material. Normals
// come from samples a ring past each edge, and edge normals from slopes
// the finest level's spacing wide, so blocks meet without a lighting seam,
// whatever their levels
// TODO: blocks around every viewer, not only the nearest
class GraphVolumes {
public:
  // An area of the volume's xz plane: its least and greatest corners
  using Area = std::pair<glm::vec2, glm::vec2>;

  // A block: its level (0 the finest) and place in that level's grid
  struct BlockKey {
    int level = 0;
    int x = 0;
    int z = 0;

    bool operator==(const BlockKey&) const = default;
    uint64_t Pack() const;
  };

  // Loads, makes and unloads blocks around the viewer; remakes all of a
  // dirty volume's
  void Update(ECS& ecs);

  void Shutdown();

  // The blocks to show for a viewer at `viewer` (volume space, xz): the
  // quadtree's leaves within the view distance, a block split while the
  // viewer is nearer than kSplit of its size. `bounds`: the volume's when
  // it isn't endless; blocks outside them are left out
  static std::vector<BlockKey> Select(const GeneratorGraph::Terrain& terrain,
                                      glm::vec2 viewer,
                                      const std::optional<Area>& bounds);

  // A block's area, cut to the bounds
  static Area BlockArea(const GeneratorGraph::Terrain& terrain, BlockKey key,
                        const std::optional<Area>& bounds);

  // A block's mesh and, when its graph has Output Weight nodes, each
  // vertex's material layer weights (else none)
  struct BlockData {
    Geometry::MeshData mesh;
    std::vector<SplatMaterial::Weights> weights;
  };

  // `graph` sampled `samples` a side over the area, its heights up y, with
  // a skirt `skirt` deep down its four edges; empty when the graph doesn't
  // compile. Edge normals take slopes `edge_step` either side (the finest
  // level's spacing, so blocks of any level agree where they meet); 0: the
  // block's own spacing
  static BlockData Block(const GeneratorGraph& graph, Area area,
                         uint16_t samples, float skirt,
                         float edge_step = 0.0f);

  // A block splits while the viewer is nearer than this many of its sizes
  static constexpr float kSplit = 2.0f;

private:
  // Blocks made at once, per volume
  static constexpr size_t kInFlight = 8;

  struct BlockState {
    BlockKey key;
    Area area;
    std::future<BlockData> making;
    uint32_t making_generation = 0;
    std::unique_ptr<Mesh> mesh;
    bool splat = false;  // the mesh has layer weights
    uint32_t generation = 0;  // of the mesh shown; 0: none yet
    Entity entity = entt::null;
  };
  struct Terrain {
    // The graph the blocks are made from, copied when the volume was last
    // dirty (the editor may change its own meanwhile), and its settings
    std::shared_ptr<const GeneratorGraph> graph;
    uint32_t generation = 0;
    std::unordered_map<uint64_t, BlockState> blocks;

    // Its layers' splat material, and what it was made from (the layers,
    // MaterialLibrary's version)
    MaterialHandle splat = INVALID_MATERIAL;
    SplatMaterial::Textures splat_textures;
    std::vector<GeneratorGraph::Layer> splat_layers;
    uint32_t splat_version = 0;
  };
  // Makes the terrain's splat material again if its layers changed
  static void UpdateSplat(Terrain& terrain,
                          const std::vector<GeneratorGraph::Layer>& layers);
  static void Release(ECS& ecs, BlockState& block);
  static void Release(ECS& ecs, Terrain& terrain);

  std::unordered_map<Entity, Terrain> terrains_;
};

}  // namespace PCG

#endif  // GRAPH_VOLUMES_H
