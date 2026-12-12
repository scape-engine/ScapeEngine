#ifndef MATERIAL_LIBRARY_H
#define MATERIAL_LIBRARY_H

#include <filesystem>
#include <string>
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "engine/core/types/material_data.h"
#include "engine/renderer/material/material_registry.h"

// Material assets: .material files, a standard (PBR) material as JSON with
// its textures project-relative, as Unreal's and Godot's material assets
namespace MaterialFile {

// The file's JSON for `data`; texture paths made relative to `root`
nlohmann::json Write(const Content::MaterialData& data,
                     const std::filesystem::path& root);
// `data` from the file's JSON, texture paths made absolute under `root`;
// false when it isn't a material's
bool Read(const nlohmann::json& in, const std::filesystem::path& root,
          Content::MaterialData& data);

}  // namespace MaterialFile

// The material assets drawn, each read once and shared by whatever draws it
class MaterialLibrary {
public:
  static MaterialLibrary& Instance();

  // The asset at `path` (project-relative) under `root`, read on first use;
  // INVALID_MATERIAL (the default material) when it can't be read
  MaterialHandle Get(const std::filesystem::path& root,
                     const std::string& path);

  // Reads it again, if anything uses it: everything drawing it shows the
  // change, under the same handle
  // TODO: a texture file changed on disk keeps its old image (the texture
  // registry uploads a file once)
  void Reload(const std::filesystem::path& root, const std::string& path);

  // Every asset read so far, again (a shader graph or texture they use
  // was saved)
  void ReloadAll(const std::filesystem::path& root);

  // Forgets every asset (their handles go with the registry's)
  void Clear() { handles_.clear(); }

  // The asset at `path` under `root` read from its file, not registered (a
  // material made from others reads them); false (logged) when it can't be
  static bool Read(const std::filesystem::path& root, const std::string& path,
                   Content::MaterialData& data);

  // Goes up with every reload: whatever is made from assets remakes itself
  uint32_t Version() const { return version_; }

private:
  MaterialLibrary() = default;

  std::unordered_map<std::string, MaterialHandle> handles_;
  uint32_t version_ = 0;
};

#endif  // MATERIAL_LIBRARY_H
