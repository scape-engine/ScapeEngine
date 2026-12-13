#ifndef L_SYSTEM_PANEL_H
#define L_SYSTEM_PANEL_H

#include <memory>
#include <string>

#include <boost/signals2/connection.hpp>

#include "editor/gui/asset_preview.h"
#include "editor/gui/inspectables/mesh_list_inspectable.h"
#include "editor/gui/window_base.h"
#include "engine/math/l_system.h"
#include "engine/pcg/points/l_system_source.h"

// An L-system asset (.lsystem, PCG::LSystemFile) in the right container
// while one is open: its axiom and rules, the turtle's angle, step and
// radius, taper and tropism, the branch material, the mark symbols and
// their models, and a turntable preview of the plant grown again after
// each edit, its marks' models in place. Save writes it,
// loads its model again where it's drawn and rebuilds the spawners using
// it. Opened from the asset browser or an L-System source
// (EditorEvents::open_l_system)
class LSystemPanel : public WindowBase {
public:
  LSystemPanel();

  void Render() override;
  bool IsOpen() const { return !path_.empty(); }
  // With unsaved edits it asks first
  void Close();

private:
  // `path`: project-relative; with unsaved edits it asks first
  void Open(const std::string& path);
  bool Save();
  bool Dirty() const { return PCG::WriteLSystem(file_) != saved_; }

  bool DrawRules();
  bool DrawTurtle();
  bool DrawMarks();
  void DrawPreview();
  void DrawClosePrompt();

  std::string path_;  // project-relative; empty: none open
  PCG::LSystemFile file_;
  nlohmann::json saved_;  // as last read or written
  std::string error_;

  // The grown plant, and what the view draws of it
  void Regrow();
  bool preview_stale_ = true;
  uint64_t reloads_ = 0;  // ModelEntityFactory::Reloads() it was grown at
  Math::LSystemShape preview_;
  std::string preview_error_;
  std::unique_ptr<Mesh> tubes_;
  MeshListInspectable item_;
  AssetPreview view_;

  bool close_asked_ = false;
  std::string next_;  // to open once the open one's edits are dealt with
  boost::signals2::scoped_connection opened_;
};

#endif  // L_SYSTEM_PANEL_H
