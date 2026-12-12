#include "gradient_field.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include <imgui.h>

#include "editor/gui/components/im_components.h"
#include "editor/gui/styles/editor_styles.h"
#include "engine/math/colour_space.h"

namespace GradientField {
namespace {

constexpr int kSegments = 64;
constexpr float kMark = 6.0f;  // a stop mark's half width, and its height

ImU32 _Colour(glm::vec4 c, bool linear) {
  if (linear)
    c = Math::LinearToSRGB(glm::clamp(c, 0.0f, 1.0f));
  return ImGui::ColorConvertFloat4ToU32(
      ImVec4(c.r, c.g, c.b, std::clamp(c.a, 0.0f, 1.0f)));
}

// The band: a checkerboard under the colours, so alpha shows
void _Band(ImDrawList& draw, const Math::Gradient& gradient, ImVec2 min,
           ImVec2 max, bool linear) {
  const float cell = std::max((max.y - min.y) * 0.5f, 4.0f);
  draw.PushClipRect(min, max, true);
  draw.AddRectFilled(min, max, EditorColor::surface_5);
  for (float y = min.y; y < max.y; y += cell)
    for (float x = min.x + (int((y - min.y) / cell) % 2) * cell; x < max.x;
         x += cell * 2.0f)
      draw.AddRectFilled({x, y}, {x + cell, y + cell}, EditorColor::surface_2);
  const float width = max.x - min.x;
  for (int k = 0; k < kSegments; ++k) {
    const float t0 = float(k) / kSegments, t1 = float(k + 1) / kSegments;
    const ImU32 a = _Colour(Math::Evaluate(gradient, t0), linear);
    const ImU32 b = _Colour(Math::Evaluate(gradient, t1), linear);
    draw.AddRectFilledMultiColor({min.x + t0 * width, min.y},
                                 {min.x + t1 * width + 1.0f, max.y}, a, b, b,
                                 a);
  }
  draw.PopClipRect();
  draw.AddRect(min, max, EditorColor::line_subtle);
}

}  // namespace

bool Draw(const char* id, Math::Gradient& gradient, ImVec2 size,
          bool editable, bool linear) {
  ImGui::PushID(id);
  if (size.x <= 0.0f)
    size.x = std::max(ImGui::GetContentRegionAvail().x, 40.0f);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList& draw = *ImGui::GetWindowDrawList();
  if (!editable) {
    ImGui::Dummy(size);
    _Band(draw, gradient, origin, {origin.x + size.x, origin.y + size.y},
          linear);
    ImGui::PopID();
    return false;
  }

  // The band, then the marks' strip under it
  const float band = std::max(size.y - kMark * 2.0f, 8.0f);
  const ImVec2 band_max(origin.x + size.x, origin.y + band);
  ImGui::InvisibleButton("##gradient", ImVec2(size.x, band + kMark * 2.0f),
                         ImGuiButtonFlags_MouseButtonLeft |
                             ImGuiButtonFlags_MouseButtonRight);
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();
  ImGuiStorage& storage = *ImGui::GetStateStorage();
  const ImGuiID selected_key = ImGui::GetID("selected");
  const ImGuiID dragged_key = ImGui::GetID("dragged");
  int selected = storage.GetInt(selected_key, 0);
  int dragged = active ? storage.GetInt(dragged_key, -1) : -1;
  const auto x_of = [&](float at) {
    return origin.x + std::clamp(at, 0.0f, 1.0f) * size.x;
  };
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const float at_mouse = std::clamp((mouse.x - origin.x) / size.x, 0.0f, 1.0f);

  // The mark under the mouse, if any (the strip's)
  int under = -1;
  if ((hovered || active) && mouse.y >= band_max.y) {
    float best = kMark + 1.0f;
    for (size_t i = 0; i < gradient.stops.size(); ++i) {
      const float d = std::abs(x_of(gradient.stops[i].at) - mouse.x);
      if (d <= best) {
        best = d;
        under = static_cast<int>(i);
      }
    }
  }

  bool changed = false;
  if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(0)) {
    if (under >= 0) {
      selected = dragged = under;
    } else if (mouse.y < band_max.y) {
      gradient.stops.push_back({at_mouse, Math::Evaluate(gradient, at_mouse)});
      selected = dragged = static_cast<int>(gradient.stops.size()) - 1;
      changed = true;
    }
    storage.SetInt(dragged_key, dragged);
  }
  if (dragged >= 0 && dragged < int(gradient.stops.size()) &&
      ImGui::IsMouseDragging(0, 0.0f) &&
      gradient.stops[dragged].at != at_mouse) {
    gradient.stops[dragged].at = at_mouse;
    changed = true;
  }
  if (hovered && under >= 0 && gradient.stops.size() > 1 &&
      ImGui::IsMouseClicked(1)) {
    gradient.stops.erase(gradient.stops.begin() + under);
    if (selected >= under)
      selected = std::max(selected - 1, 0);
    under = -1;
    changed = true;
  }
  selected = std::clamp(selected, 0,
                        std::max(int(gradient.stops.size()) - 1, 0));
  storage.SetInt(selected_key, selected);
  if (hovered && !active)
    IMComponents::Tooltip("Click the band to add a stop; drag a mark to "
                          "move it, right-click one to remove it");

  _Band(draw, gradient, origin, band_max, linear);
  for (size_t i = 0; i < gradient.stops.size(); ++i) {
    const float x = x_of(gradient.stops[i].at);
    const float top = band_max.y + 1.0f;
    const bool lit = int(i) == selected;
    draw.AddTriangleFilled({x, top}, {x - kMark, top + kMark * 1.6f},
                           {x + kMark, top + kMark * 1.6f},
                           _Colour(glm::vec4(glm::vec3(gradient.stops[i].colour),
                                             1.0f),
                                   linear));
    draw.AddTriangle({x, top}, {x - kMark, top + kMark * 1.6f},
                     {x + kMark, top + kMark * 1.6f},
                     lit ? EditorColor::text_bright : EditorColor::line_dim,
                     lit ? 2.0f : 1.0f);
  }

  // The selected stop by value, and how stops blend
  if (!gradient.stops.empty()) {
    Math::Gradient::Stop& stop = gradient.stops[selected];
    changed |= IMComponents::Drag("Position", stop.at, 0.001f, 0.0f, 1.0f,
                                  "%.3f", "The selected stop's place");
    changed |= IMComponents::ColorPicker("Colour", stop.colour,
                                         "The selected stop's colour", linear);
  }
  static const char* const kInterpolations[] = {"Linear", "Constant", "Ease"};
  int interpolation = static_cast<int>(gradient.interpolation);
  if (IMComponents::Choice("Interpolation", interpolation, kInterpolations, 3,
                           "How the colour goes from one stop to the next")) {
    gradient.interpolation =
        static_cast<Math::Gradient::Interpolation>(interpolation);
    changed = true;
  }
  ImGui::PopID();
  return changed;
}

}  // namespace GradientField
