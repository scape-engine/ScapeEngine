#ifndef TEXTURE_ARRAY_PANEL_H
#define TEXTURE_ARRAY_PANEL_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <boost/signals2/connection.hpp>

#include "editor/gui/components/image_texture.h"
#include "editor/gui/window_base.h"
#include "engine/content/loaders/texture_array_loader.h"

// A texture array asset (.texarray, Content::TextureArray) in the right
// container while one is open: its size and its layers in order, each with
// a thumbnail (add, drag to reorder, replace, remove, extract one as a PNG),
// and a large preview of the selected one. Save writes it, and whatever
// reads it (terrain tiles) loads it again. Opened from the asset browser
// (EditorEvents::open_texture_array)
class TextureArrayPanel : public WindowBase {
public:
  TextureArrayPanel();

  void Render() override;
  bool IsOpen() const { return !path_.empty(); }
  // With unsaved edits it asks first
  void Close();

private:
  // A layer as loaded: its image at the array's size and a thumbnail
  struct Layer {
    Content::ImageData image;
    std::string error;
    std::unique_ptr<ImageTexture> thumbnail;
  };

  // `path`: project-relative; with unsaved edits it asks first
  void Open(const std::string& path);
  bool Save();
  bool Dirty() const { return array_ != saved_; }

  // Every layer loaded again (after a size change, a reload or opening)
  void LoadLayers();
  Layer LoadLayer(size_t index) const;
  void DrawLayers();
  void DrawPreview();
  void Extract(size_t index);
  void DrawClosePrompt();

  std::string path_;  // project-relative; empty: none open
  Content::TextureArray array_;
  Content::TextureArray saved_;  // as last read or written
  std::vector<Layer> layers_;    // one per array_.layers
  int selected_ = -1;
  std::string error_;
  std::string adding_;  // the Add Layer field
  ImageTexture preview_;
  int preview_of_ = -1;  // the layer preview_ shows
  uint64_t reloads_ = 0;  // TextureRegistry::Reloads when last loaded

  bool close_asked_ = false;
  std::string next_;  // to open once the open one's edits are dealt with
  boost::signals2::scoped_connection opened_;
};

#endif  // TEXTURE_ARRAY_PANEL_H
