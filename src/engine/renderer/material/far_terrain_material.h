#ifndef FAR_TERRAIN_MATERIAL_H
#define FAR_TERRAIN_MATERIAL_H

#include <glm/glm.hpp>

#include "engine/renderer/material/material.h"
#include "engine/renderer/material/terrain_material.h"

// What a terrain seen from far looks like: its land from the tiles of its
// TerrainMaterial, bumped by a normal map and a noise map, and its liquid
// from a height cube map. The defaults are the reference game's
struct FarTerrainMaterialData {
  float radius = 1.0f;
  // Liquid where this level (above the radius) is over the cube's height;
  // a cube texel of 1 is height_scale high
  float liquid_level = 0.0f;
  float height_scale = 1.0f;
  glm::vec3 liquid_colour{0.02f, 0.09f, 0.12f};  // linear
  float liquid_roughness = 0.35f;
  // The land's roughness; with a normal map, its alpha's scale
  float roughness = 0.9f;

  // The tile whose image (and colour) shows, projected along each axis at
  // two sizes (metres per image repeat), averaged
  int tile = 1;
  float near_size = 16384.0f;
  float far_size = 32768.0f;
  // How far the normal bends to the bumped one on land (0..1)
  float bump = 0.85f;
  // The noise map's repeats per tile image, the strength of its slope, and
  // how much its alpha takes off the normal map's roughness
  float noise_scale = 0.3125f;
  float noise_strength = 0.5f;
  float noise_roughness = 0.3f;
  // How far the liquid's normal goes back to the sphere's (0..1)
  float liquid_flatten = 0.9f;
  // The tile's normal image (its far one with Far Tiles), when it has one,
  // in place of the normal map
  bool tile_normals = true;

  bool operator==(const FarTerrainMaterialData&) const = default;
};

// Far terrain material, shaded by vs_far_terrain / fs_far_terrain: a sphere
// round the model's origin, its land a tile's image projected along each
// axis at two sizes and recoloured as TerrainMaterial does, and liquid where
// the height cube (a registry cube texture, sampled along the direction from
// the centre) is under the level. The land's normal is the normal map's
// (RG slope, A roughness) reoriented onto the sphere, plus the noise map's
// slope (RG; A takes off roughness), both registry textures; either missing
// is left out. The tile textures are a TerrainMaterial's
// (TerrainMaterial::CreateTileConstants, LoadTileImages; `tiles` its data):
// the far ones when it has Far Tiles. Their owner keeps them until the
// material goes
class FarTerrainMaterial {
public:
  static Material Build(const FarTerrainMaterialData& data,
                        const TerrainMaterialData& tiles,
                        bgfx::TextureHandle tile_constants,
                        const TerrainTileImages& images,
                        TextureId height_cube, TextureId normal_map,
                        TextureId noise_map);
};

#endif  // FAR_TERRAIN_MATERIAL_H
