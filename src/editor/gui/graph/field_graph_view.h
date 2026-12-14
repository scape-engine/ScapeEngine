#ifndef FIELD_GRAPH_VIEW_H
#define FIELD_GRAPH_VIEW_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "editor/gui/components/image_texture.h"
#include "editor/gui/graph/edit_history.h"
#include "editor/gui/graph/graph_canvas.h"
#include "engine/pcg/graph/graph_runtime.h"
#include "engine/pcg/graph/node_types.h"
#include "engine/pcg/graph/program_graph.h"

// A field graph (PCG::ProgramGraph) edited on a canvas, as Unreal's graph
// editors: nodes with their inputs on the left and outputs on the right
// (colour pins in their own colour), right-click to add nodes (typing finds
// one by name), Ctrl+Z / Ctrl+Y undo and redo. A node shows its first
// output over a square on request (godot_voxel's previews): a colour as
// it is, a value greyscale from its least to its most. A node selected
// alone shows its details in the Inspector (Unreal's Details panel), every
// input and parameter edited there. The panels holding one (PCG graphs,
// textures) open, save and close the asset
// TODO: previews of a node's other outputs, and a choice of resolution
class FieldGraphView {
public:
  struct Options {
    const char* id;  // the canvas's
    // The node types the add menu lists
    std::function<bool(PCG::NodeTypeID, const PCG::NodeType&)> offers;
    // The node selected alone in the Inspector; else the panel holding the
    // view draws it (DrawSelected, Blender's sidebar)
    bool inspector = true;
    // A node just added from the menu, for the host's own defaults (a
    // texture's noise scaled to its UV square)
    std::function<void(PCG::ProgramGraph::Node&)> added;
  };
  explicit FieldGraphView(Options options);

  // A graph to edit as it was saved, from `where` (the Inspector says so):
  // nothing to undo, the view frames it
  void Load(const PCG::ProgramGraph& graph, std::string where);
  void Clear();

  const PCG::ProgramGraph& Graph() const { return graph_; }
  // For edits from elsewhere (a panel's own fields): Edited after each
  PCG::ProgramGraph& EditGraph() { return graph_; }
  // After an edit: unsaved, and whether it still compiles
  void Edited();
  bool Dirty() const { return dirty_; }
  void Saved() { dirty_ = false; }
  // Why the graph doesn't compile; empty: it does
  const std::string& Error() const { return error_; }
  // Bumped at each edit: what shows the graph's result makes it again
  uint64_t Version() const { return version_; }

  // A toolbar's undo and redo (their keys while `focused`), and Frame
  void DrawHistory(bool focused);
  void Frame() { canvas_.FrameContent(); }
  // The previews' square: from `min`, `side` across; `over` says what it
  // is in a preview's caption ("256 m")
  void SetPreviewSquare(glm::vec2 min, float side, std::string over);
  // Where its positions live (a tileable texture's repeat): what it
  // compiles with
  void SetDomain(PCG::GraphRuntime::Domain domain);

  // The canvas, in the space left
  void Draw();
  // The node selected alone, its inputs and parameters (Options::inspector
  // false); a hint when none is
  void DrawSelected();

private:
  // What the open menu is for
  // Value: a colour, gradient or curve edited in place
  enum class Menu { AddNode, Node, Choice, Value };

  // The graph as the history had it (an undo or redo)
  void Restore(const nlohmann::json& state);

  void DrawNode(PCG::ProgramGraph::Node& node);
  void DrawParams(PCG::ProgramGraph::Node& node);
  void DrawLinks();
  void HandleCreate();
  void HandleDelete();
  void HandleMenus();
  // The node (0: none) in the Inspector (EditorEvents::inspect_item)
  void ShowDetails(uint32_t node_id);
  void DrawDetails(uint32_t node_id);
  void AddNode(uint32_t type_id);
  // The previews again, from the graph as it is (a debug compile)
  void UpdatePreviews();

  Options options_;
  GraphCanvas canvas_;
  std::string where_;
  PCG::ProgramGraph graph_;
  bool dirty_ = false;
  uint64_t version_ = 0;
  PCG::GraphRuntime::Domain domain_;
  std::string error_;
  bool place_ = false;  // nodes go to their saved places on the next frame
  bool frame_ = false;  // and the view frames them (a graph just loaded)
  // Edits go in as one step once no mouse button is down (a whole drag)
  EditHistory<nlohmann::json> history_;
  bool unrecorded_ = false;
  char search_[64] = "";  // the add-node menu's
  uint32_t details_node_ = 0;  // the node in the Inspector; 0: none
  Menu menu_ = Menu::AddNode;
  ImVec2 menu_at_;  // where a node added from the menu goes, canvas space
  ed::NodeId menu_node_;
  size_t menu_param_ = 0;  // the parameter (or input) the menu edits
  bool menu_input_ = false;  // Value: an unlinked input's colour, else a param
  // Opens the Value menu for node `id`'s parameter or input `index`
  void EditValue(uint32_t id, size_t index, bool input);

  // The nodes showing their output, by node id: the image, and the values
  // it spans (a value's; none when the graph didn't run)
  struct NodePreview {
    ImageTexture image;
    float min = 0.0f;
    float max = 0.0f;
    bool colour = false;
    bool shown = false;
  };
  std::unordered_map<uint32_t, std::unique_ptr<NodePreview>> previews_;
  glm::vec2 preview_min_{-128.0f};
  float preview_side_ = 256.0f;
  std::string preview_over_ = "256 m";
  bool previews_stale_ = true;
  // Kept for its resources (noise), made once per seed
  PCG::GraphRuntime::State preview_state_;
};

#endif  // FIELD_GRAPH_VIEW_H
