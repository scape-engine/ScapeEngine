#include "material_library.h"

#include <array>
#include <vector>

#include "engine/content/io/json.h"
#include "engine/core/logger.h"
#include "engine/renderer/material/standard_material.h"

namespace MaterialFile {
namespace {

using Content::MaterialBlend;
using Content::MaterialData;

constexpr std::array<const char*, 5> kBlends = {"Opaque", "Mask", "Blend",
                                                 "Additive", "AlphaAdditive"};

// The material's texture slots, by their key in the file
std::array<std::pair<const char*, std::string MaterialData::*>, 5> _Maps() {
  return {{{"albedo_map", &MaterialData::albedo_map},
           {"normal_map", &MaterialData::normal_map},
           {"metallic_roughness_map", &MaterialData::metallic_roughness_map},
           {"ao_map", &MaterialData::ao_map},
           {"emissive_map", &MaterialData::emissive_map}}};
}

}  // namespace

nlohmann::json Write(const MaterialData& data,
                     const std::filesystem::path& root) {
  nlohmann::json out = {
      {"base_color",
       {data.base_color.r, data.base_color.g, data.base_color.b,
        data.base_color.a}},
      {"metallic", data.metallic},
      {"roughness", data.roughness},
      {"emissive", {data.emissive.r, data.emissive.g, data.emissive.b}},
      {"emissive_strength", data.emissive_strength},
      {"blend", kBlends[static_cast<size_t>(data.blend)]},
      {"alpha_cutoff", data.alpha_cutoff},
      {"unlit", data.unlit},
      {"double_sided", data.double_sided}};
  if (!data.shader_graph.empty()) {
    out["shader_graph"] = std::filesystem::path(data.shader_graph)
                              .lexically_relative(root)
                              .generic_string();
    nlohmann::json inputs = nlohmann::json::object();
    for (const auto& [name, v] : data.graph_inputs)
      inputs[name] = {v.r, v.g, v.b, v.a};
    out["graph_inputs"] = inputs;
  }
  for (const auto& [key, member] : _Maps()) {
    const std::string& path = data.*member;
    out[key] = path.empty() ? std::string()
                            : std::filesystem::path(path)
                                  .lexically_relative(root)
                                  .generic_string();
  }
  return out;
}

bool Read(const nlohmann::json& in, const std::filesystem::path& root,
          MaterialData& data) {
  if (!in.is_object())
    return false;
  try {
    data.is_pbr = true;
    if (auto it = in.find("base_color"); it != in.end() && it->size() == 4)
      data.base_color = {(*it)[0], (*it)[1], (*it)[2], (*it)[3]};
    data.metallic = in.value("metallic", data.metallic);
    data.roughness = in.value("roughness", data.roughness);
    if (auto it = in.find("emissive"); it != in.end() && it->size() == 3)
      data.emissive = {(*it)[0], (*it)[1], (*it)[2]};
    data.emissive_strength =
        in.value("emissive_strength", data.emissive_strength);
    const std::string blend = in.value("blend", std::string("Opaque"));
    for (size_t i = 0; i < kBlends.size(); ++i)
      if (blend == kBlends[i])
        data.blend = static_cast<MaterialBlend>(i);
    data.alpha_cutoff = in.value("alpha_cutoff", data.alpha_cutoff);
    data.unlit = in.value("unlit", data.unlit);
    data.double_sided = in.value("double_sided", data.double_sided);
    for (const auto& [key, member] : _Maps()) {
      const std::string path = in.value(key, std::string());
      data.*member = path.empty() ? std::string() : (root / path).string();
    }
    const std::string graph = in.value("shader_graph", std::string());
    data.shader_graph = graph.empty() ? std::string() : (root / graph).string();
    if (auto it = in.find("graph_inputs"); it != in.end() && it->is_object())
      for (const auto& [name, v] : it->items())
        if (v.is_array() && v.size() == 4)
          data.graph_inputs[name] = {v[0], v[1], v[2], v[3]};
  } catch (const nlohmann::json::exception&) {
    return false;
  }
  return true;
}

}  // namespace MaterialFile

bool MaterialLibrary::Read(const std::filesystem::path& root,
                           const std::string& path,
                           Content::MaterialData& data) {
  data.name = std::filesystem::path(path).stem().string();
  const auto json = Content::ReadJsonFile((root / path).string());
  if (json && MaterialFile::Read(*json, root, data))
    return true;
  Logger::getInstance().Log(LogLevel::Warning,
                            "[MaterialLibrary] Can't read " + path);
  return false;
}

MaterialLibrary& MaterialLibrary::Instance() {
  static MaterialLibrary library;
  return library;
}

MaterialHandle MaterialLibrary::Get(const std::filesystem::path& root,
                                    const std::string& path) {
  if (path.empty())
    return INVALID_MATERIAL;
  if (const auto it = handles_.find(path); it != handles_.end())
    return it->second;
  Content::MaterialData data;
  const MaterialHandle handle =
      Read(root, path, data) ? MaterialRegistry::Instance().Register(data)
                              : INVALID_MATERIAL;
  handles_[path] = handle;
  return handle;
}

void MaterialLibrary::ReloadAll(const std::filesystem::path& root) {
  std::vector<std::string> paths;
  for (const auto& [path, handle] : handles_)
    paths.push_back(path);
  for (const std::string& path : paths)
    Reload(root, path);
}

void MaterialLibrary::Reload(const std::filesystem::path& root,
                             const std::string& path) {
  ++version_;
  const auto it = handles_.find(path);
  if (it == handles_.end())
    return;
  Content::MaterialData data;
  if (!Read(root, path, data))
    return;
  if (it->second == INVALID_MATERIAL)
    it->second = MaterialRegistry::Instance().Register(data);
  else
    MaterialRegistry::Instance().Replace(it->second,
                                         StandardMaterial::Build(data));
}
