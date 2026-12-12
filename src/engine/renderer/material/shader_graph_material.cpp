#include "shader_graph_material.h"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/content/io/json.h"
#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
#include "engine/math/noise/OpenSimplex2S.hpp"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/texture/shader_graph.h"
#include "engine/pcg/texture/texture_graph.h"
#include "engine/renderer/graphics_renderer.h"
#include "engine/renderer/shaders/shader_manager.h"
#include "engine/resources/shader_utils.h"

namespace {

// A file's programs, made again when its shader's bytes change; the
// fragment shader shared by the three, the vertex shaders ShaderManager's
struct Programs {
  std::vector<uint8_t> bytes, pre_pass_bytes, shadow_bytes;
  bgfx::ShaderHandle fragment = BGFX_INVALID_HANDLE;
  bgfx::ShaderHandle pre_pass_fragment = BGFX_INVALID_HANDLE;
  bgfx::ShaderHandle shadow_fragment = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle plain = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle instanced = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle skinned = BGFX_INVALID_HANDLE;
  // A masked material's cut-outs (invalid: none in the file)
  DepthPrograms pre_pass;
  DepthPrograms shadow;
};

std::unordered_map<std::string, Programs>& _Cache() {
  static std::unordered_map<std::string, Programs> cache;
  return cache;
}

void _Destroy(Programs& p) {
  for (bgfx::ProgramHandle* program :
       {&p.plain, &p.instanced, &p.skinned, &p.pre_pass.instanced,
        &p.pre_pass.plain, &p.pre_pass.skinned, &p.shadow.instanced,
        &p.shadow.plain, &p.shadow.skinned})
    if (bgfx::isValid(*program))
      bgfx::destroy(*program);
  for (bgfx::ShaderHandle* shader :
       {&p.fragment, &p.pre_pass_fragment, &p.shadow_fragment})
    if (bgfx::isValid(*shader))
      bgfx::destroy(*shader);
  p = {};
}

// `bytes` as a shader; invalid when empty
bgfx::ShaderHandle _Shader(const std::vector<uint8_t>& bytes) {
  return bytes.empty() ? bgfx::ShaderHandle BGFX_INVALID_HANDLE
                       : bgfx::createShader(bgfx::copy(
                             bytes.data(), static_cast<uint32_t>(bytes.size())));
}

bgfx::ProgramHandle _Program(const char* vertex, bgfx::ShaderHandle fragment) {
  const bgfx::ShaderHandle vs = ShaderManager::LoadShader(vertex);
  return bgfx::isValid(vs) && bgfx::isValid(fragment)
             ? bgfx::createProgram(vs, fragment, false)
             : bgfx::ProgramHandle BGFX_INVALID_HANDLE;
}

const Programs& _Make(const std::string& file,
                      const std::vector<uint8_t>& bytes,
                      const std::vector<uint8_t>& pre_pass,
                      const std::vector<uint8_t>& shadow) {
  Programs& p = _Cache()[file];
  if (p.bytes == bytes && p.pre_pass_bytes == pre_pass &&
      p.shadow_bytes == shadow && bgfx::isValid(p.fragment))
    return p;
  _Destroy(p);
  p.bytes = bytes;
  p.pre_pass_bytes = pre_pass;
  p.shadow_bytes = shadow;
  p.fragment = _Shader(bytes);
  p.plain = _Program("vs_lit.bin", p.fragment);
  p.instanced = _Program("vs_lit_instanced.bin", p.fragment);
  p.skinned = _Program("vs_lit_skinned.bin", p.fragment);
  p.pre_pass_fragment = _Shader(pre_pass);
  p.pre_pass = {
      _Program("vs_pre_pass_masked_instanced.bin", p.pre_pass_fragment),
      _Program("vs_pre_pass_masked.bin", p.pre_pass_fragment),
      _Program("vs_pre_pass_masked_skinned.bin", p.pre_pass_fragment)};
  p.shadow_fragment = _Shader(shadow);
  p.shadow = {_Program("vs_shadow_masked_instanced.bin", p.shadow_fragment),
              _Program("vs_shadow_masked.bin", p.shadow_fragment),
              _Program("vs_shadow_masked_skinned.bin", p.shadow_fragment)};
  return p;
}

// OpenSimplex2S's tables for a seed (Table2D), one texture per seed
// for every graph that reads it
bgfx::TextureHandle _SimplexTable(int seed) {
  static std::unordered_map<int, bgfx::TextureHandle> tables;
  bgfx::TextureHandle& table = tables[seed];
  if (!bgfx::isValid(table)) {
    std::vector<float> rgba(2048 * 4);
    OpenSimplex2S(seed).Table2D(rgba.data());
    table = bgfx::createTexture2D(
        2048, 1, false, 1, bgfx::TextureFormat::RGBA32F,
        BGFX_SAMPLER_POINT | BGFX_SAMPLER_UVW_CLAMP,
        bgfx::copy(rgba.data(), static_cast<uint32_t>(rgba.size() * 4)));
  }
  return table;
}

}  // namespace

std::string ShaderGraphMaterial::Folder() {
  const std::string folder = GetShaderFolder(bgfx::getRendererType());
  return folder == "dx12" ? "dx11" : folder;
}

std::optional<Material> ShaderGraphMaterial::Build(
    const Content::MaterialData& data) {
  namespace SG = PCG::ShaderGraph;
  const auto json = Content::ReadJsonFile(data.shader_graph);
  SG::Asset asset;
  PCG::ProgramGraph graph;
  // Its samplers and inputs, as its shader was made
  SG::Code code;
  std::string error = "not a shader graph";
  if (!json || !SG::Read(*json, asset) ||
      !PCG::GraphSerializer::FromJson(asset.graph, graph) ||
      !SG::Generate(graph, code, error)) {
    Logger::getInstance().Log(LogLevel::Warning, "[ShaderGraphMaterial] " +
                                                     data.shader_graph + ": " +
                                                     error);
    return std::nullopt;
  }
  return Build(data, code, asset.shaders, data.shader_graph);
}

std::optional<Material> ShaderGraphMaterial::Build(
    const Content::MaterialData& data, const PCG::ShaderGraph::Code& code,
    const std::map<std::string, std::vector<uint8_t>>& shaders,
    const std::string& key) {
  namespace SG = PCG::ShaderGraph;
  const auto fail = [&](const std::string& why) -> std::optional<Material> {
    Logger::getInstance().Log(LogLevel::Warning, "[ShaderGraphMaterial] " +
                                                     data.shader_graph + ": " +
                                                     why);
    return std::nullopt;
  };
  const std::string folder = Folder();
  const auto shader = shaders.find(folder);
  if (shader == shaders.end() || shader->second.empty())
    return fail("no " + folder + " shader (save it in the editor)");
  const auto stage = [&](const char* suffix) {
    const auto it = shaders.find(folder + suffix);
    return it != shaders.end() ? it->second : std::vector<uint8_t>();
  };
  const Programs& programs =
      _Make(key, shader->second, stage(".pre_pass"), stage(".shadow"));
  if (!bgfx::isValid(programs.plain))
    return fail("its shader doesn't load");

  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());
  Material material;
  material.name = data.name;
  material.program = programs.plain;
  material.instanced_program = programs.instanced;
  material.skinned_program = programs.skinned;
  const auto param = [&](const std::string& name, const glm::vec4& value) {
    return MaterialParam{
        graphics.CreateUniform(name.c_str(), bgfx::UniformType::Vec4), value};
  };
  material.params = {
      // z: the mask's alpha cutoff (0: none), w: 1 when unlit
      param("u_materialParams",
            glm::vec4(0.0f, 0.0f,
                      data.blend == Content::MaterialBlend::Mask
                          ? data.alpha_cutoff
                          : 0.0f,
                      data.unlit ? 1.0f : 0.0f)),
      // w: 1 when double-sided (normals turn to the viewer)
      param("u_emissive",
            glm::vec4(0.0f, 0.0f, 0.0f, data.double_sided ? 1.0f : 0.0f)),
  };
  for (size_t k = 0; k < code.inputs.size(); ++k) {
    glm::vec4 value = code.inputs[k].value;
    if (const auto it = data.graph_inputs.find(code.inputs[k].name);
        it != data.graph_inputs.end())
      value = it->second;
    material.params.push_back(param("u_graphInput" + std::to_string(k), value));
  }

  auto& registry = TextureRegistry::Instance();
  for (size_t k = 0; k < code.samplers.size(); ++k) {
    const SG::Sampler& s = code.samplers[k];
    const bgfx::UniformHandle uniform = graphics.CreateUniform(
        ("s_graph" + std::to_string(k)).c_str(), bgfx::UniformType::Sampler);
    if (s.table) {
      material.textures.push_back(MaterialTexture{
          uniform, static_cast<uint8_t>(k), INVALID_TEXTURE,
          _SimplexTable(s.seed),
          BGFX_SAMPLER_POINT | BGFX_SAMPLER_UVW_CLAMP});
      continue;
    }
    std::filesystem::path file(s.file);
    if (file.is_relative())
      file = PCG::TextureGraph::Root() / file;
    const uint32_t flags =
        (s.repeat ? 0u : BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP) |
        (s.linear ? 0u : BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT);
    material.textures.push_back(MaterialTexture{
        uniform, static_cast<uint8_t>(k),
        registry.Acquire(file.string(),
                         s.srgb ? TextureType::ALBEDO : TextureType::IMAGE),
        graphics.GetWhiteTexture(), flags});
  }

  material.blend = data.blend;
  material.double_sided = data.double_sided;
  // Masked: the depth passes cut it out by the graph's alpha
  if (data.blend == Content::MaterialBlend::Mask) {
    material.pre_pass_programs = programs.pre_pass;
    material.shadow_programs = programs.shadow;
  }
  return material;
}
