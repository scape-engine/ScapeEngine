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

bool Compile(const std::string& fragment,
             std::map<std::string, std::vector<uint8_t>>& shaders,
             std::string& error) {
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
  const fs::path source = folder / "fs_graph.sc";
  std::ofstream(source, std::ios::binary) << fragment;

  bool made = true;
  for (const PCG::ShaderGraph::Backend& backend : PCG::ShaderGraph::kBackends) {
#ifndef _WIN32
    if (std::string_view(backend.platform) == "windows")
      continue;
#endif
    const fs::path out = folder / (std::string(backend.folder) + ".bin");
    const fs::path log = folder / (std::string(backend.folder) + ".log");
    fs::remove(out, ec);
    std::string command =
        _Quote(shaderc) + " --platform " + backend.platform +
        " --type fragment --profile " + backend.profile + " -i " +
        _Quote(include / "bgfx_utils" / "common") + " -i " +
        _Quote(include / "bgfx_utils" / "src") + " -i " +
        _Quote(include / "shaders" / "materials") + " -f " + _Quote(source) +
        " -o " + _Quote(out) + " --varyingdef " +
        _Quote(include / "shaders" / "varying_materials.def.sc") + " > " +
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
      error = std::string(backend.folder) + ": " + words;
      made = false;
      break;
    }
    shaders[backend.folder] = std::vector<uint8_t>(bytes.begin(), bytes.end());
  }
  fs::remove_all(folder, ec);
  if (!made)
    shaders.clear();
  return made;
}

}  // namespace ShaderGraphCompiler
