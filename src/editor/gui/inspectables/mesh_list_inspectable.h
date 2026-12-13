#ifndef MESH_LIST_INSPECTABLE_H
#define MESH_LIST_INSPECTABLE_H

#include <vector>

#include <glm/glm.hpp>

#include "editor/gui/asset_preview.h"
#include "editor/pipelines/preview_pipeline.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "inspectable_base.h"

// Meshes a panel lays out for an AssetPreview (a grown plant, a grown
// build), each where the panel puts it, and lines drawn over them
// (locators, boxes) with a button to hide them; the panel owns the meshes
class MeshListInspectable : public InspectableBase {
public:
  struct Line {
    glm::vec3 a{0.0f};
    glm::vec3 b{0.0f};
    ImU32 color = IM_COL32_WHITE;
  };

  void RenderStaticContent(ImDrawList&) override {}
  void RenderDynamicContent(ImDrawList&) override {}
  std::vector<PreviewMesh> PreviewMeshes() override { return meshes; }

  void RenderPreviewButtons(AssetPreview& preview) override {
    if (!lines.empty() &&
        preview.Button(ICON_FA_LOCATION_CROSSHAIRS, show_lines, lines_tooltip))
      show_lines = !show_lines;
  }
  void RenderPreviewOverlay(AssetPreview& preview) override {
    if (show_lines)
      for (const Line& line : lines)
        preview.Line(line.a, line.b, line.color, 1.5f);
  }

  // A frame's axes, `length` long: x red, y green, z blue
  void AddAxes(const glm::mat4& frame, float length) {
    const glm::vec3 at(frame[3]);
    const ImU32 colors[3] = {IM_COL32(230, 70, 70, 255),
                             IM_COL32(90, 210, 90, 255),
                             IM_COL32(80, 130, 240, 255)};
    for (int i = 0; i < 3; ++i) {
      const glm::vec3 axis(frame[i]);
      if (glm::length(axis) > 0.0f)
        lines.push_back({at, at + glm::normalize(axis) * length, colors[i]});
    }
  }
  // A box's 12 edges, min and max in the space `frame` places
  void AddBox(const glm::vec3& lo, const glm::vec3& hi, const glm::mat4& frame,
              ImU32 color) {
    const auto corner = [&](int k) {
      return glm::vec3(frame * glm::vec4(k & 1 ? hi.x : lo.x,
                                         k & 2 ? hi.y : lo.y,
                                         k & 4 ? hi.z : lo.z, 1.0f));
    };
    for (int k = 0; k < 8; ++k)
      for (int bit = 1; bit < 8; bit <<= 1)
        if (!(k & bit))
          lines.push_back({corner(k), corner(k | bit), color});
  }

  std::vector<PreviewMesh> meshes;
  std::vector<Line> lines;
  bool show_lines = true;
  const char* lines_tooltip = "Show locators and boxes";
};

#endif  // MESH_LIST_INSPECTABLE_H
