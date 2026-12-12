#include "shader_graph_compiler.h"

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string_view>

#include "engine/pcg/texture/shader_graph.h"
#include "platform/paths.h"

namespace ShaderGraphCompiler {
namespace {

namespace fs = std::filesystem;

std::string _Quote(const fs::path& path) {
  return "\"" + path.string() + "\"";
}

std::string _Read(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

bool Compile(const PCG::ShaderGraph::Code& code,
             std::map<std::string, std::vector<uint8_t>>& shaders,
             std::string& error, std::string_view only) {
  shaders.clear();
  const fs::path tools = fs::path(Platform::GetExecutableDir()) / "tools" /
                         "shaderc";
#ifdef _WIN32
  const fs::path shaderc = tools / "shaderc.exe";
#else
  const fs::path shaderc = tools / "shaderc";
#endif
  if (!fs::exists(shaderc)) {
    error = "No shaderc beside the editor (" + shaderc.string() +
            "); build the editor again";
    return false;
  }
  const fs::path include = tools / "include";

  // A folder per job: saves may overlap
  static std::atomic<int> jobs{0};
  std::error_code ec;
  const fs::path folder = fs::temp_directory_path(ec) / "scape_shader_graph" /
                          std::to_string(++jobs);
  fs::create_directories(folder, ec);
  bool made = true;
  for (const PCG::ShaderGraph::Stage& stage : PCG::ShaderGraph::kStages)
  for (const PCG::ShaderGraph::Backend& backend : PCG::ShaderGraph::kBackends) {
#ifndef _WIN32
    if (std::string_view(backend.platform) == "windows")
      continue;
#endif
    if (!made)
      break;
    if (!only.empty() &&
        (backend.folder != only || *stage.suffix != '\0'))
      continue;
    const fs::path source = folder / ("fs_graph" + std::string(stage.suffix) +
                                      ".sc");
    if (!fs::exists(source))
      std::ofstream(source, std::ios::binary) << code.*stage.source;
    const std::string key = std::string(backend.folder) + stage.suffix;
    const fs::path out = folder / (key + ".bin");
    const fs::path log = folder / (key + ".log");
    fs::remove(out, ec);
    std::string command =
        _Quote(shaderc) + " --platform " + backend.platform +
        " --type fragment --profile " + backend.profile + " -i " +
        _Quote(include / "bgfx_utils" / "common") + " -i " +
        _Quote(include / "bgfx_utils" / "src") + " -i " +
        _Quote(include / "shaders" / "materials") + " -f " + _Quote(source) +
        " -o " + _Quote(out) + " --varyingdef " +
        _Quote(include / "shaders" / stage.varying) + " > " +
        _Quote(log) + " 2>&1";
#ifdef _WIN32
    // cmd drops the outer quotes of a command that starts with one
    command = "\"" + command + "\"";
#endif
    const int result = std::system(command.c_str());
    const std::string bytes = _Read(out);
    if (result != 0 || bytes.empty()) {
      // Its last words: shaderc ends with the error
      std::string words = _Read(log);
      if (words.size() > 1500)
        words = "..." + words.substr(words.size() - 1500);
      error = key + ": " + words;
      made = false;
      break;
    }
    shaders[key] = std::vector<uint8_t>(bytes.begin(), bytes.end());
  }
  fs::remove_all(folder, ec);
  if (!made)
    shaders.clear();
  return made;
}

}  // namespace ShaderGraphCompiler
