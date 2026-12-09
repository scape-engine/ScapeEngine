#ifndef UV_EDITOR_WINDOW_H
#define UV_EDITOR_WINDOW_H

#include <string>
#include <unordered_set>
#include <vector>

#include "window_base.h"

class Mesh;

struct UVEditorBounds {
  double min_u;
  double max_u;
  double min_v;
  double max_v;
};

class UVEditorWindow : public WindowBase {
public:
  void Render() override;

private:
  struct MeshEntry {
    const Mesh* mesh;
    std::string label;
  };

  void CollectMeshes(Entity entity, std::vector<MeshEntry>& meshes,
                     std::unordered_set<Entity>& visited) const;
  void RenderMeshes(const std::vector<MeshEntry>& meshes);
  void DrawCanvas(const Mesh& mesh);

  uint32_t selected_mesh_ = 0;
  const Mesh* active_mesh_ = nullptr;
  UVEditorBounds bounds_{};
  bool bounds_valid_ = false;
};

#endif  // UV_EDITOR_WINDOW_H
