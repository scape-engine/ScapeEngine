#ifndef MESH_LIST_INSPECTABLE_H
#define MESH_LIST_INSPECTABLE_H

#include <vector>

#include "editor/pipelines/preview_pipeline.h"
#include "inspectable_base.h"

// Meshes a panel lays out for an AssetPreview (a grown plant, a grown
// build), each where the panel puts it; the panel owns the meshes
class MeshListInspectable : public InspectableBase {
public:
  void RenderStaticContent(ImDrawList&) override {}
  void RenderDynamicContent(ImDrawList&) override {}
  std::vector<PreviewMesh> PreviewMeshes() override { return meshes; }

  std::vector<PreviewMesh> meshes;
};

#endif  // MESH_LIST_INSPECTABLE_H
