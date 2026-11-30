#ifndef SPLAT_MATERIAL_H
#define SPLAT_MATERIAL_H

#include <bgfx/bgfx.h>

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "engine/core/types/geometry_data.h"
#include "engine/core/types/material_data.h"
#include "engine/renderer/material/material.h"
#include "engine/renderer/model/mesh.h"

// A splat material (UE's landscape layer blend, godot_voxel's texture
// weights): up to kLayers standard materials, each vertex weighing them.
// A layer shows its base colour, metallic and roughness, its albedo map
// projected from three sides (triplanar) every `tiling` metres; shaded by
// vs_splat / fs_splat and lit as the standard material is
// TODO: the layers' normal, metallic-roughness, occlusion and emissive maps
class SplatMaterial {
public:
  static constexpr int kLayers = 8;
  using Weights = std::array<float, kLayers>;

  struct Layer {
    Content::MaterialData material;
    float tiling = 4.0f;
  };

  // The textures a built material reads; the caller destroys them
  struct Textures {
    bgfx::TextureHandle constants = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle albedo = BGFX_INVALID_HANDLE;
    void Destroy();
  };

  // The layers' constants and albedo maps; a layer whose map is missing or
  // another size than the first shows its colour alone (`error` says which)
  static Textures CreateTextures(const std::vector<Layer>& layers,
                                 std::string& error);
  static Material Build(const Textures& textures);

  // `mesh` with each vertex's layer weights, in the splat vertex layout
  // (weights in TexCoord0 and TexCoord2, as layers 0-3 and 4-7)
  static std::unique_ptr<Mesh> MakeMesh(const Geometry::MeshData& mesh,
                                        const std::vector<Weights>& weights);
};

#endif  // SPLAT_MATERIAL_H
