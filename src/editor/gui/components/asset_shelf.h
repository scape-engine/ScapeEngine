#ifndef ASSET_SHELF_H
#define ASSET_SHELF_H

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "editor/gui/components/image_texture.h"
#include "engine/content/image_data.h"

// A drawer of one kind of asset, as Blender's asset shelf: the project's
// files of its extensions as named thumbnails, a search, New (its
// templates', beside the open one), and per asset Rename, Duplicate and
// Delete (to the Recycle Bin, asked first). A panel draws it in the space
// it gives and opens what is clicked
class AssetShelf {
public:
  struct Options {
    std::vector<std::string> extensions;
    // AssetTemplates' names for New; more than one: New asks which
    std::vector<const char*> new_templates;
    // A file's thumbnail (absolute path); invalid: its kind's icon
    std::function<Content::ImageData(const std::filesystem::path&)> thumbnail;
  };
  explicit AssetShelf(Options options);
  ~AssetShelf();

  // The shelf, `open` (project-relative) marked; the asset clicked or just
  // made, else empty
  std::string Draw(const std::string& open);
  // Its thumbnail made again (it was saved)
  void Refresh(const std::string& path);

private:
  struct Thumbnail;

  void Scan();
  void DrawMenu();
  void DrawDeletePrompt();
  bool Rename(const std::string& path, const std::string& name);

  Options options_;
  std::vector<std::string> files_;  // project-relative, sorted
  double scanned_at_ = -1.0;
  std::unordered_map<std::string, std::unique_ptr<Thumbnail>> thumbnails_;
  char search_[64] = "";
  std::string menu_for_;
  std::string renaming_;
  char rename_[128] = "";
  bool rename_focus_ = false;
  std::string deleting_;
  bool delete_asked_ = false;
  std::string made_;  // made or duplicated this frame: opened
};

#endif  // ASSET_SHELF_H
