#ifndef L_SYSTEM_PANEL_H
#define L_SYSTEM_PANEL_H

#include <string>

#include <boost/signals2/connection.hpp>

#include "editor/gui/window_base.h"
#include "engine/math/l_system.h"
#include "engine/pcg/points/l_system_source.h"

// An L-system asset (.lsystem, PCG::LSystemFile) in the right container
// while one is open: its axiom and rules, the turtle's angle, step and
// radius, the mark symbols and their models, and a preview grown again
// after each edit, from the side, turned about y at will. Save writes it,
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

  bool preview_stale_ = true;
  Math::LSystemShape preview_;
  std::string preview_error_;
  float view_turn_ = 0.0f;  // degrees about y

  bool close_asked_ = false;
  std::string next_;  // to open once the open one's edits are dealt with
  boost::signals2::scoped_connection opened_;
};

#endif  // L_SYSTEM_PANEL_H
