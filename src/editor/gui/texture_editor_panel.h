#ifndef TEXTURE_EDITOR_PANEL_H
#define TEXTURE_EDITOR_PANEL_H

#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <boost/signals2/connection.hpp>

#include "editor/gui/asset_preview.h"
#include "editor/gui/components/asset_shelf.h"
#include "editor/gui/components/image_texture.h"
#include "editor/gui/graph/field_graph_view.h"
#include "editor/gui/window_base.h"
#include "engine/pcg/texture/shader_graph.h"
#include "engine/pcg/texture/texture_graph.h"
#include "engine/renderer/material/material_registry.h"

class Mesh;

// Texture assets (.texture, PCG::TextureGraph) edited as Blender's
// shading workspace: one window (Texture Editor, floating or docked) with
// the graph on the left and a sidebar on the right: the result, flat or on
// a sphere, cube or plane in the asset preview's frame, then the texture's
// size and format, its exposed inputs and the selected node (Blender's
// N panel). Every edit shows at once: in the window, on the shelf and on
// whatever in the scene uses it (TextureRegistry::Show); Save writes the
// asset. The Properties tab (TexturePanel) holds the project's textures on
// a shelf, as Blender's asset shelf; picking one opens it here (also from
// the asset browser, EditorEvents::open_texture). Shader graphs
// (.shadergraph, PCG::ShaderGraph) open here too: the same graph ending in
// a Material Output, shown with its own surface shader made after each
// edit; Save writes it and makes its shaders in the background
// (ShaderGraphCompiler), then the materials using it again
class TextureEditor {
public:
  TextureEditor();
  ~TextureEditor();

  bool IsOpen() const { return !path_.empty(); }
  // With unsaved edits it asks first
  void Close();

  // The shelf, for the Properties tab
  void RenderShelf();
  // The editor window, while one is open
  void RenderWindow();

private:
  class PreviewItem;

  // `texture`: project-relative; with unsaved edits it asks first
  void Open(const std::string& texture);
  bool Save();
  bool Dirty() const { return view_.Dirty() || settings_edited_; }

  void DrawToolbar();
  void DrawSidebar();
  void DrawSettings();
  void DrawInputs();
  void DrawPreview(float width);
  // Bakes the result again after an edit; once edits pause, at its own size
  // for the scene and the shelf
  void Bake();
  // The open shader graph as it is now, as a material for the shape preview
  // (invalid: a texture, or not made yet): its surface shader made after
  // each edit for this renderer alone, one at a time, the last edit next
  MaterialHandle ShapeMaterial();
  void MakeShapeShader(const PCG::ShaderGraph::Code& code);
  // Writes the open shader graph's shaders once they're made
  void PollShaders();
  void MakeShaders(const std::string& path,
                   const PCG::ShaderGraph::Code& code);
  // Once a frame, from whichever side draws first
  void DrawClosePrompt();

  FieldGraphView view_;
  AssetShelf shelf_;
  std::string path_;  // project-relative; empty: none open
  std::string error_;  // why it can't be saved
  int width_ = 512;
  int height_ = 512;
  PCG::TextureGraph::Format format_;
  bool tiling_ = true;  // TextureGraph::Asset::tiling
  Content::Compression compression_ = Content::Compression::None;
  bool mips_ = true;
  bool settings_edited_ = false;  // size, format, tiling, compression, mips
  bool shader_ = false;  // a shader graph, not a texture
  std::string shader_error_;  // why the graph can't be a shader
  uint64_t checked_version_ = UINT64_MAX;

  // Shaders being made for a saved shader graph; another save meanwhile
  // waits for them, then makes its own
  struct Shaders {
    std::string path;  // project-relative
    PCG::ShaderGraph::Code code;  // made from
    std::map<std::string, std::vector<uint8_t>> made;
    std::string error;
  };
  std::future<Shaders> making_;
  std::string waiting_path_;
  PCG::ShaderGraph::Code waiting_code_;
  std::string shaders_error_;  // shaderc's, for the last save

  ImageTexture preview_;
  ImageTexture shape_texture_;  // the same, decoded as a colour slot does
  uint64_t baked_version_ = UINT64_MAX;
  std::string bake_error_;
  uint64_t shown_version_ = UINT64_MAX;  // pushed to the scene
  double edited_at_ = 0.0;
  float sidebar_width_ = 360.0f;
  bool focus_ = false;  // bring the window forward next frame
  std::unique_ptr<PreviewItem> item_;
  MaterialHandle shape_material_ = INVALID_MATERIAL;
  std::future<Shaders> shape_making_;
  std::optional<PCG::ShaderGraph::Code> shape_waiting_;
  std::string shape_error_;  // shaderc's, for the shape's shader
  AssetPreview shape_view_;

  bool close_asked_ = false;
  int prompt_frame_ = -1;
  std::string next_;  // to open once the open one's edits are dealt with
  boost::signals2::scoped_connection opened_;
};

// The Properties tab: the shelf
class TexturePanel : public WindowBase {
public:
  explicit TexturePanel(std::shared_ptr<TextureEditor> editor)
      : editor_(std::move(editor)) {}
  void Render() override;

private:
  std::shared_ptr<TextureEditor> editor_;
};

// The editor window, drawn while a texture is open
class TextureEditorWindow : public WindowBase {
public:
  explicit TextureEditorWindow(std::shared_ptr<TextureEditor> editor)
      : editor_(std::move(editor)) {}
  void Render() override;

private:
  std::shared_ptr<TextureEditor> editor_;
};

#endif  // TEXTURE_EDITOR_PANEL_H
