#ifndef TILE_SET_PANEL_H
#define TILE_SET_PANEL_H

#include <string>

#include <boost/signals2/connection.hpp>

#include "editor/gui/window_base.h"
#include "engine/math/tile_solver.h"
#include "engine/pcg/points/tile_solver_source.h"

// A tile set asset (.tileset, PCG::TileSetFile) in the right container while
// one is open: its tiles (model, weight, turns, a socket per face), the
// socket pairs that also meet, the grid edges' sockets, and a preview grid
// solved again after each edit, a layer at a time from above. Save writes it
// and rebuilds the spawners reading it. Opened from the asset browser or a
// Tile Solver source (EditorEvents::open_tile_set)
class TileSetPanel : public WindowBase {
public:
  TileSetPanel();

  void Render() override;
  bool IsOpen() const { return !path_.empty(); }
  // With unsaved edits it asks first
  void Close();

private:
  // `path`: project-relative; with unsaved edits it asks first
  void Open(const std::string& path);
  bool Save();
  bool Dirty() const { return PCG::WriteTileSet(file_) != saved_; }

  bool DrawTile(size_t index);
  bool DrawSocket(const char* label, std::string& socket, const char* tooltip);
  void DrawPreview();
  void DrawClosePrompt();

  std::string path_;  // project-relative; empty: none open
  PCG::TileSetFile file_;
  nlohmann::json saved_;  // as last read or written
  std::string error_;

  glm::ivec3 preview_size_{12, 1, 12};
  int preview_layer_ = 0;
  uint64_t preview_seed_ = 1;
  bool preview_stale_ = true;
  Math::TileGrid preview_;
  std::string preview_error_;

  bool close_asked_ = false;
  std::string next_;  // to open once the open one's edits are dealt with
  boost::signals2::scoped_connection opened_;
};

#endif  // TILE_SET_PANEL_H
