#ifndef SHADER_GRAPH_COMPILER_H
#define SHADER_GRAPH_COMPILER_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// Shader graphs' shaders made in the editor, with the shaderc and headers
// copied beside it at build (tools/shaderc, src/editor/xmake.lua), for
// every backend the engine reads (PCG::ShaderGraph::kBackends; Direct3D
// only on Windows, where its compiler is)
namespace ShaderGraphCompiler {

// `fragment` (PCG::ShaderGraph::Code's) compiled, by shader folder; false
// and `error` (shaderc's words) when it can't be. Blocks for a second or
// so: run it off the frame
bool Compile(const std::string& fragment,
             std::map<std::string, std::vector<uint8_t>>& shaders,
             std::string& error);

}  // namespace ShaderGraphCompiler

#endif  // SHADER_GRAPH_COMPILER_H
