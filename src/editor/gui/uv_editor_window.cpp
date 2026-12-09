#include "uv_editor_window.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "imgui_internal.h"

#include "editor/gui/styles/editor_styles.h"
#include "editor/runtime/runtime.h"
#include "editor/systems/model_asset.h"
#include "engine/ecs/world.h"
#include "engine/renderer/model/mesh.h"

namespace {

bool Finite(const glm::vec2& uv) {
  return std::isfinite(uv.x) && std::isfinite(uv.y);
}

bool GetBounds(const Mesh& mesh, UVEditorBounds& bounds) {
  glm::dvec2 low(std::numeric_limits<double>::max());
  glm::dvec2 high(std::numeric_limits<double>::lowest());
  bool found = false;
  for (uint32_t i = 0; i < mesh.UVCount(); ++i) {
    const glm::vec2 uv = mesh.UV(i);
    if (!Finite(uv))
      continue;
    const glm::dvec2 coordinate(uv);
    low = glm::min(low, coordinate);
    high = glm::max(high, coordinate);
    found = true;
  }
  if (!found)
    return false;

  bounds.min_u = std::floor(low.x);
  bounds.min_v = std::floor(low.y);
  bounds.max_u = std::ceil(high.x);
  bounds.max_v = std::ceil(high.y);

  // At large magnitudes, adding one tile can round away; pad collapsed spans.
  if (bounds.max_u - bounds.min_u < 1.0) {
    const double center = (bounds.min_u + bounds.max_u) * 0.5;
    const double span = std::max(1.0, std::abs(center) * 1e-6);
    bounds.min_u = center - span * 0.5;
    bounds.max_u = center + span * 0.5;
  }
  if (bounds.max_v - bounds.min_v < 1.0) {
    const double center = (bounds.min_v + bounds.max_v) * 0.5;
    const double span = std::max(1.0, std::abs(center) * 1e-6);
    bounds.min_v = center - span * 0.5;
    bounds.max_v = center + span * 0.5;
  }
  return true;
}

ImVec2 ToScreen(const glm::vec2& uv, const UVEditorBounds& bounds,
                const ImVec2& origin, double pixels_per_tile) {
  return ImVec2(
      origin.x + static_cast<float>((static_cast<double>(uv.x) - bounds.min_u) *
                                    pixels_per_tile),
      origin.y + static_cast<float>((bounds.max_v - static_cast<double>(uv.y)) *
                                    pixels_per_tile));
}

}  // namespace

void UVEditorWindow::CollectMeshes(Entity entity,
                                   std::vector<MeshEntry>& meshes,
                                   std::unordered_set<Entity>& visited) const {
  ECS& world = ECS::Main();
  if (!world.Reg().valid(entity) || !visited.insert(entity).second)
    return;

  const auto* transform = world.Reg().try_get<TransformComponent>(entity);
  if (!transform)
    return;

  if (const auto* renderer =
          world.Reg().try_get<MeshRendererComponent>(entity);
      renderer && renderer->enabled_ && renderer->mesh_ &&
      renderer->mesh_->UVCount() > 0) {
    std::string label =
        transform->name_.empty() ? "Mesh" : transform->name_;
    label += " / Mesh " + std::to_string(renderer->mesh_index_);
    meshes.push_back({renderer->mesh_, std::move(label)});
  }
  for (Entity child : transform->children_)
    CollectMeshes(child, meshes, visited);
}

void UVEditorWindow::Render() {
  if (ImGuiWindow* viewport = ImGui::FindWindowByName("Viewport");
      viewport && viewport->DockId != 0)
    ImGui::SetNextWindowDockID(viewport->DockId, ImGuiCond_FirstUseEver);
  const bool visible = ImGui::Begin("UV Editor");
  if (!visible) {
    ImGui::End();
    return;
  }

  const EditorState& state = Runtime::State();
  const Entity selected = state.selected_entity;
  if (selected != entt::null && ECS::Main().Reg().valid(selected)) {
    std::vector<MeshEntry> meshes;
    std::unordered_set<Entity> visited;
    CollectMeshes(selected, meshes, visited);
    RenderMeshes(meshes);
  } else if (state.selected_asset != 0) {
    const auto asset = Runtime::Project().Assets().Get(state.selected_asset);
    auto* model = asset ? dynamic_cast<ModelAsset*>(asset.get()) : nullptr;
    if (model) {
      std::vector<MeshEntry> meshes;
      const auto preview_meshes = model->PreviewMeshes();
      for (size_t i = 0; i < preview_meshes.size(); ++i)
        if (preview_meshes[i].mesh && preview_meshes[i].mesh->UVCount() > 0)
          meshes.push_back(
              {preview_meshes[i].mesh,
               asset->GetPath().filename().string() + " / Mesh " +
                   std::to_string(i)});
      RenderMeshes(meshes);
    } else {
      active_mesh_ = nullptr;
      bounds_valid_ = false;
      ImGui::TextDisabled("Select a model asset or entity to inspect its UVs.");
    }
  } else {
    active_mesh_ = nullptr;
    bounds_valid_ = false;
    ImGui::TextDisabled("Select a model asset or entity to inspect its UVs.");
  }
  ImGui::End();
}

void UVEditorWindow::RenderMeshes(const std::vector<MeshEntry>& meshes) {
  if (meshes.empty()) {
    active_mesh_ = nullptr;
    bounds_valid_ = false;
    ImGui::TextDisabled("The selected model has no mesh UV coordinates.");
    return;
  }

  selected_mesh_ = std::min<uint32_t>(
      selected_mesh_, static_cast<uint32_t>(meshes.size() - 1));
  if (active_mesh_ != meshes[selected_mesh_].mesh) {
    active_mesh_ = meshes[selected_mesh_].mesh;
    bounds_valid_ = false;
  }

  if (meshes.size() > 1) {
    if (ImGui::BeginCombo("Mesh", meshes[selected_mesh_].label.c_str())) {
      for (uint32_t i = 0; i < meshes.size(); ++i) {
        const bool current = i == selected_mesh_;
        if (ImGui::Selectable(meshes[i].label.c_str(), current)) {
          selected_mesh_ = i;
          active_mesh_ = meshes[i].mesh;
        }
        if (current)
          ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
  } else {
    ImGui::TextUnformatted(meshes.front().label.c_str());
  }

  const Mesh& mesh = *meshes[selected_mesh_].mesh;
  ImGui::SameLine();
  ImGui::TextDisabled("%u vertices  |  %u triangles", mesh.UVCount(),
                      mesh.IndexCount() / 3);
  if (mesh.UVCount() > 25000 || mesh.IndexCount() / 3 > 50000)
    ImGui::TextDisabled("Dense UV layouts are sampled for display.");

  ImGui::TextDisabled("Read-only UV and UDIM layout.");
  DrawCanvas(mesh);
}

void UVEditorWindow::DrawCanvas(const Mesh& mesh) {
  // UVs are immutable in this viewer, so cache the full-mesh bounds per mesh.
  if (!bounds_valid_)
    bounds_valid_ = GetBounds(mesh, bounds_);
  if (!bounds_valid_) {
    ImGui::TextDisabled("This mesh contains no finite UV coordinates.");
    return;
  }
  const UVEditorBounds& bounds = bounds_;
  const ImVec2 available = ImGui::GetContentRegionAvail();
  const ImVec2 canvas_size(std::max(available.x, 80.0f),
                           std::max(available.y, 80.0f));
  const ImVec2 canvas_min = ImGui::GetCursorScreenPos();
  const ImVec2 canvas_max = canvas_min + canvas_size;

  ImDrawList& draw = *ImGui::GetWindowDrawList();
  draw.AddRectFilled(canvas_min, canvas_max, EditorColor::surface_1);
  draw.PushClipRect(canvas_min, canvas_max, true);

  const double tile_width = bounds.max_u - bounds.min_u;
  const double tile_height = bounds.max_v - bounds.min_v;
  const double pixels_per_tile =
      std::min(static_cast<double>(canvas_size.x - 24.0f) / tile_width,
               static_cast<double>(canvas_size.y - 24.0f) / tile_height);
  if (!(pixels_per_tile > 0.0) || !std::isfinite(pixels_per_tile)) {
    draw.PopClipRect();
    return;
  }

  const ImVec2 origin(
      canvas_min.x + static_cast<float>(
                         (canvas_size.x - tile_width * pixels_per_tile) * 0.5),
      canvas_min.y + static_cast<float>(
                         (canvas_size.y - tile_height * pixels_per_tile) * 0.5));
  const ImVec2 grid_max(
      origin.x + static_cast<float>(tile_width * pixels_per_tile),
      origin.y + static_cast<float>(tile_height * pixels_per_tile));

  const bool safe_grid =
      tile_width <= 128.0f && tile_height <= 128.0f &&
      std::abs(bounds.min_u) <= 1000000.0f &&
      std::abs(bounds.max_u) <= 1000000.0f &&
      std::abs(bounds.min_v) <= 1000000.0f &&
      std::abs(bounds.max_v) <= 1000000.0f;
  if (safe_grid) {
    const int min_u = static_cast<int>(bounds.min_u);
    const int max_u = static_cast<int>(bounds.max_u);
    const int min_v = static_cast<int>(bounds.min_v);
    const int max_v = static_cast<int>(bounds.max_v);
    const bool show_tile_labels = tile_width * tile_height <= 256.0f;
    if (show_tile_labels) {
      for (int v = min_v; v < max_v; ++v)
        for (int u = min_u; u < max_u; ++u) {
          const ImVec2 tile_min = ToScreen(glm::vec2(u, v + 1), bounds, origin,
                                           pixels_per_tile);
          const ImVec2 tile_max = ToScreen(glm::vec2(u + 1, v), bounds, origin,
                                           pixels_per_tile);
          if ((u + v) % 2 == 0)
            draw.AddRectFilled(tile_min, tile_max, EditorColor::surface_2);
        }
    }
    for (int u = min_u; u <= max_u; ++u) {
      const ImVec2 at = ToScreen(glm::vec2(u, min_v), bounds, origin,
                                 pixels_per_tile);
      draw.AddLine(ImVec2(at.x, origin.y), ImVec2(at.x, grid_max.y),
                   EditorColor::line_strong);
    }
    for (int v = min_v; v <= max_v; ++v) {
      const ImVec2 at = ToScreen(glm::vec2(min_u, v), bounds, origin,
                                 pixels_per_tile);
      draw.AddLine(ImVec2(origin.x, at.y), ImVec2(grid_max.x, at.y),
                   EditorColor::line_strong);
    }
    if (show_tile_labels) {
      for (int v = min_v; v < max_v; ++v)
        for (int u = min_u; u < max_u; ++u) {
          const ImVec2 tile_min = ToScreen(glm::vec2(u, v + 1), bounds, origin,
                                           pixels_per_tile);
          char label[32];
          if (u >= 0 && u <= 9 && v >= 0)
            std::snprintf(label, sizeof(label), "%d", 1001 + u + v * 10);
          else
            std::snprintf(label, sizeof(label), "U%d V%d", u, v);
          draw.AddText(tile_min + ImVec2(5.0f, 4.0f), EditorColor::text_dim,
                       label);
        }
    }
  } else {
    draw.AddRect(origin, grid_max, EditorColor::line_strong);
  }

  const std::vector<uint32_t>& indices = mesh.Indices();
  const size_t triangle_count = indices.size() / 3;
  const size_t triangle_step =
      std::max<size_t>(1, (triangle_count + 49999) / 50000);
  // Sample large meshes so UV overlays cannot exhaust the editor draw list.
  for (size_t triangle = 0; triangle < triangle_count;
       triangle += triangle_step) {
    const size_t i = triangle * 3;
    const uint32_t a = indices[i];
    const uint32_t b = indices[i + 1];
    const uint32_t c = indices[i + 2];
    if (a >= mesh.UVCount() || b >= mesh.UVCount() || c >= mesh.UVCount())
      continue;
    const glm::vec2 ua = mesh.UV(a);
    const glm::vec2 ub = mesh.UV(b);
    const glm::vec2 uc = mesh.UV(c);
    if (!Finite(ua) || !Finite(ub) || !Finite(uc))
      continue;
    const ImVec2 pa = ToScreen(ua, bounds, origin, pixels_per_tile);
    const ImVec2 pb = ToScreen(ub, bounds, origin, pixels_per_tile);
    const ImVec2 pc = ToScreen(uc, bounds, origin, pixels_per_tile);
    draw.AddLine(pa, pb, IM_COL32(105, 157, 21, 200));
    draw.AddLine(pb, pc, IM_COL32(105, 157, 21, 200));
    draw.AddLine(pc, pa, IM_COL32(105, 157, 21, 200));
  }

  const size_t point_count = mesh.UVCount();
  const size_t point_step = std::max<size_t>(1, (point_count + 24999) / 25000);
  for (size_t i = 0; i < point_count; i += point_step) {
    const glm::vec2 uv = mesh.UV(static_cast<uint32_t>(i));
    if (!Finite(uv))
      continue;
    const ImVec2 point = ToScreen(uv, bounds, origin, pixels_per_tile);
    draw.AddCircleFilled(point, 2.5f, EditorColor::text_bright);
  }

  draw.PopClipRect();
}
