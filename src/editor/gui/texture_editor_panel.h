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

// Texture assets (.texture, PCG::TextureGraph) as Blender's textures: the
// properties side (TexturePanel, in the right container, as Blender's
// Material tab) holds the project's textures on a shelf and the open
// one's size, exposed inputs and preview, flat or on a sphere, cube or
// plane; its graph (TextureGraphPanel, in the bottom panels while one is
// open) is edited as the PCG graph is, its previews over the UV square.
// Save writes the asset and makes again the textures, materials and
// terrains made from it. Opened from the shelf or the asset browser
// (EditorEvents::open_texture). Shader graphs (.shadergraph,
// PCG::ShaderGraph) open here too: the same graph ending in a Material
// Output, its preview the base colour; Save writes it and makes its
// shaders in the background (ShaderGraphCompiler), then the materials
// using it again
class TextureEditor {
public:
  TextureEditor();
  ~TextureEditor();

  bool IsOpen() const { return !path_.empty(); }
  // With unsaved edits it asks first
  void Close();

  void RenderProperties();
  void RenderGraph();

private:
  class PreviewItem;

  // `texture`: project-relative; with unsaved edits it asks first
  void Open(const std::string& texture);
  bool Save();
  bool Dirty() const { return view_.Dirty() || settings_edited_; }

  void DrawInputs();
  void DrawPreview();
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
  bool settings_edited_ = false;  // size or format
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
  bool flat_ = true;  // the preview flat, else on a shape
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

// The right container's tab
class TexturePanel : public WindowBase {
public:
  explicit TexturePanel(std::shared_ptr<TextureEditor> editor)
      : editor_(std::move(editor)) {}
  void Render() override;

private:
  std::shared_ptr<TextureEditor> editor_;
};

// The bottom panels' tab, while a texture is open
class TextureGraphPanel : public WindowBase {
public:
  explicit TextureGraphPanel(std::shared_ptr<TextureEditor> editor)
      : editor_(std::move(editor)) {}
  void Render() override;

private:
  std::shared_ptr<TextureEditor> editor_;
};

#endif  // TEXTURE_EDITOR_PANEL_H
