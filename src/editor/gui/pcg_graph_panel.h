#ifndef PCG_GRAPH_PANEL_H
#define PCG_GRAPH_PANEL_H

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

#include <boost/signals2/connection.hpp>
#include <nlohmann/json.hpp>

#include "editor/gui/components/image_texture.h"
#include "editor/gui/graph/edit_history.h"
#include "editor/gui/graph/graph_canvas.h"
#include "editor/gui/window_base.h"
#include "engine/pcg/graph/graph_runtime.h"
#include "engine/pcg/graph/program_graph.h"

// A PCG graph asset (.pcggraph) as Unreal's PCG graph editor: nodes with
// their inputs on the left and outputs on the right, right-click to add
// nodes (typing finds one by name), Save writes the asset and reloads the
// generators using it, Ctrl+Z / Ctrl+Y undo and redo. Opened
// from a Graph generator's Inspector or the asset browser
// (EditorEvents::open_pcg_graph), in the bottom panels while one is open.
// A node shows its first output over a square about the origin on request
// (godot_voxel's previews), greyscale from its least to its most
// TODO: previews of a node's other outputs, and a choice of resolution
// A node selected alone shows its details in the Inspector (Unreal's
// Details panel): its name, inputs, parameters and outputs, edited as on it
class PCGGraphPanel : public WindowBase {
public:
  PCGGraphPanel();

  void Render() override;

  bool IsOpen() const { return !path_.empty(); }
  // At once when saved; with unsaved edits it asks first
  void Close();

private:
  // What the open menu is for
  enum class Menu { AddNode, Node, Choice };

  // `graph`: project-relative
  void Open(const std::string& graph);
  bool Save();
  // After an edit: unsaved, and whether it still compiles
  void Edited();
  // The graph as the history had it (an undo or redo)
  void Restore(const nlohmann::json& state);

  void DrawToolbar();
  void DrawNode(PCG::ProgramGraph::Node& node);
  void DrawParams(PCG::ProgramGraph::Node& node);
  void DrawLinks();
  void HandleCreate();
  void HandleDelete();
  void HandleMenus();
  void DrawClosePrompt();
  // The node (0: none) in the Inspector (EditorEvents::inspect_item)
  void ShowDetails(uint32_t node_id);
  void DrawDetails(uint32_t node_id);

  void AddNode(uint32_t type_id);
  // The previews again, from the graph as it is (a debug compile)
  void UpdatePreviews();

  GraphCanvas canvas_;
  std::string path_;  // project-relative; empty: none open
  PCG::ProgramGraph graph_;
  bool dirty_ = false;
  std::string error_;  // why the graph doesn't compile (or save)
  bool place_ = false;  // nodes go to their saved places on the next frame
  bool frame_ = false;  // and the view frames them (a graph just opened)
  // Edits go in as one step once no mouse button is down (a whole drag)
  EditHistory<nlohmann::json> history_;
  bool unrecorded_ = false;
  char search_[64] = "";  // the add-node menu's
  uint32_t details_node_ = 0;  // the node in the Inspector; 0: none
  bool close_asked_ = false;
  Menu menu_ = Menu::AddNode;
  ImVec2 menu_at_;  // where a node added from the menu goes, canvas space
  ed::NodeId menu_node_;
  size_t menu_param_ = 0;  // the enum parameter the menu chooses for

  // The nodes showing their output, by node id: the image, and the values
  // it spans (none when the graph didn't run)
  struct NodePreview {
    ImageTexture image;
    float min = 0.0f;
    float max = 0.0f;
    bool shown = false;
  };
  std::unordered_map<uint32_t, std::unique_ptr<NodePreview>> previews_;
  float preview_area_ = 256.0f;  // the square's side, in metres
  bool previews_stale_ = true;
  // Kept for its resources (noise), made once per seed
  PCG::GraphRuntime::State preview_state_;
  boost::signals2::scoped_connection opened_;
  boost::signals2::scoped_connection selected_;  // a graph volume opens it
};

#endif  // PCG_GRAPH_PANEL_H
