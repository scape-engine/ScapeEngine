#ifndef WATER_SUBSYSTEM_H
#define WATER_SUBSYSTEM_H

#include <glm/glm.hpp>

#include <memory>
#include <unordered_map>
#include <vector>

#include "engine/ecs/components/draw_ranges_component.h"
#include "engine/ecs/world.h"
#include "engine/math/cube_height_grid.h"
#include "engine/renderer/material/material_registry.h"
#include "engine/renderer/material/water_material.h"
#include "engine/renderer/model/mesh.h"
#include "water/wave_cascades.h"
#include "water/water_waves.h"

namespace Water {

// How a water surface is made: its wave cascades, the grid drawn under the
// viewer and its look. Edits apply when the surface is made again
struct SurfaceSettings {
  Worldgen::WaveCascadeSettings cascades;
  float patch_size = 4096.0f;  // metres across the grid
  int grid_resolution = 256;   // vertices across, closer in the middle
  // Drawn while the viewer is at most this high over it (m); 0: at any
  // height. Higher, what is under it shows its own water (a planet's far
  // terrain draws its sea), and the grid would show over land the near
  // terrain no longer covers
  float draw_altitude = 10000.0f;
  // Tiles across the grid, each drawn only where the ground under it can be
  // lower than the surface + Cull Margin (with a ground grid: Make)
  int tiles = 16;
  // Metres of ground over the surface that still draw a tile: waves, and
  // detail the coarse ground grid misses
  float cull_margin = 20.0f;
  WaterMaterialData look;
};

// Water surfaces (WaveFieldComponent): moves their waves on every frame and
// turns them into the generic components the renderer reads, a compute job
// writing the wave cascades and the shader params the water material reads.
// Nothing here is tied to planets
class Subsystem {
public:
  // Makes `entity` a water surface of `waves` (shared, not copied) on its
  // parent's sphere of `radius` (0: the parent's y = 0 plane). `ground`: an
  // entity whose HeightGridComponent culls its tiles (null: none culled)
  void Make(ECS& ecs, Entity entity,
            std::shared_ptr<const Worldgen::WaterWaveSettings> waves,
            float radius, const SurfaceSettings& settings,
            Entity ground = entt::null);

  // Every surface, once per frame before it is drawn
  void Update(ECS& ecs);

  void Shutdown();

  // A tile of a grid: its corners on the grid's plane and its run of the
  // mesh's indices (the tiles' runs follow each other, row by row)
  struct Tile {
    glm::vec2 low, high;
    uint32_t first = 0, count = 0;
  };
  // The runs of `tiles` to draw: those whose ground (`grid`, distances from
  // the sphere's centre) can be lower than `radius` + `margin` somewhere
  // under them, the grid's axes turned by `frame` (x, up, z); every tile
  // without a grid
  static void CullTiles(const std::vector<Tile>& tiles,
                        const Math::CubeHeightGrid* grid, float radius,
                        float margin, const glm::mat3& frame,
                        std::vector<DrawRangesComponent::Range>& ranges);

private:
  // A surface's grid, its tiles and material, released once its entity is
  // gone
  struct Surface {
    std::unique_ptr<Mesh> mesh;
    std::vector<Tile> tiles;
    MaterialHandle material = INVALID_MATERIAL;
  };
  static void Release(Surface& surface);

  std::unordered_map<Entity, Surface> surfaces_;
};

}  // namespace Water

#endif  // WATER_SUBSYSTEM_H
