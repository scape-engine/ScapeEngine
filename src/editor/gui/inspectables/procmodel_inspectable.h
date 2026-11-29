#ifndef PROCMODEL_INSPECTABLE_H
#define PROCMODEL_INSPECTABLE_H

#include <string>
#include <utility>
#include <vector>

#include "editor/gui/procmodel_preview.h"
#include "inspectable_base.h"

// A procedural model's descriptor with only its preview, for showing one
// in the Asset Viewer (EditorEvents::view_asset)
class ProcModelInspectable : public InspectableBase {
public:
  // `descriptor`: project relative
  explicit ProcModelInspectable(std::string descriptor)
      : preview_(std::move(descriptor)) {}

  ProcModelPreview& Preview() { return preview_; }

  void RenderStaticContent(ImDrawList& draw_list) override {}
  void RenderDynamicContent(ImDrawList& draw_list) override {}
  std::vector<PreviewMesh> PreviewMeshes() override {
    return preview_.Meshes();
  }
  void RenderPreviewButtons(AssetPreview& preview) override {
    preview_.RenderButtons(preview);
  }
  void RenderPreviewOverlay(AssetPreview& preview) override {
    preview_.RenderOverlay(preview);
  }
  void RenderPreviewRows(AssetPreview& preview) override {
    preview_.RenderRows();
  }

private:
  ProcModelPreview preview_;
};

#endif  // PROCMODEL_INSPECTABLE_H
