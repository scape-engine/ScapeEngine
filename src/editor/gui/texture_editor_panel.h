#ifndef TEXTURE_EDITOR_PANEL_H
#define TEXTURE_EDITOR_PANEL_H

#include <cstdint>
#include <string>

#include <boost/signals2/connection.hpp>

#include "editor/gui/components/asset_shelf.h"
#include "editor/gui/components/image_texture.h"
#include "editor/gui/graph/field_graph_view.h"
#include "editor/gui/window_base.h"

// Texture assets (.texture, PCG::TextureGraph) as Blender's and Substance's
// node texture editors: the project's textures on a shelf (left), the
// open one's graph (centre, a FieldGraphView, its previews over the UV
// square) and the texture as it bakes (right). Save writes the asset and
// its size. Opened from the shelf or the asset browser
// (EditorEvents::open_texture), in the bottom panels
// TODO: the texture on a sphere, cube or plane (AssetPreview), and the
// materials and planets using it made again on Save
class TextureEditorPanel : public WindowBase {
public:
  TextureEditorPanel();

  void Render() override;

private:
  // `texture`: project-relative; with unsaved edits it asks first
  void Open(const std::string& texture);
  bool Save();
  void Close();

  void DrawToolbar();
  void DrawPreview();
  void DrawClosePrompt();

  FieldGraphView view_;
  AssetShelf shelf_;
  std::string path_;  // project-relative; empty: none open
  std::string error_;  // why it can't be saved
  int width_ = 512;
  int height_ = 512;
  bool size_edited_ = false;
  ImageTexture preview_;
  uint64_t baked_version_ = UINT64_MAX;
  std::string bake_error_;
  bool close_asked_ = false;
  std::string next_;  // to open once the open one's edits are dealt with
  boost::signals2::scoped_connection opened_;
};

#endif  // TEXTURE_EDITOR_PANEL_H
