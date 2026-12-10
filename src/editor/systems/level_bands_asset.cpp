#include "level_bands_asset.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>

#include "editor/gui/components/im_components.h"
#include "editor/gui/components/inspectable_components.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/renderer/icons/icon_loader.h"

LevelBandsAsset::Kind LevelBandsAsset::Of() const {
  const std::string extension = GetPath().extension().string();
  return extension == ".levelladder" ? Kind::Ladder
         : extension == ".levelmask" ? Kind::Mask
                                     : Kind::Bands;
}

nlohmann::json LevelBandsAsset::Json() const {
  switch (Of()) {
    case Kind::Ladder: return LevelBands::Write(ladder_);
    case Kind::Mask: return LevelBands::Write(mask_);
    case Kind::Bands: break;
  }
  return LevelBands::Write(bands_);
}

void LevelBandsAsset::OnDefaultLoad(const std::filesystem::path& meta_path) {
  ladder_ = {};
  mask_ = {};
  bands_ = {};
  error_.clear();
  std::ifstream file(Runtime::Project().AbsolutePath(GetPath()));
  const nlohmann::json in =
      file ? nlohmann::json::parse(file, nullptr, false) : nlohmann::json();
  if (!in.is_object()) {
    error_ = file ? "not a JSON object" : "can't open it";
    return;
  }
  LevelBands::Read(in, ladder_);
  LevelBands::Read(in, mask_);
  LevelBands::Read(in, bands_);
}

void LevelBandsAsset::OnReload() {
  OnDefaultLoad({});
}

void LevelBandsAsset::DrawInspectorUI() {
  if (!error_.empty()) {
    IMComponents::HelpBox("Can't read this file: " + error_,
                          IMComponents::Message::Error);
    return;
  }
  const nlohmann::json before = Json();
  switch (Of()) {
    case Kind::Ladder: DrawLadder(); break;
    case Kind::Mask: DrawMask(); break;
    case Kind::Bands: DrawBands(); break;
  }
  pending_ |= Json() != before;
  if (pending_ && !ImGui::IsAnyItemActive()) {
    pending_ = false;
    std::ofstream(Runtime::Project().AbsolutePath(GetPath()),
                  std::ios::binary)
        << Json().dump(2);
    LevelBands::Changed();
  }
}

void LevelBandsAsset::DrawLadder() {
  using namespace InspectableComponents;
  if (!BeginSection("Ladder", true))
    return;
  IMComponents::HelpBox(
      "How far each level loads round the viewer, in cells of that level "
      "(used by Rings selection). Levels count from the finest, 0");
  static const char* const shapes[] = {"Round", "Square"};
  int shape = static_cast<int>(ladder_.shape);
  if (IMComponents::Choice("Ring Shape", shape, shapes, 2,
                           "Round: the cells within the reach; Square: the "
                           "(2 x reach)^2 cells nearest the cell below the "
                           "viewer, ring by ring, side middles before "
                           "corners"))
    ladder_.shape = static_cast<LevelBands::Ladder::Shape>(shape);
  const bool square = ladder_.shape == LevelBands::Ladder::Shape::Square;
  IMComponents::BeginDisabledIf(square, "Round shape (Square always centres "
                                        "on the ground below the viewer)");
  static const char* const centres[] = {"Viewer", "Ground Below Viewer"};
  int centre = static_cast<int>(ladder_.centre);
  if (IMComponents::Choice("Ring Centre", centre, centres, 2,
                           "Viewer: rings reach the ground only near it; "
                           "Ground Below Viewer: they stay under it at any "
                           "height"))
    ladder_.centre = static_cast<LevelBands::Ladder::Centre>(centre);
  IMComponents::EndDisabledIf();
  IMComponents::BeginDisabledIf(!square, "Square shape");
  int most = ladder_.most_cells;
  if (IMComponents::Slider("Most Cells Per Level", most, 0, 100000,
                           "The most cells a Square level takes; 0: no "
                           "limit"))
    ladder_.most_cells = std::max(most, 0);
  IMComponents::EndDisabledIf();
  int remove = -1;
  for (size_t level = 0; level < ladder_.reach.size(); ++level) {
    ImGui::PushID(static_cast<int>(level));
    IMComponents::Drag("Level " + std::to_string(level) + " Reach",
                       ladder_.reach[level], 0.1f, 0.0f, 1.0e6f, "%.1f",
                       "Cells of this level loaded round the viewer; 0: none");
    if (level + 1 == ladder_.reach.size() && ImGui::SmallButton("Remove Level"))
      remove = static_cast<int>(level);
    ImGui::PopID();
  }
  if (remove >= 0)
    ladder_.reach.pop_back();
  if (ImGui::SmallButton("Add Level"))
    ladder_.reach.push_back(ladder_.reach.empty() ? 1.0f
                                                  : ladder_.reach.back());
  EndSection();
}

void LevelBandsAsset::DrawMask() {
  using namespace InspectableComponents;
  if (!BeginSection("Mask", true))
    return;
  IMComponents::HelpBox(
      "Per level, from the finest (0): whether it streams, and whether its "
      "cells hide the coarser streamed level once they cover it (Rings "
      "selection; Split's levels never overlap)");
  const size_t levels =
      std::max(mask_.streamed.size(), mask_.replaces_parent.size());
  mask_.streamed.resize(levels, false);
  mask_.replaces_parent.resize(levels, false);
  for (size_t level = 0; level < levels; ++level) {
    ImGui::PushID(static_cast<int>(level));
    bool streamed = mask_.streamed[level];
    bool replaces = mask_.replaces_parent[level];
    IMComponents::Label("Level " + std::to_string(level));
    if (IMComponents::Input("Streamed", streamed, "It loads"))
      mask_.streamed[level] = streamed;
    IMComponents::BeginDisabledIf(!streamed, "the level streaming");
    if (IMComponents::Input("Replaces Parent", replaces,
                            "Its cells hide the coarser streamed cell they "
                            "cover"))
      mask_.replaces_parent[level] = replaces;
    IMComponents::EndDisabledIf();
    ImGui::PopID();
  }
  if (ImGui::SmallButton("Add Level")) {
    mask_.streamed.push_back(false);
    mask_.replaces_parent.push_back(false);
  }
  if (levels > 0) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Remove Level")) {
      mask_.streamed.pop_back();
      mask_.replaces_parent.pop_back();
    }
  }
  if (mask_.Finest() < 0)
    IMComponents::HelpBox("No level streams: nothing loads in its bands",
                          IMComponents::Message::Warning);
  EndSection();
}

// A range end: a number, or open (infinite) while `open` is on
static void _End(const char* label, const char* open_label, float& value,
                 float infinite) {
  bool open = std::isinf(value);
  if (IMComponents::Input(open_label, open, "No limit on this side")) {
    value = open ? infinite : 0.0f;
  }
  IMComponents::BeginDisabledIf(open, "a limit on this side");
  if (!open)
    IMComponents::Drag(label, value, 10.0f, -1.0e9f, 1.0e9f, "%.1f",
                       "In the band set's measure");
  IMComponents::EndDisabledIf();
}

void LevelBandsAsset::DrawBands() {
  using namespace InspectableComponents;
  constexpr float inf = std::numeric_limits<float>::infinity();
  if (BeginSection("Band Set", true)) {
    int measure = static_cast<int>(bands_.measure);
    if (IMComponents::Choice("Measure", measure, LevelBands::kMeasureNames, 3,
                             "What the bands' ranges measure, from the "
                             "viewer"))
      bands_.measure = static_cast<LevelBands::Measure>(measure);
    IMComponents::Slider("Cover Share", bands_.cover_share, 0.01f, 1.0f,
                         "%.2f",
                         "The share of a cell's finer children that must "
                         "show before they hide it");
    IMComponents::Input("Hide Unreplacing", bands_.hide_unreplacing,
                        "Loaded levels show only while their mask lets them "
                        "replace their parent (the coarsest's: what draws "
                        "beyond, e.g. a far planet); the others load hidden "
                        "for a later band. Off: every loaded level shows");
    EndSection();
  }
  static const IMComponents::AssetKind mask_kind = {
      "Level Mask", ICON_FA_LAYER_GROUP, {".levelmask"}};
  int remove = -1, raise = -1;
  for (size_t i = 0; i < bands_.bands.size(); ++i) {
    LevelBands::Band& band = bands_.bands[i];
    ImGui::PushID(static_cast<int>(i));
    const std::string title =
        (band.name.empty() ? "Band " + std::to_string(i + 1) : band.name) +
        "###Band";
    if (BeginSection(title)) {
      IMComponents::InputText("Name", band.name);
      IMComponents::AssetField(
          "Mask", band.mask, mask_kind,
          [] { return Runtime::Project().Files(mask_kind.extensions); },
          "The levels it streams; swap it for another mask freely");
      if (!band.mask.empty() &&
          !std::filesystem::exists(
              Runtime::Project().AbsolutePath(band.mask)))
        IMComponents::HelpBox("The mask file isn't there",
                              IMComponents::Message::Warning);
      _End("From", "No Lower End", band.from, -inf);
      _End("To", "No Upper End", band.to, inf);
      IMComponents::Drag("Margin", band.margin, 1.0f, 0.0f, 1.0e9f, "%.1f",
                         "Once in, it holds until the measure is this far "
                         "past its range, so it doesn't flicker at an edge");
      IMComponents::Label("Gates (all must hold before it starts)");
      int remove_gate = -1;
      for (size_t g = 0; g < band.gates.size(); ++g) {
        LevelBands::Gate& gate = band.gates[g];
        ImGui::PushID(static_cast<int>(g));
        IMComponents::Input("Level", gate.level, 0.1f,
                            "The level the gate looks at");
        gate.level = std::max(gate.level, 0);
        static const char* const kinds[] = {"Ready", "Idle"};
        int kind = static_cast<int>(gate.kind);
        if (IMComponents::Choice("Needs", kind, kinds, 2,
                                 "Ready: all its wanted cells loaded and "
                                 "shown; Idle: none of it loaded"))
          gate.kind = static_cast<LevelBands::Gate::Kind>(kind);
        if (ImGui::SmallButton("Remove Gate"))
          remove_gate = static_cast<int>(g);
        ImGui::PopID();
      }
      if (remove_gate >= 0)
        band.gates.erase(band.gates.begin() + remove_gate);
      if (ImGui::SmallButton("Add Gate"))
        band.gates.push_back({});
      if (ImGui::SmallButton("Remove Band"))
        remove = static_cast<int>(i);
      if (i > 0) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Move Up"))
          raise = static_cast<int>(i);
      }
      EndSection();
    }
    ImGui::PopID();
  }
  if (remove >= 0)
    bands_.bands.erase(bands_.bands.begin() + remove);
  else if (raise > 0)
    std::swap(bands_.bands[raise], bands_.bands[raise - 1]);
  if (ImGui::SmallButton("Add Band")) {
    LevelBands::Band band;
    band.from = bands_.bands.empty() ? -inf : bands_.bands.back().to;
    band.to = inf;
    if (std::isinf(band.from) && band.from > 0.0f)
      band.from = 0.0f;
    bands_.bands.push_back(band);
  }
  for (const std::string& problem : LevelBands::Check(bands_))
    IMComponents::HelpBox(problem, IMComponents::Message::Warning);
}

uint32_t LevelBandsAsset::GetIcon() const {
  return IconLoader::GetIconHandle("file");
}
