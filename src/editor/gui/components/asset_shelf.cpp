#include "asset_shelf.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include <imgui.h>

#include "editor/gui/components/im_components.h"
#include "editor/gui/icons/asset_icons.h"
#include "editor/gui/modals/popup_menu.h"
#include "editor/gui/styles/editor_styles.h"
#include "editor/project/asset_templates.h"
#include "editor/project/trash.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/core/logger.h"

namespace {

constexpr float kTile = 72.0f;  // a thumbnail's side
constexpr double kRescan = 2.0;  // seconds between looks at the project

std::string _Lower(std::string text) {
  for (char& c : text)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

// `stem`, else "<stem> 2", ... : the first not in `folder`
std::filesystem::path _Free(const std::filesystem::path& folder,
                            const std::string& stem,
                            const std::string& extension) {
  std::filesystem::path path = folder / (stem + extension);
  for (int n = 2; std::filesystem::exists(path); ++n)
    path = folder / (stem + " " + std::to_string(n) + extension);
  return path;
}

}  // namespace

struct AssetShelf::Thumbnail {
  ImageTexture image;
  std::filesystem::file_time_type time;
  bool made = false;
};

AssetShelf::AssetShelf(Options options) : options_(std::move(options)) {}

AssetShelf::~AssetShelf() = default;

void AssetShelf::Refresh(const std::string& path) {
  thumbnails_.erase(path);
}

void AssetShelf::Scan() {
  scanned_at_ = ImGui::GetTime();
  files_ = Runtime::Project().Files(options_.extensions);
  // Gone files take their thumbnails with them
  for (auto it = thumbnails_.begin(); it != thumbnails_.end();)
    it = std::binary_search(files_.begin(), files_.end(), it->first)
             ? std::next(it)
             : thumbnails_.erase(it);
}

std::string AssetShelf::Draw(const std::string& open) {
  made_.clear();
  if (scanned_at_ < 0.0 || ImGui::GetTime() - scanned_at_ > kRescan)
    Scan();

  // New, and the search
  const auto make = [&](const char* name) {
    if (const AssetTemplates::Template* kind = AssetTemplates::Find(name)) {
      const std::filesystem::path folder =
          open.empty() ? Runtime::Project().AbsolutePath("")
                       : Runtime::Project().AbsolutePath(open).parent_path();
      made_ = AssetTemplates::Create(*kind, folder);
      Scan();
    }
  };
  if (ImGui::Button(ICON_FA_PLUS " New")) {
    if (options_.new_templates.size() == 1)
      make(options_.new_templates[0]);
    else
      ImGui::OpenPopup("##shelf_new");
  }
  if (ImGui::BeginPopup("##shelf_new")) {
    for (const char* name : options_.new_templates)
      if (ImGui::MenuItem(name))
        make(name);
    ImGui::EndPopup();
  }
  IMComponents::Tooltip("A new one beside the open one (else in the "
                        "project's folder)");
  ImGui::SameLine();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  IMComponents::SearchField(
      *ImGui::GetWindowDrawList(), "##shelf_search", search_, sizeof(search_),
      at, ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight()),
      "Search...");
  ImGui::NewLine();

  std::string clicked;
  ImGui::BeginChild("##shelf");
  const std::string query = _Lower(search_);
  const ImGuiStyle& style = ImGui::GetStyle();
  const float text = ImGui::GetTextLineHeightWithSpacing();
  const int columns = std::max(
      1, static_cast<int>((ImGui::GetContentRegionAvail().x +
                           style.ItemSpacing.x) /
                          (kTile + style.ItemSpacing.x)));
  bool made_one = false;  // a thumbnail a frame, so none stalls
  int shown = 0;
  for (const std::string& path : files_) {
    const std::filesystem::path file(path);
    const std::string name = file.stem().string();
    if (!query.empty() && _Lower(name).find(query) == std::string::npos)
      continue;
    if (shown++ % columns != 0)
      ImGui::SameLine();
    ImGui::PushID(path.c_str());
    ImGui::BeginGroup();
    const ImVec2 min = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable("##tile", path == open, 0,
                          ImVec2(kTile, kTile + text)))
      clicked = path;
    IMComponents::Tooltip(path);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
      menu_for_ = path;
      PopupMenu::Open();
    }

    // Its thumbnail, made again once the file changes
    auto& thumbnail = thumbnails_[path];
    if (!thumbnail)
      thumbnail = std::make_unique<Thumbnail>();
    std::error_code error;
    const auto time = std::filesystem::last_write_time(
        Runtime::Project().AbsolutePath(path), error);
    if ((!thumbnail->made || time != thumbnail->time) && !made_one &&
        options_.thumbnail) {
      made_one = true;
      thumbnail->made = true;
      thumbnail->time = time;
      const Content::ImageData image =
          options_.thumbnail(Runtime::Project().AbsolutePath(path));
      if (image.Valid() && image.format == Content::ImageFormat::RGBA8) {
        std::vector<uint32_t> pixels(static_cast<size_t>(image.width) *
                                     image.height);
        std::memcpy(pixels.data(), image.pixels.data(),
                    std::min(pixels.size() * 4, image.pixels.size()));
        thumbnail->image.Set(image.width, image.height, pixels);
      }
    }
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const ImVec2 image_max(min.x + kTile, min.y + kTile);
    if (thumbnail->image.Valid()) {
      draw.AddImage(thumbnail->image.Id(), min, image_max);
      draw.AddRect(min, image_max,
                   path == open ? EditorColor::accent : EditorColor::line_strong);
    } else {
      draw.AddRectFilled(min, image_max, EditorColor::surface_3, 3.0f);
      const char* icon =
          EditorIcons::GetAssetIconForExtension(file.extension().string());
      const ImVec2 size = ImGui::CalcTextSize(icon);
      draw.AddText({min.x + (kTile - size.x) * 0.5f,
                    min.y + (kTile - size.y) * 0.5f},
                   EditorColor::text_dim, icon);
    }

    // Its name, or the field renaming it
    const ImVec2 name_at(min.x, image_max.y + style.ItemSpacing.y * 0.5f);
    if (renaming_ == path) {
      const ImVec2 cursor = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(name_at);
      ImGui::SetNextItemWidth(kTile);
      if (std::exchange(rename_focus_, false))
        ImGui::SetKeyboardFocusHere();
      const bool entered = ImGui::InputText(
          "##rename", rename_, sizeof(rename_),
          ImGuiInputTextFlags_EnterReturnsTrue |
              ImGuiInputTextFlags_AutoSelectAll);
      if (entered || ImGui::IsItemDeactivated()) {
        if (!ImGui::IsKeyPressed(ImGuiKey_Escape) && Rename(path, rename_))
          Scan();
        renaming_.clear();
      }
      ImGui::SetCursorScreenPos(cursor);
    } else {
      draw.PushClipRect(name_at, {name_at.x + kTile, name_at.y + text}, true);
      draw.AddText(name_at, path == open ? EditorColor::text_bright
                                         : EditorColor::text,
                   name.c_str());
      draw.PopClipRect();
    }
    ImGui::EndGroup();
    ImGui::PopID();
  }
  if (shown == 0)
    IMComponents::Label(files_.empty() ? "None yet: New makes one"
                                       : "None is called that",
                        EditorColor::text_dim);
  DrawMenu();
  ImGui::EndChild();
  DrawDeletePrompt();
  return made_.empty() ? clicked : made_;
}

void AssetShelf::DrawMenu() {
  if (PopupMenu::Begin()) {
    if (PopupMenu::Item(ICON_FA_PENCIL, "Rename")) {
      renaming_ = menu_for_;
      rename_focus_ = true;
      std::snprintf(rename_, sizeof(rename_), "%s",
                    std::filesystem::path(menu_for_).stem().string().c_str());
    }
    if (PopupMenu::Item(ICON_FA_COPY, "Duplicate")) {
      const std::filesystem::path from =
          Runtime::Project().AbsolutePath(menu_for_);
      const std::filesystem::path to =
          _Free(from.parent_path(), from.stem().string(),
                from.extension().string());
      std::error_code error;
      std::filesystem::copy_file(from, to, error);
      if (error) {
        Logger::getInstance().Log(LogLevel::Warning,
                                  "Can't duplicate " + menu_for_ + ": " +
                                      error.message());
      } else {
        made_ = to.lexically_relative(Runtime::Project().AbsolutePath(""))
                    .generic_string();
        Scan();
      }
    }
    if (PopupMenu::Item(ICON_FA_TRASH, "Delete")) {
      deleting_ = menu_for_;
      delete_asked_ = true;
    }
    PopupMenu::End();
  }
  PopupMenu::Pop();
}

bool AssetShelf::Rename(const std::string& path, const std::string& name) {
  if (name.empty() || name.find_first_of("/\\") != std::string::npos)
    return false;
  const std::filesystem::path from = Runtime::Project().AbsolutePath(path);
  const std::filesystem::path to =
      from.parent_path() / (name + from.extension().string());
  if (to == from)
    return false;
  if (std::filesystem::exists(to)) {
    Logger::getInstance().Log(LogLevel::Warning,
                              "Can't rename: " + to.filename().string() +
                                  " already exists");
    return false;
  }
  // The project watcher sees the move and keeps its asset (and .meta), as
  // the asset browser's rename
  // TODO: references to the old path (scenes, materials) aren't updated
  std::error_code error;
  std::filesystem::rename(from, to, error);
  if (error) {
    Logger::getInstance().Log(LogLevel::Warning,
                              "Can't rename " + path + ": " + error.message());
    return false;
  }
  return true;
}

void AssetShelf::DrawDeletePrompt() {
  if (std::exchange(delete_asked_, false))
    ImGui::OpenPopup("Delete##asset_shelf");
  if (!ImGui::BeginPopupModal("Delete##asset_shelf", nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::Text("Delete %s?", deleting_.c_str());
  ImGui::TextUnformatted("It goes to the Recycle Bin.");
  bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);
  if (ImGui::Button("Delete")) {
    close = true;
    const std::filesystem::path file = Runtime::Project().AbsolutePath(deleting_);
    std::vector<std::filesystem::path> paths = {file};
    if (std::filesystem::exists(file.string() + ".meta"))
      paths.push_back(file.string() + ".meta");
    std::string error;
    if (MoveToTrash(paths, error))
      Scan();
    else
      Logger::getInstance().Log(LogLevel::Warning,
                                "Can't delete " + deleting_ + ": " + error);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel"))
    close = true;
  if (close) {
    deleting_.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
