#include "tile_set_panel.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

#include "editor/events.h"
#include "editor/gui/icons/asset_icons.h"
#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
#include "engine/ecs/components/volume_component.h"
#include "engine/ecs/world.h"
#include "engine/pcg/generator_resource.h"
#include "engine/pcg/points/spawner_generator.h"

namespace {

constexpr const char* kFaceLabels[Math::kTileFaces] = {
    "+X", "-X", "Top (+Y)", "Bottom (-Y)", "+Z", "-Z"};
constexpr const char* kTurns[] = {"None", "Half Turns", "Quarter Turns"};

// Every socket the set names, sorted
std::vector<std::string> _Sockets(const PCG::TileSetFile& file) {
  std::vector<std::string> sockets;
  const auto add = [&](const std::string& s) {
    if (!s.empty() && std::find(sockets.begin(), sockets.end(), s) ==
                          sockets.end())
      sockets.push_back(s);
  };
  for (const Math::Tile& tile : file.set.tiles)
    for (const std::string& s : tile.sockets)
      add(s);
  for (const auto& [a, b] : file.set.pairs) {
    add(a);
    add(b);
  }
  for (const std::string& s : file.set.boundary)
    add(s);
  std::sort(sockets.begin(), sockets.end());
  return sockets;
}

ImU32 _TileColour(int tile) {
  float r, g, b;
  ImGui::ColorConvertHSVtoRGB(std::fmod(tile * 0.618034f, 1.0f), 0.45f, 0.85f,
                              r, g, b);
  return ImGui::GetColorU32(ImVec4(r, g, b, 1.0f));
}

}  // namespace

TileSetPanel::TileSetPanel() {
  opened_ = EditorEvents::open_tile_set.connect(
      [this](const std::string& path) { Open(path); });
}

void TileSetPanel::Open(const std::string& path) {
  if (path == path_)
    return;
  if (IsOpen() && Dirty()) {
    next_ = path;
    close_asked_ = true;
    return;
  }
  PCG::TileSetFile file;
  std::string error;
  if (!PCG::LoadTileSet(Runtime::Project().AbsolutePath(path), file, error)) {
    Logger::getInstance().Log(LogLevel::Error, "[TileSet] " + error);
    return;
  }
  path_ = path;
  file_ = std::move(file);
  saved_ = PCG::WriteTileSet(file_);
  error_.clear();
  preview_stale_ = true;
}

void TileSetPanel::Close() {
  if (Dirty()) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  file_ = {};
  error_.clear();
}

bool TileSetPanel::Save() {
  if (!PCG::SaveTileSet(Runtime::Project().AbsolutePath(path_), file_,
                        error_))
    return false;
  error_.clear();
  saved_ = PCG::WriteTileSet(file_);
  // The spawners solving it make their points again
  for (auto [entity, volume] : ECS::Main().View<VolumeComponent>().each()) {
    auto resource =
        EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
            volume.generator_id);
    auto* spawner =
        resource ? dynamic_cast<PCG::SpawnerGenerator*>(resource->Get())
                 : nullptr;
    auto* source = spawner ? dynamic_cast<PCG::TileSolverSource*>(
                                 spawner->source.get())
                           : nullptr;
    if (source && source->tile_set == path_)
      volume.dirty = true;
  }
  return true;
}

bool TileSetPanel::DrawSocket(const char* label, std::string& socket,
                              const char* tooltip) {
  return IMComponents::Pick(
      label, socket, [this] { return _Sockets(file_); }, "type a new socket",
      tooltip, "None", "No sockets yet: type one and press Enter");
}

// True when an edit was made; a removed tile is gone on return
bool TileSetPanel::DrawTile(size_t index) {
  static const IMComponents::AssetKind kModel = {
      "None", ICON_FA_CUBE,
      EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Model)};
  Math::Tile& tile = file_.set.tiles[index];
  std::string& model = file_.models[index];
  bool edited = false;
  ImGui::PushID(static_cast<int>(index));
  const std::string title =
      (tile.name.empty() ? std::string("(unnamed)") : tile.name) + "###tile";
  ImGui::PushStyleColor(ImGuiCol_Header, _TileColour(static_cast<int>(index)) &
                                             IM_COL32(255, 255, 255, 90));
  const bool open = ImGui::CollapsingHeader(title.c_str());
  ImGui::PopStyleColor();
  if (open) {
    edited |= IMComponents::InputText("Name", tile.name, "",
                                      "Shown in the preview and given to its "
                                      "points (attribute \"tile\")");
    edited |= IMComponents::AssetField(
        "Model", model, kModel,
        [] { return Runtime::Project().Files(kModel.extensions); },
        "What a spawner places in its cells: a model file, a procmodel "
        "(procmodel:<descriptor>) or a primitive (primitive:cube); none: "
        "nothing, as air");
    edited |= IMComponents::Drag("Weight", tile.weight, 0.05f, 0.0f, 1000.0f,
                                 "%.2f",
                                 "How often it's picked against the others; "
                                 "its turns share it");
    int turns = static_cast<int>(tile.turns);
    if (IMComponents::Choice("Turns", turns, kTurns, 3,
                             "The turns round y it may also take, sockets "
                             "turning with it")) {
      tile.turns = static_cast<Math::TileTurns>(turns);
      edited = true;
    }
    for (int f = 0; f < Math::kTileFaces; ++f)
      edited |= DrawSocket(kFaceLabels[f], tile.sockets[f],
                           "It meets a neighbour whose facing socket is the "
                           "same, or paired with it below");
    if (ImGui::Button(ICON_FA_TRASH " Remove Tile")) {
      file_.set.tiles.erase(file_.set.tiles.begin() + index);
      file_.models.erase(file_.models.begin() + index);
      edited = true;
    }
  }
  ImGui::PopID();
  return edited;
}

void TileSetPanel::DrawPreview() {
  IMComponents::SectionTitle("Preview");
  bool changed = IMComponents::Row(
      "Size",
      [&] {
        if (!ImGui::InputInt3("##preview_size", &preview_size_.x,
                              ImGuiInputTextFlags_EnterReturnsTrue))
          return false;
        preview_size_ =
            glm::clamp(preview_size_, glm::ivec3(1), glm::ivec3(64, 8, 64));
        return true;
      },
      "Cells across x, up y and across z (at most 64 x 8 x 64)");
  changed |= IMComponents::Row(
      "Seed",
      [&] {
        ImGui::InputScalar("##preview_seed", ImGuiDataType_U64, &preview_seed_);
        return ImGui::IsItemDeactivatedAfterEdit();
      },
      "The preview's seed; a spawner's source has its own");
  ImGui::SameLine();
  if (ImGui::SmallButton(ICON_FA_DICE " Next")) {
    ++preview_seed_;
    changed = true;
  }
  if (changed)
    preview_stale_ = true;
  if (preview_stale_) {
    preview_stale_ = false;
    preview_error_.clear();
    if (!Math::SolveTiles(file_.set, preview_size_, preview_seed_, {},
                          preview_, preview_error_))
      preview_ = {};
  }
  if (!preview_error_.empty()) {
    IMComponents::HelpBox(preview_error_, IMComponents::Message::Warning);
    return;
  }
  IMComponents::BeginDisabledIf(preview_.size.y < 2, "Size: more than 1 up y");
  IMComponents::Slider("Layer", preview_layer_, 0,
                       std::max(0, preview_.size.y - 1),
                       "The layer seen from above");
  IMComponents::EndDisabledIf();
  preview_layer_ = std::clamp(preview_layer_, 0, std::max(0, preview_.size.y - 1));

  // From above: x to the right, z down; a tick shows each tile's own +x
  const float side = std::clamp(
      ImGui::GetContentRegionAvail().x / std::max(1, preview_.size.x), 4.0f,
      32.0f);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList& draw = *ImGui::GetWindowDrawList();
  const ImVec2 mouse = ImGui::GetMousePos();
  for (int z = 0; z < preview_.size.z; ++z)
    for (int x = 0; x < preview_.size.x; ++x) {
      const Math::TileCell& cell = preview_.at({x, preview_layer_, z});
      const ImVec2 lo(origin.x + x * side, origin.y + z * side);
      const ImVec2 hi(lo.x + side - 1.0f, lo.y + side - 1.0f);
      const bool air = cell.tile < 0 || file_.models[cell.tile].empty();
      draw.AddRectFilled(lo, hi,
                         air ? IM_COL32(40, 40, 40, 255)
                             : _TileColour(cell.tile));
      static constexpr ImVec2 kAxis[4] = {
          {1.0f, 0.0f}, {0.0f, -1.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}};
      const ImVec2 c((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
      const ImVec2 axis = kAxis[cell.turn & 3];
      draw.AddLine(c, ImVec2(c.x + axis.x * side * 0.4f,
                             c.y + axis.y * side * 0.4f),
                   IM_COL32(0, 0, 0, 160));
      if (cell.tile >= 0 && mouse.x >= lo.x && mouse.x < hi.x &&
          mouse.y >= lo.y && mouse.y < hi.y && ImGui::IsWindowHovered())
        ImGui::SetTooltip("%s, %d quarter turn(s)\ncell %d, %d, %d",
                          file_.set.tiles[cell.tile].name.c_str(), cell.turn,
                          x, preview_layer_, z);
    }
  ImGui::Dummy(ImVec2(side * preview_.size.x, side * preview_.size.z));
}

void TileSetPanel::Render() {
  const bool visible = ImGui::Begin("Tile Set", nullptr);
  if (!visible || !IsOpen()) {
    if (visible)
      IMComponents::Label("Open a .tileset from the asset browser",
                          EditorColor::text_dim);
    DrawClosePrompt();
    ImGui::End();
    return;
  }
  IMComponents::SectionTitle(
      (std::filesystem::path(path_).stem().string() + (Dirty() ? " *" : ""))
          .c_str());
  ImGui::BeginDisabled(!Dirty());
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save"))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip("Write the tile set; spawners solving it rebuild");
  if (!error_.empty())
    IMComponents::HelpBox(error_, IMComponents::Message::Error);

  bool edited = false;
  IMComponents::SectionTitle("Tiles");
  if (file_.set.tiles.empty())
    IMComponents::HelpBox("No tiles: nothing can fill a grid",
                          IMComponents::Message::Warning);
  for (size_t i = 0; i < file_.set.tiles.size(); ++i)
    edited |= DrawTile(i);
  if (ImGui::Button(ICON_FA_PLUS " Add Tile")) {
    file_.set.tiles.push_back({"Tile " +
                               std::to_string(file_.set.tiles.size() + 1)});
    file_.models.emplace_back();
    edited = true;
  }

  IMComponents::SectionTitle("Socket Pairs");
  IMComponents::Label("Sockets that meet besides matching ones",
                      EditorColor::text_dim);
  for (size_t i = 0; i < file_.set.pairs.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    auto& [a, b] = file_.set.pairs[i];
    edited |= DrawSocket("Socket", a, "");
    edited |= DrawSocket("Meets", b, "Either way round");
    if (ImGui::SmallButton(ICON_FA_TRASH " Remove Pair")) {
      file_.set.pairs.erase(file_.set.pairs.begin() + i);
      edited = true;
      ImGui::PopID();
      break;
    }
    ImGui::Separator();
    ImGui::PopID();
  }
  if (ImGui::Button(ICON_FA_PLUS " Add Pair")) {
    file_.set.pairs.emplace_back();
    edited = true;
  }

  IMComponents::SectionTitle("Grid Edges");
  IMComponents::Label("The socket each side of the grid meets; none: any",
                      EditorColor::text_dim);
  ImGui::PushID("boundary");
  for (int f = 0; f < Math::kTileFaces; ++f)
    edited |= DrawSocket(kFaceLabels[f], file_.set.boundary[f],
                         "Tiles on this side face it");
  ImGui::PopID();

  if (edited)
    preview_stale_ = true;
  DrawPreview();
  DrawClosePrompt();
  ImGui::End();
}

void TileSetPanel::DrawClosePrompt() {
  if (std::exchange(close_asked_, false))
    ImGui::OpenPopup("Unsaved Tile Set");
  if (!ImGui::BeginPopupModal("Unsaved Tile Set", nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::TextUnformatted(("Save the changes to " + path_ + "?").c_str());
  const auto then = [this] {
    const std::string next = std::exchange(next_, {});
    if (next.empty())
      Close();
    else
      Open(next);
  };
  if (ImGui::Button("Save")) {
    if (Save())
      then();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard")) {
    saved_ = PCG::WriteTileSet(file_);
    then();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    next_.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
