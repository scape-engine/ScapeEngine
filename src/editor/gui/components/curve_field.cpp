#include "curve_field.h"

#include <algorithm>
#include <cstdio>

#include <imgui.h>

#include "editor/gui/components/im_components.h"
#include "editor/gui/styles/editor_styles.h"

namespace CurveField {
namespace {

constexpr float kPick = 6.0f;  // pixels from a point that pick it
constexpr int kSegments = 64;

// The points' bounds, a little wider so none sits on the frame
void _Frame(const Math::Curve& curve, glm::vec2& min, glm::vec2& max) {
  min = glm::vec2(0.0f);
  max = glm::vec2(1.0f);
  if (curve.points.empty())
    return;
  min = max = curve.points.front();
  for (const glm::vec2 p : curve.points) {
    min = glm::min(min, p);
    max = glm::max(max, p);
  }
  const glm::vec2 span = glm::max(max - min, glm::vec2(1e-3f));
  min -= span * 0.08f;
  max += span * 0.08f;
}

}  // namespace

bool Draw(const char* id, Math::Curve& curve, ImVec2 size, bool editable) {
  ImGui::PushID(id);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  if (size.x <= 0.0f)
    size.x = std::max(ImGui::GetContentRegionAvail().x, 40.0f);
  if (editable)
    ImGui::InvisibleButton("##curve", size,
                           ImGuiButtonFlags_MouseButtonLeft |
                               ImGuiButtonFlags_MouseButtonRight);
  else
    ImGui::Dummy(size);
  const bool hovered = editable && ImGui::IsItemHovered();
  const bool active = editable && ImGui::IsItemActive();

  // The view keeps still while a point moves, else follows the points
  ImGuiStorage* storage = ImGui::GetStateStorage();
  const ImGuiID dragged_key = ImGui::GetID("dragged");
  int dragged = active ? storage->GetInt(dragged_key, -1) : -1;
  glm::vec2 min, max;
  _Frame(curve, min, max);
  const ImGuiID view_key[4] = {ImGui::GetID("x0"), ImGui::GetID("y0"),
                               ImGui::GetID("x1"), ImGui::GetID("y1")};
  if (dragged >= 0) {
    min = {storage->GetFloat(view_key[0]), storage->GetFloat(view_key[1])};
    max = {storage->GetFloat(view_key[2]), storage->GetFloat(view_key[3])};
  }
  const auto to_screen = [&](glm::vec2 p) {
    const glm::vec2 t = (p - min) / (max - min);
    return ImVec2(origin.x + t.x * size.x, origin.y + (1.0f - t.y) * size.y);
  };
  const auto to_curve = [&](ImVec2 s) {
    const glm::vec2 t((s.x - origin.x) / size.x,
                      1.0f - (s.y - origin.y) / size.y);
    return min + t * (max - min);
  };

  // The point under the mouse, if any
  int under = -1;
  if (hovered || active) {
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    float best = kPick * kPick;
    for (size_t i = 0; i < curve.points.size(); ++i) {
      const ImVec2 s = to_screen(curve.points[i]);
      const float dx = s.x - mouse.x, dy = s.y - mouse.y;
      if (dx * dx + dy * dy <= best) {
        best = dx * dx + dy * dy;
        under = static_cast<int>(i);
      }
    }
  }

  bool changed = false;
  if (editable) {
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(0)) {
      dragged = under;
      storage->SetInt(dragged_key, dragged);
      storage->SetFloat(view_key[0], min.x);
      storage->SetFloat(view_key[1], min.y);
      storage->SetFloat(view_key[2], max.x);
      storage->SetFloat(view_key[3], max.y);
    }
    if (dragged >= 0 && dragged < int(curve.points.size()) &&
        ImGui::IsMouseDragging(0, 0.0f)) {
      glm::vec2 p = to_curve(ImGui::GetIO().MousePos);
      const size_t i = static_cast<size_t>(dragged);
      if (i > 0)
        p.x = std::max(p.x, curve.points[i - 1].x);
      if (i + 1 < curve.points.size())
        p.x = std::min(p.x, curve.points[i + 1].x);
      if (p != curve.points[i]) {
        curve.points[i] = p;
        changed = true;
      }
    }
    if (hovered && under < 0 && ImGui::IsMouseDoubleClicked(0)) {
      const glm::vec2 p = to_curve(ImGui::GetIO().MousePos);
      const auto at = std::upper_bound(
          curve.points.begin(), curve.points.end(), p.x,
          [](float x, glm::vec2 q) { return x < q.x; });
      curve.points.insert(at, p);
      changed = true;
    }
    if (hovered && under >= 0 && curve.points.size() > 2 &&
        ImGui::IsMouseClicked(1)) {
      curve.points.erase(curve.points.begin() + under);
      under = -1;
      changed = true;
    }
    if (hovered && !active)
      IMComponents::Tooltip(
          "Drag a point to move it; double-click to add one, right-click "
          "one to remove it");
  }

  // Frame, quarter lines, the curve, its points
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const ImVec2 end(origin.x + size.x, origin.y + size.y);
  draw->AddRectFilled(origin, end, EditorColor::surface_1, 3.0f);
  for (int k = 1; k < 4; ++k) {
    const float x = origin.x + size.x * k / 4.0f;
    const float y = origin.y + size.y * k / 4.0f;
    draw->AddLine({x, origin.y}, {x, end.y}, EditorColor::grid_minor);
    draw->AddLine({origin.x, y}, {end.x, y}, EditorColor::grid_minor);
  }
  draw->PushClipRect(origin, end, true);
  const Math::CurveSampler sampler(curve);
  ImVec2 line[kSegments + 1];
  for (int k = 0; k <= kSegments; ++k) {
    const float x = min.x + (max.x - min.x) * k / kSegments;
    line[k] = to_screen({x, sampler.Sample(x)});
  }
  draw->AddPolyline(line, kSegments + 1, EditorColor::accent_hover, 0,
                    1.5f);
  for (size_t i = 0; i < curve.points.size(); ++i) {
    const bool lit = int(i) == under || int(i) == dragged;
    draw->AddCircleFilled(to_screen(curve.points[i]), lit ? 4.5f : 3.5f,
                          lit ? EditorColor::text_bright : EditorColor::text);
  }
  draw->PopClipRect();
  draw->AddRect(origin, end, EditorColor::line_subtle, 3.0f);

  // The point being moved or pointed at, by value
  if (editable && (dragged >= 0 || under >= 0)) {
    const glm::vec2 p = curve.points[dragged >= 0 ? dragged : under];
    char text[48];
    std::snprintf(text, sizeof(text), "%.3f, %.3f", p.x, p.y);
    draw->AddText({origin.x + 4.0f, origin.y + 2.0f}, EditorColor::text_dim,
                  text);
  }
  ImGui::PopID();
  return changed;
}

}  // namespace CurveField
