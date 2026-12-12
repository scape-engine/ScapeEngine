#ifndef SHADER_GRAPH_MATERIAL_H
#define SHADER_GRAPH_MATERIAL_H

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "engine/core/types/material_data.h"
#include "engine/pcg/texture/shader_graph.h"
#include "engine/renderer/material/material.h"

// A material shaded by a shader graph (PCG::ShaderGraph, a .shadergraph
// file): its fragment shader, made in the editor, with vs_lit's vertex
// shaders; its images at stages 0 up, its inputs as uniforms, the values
// `data.graph_inputs` gives by name over the graph's own. The rest is the
// material's: blend, alpha cutoff, unlit, double-sided. A file saved again
// makes its programs again (MaterialLibrary::ReloadAll)
class ShaderGraphMaterial {
public:
  // None (logged) when the file can't be read or has no shader for this
  // backend
  static std::optional<Material> Build(const Content::MaterialData& data);

  // The same from a graph's code and its shaders keyed as the file keeps
  // them (e.g. made for an editor preview, not saved); `key` names its
  // programs (the file's path for a file)
  static std::optional<Material> Build(
      const Content::MaterialData& data, const PCG::ShaderGraph::Code& code,
      const std::map<std::string, std::vector<uint8_t>>& shaders,
      const std::string& key);

  // The folder of the shaders this renderer reads (the file's keys)
  static std::string Folder();
};

#endif  // SHADER_GRAPH_MATERIAL_H
