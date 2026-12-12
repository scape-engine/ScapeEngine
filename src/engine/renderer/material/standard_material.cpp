#include "standard_material.h"

#include <optional>
#include <string>
#include <utility>

#include "engine/context/engine_context.h"
#include "engine/renderer/graphics_renderer.h"
#include "engine/renderer/material/shader_graph_material.h"
#include "engine/renderer/shaders/shader_manager.h"

Material StandardMaterial::Build(const Content::MaterialData& data) {
  // A shader graph's, else (it can't be made) the standard one's
  if (!data.shader_graph.empty())
    if (std::optional<Material> made = ShaderGraphMaterial::Build(data))
      return std::move(*made);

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
  };

  // Stages must match the samplers of fs_lit.sc. The texture type picks the
  // color space: color textures are sRGB, data textures linear
  const auto texture = [&](const char* sampler, uint8_t stage,
                           const std::string& key, TextureType type,
                           bgfx::TextureHandle fallback) {
    return MaterialTexture{
        graphics.CreateUniform(sampler, bgfx::UniformType::Sampler), stage,
        registry.Acquire(key, type), fallback};
  };
  const bgfx::TextureHandle white = graphics.GetWhiteTexture();
  material.textures = {
      texture("s_albedo", 0, data.albedo_map, TextureType::ALBEDO, white),
      texture("s_normalMap", 1, data.normal_map, TextureType::NORMAL,
              graphics.GetFlatNormalTexture()),
      texture("s_metallicRoughnessMap", 2, data.metallic_roughness_map,
              TextureType::ROUGHNESS, white),
      texture("s_occlusionMap", 3, data.ao_map, TextureType::OCCLUSION, white),
      texture("s_emissiveMap", 4, data.emissive_map, TextureType::EMISSIVE,
              white),
  };

  material.blend = data.blend;
  material.double_sided = data.double_sided;
  // Masked: the depth passes cut it out alike
  if (data.blend == Content::MaterialBlend::Mask) {
    const auto depth = [](const char* folder, const std::string& vertex,
                          const char* fragment) {
      ShaderManager& shaders = EngineContext::Shader();
      return DepthPrograms{
          shaders.LoadProgram(folder, vertex + "_instanced.bin", fragment),
          shaders.LoadProgram(folder, vertex + ".bin", fragment),
          shaders.LoadProgram(folder, vertex + "_skinned.bin", fragment)};
    };
    material.pre_pass_programs =
        depth("pre_pass", "vs_pre_pass_masked", "fs_pre_pass_masked.bin");
    material.shadow_programs =
        depth("shadow", "vs_shadow_masked", "fs_shadow_masked.bin");
  }

  // TODO: normal scale, occlusion strength, KHR_texture_transform, UV sets
  return material;
}
