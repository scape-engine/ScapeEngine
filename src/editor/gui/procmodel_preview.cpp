#include "procmodel_preview.h"

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <functional>
#include <random>

#include <glm/gtc/matrix_transform.hpp>

#include "editor/events.h"
#include "editor/gui/asset_preview.h"
#include "editor/gui/components/im_components.h"
#include "editor/gui/styles/editor_styles.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/context/engine_context.h"
#include "engine/pcg/pcg_engine.h"
#include "engine/pcg/procmodel/instantiator/model_instantiator.h"
#include "engine/renderer/model/mesh.h"

namespace {

// A part's colour, the same for its id every time
glm::vec4 _PartColour(const std::string& id) {
  const float hue =
      static_cast<float>(std::hash<std::string>{}(id) % 1000) / 1000.0f;
  glm::vec4 colour(1.0f);
  ImGui::ColorConvertHSVtoRGB(hue, 0.6f, 1.0f, colour.r, colour.g, colour.b);
  return colour;
}

uint64_t _RandomSeed() {
  static std::mt19937_64 random{std::random_device{}()};
  return random();
}

// The buttons' glyphs while off
constexpr ImU32 kPartsColour = IM_COL32(240, 170, 80, 255);
constexpr ImU32 kOriginColour = IM_COL32(240, 90, 90, 255);

}  // namespace

ProcModelPreview::ProcModelPreview(std::string descriptor, uint64_t seed)
    : descriptor_(std::move(descriptor)), start_seed_(seed), seed_(seed) {
  Generate();
}

ProcModelPreview::ProcModelPreview(std::string descriptor)
    : ProcModelPreview(std::move(descriptor), _RandomSeed()) {}

const std::vector<PreviewMesh>& ProcModelPreview::Meshes() {
  if (draw_version_ != EngineContext::PCG().GetProcModel().DrawVersion())
    Generate();
  return meshes_;
}

std::vector<PreviewMesh> ProcModelPreview::GroupMeshes(
    const std::string& group) {
  Meshes();  // made again if it reloaded
  std::vector<PreviewMesh> meshes;
  if (const Cell* cell = Shown())
    for (const Part& part : cell->parts)
      if (std::find(part.groups.begin(), part.groups.end(), group) !=
          part.groups.end())
        meshes.insert(meshes.end(), part.meshes.begin(), part.meshes.end());
  return meshes;
}

void ProcModelPreview::Generate() {
  cells_.clear();
  auto& procmodel = EngineContext::PCG().GetProcModel();
  draw_version_ = procmodel.DrawVersion();
  archetype_ =
      procmodel.Archetype(Runtime::Project().AbsolutePath(descriptor_).string());
  if (!archetype_) {
    Show();
    return;
  }
  // The grid's page of seeds holds `seed_`
  const uint64_t count = grid_ ? static_cast<uint64_t>(grid_side_ * grid_side_)
                               : 1;
  const uint64_t first = seed_ - seed_ % count;
  extent_ = 0.0f;
  for (uint64_t seed = first; seed - first < count; ++seed) {
    const auto instance = procmodel.Generate(*archetype_, seed);
    if (!instance)
      continue;
    Cell& cell = cells_.emplace_back();
    cell.seed = seed;
    // Deformed as placed, but not merged: each part keeps its meshes
    cell.deformed = procmodel.Deformed(*archetype_, *instance);
    for (const ProcModel::ResolvedDescriptor& descriptor :
         instance->model.descriptors) {
      const ProcModel::InstanceModel one{instance->model.model_id,
                                         instance->model.seed,
                                         {descriptor},
                                         instance->model.model_scale};
      const auto meshes = ProcModel::ModelInstantiator::Parts(
          one, archetype_->GetGraph(), nullptr,
          cell.deformed ? &cell.deformed->meshes : nullptr);
      if (!meshes) {  // skinned: it animates, which this doesn't show
        cells_.clear();
        Show();
        return;
      }
      auto part = std::find_if(
          cell.parts.begin(), cell.parts.end(),
          [&](const Part& p) { return p.id == descriptor.descriptor_id; });
      if (part == cell.parts.end())
        part = cell.parts.insert(cell.parts.end(),
                                 Part{descriptor.descriptor_id, {}, {}});
      if (std::find(part->groups.begin(), part->groups.end(),
                    descriptor.group_id) == part->groups.end())
        part->groups.push_back(descriptor.group_id);
      for (const auto& mesh : *meshes)
        part->meshes.push_back({mesh.mesh, mesh.matrix});
    }
    for (const Part& part : cell.parts)
      for (const PreviewMesh& mesh : part.meshes)
        extent_ = std::max(
            extent_,
            glm::length(glm::vec3(mesh.transform *
                                  glm::vec4(mesh.mesh->BoundsCenter(), 1.0f))) +
                mesh.mesh->BoundsRadius() *
                    glm::length(glm::vec3(mesh.transform[0])));
  }
  // Rows of the grid along x, then z, about the origin, far enough apart
  // that neighbours don't touch
  spacing_ = std::max(extent_, 1e-3f) * 2.2f;
  const float middle = (grid_side_ - 1) * 0.5f;
  for (Cell& cell : cells_) {
    const int at = static_cast<int>(cell.seed - first);
    if (grid_)
      cell.offset = glm::vec3((at % grid_side_ - middle) * spacing_, 0.0f,
                              (at / grid_side_ - middle) * spacing_);
    glm::vec3 low(FLT_MAX), high(-FLT_MAX);
    for (const Part& part : cell.parts)
      for (const PreviewMesh& mesh : part.meshes) {
        const glm::vec3 centre =
            cell.offset + glm::vec3(mesh.transform *
                                    glm::vec4(mesh.mesh->BoundsCenter(), 1.0f));
        const float radius = mesh.mesh->BoundsRadius() *
                             glm::length(glm::vec3(mesh.transform[0]));
        low = glm::min(low, centre - radius);
        high = glm::max(high, centre + radius);
      }
    if (low.x <= high.x) {
      cell.centre = (low + high) * 0.5f;
      cell.radius = glm::length(high - low) * 0.5f;
    }
  }
  Show();
}

void ProcModelPreview::Show() {
  meshes_.clear();
  for (const Cell& cell : cells_) {
    const glm::mat4 offset = glm::translate(glm::mat4(1.0f), cell.offset);
    for (const Part& part : cell.parts) {
      if ((!solo_.empty() && part.id != solo_) ||
          std::find(hidden_.begin(), hidden_.end(), part.id) != hidden_.end())
        continue;
      const glm::vec4 colour =
          colours_ ? _PartColour(part.id) : glm::vec4(1.0f);
      for (const PreviewMesh& mesh : part.meshes)
        meshes_.push_back({mesh.mesh, offset * mesh.transform, colour});
    }
  }
}

const ProcModelPreview::Cell* ProcModelPreview::Shown() const {
  for (const Cell& cell : cells_)
    if (cell.seed == seed_)
      return &cell;
  return nullptr;
}

void ProcModelPreview::RenderButtons(AssetPreview& preview) {
  if (preview.Button(ICON_FA_LOCATION_CROSSHAIRS, origin_, "Origin",
                     kOriginColour))
    origin_ = !origin_;
  if (preview.Button(ICON_FA_PALETTE, colours_, "Colour individual parts",
                     kPartsColour)) {
    colours_ = !colours_;
    Show();
  }
  if (preview.Button(ICON_FA_TABLE_CELLS, grid_,
                     "Seeds side by side; click one to preview it")) {
    grid_ = !grid_;
    Generate();
  }
  if (preview.Button(ICON_FA_SITEMAP, false, "Open in the asset graph"))
    EditorEvents::open_asset_graph(descriptor_);
}

void ProcModelPreview::RenderOverlay(AssetPreview& preview) {
  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  if (grid_) {
    // A tile under each seed's model, the one previewed lit and the one
    // under the mouse outlined, with their seeds; a click frames the one
    // under the mouse, a second click the whole grid again
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool inside =
        ImGui::IsMouseHoveringRect(preview.ViewMin(), preview.ViewMax());
    const Cell* hovered = nullptr;
    float nearest = FLT_MAX;
    for (const Cell& cell : cells_) {
      if (!preview.InFront(cell.offset))
        continue;
      const ImVec2 apart = preview.Project(cell.offset) - mouse;
      const float distance = apart.x * apart.x + apart.y * apart.y;
      if (inside && distance < nearest) {
        nearest = distance;
        hovered = &cell;
      }
    }
    const float half = spacing_ * 0.45f;
    for (const Cell& cell : cells_) {
      const bool shown = cell.seed == seed_;
      std::vector<glm::vec3> corners;
      for (int corner = 0; corner < 4; ++corner)
        corners.push_back(
            cell.offset + glm::vec3(corner == 1 || corner == 2 ? half : -half,
                                    0.0f, corner >= 2 ? half : -half));
      preview.Polygon(corners, shown ? IM_COL32(82, 131, 232, 40) : 0,
                      shown              ? EditorColor::accent_hover
                      : &cell == hovered ? EditorColor::text
                                         : EditorColor::line_strong,
                      shown || &cell == hovered ? 2.0f : 1.0f);
      const glm::vec3 label_at = cell.offset + glm::vec3(0.0f, 0.0f, half);
      if ((!shown && &cell != hovered) || !preview.InFront(label_at))
        continue;
      const std::string label =
          std::to_string(static_cast<unsigned long long>(cell.seed));
      const ImVec2 size = ImGui::CalcTextSize(label.c_str());
      const ImVec2 at = preview.Project(label_at);
      draw_list.AddText(at - ImVec2(size.x * 0.5f, 0.0f),
                        shown ? EditorColor::accent_hover : EditorColor::text,
                        label.c_str());
    }
    if (hovered && preview.Clicked()) {
      if (hovered->seed == seed_ && preview.Framed()) {
        preview.Unframe();
      } else {
        seed_ = hovered->seed;
        preview.Frame(hovered->centre, hovered->radius);
      }
    }
    // Framed, it follows the seed previewed
    if (preview.Framed())
      if (const Cell* cell = Shown())
        preview.Frame(cell->centre, cell->radius);
  } else if (preview.Framed()) {
    preview.Unframe();
  }
  if (!origin_)
    return;
  // Its axes from the origin, a quarter of its reach long
  const float length = std::max(extent_, 1e-3f) * 0.25f;
  const ImU32 axes[3] = {IM_COL32(230, 70, 70, 255), IM_COL32(110, 200, 60, 255),
                         IM_COL32(80, 130, 240, 255)};
  for (int axis = 0; axis < 3; ++axis) {
    glm::vec3 end(0.0f);
    end[axis] = length;
    preview.Line(glm::vec3(0.0f), end, axes[axis], 2.0f);
  }
  if (preview.InFront(glm::vec3(0.0f)))
    draw_list.AddCircleFilled(preview.Project(glm::vec3(0.0f)), 3.5f,
                              IM_COL32(255, 255, 255, 255));
}

void ProcModelPreview::RenderRows(const std::function<void(uint64_t)>& use) {
  // Any seed of the model; back to its own, or made its own
  IMComponents::Row(
      "Seed",
      [&] {
        // The value, then the buttons at the field's right end, room kept for
        // the reset and use so they stay put; a value too long is clipped
        const float button = ImGui::GetFrameHeight();
        const float buttons = use ? 5.0f : 4.0f;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float buttons_x =
            at.x + std::max(ImGui::GetContentRegionAvail().x -
                                button * buttons - 2.0f * (buttons - 1.0f),
                            0.0f);
        const std::string value =
            std::to_string(static_cast<unsigned long long>(seed_));
        ImGui::AlignTextToFramePadding();
        ImGui::PushClipRect(at, ImVec2(buttons_x - 4.0f, at.y + button), true);
        ImGui::TextUnformatted(value.c_str());
        ImGui::PopClipRect();
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(buttons_x, at.y));
        bool changed = false;
        if (IMComponents::ToolButton(ICON_FA_CHEVRON_LEFT, false,
                                     ImVec2(button, button))) {
          --seed_;
          changed = true;
        }
        ImGui::SameLine(0.0f, 2.0f);
        if (IMComponents::ToolButton(ICON_FA_CHEVRON_RIGHT, false,
                                     ImVec2(button, button))) {
          ++seed_;
          changed = true;
        }
        ImGui::SameLine(0.0f, 2.0f);
        if (IMComponents::ToolButton(ICON_FA_DICE, false,
                                     ImVec2(button, button))) {
          seed_ = _RandomSeed();
          changed = true;
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("A random seed");
        if (seed_ != start_seed_) {
          ImGui::SameLine(0.0f, 2.0f);
          if (IMComponents::ToolButton(ICON_FA_ROTATE_LEFT, false,
                                       ImVec2(button, button))) {
            seed_ = start_seed_;
            changed = true;
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Back to %llu",
                              static_cast<unsigned long long>(start_seed_));
          if (use) {
            ImGui::SameLine(0.0f, 2.0f);
            if (IMComponents::ToolButton(ICON_FA_CHECK, false,
                                         ImVec2(button, button))) {
              start_seed_ = seed_;
              use(seed_);
            }
            if (ImGui::IsItemHovered())
              ImGui::SetTooltip("Use this seed");
          }
        }
        if (changed)
          Generate();
        return changed;
      });

  if (grid_)
    IMComponents::Row("Grid", [&] {
      ImGui::SetNextItemWidth(-FLT_MIN);
      if (!ImGui::SliderInt("##preview_grid", &grid_side_, 2, 6,
                            "%d per side"))
        return false;
      Generate();
      return true;
    });

  const Cell* shown = Shown();
  if (!shown || shown->parts.empty() ||
      !IMComponents::Foldout("Parts##preview_parts"))
    return;
  // Each part: shown or hidden, alone on a click
  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  const float height = ImGui::GetFrameHeight();
  bool changed = false;
  for (const Part& part : shown->parts) {
    ImGui::PushID(part.id.c_str());
    const auto hidden = std::find(hidden_.begin(), hidden_.end(), part.id);
    const bool shown = hidden == hidden_.end();
    if (IMComponents::GlyphButton(
            draw_list, "##shown", shown ? ICON_FA_EYE : ICON_FA_EYE_SLASH,
            ImGui::GetCursorScreenPos(), ImVec2(height, height),
            shown ? EditorColor::text : EditorColor::text_dim,
            shown ? "Hide" : "Show")) {
      if (shown)
        hidden_.push_back(part.id);
      else
        hidden_.erase(hidden);
      changed = true;
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (colours_) {
      const ImVec2 at = ImGui::GetCursorScreenPos() + ImVec2(0.0f, height * 0.3f);
      const glm::vec4 c = _PartColour(part.id);
      draw_list.AddRectFilled(at, at + ImVec2(height * 0.4f, height * 0.4f),
                              ImGui::ColorConvertFloat4ToU32(
                                  ImVec4(c.r, c.g, c.b, 1.0f)),
                              2.0f);
      ImGui::Dummy(ImVec2(height * 0.4f, height));
      ImGui::SameLine(0.0f, 6.0f);
    }
    const std::string label =
        part.meshes.size() > 1
            ? part.id + "  x" + std::to_string(part.meshes.size())
            : part.id;
    if (ImGui::Selectable(label.c_str(), solo_ == part.id, 0,
                          ImVec2(0.0f, height))) {
      solo_ = solo_ == part.id ? std::string() : part.id;
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(solo_ == part.id ? "Show every part"
                                         : "Show this part");
    ImGui::PopID();
  }
  if (changed)
    Show();
}
