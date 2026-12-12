#ifndef MESH_LOADER_H
#define MESH_LOADER_H

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "engine/core/types/geometry_data.h"
#include "engine/content/scene_data.h"

namespace Content {

class MeshLoader {
public:
  // Load from file (dispatch based on extension). Given `skeletal`, an
  // animated model fills it and its meshes come skinned to it, in model space
  static std::vector<Geometry::MeshData> Load(const std::string& path,
                                              SkeletalData* skeletal = nullptr);

  static bool IsSupported(const std::string& path);

  // Load hierarchical scene files
  static SceneData LoadScene(const std::string& path);

  // Makes the meshes of files with `extension` (".lsystem") in place of
  // importing them: files that describe a model rather than hold one (the
  // PCG's L-systems). As a scene: one node holding them all, no materials.
  // Set at start up, before any load
  using Maker =
      std::function<std::vector<Geometry::MeshData>(const std::filesystem::path&)>;
  static void SetMaker(const std::string& extension, Maker maker);
  // Whether `path`'s extension has a maker
  static bool HasMaker(const std::string& path);

};

}  // namespace Content

#endif  // MESH_LOADER_H
