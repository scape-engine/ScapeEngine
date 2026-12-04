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

// Bound for a missing normal or noise map, which the shader leaves out
static bgfx::TextureHandle _FlatMap() {
  static bgfx::TextureHandle map = [] {
    const uint8_t texel[4] = {128, 128, 255, 255};
    return bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8,
                                 BGFX_SAMPLER_NONE,
                                 bgfx::copy(texel, sizeof(texel)));
  }();
  return map;
}

Material FarTerrainMaterial::Build(const FarTerrainMaterialData& data,
                                   bgfx::TextureHandle tile_constants,
                                   bgfx::TextureHandle tile_images,
                                   TextureId height_cube, TextureId normal_map,
                                   TextureId noise_map) {
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());

  Material material;
  material.name = "Far Terrain";
  material.program = EngineContext::Shader().LoadProgram(
      "far_terrain", "vs_far_terrain.bin", "fs_far_terrain.bin");

  // Must match fs_far_terrain.sc
  auto param = [&](const char* name, const glm::vec4& value) {
    return MaterialParam{
        graphics.CreateUniform(name, bgfx::UniformType::Vec4), value};
  };
  material.params = {
      param("u_farTerrain", glm::vec4(data.liquid_level, data.height_scale,
                                      data.radius, data.roughness)),
      param("u_liquidColour",
            glm::vec4(data.liquid_colour, data.liquid_roughness)),
      param("u_farTile", glm::vec4(static_cast<float>(data.tile),
                                   data.near_size, data.far_size,
                                   data.noise_scale)),
      param("u_farBump", glm::vec4(data.bump, data.noise_strength,
                                   data.noise_roughness, data.liquid_flatten)),
      param("u_farMaps",
            glm::vec4(normal_map != INVALID_TEXTURE ? 1.0f : 0.0f,
                      noise_map != INVALID_TEXTURE ? 1.0f : 0.0f, 0.0f, 0.0f)),
  };
  auto sampler = [&](const char* name, uint8_t stage, TextureId texture,
                     bgfx::TextureHandle fallback) {
    return MaterialTexture{
        graphics.CreateUniform(name, bgfx::UniformType::Sampler), stage,
        texture, fallback};
  };
  material.textures = {
      sampler("s_tileConstants", 0, INVALID_TEXTURE, tile_constants),
      sampler("s_tileImages", 1, INVALID_TEXTURE, tile_images),
      sampler("s_heightCube", 2, height_cube, _HighCube()),
      sampler("s_farNormal", 3, normal_map, _FlatMap()),
      sampler("s_farNoise", 4, noise_map, _FlatMap()),
  };
  return material;
}
