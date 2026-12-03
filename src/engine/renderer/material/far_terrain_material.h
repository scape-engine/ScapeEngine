#ifndef FAR_TERRAIN_MATERIAL_H
#define FAR_TERRAIN_MATERIAL_H

#include <glm/glm.hpp>

#include "engine/renderer/material/material.h"

// What a terrain seen from far looks like: its land from the tiles of its
// TerrainMaterial, its liquid from a height cube map
struct FarTerrainMaterialData {
  float radius = 1.0f;
  // Liquid where this level (above the radius) is over the cube's height;
  // a cube texel of 1 is height_scale high
  float liquid_level = 0.0f;
  float height_scale = 1.0f;
  glm::vec3 liquid_colour{0.02f, 0.09f, 0.12f};  // linear
  float liquid_roughness = 0.35f;
  float roughness = 0.9f;

  bool operator==(const FarTerrainMaterialData&) const = default;
};

// Far terrain material, shaded by vs_far_terrain / fs_far_terrain: a sphere
// round the model's origin, its land one tile's image (tile 1) projected
// along each axis at two scales and recoloured as TerrainMaterial does, and
// liquid where the height cube (a registry cube texture, sampled along the
// direction from the centre) is under the level. The tile textures are a
// TerrainMaterial's (TerrainMaterial::CreateTileConstants, LoadTileImages);
// their owner keeps them until the material goes
class FarTerrainMaterial {
public:
  static Material Build(const FarTerrainMaterialData& data,
                        bgfx::TextureHandle tile_constants,
                        bgfx::TextureHandle tile_images,
                        TextureId height_cube);
};

#endif  // FAR_TERRAIN_MATERIAL_H
