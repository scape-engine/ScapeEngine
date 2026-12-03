#include "far_terrain_material.h"

#include "engine/context/engine_context.h"
#include "engine/renderer/graphics_renderer.h"

// Bound while the height cube is missing: 1 everywhere, so no liquid
static bgfx::TextureHandle _HighCube() {
  static bgfx::TextureHandle cube = [] {
    const uint8_t texels[6] = {255, 255, 255, 255, 255, 255};
    return bgfx::createTextureCube(1, false, 1, bgfx::TextureFormat::R8,
                                   BGFX_SAMPLER_NONE,
                                   bgfx::copy(texels, sizeof(texels)));
  }();
  return cube;
}

Material FarTerrainMaterial::Build(const FarTerrainMaterialData& data,
                                   bgfx::TextureHandle tile_constants,
                                   bgfx::TextureHandle tile_images,
                                   TextureId height_cube) {
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());

  Material material;
  material.name = "Far Terrain";
  material.program = EngineContext::Shader().LoadProgram(
      "far_terrain", "vs_far_terrain.bin", "fs_far_terrain.bin");

  // Must match fs_far_terrain.sc
  material.params = {
      MaterialParam{
          graphics.CreateUniform("u_farTerrain", bgfx::UniformType::Vec4),
          glm::vec4(data.liquid_level, data.height_scale, data.radius,
                    data.roughness)},
      MaterialParam{
          graphics.CreateUniform("u_liquidColour", bgfx::UniformType::Vec4),
          glm::vec4(data.liquid_colour, data.liquid_roughness)},
  };
  material.textures = {
      MaterialTexture{
          graphics.CreateUniform("s_tileConstants", bgfx::UniformType::Sampler),
          0, INVALID_TEXTURE, tile_constants},
      MaterialTexture{
          graphics.CreateUniform("s_tileImages", bgfx::UniformType::Sampler),
          1, INVALID_TEXTURE, tile_images},
      MaterialTexture{
          graphics.CreateUniform("s_heightCube", bgfx::UniformType::Sampler),
          2, height_cube, _HighCube()},
  };
  return material;
}
