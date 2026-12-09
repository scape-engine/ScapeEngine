#include "standard_material.h"

#include "engine/context/engine_context.h"
#include "engine/renderer/graphics_renderer.h"

Material StandardMaterial::Build(const Content::MaterialData& data) {
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());
  auto& registry = TextureRegistry::Instance();

  Material material;
  material.name = data.name;
  material.program = EngineContext::Shader().LoadProgram(
      "materials", "vs_lit.bin", "fs_lit.bin");
  material.instanced_program = EngineContext::Shader().LoadProgram(
      "materials", "vs_lit_instanced.bin", "fs_lit.bin");
  material.skinned_program = EngineContext::Shader().LoadProgram(
      "materials", "vs_lit_skinned.bin", "fs_lit.bin");

  // Factors, multiplied with the textures in the shader (fs_lit.sc)
  const auto param = [&](const char* name, const glm::vec4& value) {
    return MaterialParam{graphics.CreateUniform(name, bgfx::UniformType::Vec4),
                         value};
  };
  material.params = {
      param("u_meshColor", data.base_color),
      // z: the mask's alpha cutoff (0: none), w: 1 when unlit
      param("u_materialParams",
            glm::vec4(data.metallic, data.roughness,
                      data.blend == Content::MaterialBlend::Mask
                          ? data.alpha_cutoff
                          : 0.0f,
                      data.unlit ? 1.0f : 0.0f)),
      // w: 1 when double-sided (normals turn to the viewer)
      param("u_emissive", glm::vec4(data.emissive * data.emissive_strength,
                                    data.double_sided ? 1.0f : 0.0f)),
      param("u_udimFlags0",
            glm::vec4(!data.albedo_udim_tiles.empty() ? 1.0f : 0.0f,
                      !data.normal_udim_tiles.empty() ? 1.0f : 0.0f,
                      !data.metallic_roughness_udim_tiles.empty() ? 1.0f
                                                                  : 0.0f,
                      !data.ao_udim_tiles.empty() ? 1.0f : 0.0f)),
      param("u_udimFlags1",
            glm::vec4(!data.emissive_udim_tiles.empty() ? 1.0f : 0.0f, 0.0f,
                      0.0f, 0.0f)),
  };

  // Stages must match the samplers of fs_lit.sc. The texture type picks the
  // color space: color textures are sRGB, data textures linear
  const auto texture = [&](const char* sampler, uint8_t stage,
                           const std::string& key,
                           const std::vector<std::string>& udim_tiles,
                           TextureType type) {
    return MaterialTexture{
        graphics.CreateUniform(sampler, bgfx::UniformType::Sampler), stage,
        udim_tiles.empty() ? registry.Acquire(key, type)
                           : registry.AcquireArray(udim_tiles, type),
        registry.FallbackArray(type)};
  };
  material.textures = {
      texture("s_albedo", 0, data.albedo_map, data.albedo_udim_tiles,
              TextureType::ALBEDO),
      texture("s_normalMap", 1, data.normal_map, data.normal_udim_tiles,
              TextureType::NORMAL),
      texture("s_metallicRoughnessMap", 2, data.metallic_roughness_map,
              data.metallic_roughness_udim_tiles, TextureType::ROUGHNESS),
      texture("s_occlusionMap", 3, data.ao_map, data.ao_udim_tiles,
              TextureType::OCCLUSION),
      texture("s_emissiveMap", 4, data.emissive_map, data.emissive_udim_tiles,
              TextureType::EMISSIVE),
  };

  material.blend = data.blend;
  material.double_sided = data.double_sided;

  // TODO: normal scale, occlusion strength, KHR_texture_transform, UV sets
  return material;
}
