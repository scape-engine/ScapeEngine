#include "asset_preview.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "editor/gui/components/im_components.h"
#include "editor/gui/inspectables/inspectable_base.h"
#include "editor/gui/styles/editor_styles.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/math/transformation.h"
#include "engine/renderer/model/mesh.h"
#include "platform/window_manager.h"

namespace {

// The camera's vertical field of view (PreviewPipeline's)
constexpr float kFov = 45.0f;
// The least clip-space w a point drawn over the view may have: nearer is
// behind the camera, or too close to show
constexpr float kNearW = 0.01f;

}  // namespace

AssetPreview::AssetPreview()
    : output_(Runtime::GetPreviewPipeline().CreateOutput()) {}

void AssetPreview::Reset() {
  yaw_ = 0.6f;
  pitch_ = 0.35f;
  zoom_ = 1.0f;
  lod_ = 0;
  frame_radius_ = radius_ = 0.0f;
}

void AssetPreview::Frame(const glm::vec3& centre, float radius) {
  frame_centre_ = centre;
  frame_radius_ = std::max(radius, 1e-4f);
}

void AssetPreview::RenderButtons(InspectableBase& item, size_t lods,
                                 bool scene) {
  // On a dark strip behind them, drawn once their width is known
  constexpr float pad = 4.0f;
  button_size_ = ImGui::GetFrameHeight();
  // (inside what the window shows: a view may reach into its padding)
  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  const ImVec2 start(
      std::max(view_min_.x, draw_list.GetClipRectMin().x) + pad * 2.0f,
      view_max_.y - button_size_ - pad * 3.0f);
  button_at_ = start;
  draw_list.ChannelsSplit(2);
  draw_list.ChannelsSetCurrent(1);
  // Its own ID scope: the panel around may have buttons with the same icons
  ImGui::PushID(this);

  if (Button(ICON_FA_CIRCLE_HALF_STROKE, light_background_,
             "Light background"))
    light_background_ = !light_background_;
  if (scene && Button(ICON_FA_CUBE, bounds_, "Show bounds"))
    bounds_ = !bounds_;
  // TODO: Toggling this switches the scene water's lighting instead of the
  // preview's
  if (scene && Button(ICON_FA_SUN, lit_, "Lighting; off: flat colours"))
    lit_ = !lit_;
  // Through its LODs, when its meshes have any
  if (scene && lods > 0) {
    if (Button(ICON_FA_LAYER_GROUP, lod_ > 0, "Show next LOD"))
      lod_ = (lod_ + 1) % static_cast<int>(lods + 1);
  } else {
    lod_ = 0;
  }
  item.RenderPreviewButtons(*this);
  if (Button(ICON_FA_ROTATE_LEFT, false, "Reset view")) {
    Reset();
    image_zoom_ = 1.0f;
    image_pan_ = ImVec2(0.0f, 0.0f);
  }
  ImGui::PopID();

  draw_list.ChannelsSetCurrent(0);
  draw_list.AddRectFilled(start - ImVec2(pad, pad),
                          ImVec2(button_at_.x - 2.0f + pad,
                                 start.y + button_size_ + pad),
                          IM_COL32(0, 0, 0, 120),
                          EditorSizes::control_radius + pad);
  draw_list.ChannelsMerge();
}

bool AssetPreview::Button(const char* icon, bool on, const char* tooltip,
                          ImU32 color) {
  ImGui::SetCursorScreenPos(button_at_);
  const bool clicked =
      IMComponents::ToolButton(icon, on, ImVec2(button_size_, button_size_),
                               color);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", tooltip);
  button_at_.x += button_size_ + 2.0f;
  return clicked;
}

void AssetPreview::RenderView(InspectableBase& item, ImVec2 size,
                              bool details) {
  clicked_ = false;
  std::vector<PreviewMesh> meshes = item.PreviewMeshes();
  if (meshes.empty() || size.x < 1.0f)
    return;
  // At the LOD shown, those that have it
  uint32_t triangles = 0;
  size_t most_lods = 0;
  for (PreviewMesh& preview : meshes) {
    const auto& lods = preview.mesh->Lods();
    most_lods = std::max(most_lods, lods.size());
    if (lod_ > 0 && lod_ <= static_cast<int>(lods.size()) &&
        lods[lod_ - 1].mesh)
      preview.mesh = lods[lod_ - 1].mesh;
    triangles += preview.mesh->IndexCount() / 3;
  }

  // The facts and the item's rows below, at last frame's height; rows
  // longer than under half the size scroll, so the view keeps the rest
  const float below =
      details ? ImGui::GetFrameHeight() + std::min(rows_height_, size.y * 0.45f)
              : 0.0f;
  const ImVec2 view_size(size.x, std::max(size.y - below, 60.0f));
  const ImVec2 at = ImGui::GetCursorScreenPos();
  view_min_ = at;
  view_max_ = at + view_size;

  // A sphere around the meshes, scaled to a unit one: any size frames alike
  glm::vec3 low(FLT_MAX), high(-FLT_MAX);
  for (const PreviewMesh& preview : meshes) {
    const glm::mat3 basis(preview.transform);
    const float scale = std::sqrt(std::max(
        {glm::dot(basis[0], basis[0]), glm::dot(basis[1], basis[1]),
         glm::dot(basis[2], basis[2])}));
    const glm::vec3 centre =
        preview.transform * glm::vec4(preview.mesh->BoundsCenter(), 1.0f);
    const float radius = preview.mesh->BoundsRadius() * scale;
    low = glm::min(low, centre - radius);
    high = glm::max(high, centre + radius);
  }
  // or the one framed, eased to over a few frames
  const glm::vec3 centre =
      Framed() ? frame_centre_ : (low + high) * 0.5f;
  const float radius =
      Framed() ? frame_radius_
               : std::max(glm::length(high - low) * 0.5f, 1e-4f);
  if (radius_ <= 0.0f) {
    centre_ = centre;
    radius_ = radius;
  } else {
    const float ease =
        1.0f - std::exp(-12.0f * ImGui::GetIO().DeltaTime);
    centre_ += (centre - centre_) * ease;
    radius_ += (radius - radius_) * ease;
  }
  const glm::mat4 space =
      glm::scale(glm::mat4(1.0f), glm::vec3(1.0f / radius_)) *
      glm::translate(glm::mat4(1.0f), -centre_);

  // Dragging turns it, the wheel zooms, a click is the item's; the buttons
  // over it take their own
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("##preview_view", view_size);
  // Under the drag threshold the delta reads zero
  clicked_ = ImGui::IsItemDeactivated() &&
             ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x == 0.0f &&
             ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y == 0.0f;
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
    const ImVec2 delta = ImGui::GetIO().MouseDelta;
    yaw_ += delta.x * 0.01f;
    pitch_ = std::clamp(pitch_ + delta.y * 0.01f, -1.5f, 1.5f);
  }
  if (ImGui::IsItemHovered() && ImGui::GetIO().MouseWheel != 0.0f)
    zoom_ = std::clamp(zoom_ * std::pow(0.9f, ImGui::GetIO().MouseWheel),
                       0.2f, 5.0f);

  PreviewPipeline& pipeline = Runtime::GetPreviewPipeline();
  const float dpi = WindowManager::GetDPIScale();
  pipeline.ResizeOutput(output_, view_size.x * dpi, view_size.y * dpi);

  PreviewRenderInstruction instruction;
  instruction.output_index = output_;
  const ImVec4 background = ImGui::ColorConvertU32ToFloat4(
      light_background_ ? IM_COL32(170, 170, 175, 255) : EditorColor::surface_1);
  instruction.background_color =
      glm::vec4(background.x, background.y, background.z, 1.0f);
  instruction.lit = lit_;
  for (const PreviewMesh& preview : meshes)
    instruction.meshes.push_back(
        {preview.mesh, space * preview.transform, preview.color});
  // The unit sphere fills the view at zoom 1
  const glm::quat turn =
      glm::angleAxis(yaw_, glm::vec3(0.0f, 1.0f, 0.0f)) *
      glm::angleAxis(pitch_, glm::vec3(1.0f, 0.0f, 0.0f));
  const float distance = zoom_ / std::sin(glm::radians(kFov * 0.5f));
  instruction.camera_transform.rotation_ = turn;
  instruction.camera_transform.position_ =
      turn * glm::vec3(0.0f, 0.0f, -distance);
  pipeline.AddRenderInstruction(instruction);
  pipeline.Render();

  view_projection_ =
      Transformation::Projection(kFov, view_size.x / view_size.y, 0.01f,
                                 1000.0f) *
      Transformation::View(instruction.camera_transform.position_, turn) *
      space;

  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  const bgfx::TextureHandle texture = pipeline.GetOutputTexture(output_);
  if (bgfx::isValid(texture))
    draw_list.AddImage((ImTextureID)(uintptr_t)texture.idx, view_min_,
                       view_max_, ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
  draw_list.PushClipRect(view_min_, view_max_, true);
  if (bounds_) {
    // The box around the meshes' spheres
    glm::vec3 corners[8];
    for (int i = 0; i < 8; ++i)
      corners[i] = glm::vec3(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y,
                             i & 4 ? high.z : low.z);
    for (int i = 0; i < 8; ++i)
      for (int bit = 1; bit < 8; bit <<= 1)
        if (!(i & bit))
          Line(corners[i], corners[i | bit], IM_COL32(120, 200, 255, 200));
  }
  item.RenderPreviewOverlay(*this);
  draw_list.PopClipRect();
  if (!details)
    return;
  const ImVec2 under = ImGui::GetCursorScreenPos();
  RenderButtons(item, most_lods);
  ImGui::SetCursorScreenPos(under);

  // What it draws, on the line under it
  ImGui::AlignTextToFramePadding();
  ImGui::TextDisabled("%u meshes   %u triangles",
                      static_cast<uint32_t>(meshes.size()), triangles);
  if (most_lods > 0) {
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::TextDisabled("LOD %d", lod_);
  }

  ImGui::BeginChild("##preview_rows",
                    ImVec2(size.x, std::max(at.y + size.y -
                                                ImGui::GetCursorScreenPos().y,
                                            1.0f)));
  const float rows_top = ImGui::GetCursorScreenPos().y;
  item.RenderPreviewRows(*this);
  rows_height_ = ImGui::GetCursorScreenPos().y - rows_top;
  ImGui::EndChild();
}

void AssetPreview::RenderImage(InspectableBase& item, ImTextureID image,
                               float aspect, ImVec2 size) {
  clicked_ = false;
  if (size.x < 1.0f || size.y < 1.0f)
    return;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  view_min_ = at;
  view_max_ = at + size;
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("##preview_image", size);
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
    image_pan_ += ImGui::GetIO().MouseDelta / size;
  if (ImGui::IsItemHovered() && ImGui::GetIO().MouseWheel != 0.0f)
    image_zoom_ = std::clamp(
        image_zoom_ * std::pow(1.1f, ImGui::GetIO().MouseWheel), 0.25f, 16.0f);

  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  draw_list.AddRectFilled(view_min_, view_max_,
                          light_background_ ? IM_COL32(170, 170, 175, 255)
                                            : EditorColor::surface_1);
  // Fitted with a margin, then zoomed and panned
  const float margin = 0.9f * image_zoom_;
  ImVec2 extent = aspect >= size.x / size.y
                      ? ImVec2(size.x, size.x / aspect)
                      : ImVec2(size.y * aspect, size.y);
  extent *= margin;
  const ImVec2 centre = at + size * 0.5f + image_pan_ * size;
  const ImVec2 min = centre - extent * 0.5f, max = centre + extent * 0.5f;
  draw_list.PushClipRect(view_min_, view_max_, true);
  // A checkerboard under it shows its alpha
  constexpr float cell = 12.0f;
  for (float y = min.y; y < max.y; y += cell)
    for (float x = min.x; x < max.x; x += cell)
      if ((int((x - min.x) / cell) + int((y - min.y) / cell)) & 1)
        draw_list.AddRectFilled(ImVec2(x, y),
                                ImVec2(std::min(x + cell, max.x),
                                       std::min(y + cell, max.y)),
                                IM_COL32(255, 255, 255, 24));
  draw_list.AddImage(image, min, max);
  draw_list.AddRect(min, max, EditorColor::line_subtle);
  draw_list.PopClipRect();
  const ImVec2 under = ImGui::GetCursorScreenPos();
  RenderButtons(item, 0, false);
  ImGui::SetCursorScreenPos(under);
}

ImVec2 AssetPreview::Project(const glm::vec3& point) const {
  return _Screen(view_projection_ * glm::vec4(point, 1.0f));
}

ImVec2 AssetPreview::_Screen(const glm::vec4& clip) const {
  const glm::vec2 ndc = glm::vec2(clip) / std::max(clip.w, kNearW);
  // The image shows the view's texture upside down
  return ImVec2(
      view_min_.x + (ndc.x + 1.0f) * 0.5f * (view_max_.x - view_min_.x),
      view_min_.y + (ndc.y + 1.0f) * 0.5f * (view_max_.y - view_min_.y));
}

bool AssetPreview::InFront(const glm::vec3& point) const {
  return (view_projection_ * glm::vec4(point, 1.0f)).w > kNearW;
}

void AssetPreview::Line(const glm::vec3& a, const glm::vec3& b, ImU32 color,
                        float thickness) const {
  glm::vec4 from = view_projection_ * glm::vec4(a, 1.0f);
  glm::vec4 to = view_projection_ * glm::vec4(b, 1.0f);
  if (from.w <= kNearW && to.w <= kNearW)
    return;
  // The end behind, moved up to where the line crosses
  if (from.w <= kNearW)
    from += (to - from) * ((kNearW - from.w) / (to.w - from.w));
  else if (to.w <= kNearW)
    to += (from - to) * ((kNearW - to.w) / (from.w - to.w));
  ImGui::GetWindowDrawList()->AddLine(_Screen(from), _Screen(to), color,
                                      thickness);
}

void AssetPreview::Polygon(const std::vector<glm::vec3>& points, ImU32 fill,
                           ImU32 outline, float thickness) const {
  // Cut at the near plane, a corner where each edge crosses it
  std::vector<ImVec2> screen;
  for (size_t i = 0; i < points.size(); ++i) {
    const glm::vec4 a = view_projection_ * glm::vec4(points[i], 1.0f);
    const glm::vec4 b =
        view_projection_ * glm::vec4(points[(i + 1) % points.size()], 1.0f);
    if (a.w > kNearW)
      screen.push_back(_Screen(a));
    if ((a.w > kNearW) != (b.w > kNearW))
      screen.push_back(_Screen(a + (b - a) * ((kNearW - a.w) / (b.w - a.w))));
  }
  if (screen.size() < 3)
    return;
  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  if (fill)
    draw_list.AddConvexPolyFilled(screen.data(),
                                  static_cast<int>(screen.size()), fill);
  if (outline)
    draw_list.AddPolyline(screen.data(), static_cast<int>(screen.size()),
                          outline, ImDrawFlags_Closed, thickness);
}
