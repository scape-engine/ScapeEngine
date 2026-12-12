#ifndef PCG_GRAPH_PANEL_H
#define PCG_GRAPH_PANEL_H

#include <string>

#include <boost/signals2/connection.hpp>

#include "editor/gui/graph/field_graph_view.h"
#include "editor/gui/window_base.h"

// A PCG graph asset (.pcggraph) as Unreal's PCG graph editor, on a
// FieldGraphView: Save writes the asset and reloads the generators using
// it. Opened from a Graph generator's Inspector or the asset browser
// (EditorEvents::open_pcg_graph), in the bottom panels while one is open.
// Node previews cover a square about the origin, its size on the toolbar
class PCGGraphPanel : public WindowBase {
public:
  PCGGraphPanel();

  void Render() override;

  bool IsOpen() const { return !path_.empty(); }
  // At once when saved; with unsaved edits it asks first
  void Close();

private:
  // `graph`: project-relative
  void Open(const std::string& graph);
  bool Save();

  void DrawToolbar();
  void DrawClosePrompt();

  FieldGraphView view_;
  std::string path_;  // project-relative; empty: none open
  std::string error_;  // why it can't be saved
  float preview_area_ = 256.0f;  // the preview square's side, in metres
  bool close_asked_ = false;
  boost::signals2::scoped_connection opened_;
  boost::signals2::scoped_connection selected_;  // a graph volume opens it
};

#endif  // PCG_GRAPH_PANEL_H
