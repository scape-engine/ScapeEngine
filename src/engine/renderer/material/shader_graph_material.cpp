#include "shader_graph_material.h"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/content/io/json.h"
#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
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
  std::vector<uint8_t> bytes;
  bgfx::ShaderHandle fragment = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle plain = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle instanced = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle skinned = BGFX_INVALID_HANDLE;
};

std::unordered_map<std::string, Programs>& _Cache() {
  static std::unordered_map<std::string, Programs> cache;
  return cache;
}

void _Destroy(Programs& p) {
  for (bgfx::ProgramHandle* program : {&p.plain, &p.instanced, &p.skinned})
    if (bgfx::isValid(*program))
      bgfx::destroy(*program);
  if (bgfx::isValid(p.fragment))
    bgfx::destroy(p.fragment);
  p = {};
}

const Programs& _Make(const std::string& file,
                      const std::vector<uint8_t>& bytes) {
  Programs& p = _Cache()[file];
  if (p.bytes == bytes && bgfx::isValid(p.fragment))
    return p;
  _Destroy(p);
  p.bytes = bytes;
  p.fragment = bgfx::createShader(
      bgfx::copy(bytes.data(), static_cast<uint32_t>(bytes.size())));
  if (!bgfx::isValid(p.fragment))
    return p;
  const auto program = [&](const char* vertex) {
    const bgfx::ShaderHandle vs = ShaderManager::LoadShader(vertex);
    return bgfx::isValid(vs) ? bgfx::createProgram(vs, p.fragment, false)
                             : bgfx::ProgramHandle BGFX_INVALID_HANDLE;
  };
  p.plain = program("vs_lit.bin");
  p.instanced = program("vs_lit_instanced.bin");
  p.skinned = program("vs_lit_skinned.bin");
  return p;
}

}  // namespace

std::optional<Material> ShaderGraphMaterial::Build(
    const Content::MaterialData& data) {
  namespace SG = PCG::ShaderGraph;
  const auto fail = [&](const std::string& why) -> std::optional<Material> {
    Logger::getInstance().Log(LogLevel::Warning, "[ShaderGraphMaterial] " +
                                                     data.shader_graph + ": " +
                                                     why);
    return std::nullopt;
  };
  const auto json = Content::ReadJsonFile(data.shader_graph);
  SG::Asset asset;
  PCG::ProgramGraph graph;
  if (!json || !SG::Read(*json, asset) ||
      !PCG::GraphSerializer::FromJson(asset.graph, graph))
    return fail("not a shader graph");
  // Its samplers and inputs, as its shader was made
  SG::Code code;
  std::string error;
  if (!SG::Generate(graph, code, error))
    return fail(error);
  std::string folder = GetShaderFolder(bgfx::getRendererType());
  if (folder == "dx12")
    folder = "dx11";
  const auto shader = asset.shaders.find(folder);
  if (shader == asset.shaders.end() || shader->second.empty())
    return fail("no " + folder + " shader (save it in the editor)");
  const Programs& programs = _Make(data.shader_graph, shader->second);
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
    std::filesystem::path file(s.file);
    if (file.is_relative())
      file = PCG::TextureGraph::Root() / file;
    const uint32_t flags =
        (s.repeat ? 0u : BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP) |
        (s.linear ? 0u : BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT);
    material.textures.push_back(MaterialTexture{
        graphics.CreateUniform(("s_graph" + std::to_string(k)).c_str(),
                               bgfx::UniformType::Sampler),
        static_cast<uint8_t>(k),
        registry.Acquire(file.string(),
                         s.srgb ? TextureType::ALBEDO : TextureType::IMAGE),
        graphics.GetWhiteTexture(), flags});
  }

  material.blend = data.blend;
  material.double_sided = data.double_sided;
  return material;
}
