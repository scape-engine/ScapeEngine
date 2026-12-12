#ifndef PCG_TILE_SOLVER_SOURCE_H
#define PCG_TILE_SOLVER_SOURCE_H

#include <filesystem>
#include <string>
#include <vector>

#include "engine/math/tile_solver.h"
#include "engine/pcg/points/point_source.h"

namespace PCG {

// A tile set asset (.tileset, JSON): Math::TileSet's tiles and rules, and
// each tile's model source as a spawner names it ("primitive:<shape>",
// "procmodel:<descriptor>" or a project-relative model; empty: the tile
// places nothing, as air)
struct TileSetFile {
  Math::TileSet set;
  std::vector<std::string> models;  // one per tile
};

// Face names as the file keys them, in Math::TileFace order
inline constexpr const char* kTileFaceNames[Math::kTileFaces] = {
    "+x", "-x", "+y", "-y", "+z", "-z"};

nlohmann::json WriteTileSet(const TileSetFile& file);
// False, with `error`, when it isn't a tile set
bool ReadTileSet(const nlohmann::json& in, TileSetFile& file,
                 std::string& error);
bool LoadTileSet(const std::filesystem::path& path, TileSetFile& file,
                 std::string& error);
bool SaveTileSet(const std::filesystem::path& path, const TileSetFile& file,
                 std::string& error);

// A point per tile a tile set's solved grid places (Math::SolveTiles): at
// the cell's centre on the floor, cells `cell_size` apart, the grid centred
// on the origin across x and z and rising from y 0; turned as its cell.
// Attributes: "model" (its tile's), "tile" (its name), "turn" and the
// cell's "x", "y", "z". Tiles with no model make none
class TileSolverSource : public PointSource {
public:
  std::string Type() const override { return "TileSolver"; }
  std::unique_ptr<PointSource> Clone() const override {
    return std::make_unique<TileSolverSource>(*this);
  }
  nlohmann::json Write() const override;
  void Read(const nlohmann::json& in) override;
  bool Build(const std::filesystem::path& root, std::vector<Point>& points,
             std::string& error) const override;

  std::string tile_set;  // project-relative .tileset
  glm::ivec3 size{8, 1, 8};
  glm::vec3 cell_size{4.0f};
  uint64_t seed = 1;
  int attempts = 10;
};

// The points a solved grid gives (TileSolverSource's)
void TilePoints(const TileSetFile& file, const Math::TileGrid& grid,
                glm::vec3 cell_size, std::vector<Point>& points);

}  // namespace PCG

#endif  // PCG_TILE_SOLVER_SOURCE_H
