#ifndef ASSET_PREVIEW_H
#define ASSET_PREVIEW_H

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>

#include <glm/glm.hpp>

#include <vector>

#include "editor/pipelines/preview_pipeline.h"

class InspectableBase;

// A turntable view of an item's meshes, like the preview under Unity's
// inspector: dragging turns it, the wheel zooms. Its own buttons, on a strip
// along the view's bottom, light it, show its bounds, swap the background,
// step through its LODs and reset the camera; the item adds its own
// buttons there, overlays and rows
// (InspectableBase's Preview hooks), so this knows nothing of what made it
class AssetPreview {
public:
  AssetPreview();
  AssetPreview(const AssetPreview&) = delete;
  AssetPreview& operator=(const AssetPreview&) = delete;

  // Back to the first view, for a new item
  void Reset();

  // One button on the view's strip; true when clicked. `color`: its glyph
  // while off. For the item's RenderPreviewButtons
  bool Button(const char* icon, bool on, const char* tooltip,
              ImU32 color = 0);

  // The view of the item's meshes at the cursor, `size` big with its
  // buttons, facts and the item's rows (which take what they need from the
  // bottom); with no `details`, the view alone
  void RenderView(InspectableBase& item, ImVec2 size, bool details = true);
  // An image (`aspect`: its width over height) in the same frame, fitted,
  // with the item's buttons on the same strip: a flat view of what the 3D
  // one shows on a shape. The wheel zooms, dragging pans
  void RenderImage(InspectableBase& item, ImTextureID image, float aspect,
                   ImVec2 size);

  // Frames this sphere, in the item's preview space, in place of all its
  // meshes, easing there; until Unframe or Reset
  void Frame(const glm::vec3& centre, float radius);
  void Unframe() { frame_radius_ = 0.0f; }
  bool Framed() const { return frame_radius_ > 0.0f; }

  // Where `point`, in the item's preview space, shows on screen (the last
  // view drawn); for overlays. Meaningless for a point behind the camera
  ImVec2 Project(const glm::vec3& point) const;
  bool InFront(const glm::vec3& point) const;
  // A line, or a convex polygon (filled and outlined; 0: not), in the item's
  // preview space, cut where it passes behind the camera
  void Line(const glm::vec3& a, const glm::vec3& b, ImU32 color,
            float thickness = 1.0f) const;
  void Polygon(const std::vector<glm::vec3>& points, ImU32 fill,
               ImU32 outline, float thickness = 1.0f) const;
  // Whether the view was clicked (let go without turning it) this frame
  bool Clicked() const { return clicked_; }
  // The view's rectangle on screen
  ImVec2 ViewMin() const { return view_min_; }
  ImVec2 ViewMax() const { return view_max_; }

private:
  // The buttons on a strip along the view's bottom, left to right: its own,
  // the item's, then resetting the camera. `lods`: its meshes' most
  // `scene`: a 3D view's own buttons too (lighting, bounds, LODs)
  void RenderButtons(InspectableBase& item, size_t lods, bool scene = true);
  // A clip-space point's place on screen
  ImVec2 _Screen(const glm::vec4& clip) const;

  size_t output_;  // PreviewPipeline's; it keeps its outputs

  // Turned about the meshes, and the zoom
  float yaw_ = 0.6f;
  float pitch_ = 0.35f;
  float zoom_ = 1.0f;

  bool lit_ = true;
  bool bounds_ = false;
  bool light_background_ = false;
  int lod_ = 0;  // 0: the meshes themselves, n: their nth LOD

  // The button strip being laid out: where the next goes, and their size
  ImVec2 button_at_{0.0f, 0.0f};
  float button_size_ = 0.0f;

  // The last view: item space to clip space, and where it showed
  glm::mat4 view_projection_{1.0f};
  ImVec2 view_min_{0.0f, 0.0f};
  ImVec2 view_max_{0.0f, 0.0f};
  bool clicked_ = false;
  // What Frame asked for (radius 0: the meshes), and what the view frames
  // now, easing to it (radius 0: nothing yet)
  glm::vec3 frame_centre_{0.0f};
  float frame_radius_ = 0.0f;
  glm::vec3 centre_{0.0f};
  float radius_ = 0.0f;
  // The flat view's zoom and pan (in view sizes)
  float image_zoom_ = 1.0f;
  ImVec2 image_pan_{0.0f, 0.0f};
  // The item's rows' height last frame, kept off the view's
  float rows_height_ = 0.0f;
};

#endif  // ASSET_PREVIEW_H
