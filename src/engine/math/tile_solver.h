#ifndef MATH_TILE_SOLVER_H
#define MATH_TILE_SOLVER_H

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

namespace Math {

// A grid cell's faces, as indices into a tile's sockets
enum TileFace { PosX, NegX, PosY, NegY, PosZ, NegZ };
inline constexpr int kTileFaces = 6;

// The turns a tile may take round y: none, half turns, or quarter turns
enum class TileTurns { None, Half, Quarter };

// A piece a grid is filled with: how often it's picked against the others
// (weight, shared among its turns) and the socket on each face, any text;
// two faces meet when their sockets match or a pair in its set allows it
struct Tile {
  std::string name;
  float weight = 1.0f;
  std::array<std::string, kTileFaces> sockets;
  TileTurns turns = TileTurns::None;
};

// Tiles and the rules they meet by: sockets that match besides equal ones
// (either way round), and the socket each face of the grid's edge must meet
// (empty: anything)
struct TileSet {
  std::vector<Tile> tiles;
  std::vector<std::pair<std::string, std::string>> pairs;
  std::array<std::string, kTileFaces> boundary;
};

// A cell's tile (an index into the set; -1: none) and its quarter turns
// round y, counter-clockwise seen from above: one turns +x to -z
struct TileCell {
  int tile = -1;
  int turn = 0;

  bool operator==(const TileCell&) const = default;
};

// Cells x fastest, then z, then y (layers)
struct TileGrid {
  glm::ivec3 size{0};
  std::vector<TileCell> cells;

  TileCell& at(glm::ivec3 p) { return cells[Index(p)]; }
  const TileCell& at(glm::ivec3 p) const { return cells[Index(p)]; }
  size_t Index(glm::ivec3 p) const {
    return (static_cast<size_t>(p.y) * size.z + p.z) * size.x + p.x;
  }
};

// A cell held to a tile before solving; turn -1: any of its turns
struct TileFix {
  glm::ivec3 cell{0};
  TileCell value;
};

// The socket `tile` shows on world face `face` after `turn` quarter turns
const std::string& TurnedSocket(const Tile& tile, int turn, int face);

// Fills a grid of `size` so every face meets its neighbour's, wave function
// collapse style: the cell with the fewest choices (by weight) takes one,
// and what it rules out spreads. A dead end starts again from another
// seed, at most `attempts` times. The same inputs give the same grid. False,
// with `error`, when the inputs are wrong or no attempt finished
bool SolveTiles(const TileSet& set, glm::ivec3 size, uint64_t seed,
                const std::vector<TileFix>& fixed, TileGrid& grid,
                std::string& error, int attempts = 10);

}  // namespace Math

#endif  // MATH_TILE_SOLVER_H
