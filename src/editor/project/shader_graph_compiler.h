#ifndef SHADER_GRAPH_COMPILER_H
#define SHADER_GRAPH_COMPILER_H

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "engine/pcg/texture/shader_graph.h"

// Shader graphs' shaders made in the editor, with the shaderc and headers
// copied beside it at build (tools/shaderc, src/editor/xmake.lua), for
// every backend the engine reads (PCG::ShaderGraph::kBackends; Direct3D
// only on Windows, where its compiler is)
namespace ShaderGraphCompiler {

// `code`'s shaders compiled, keyed by folder and stage (the .shadergraph
// asset's keys); false and `error` (shaderc's words) when one can't be.
// `only`: that folder's surface shader alone (a preview's). Blocks for a
// few seconds (one shader: about one): run it off the frame
bool Compile(const PCG::ShaderGraph::Code& code,
             std::map<std::string, std::vector<uint8_t>>& shaders,
             std::string& error, std::string_view only = {});

}  // namespace ShaderGraphCompiler

#endif  // SHADER_GRAPH_COMPILER_H
