#ifndef PCG_SHADER_GRAPH_H
#define PCG_SHADER_GRAPH_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "engine/pcg/graph/program_graph.h"

// Surfaces made from graphs, as Blender's and Unreal's material graphs: a
// texture graph (TextureGraph) ending in a Material Output, written out as
// a fragment shader for the lit model (materials/fs_lit.sc's), its X and Y
// the mesh's UV. It runs per pixel on the GPU, so only nodes that are
// plain maths, colours, patterns and images can be in it; noise, filters
// and Layered Texture are baked into a .texture first and read by Image
// Texture. Value Input and Colour Input nodes become uniforms, so each
// material gives its own values without compiling again
namespace PCG::ShaderGraph {

// The material's texture stages (Material, below MATERIAL_STAGE_COUNT)
inline constexpr int kMaxSamplers = 5;

// An image the shader reads at stage k (s_graph<k>), bound with the wrap
// and filter given; sRGB: bound as a colour slot (TextureType::ALBEDO), so
// an 8-bit image is decoded as it is read, as Image Texture does
struct Sampler {
  std::string file;  // as the node has it (project-relative)
  bool repeat = true;
  bool linear = true;  // filtered, else the nearest texel
  bool srgb = true;
  // No file: OpenSimplex2S's table for `seed` (Table2D), made by the material
  bool table = false;
  int seed = 0;
};

// An exposed input: uniform u_graphInput<k>, its value in x (Value Input)
// or all four (Colour Input), by name
struct Input {
  std::string name;
  bool colour = false;
  glm::vec4 value{0.0f};
};

struct Code {
  std::string fragment;  // the .sc source, beside fs_lit.sc's includes
  // A masked material's depth passes, cut out by its alpha (with
  // vs_pre_pass_masked_instanced and vs_shadow_masked_instanced)
  std::string pre_pass;
  std::string shadow;
  std::vector<Sampler> samplers;
  std::vector<Input> inputs;  // in uniform order
};

// The shader for `graph`'s Material Output; false and `error` (naming the
// node) when it has none or a node can't run in a shader
bool Generate(const ProgramGraph& graph, Code& out, std::string& error);

// The builds a shader is made in: the shader folder each backend reads
// (GetShaderFolder; Direct3D 12 reads Direct3D 11's) and shaderc's
// platform and profile for it, as the engine's own shaders (xmake.lua)
struct Backend {
  const char* folder;
  const char* platform;
  const char* profile;
};
inline constexpr Backend kBackends[] = {{"dx11", "windows", "s_5_0"},
                                        {"glsl", "linux", "440"},
                                        {"spirv", "linux", "spirv"},
                                        {"metal", "osx", "metal"}};

// The shaders a graph makes: their key's suffix after the folder, their
// varyings file (beside fs_lit.sc's) and their source
struct Stage {
  const char* suffix;
  const char* varying;
  std::string Code::* source;
};
inline const Stage kStages[] = {
    {"", "varying_materials.def.sc", &Code::fragment},
    {".pre_pass", "varying_pre_pass.def.sc", &Code::pre_pass},
    {".shadow", "varying_shadow.def.sc", &Code::shadow}};

// A .shadergraph file: {"version": 1, "graph": the graph (GraphSerializer's
// JSON), "shaders": {folder + stage suffix: shaderc's output, base64}}. The shaders are
// made on save in the editor, which has shaderc; whatever draws it only
// reads them
struct Asset {
  nlohmann::json graph;
  // By folder and stage ("dx11", "dx11.pre_pass", ...)
  std::map<std::string, std::vector<uint8_t>> shaders;
};
nlohmann::json Write(const Asset& asset);
// False when it isn't a shader graph's
bool Read(const nlohmann::json& in, Asset& asset);

}  // namespace PCG::ShaderGraph

#endif  // PCG_SHADER_GRAPH_H
