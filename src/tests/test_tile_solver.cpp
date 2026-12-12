// The tile solver (Math::SolveTiles): every face meets its neighbour's and
// the grid's edges, turns carry sockets round, fixed cells hold, the same
// seed gives the same grid, dead ends say why; and the Tile Solver source:
// the .tileset file and the points a solved grid gives

#undef NDEBUG
#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>

#include "engine/math/tile_solver.h"
#include "engine/pcg/points/tile_solver_source.h"

namespace Tests {

namespace {

bool _Fits(const Math::TileSet& set, const std::string& a,
           const std::string& b) {
  if (a == b)
    return true;
  for (const auto& [x, y] : set.pairs)
    if ((x == a && y == b) || (x == b && y == a))
      return true;
  return false;
}

// Every face against its neighbour's, or the edge's socket
void _CheckGrid(const Math::TileSet& set, const Math::TileGrid& grid) {
  static const glm::ivec3 kStep[6] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                      {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
  assert(grid.cells.size() ==
         static_cast<size_t>(grid.size.x) * grid.size.y * grid.size.z);
  for (int y = 0; y < grid.size.y; ++y)
    for (int z = 0; z < grid.size.z; ++z)
      for (int x = 0; x < grid.size.x; ++x) {
        const Math::TileCell& cell = grid.at({x, y, z});
        assert(cell.tile >= 0 && cell.tile < int(set.tiles.size()));
        for (int f = 0; f < 6; ++f) {
          const std::string& mine =
              Math::TurnedSocket(set.tiles[cell.tile], cell.turn, f);
          const glm::ivec3 q = glm::ivec3(x, y, z) + kStep[f];
          if (q.x < 0 || q.y < 0 || q.z < 0 || q.x >= grid.size.x ||
              q.y >= grid.size.y || q.z >= grid.size.z) {
            assert(set.boundary[f].empty() ||
                   _Fits(set, mine, set.boundary[f]));
            continue;
          }
          const Math::TileCell& next = grid.at(q);
          assert(_Fits(set, mine,
                       Math::TurnedSocket(set.tiles[next.tile], next.turn,
                                          f ^ 1)));
        }
      }
}

Math::Tile _Tile(const std::string& name, const std::string& side,
                 Math::TileTurns turns = Math::TileTurns::None) {
  Math::Tile tile;
  tile.name = name;
  tile.turns = turns;
  tile.sockets.fill(side);
  return tile;
}

// Grass, straight roads and corners; grass all round the edge
Math::TileSet _Roads() {
  using Math::TileTurns;
  Math::TileSet set;
  set.tiles.push_back(_Tile("Grass", "grass"));
  Math::Tile straight = _Tile("Straight", "grass", TileTurns::Half);
  straight.sockets[Math::PosX] = straight.sockets[Math::NegX] = "road";
  set.tiles.push_back(straight);
  Math::Tile corner = _Tile("Corner", "grass", TileTurns::Quarter);
  corner.sockets[Math::PosX] = corner.sockets[Math::NegZ] = "road";
  set.tiles.push_back(corner);
  for (int f : {Math::PosX, Math::NegX, Math::PosZ, Math::NegZ})
    set.boundary[f] = "grass";
  // A flat map: up and down meet anything
  for (Math::Tile& tile : set.tiles)
    tile.sockets[Math::PosY] = tile.sockets[Math::NegY] = "";
  return set;
}

}  // namespace

void TestTileSolver() {
  using namespace Math;
  std::string error;

  // Turns carry sockets round y: a corner's +x and -z road, a quarter turn
  // on, faces -z and -x
  const TileSet roads = _Roads();
  const Tile& corner = roads.tiles[2];
  assert(TurnedSocket(corner, 1, NegZ) == "road");
  assert(TurnedSocket(corner, 1, NegX) == "road");
  assert(TurnedSocket(corner, 1, PosX) == "grass");
  assert(TurnedSocket(corner, 3, PosZ) == "road");
  assert(TurnedSocket(corner, 2, PosY) == corner.sockets[PosY]);

  // Roads: everything meets, the edges are grass, and the same seed gives
  // the same grid
  TileGrid grid, again, other;
  assert(SolveTiles(roads, {16, 1, 16}, 7, {}, grid, error));
  _CheckGrid(roads, grid);
  assert(SolveTiles(roads, {16, 1, 16}, 7, {}, again, error));
  assert(grid.cells == again.cells);
  assert(SolveTiles(roads, {16, 1, 16}, 8, {}, other, error));
  assert(grid.cells != other.cells);
  int road_cells = 0;
  for (const TileCell& cell : grid.cells)
    road_cells += cell.tile != 0;
  assert(road_cells > 0);

  // A fixed cell holds, turn and all; a fix with any turn takes one
  const std::vector<TileFix> fixed = {{{5, 0, 5}, {2, 1}},
                                      {{9, 0, 3}, {1, -1}}};
  assert(SolveTiles(roads, {12, 1, 12}, 3, fixed, grid, error));
  _CheckGrid(roads, grid);
  assert((grid.at({5, 0, 5}) == TileCell{2, 1}));
  assert(grid.at({9, 0, 3}).tile == 1);

  // Stacked: walls stand on the ground or each other, roofs on walls, air
  // above; a wall's top meets the ground socket by a pair
  TileSet stack;
  stack.tiles.push_back(_Tile("Air", "air"));
  Tile wall = _Tile("Wall", "air");
  wall.sockets[NegY] = "ground";
  wall.sockets[PosY] = "top";
  stack.tiles.push_back(wall);
  Tile roof = _Tile("Roof", "air");
  roof.sockets[NegY] = "ground";
  stack.tiles.push_back(roof);
  stack.pairs = {{"top", "ground"}};
  stack.boundary[NegY] = "ground";
  stack.boundary[PosY] = "air";
  assert(SolveTiles(stack, {3, 5, 3}, 11, {}, grid, error));
  _CheckGrid(stack, grid);
  for (int z = 0; z < 3; ++z)
    for (int x = 0; x < 3; ++x) {
      assert(grid.at({x, 0, z}).tile != 0);  // never air on the ground
      assert(grid.at({x, 4, z}).tile != 1);  // never a wall at the top
    }

  // Weightless tiles only fill what nothing else can
  TileSet rare;
  rare.tiles = {_Tile("Common", "x"), _Tile("Rare", "x")};
  rare.tiles[1].weight = 0.0f;
  assert(SolveTiles(rare, {10, 2, 10}, 5, {}, grid, error));
  for (const TileCell& cell : grid.cells)
    assert(cell.tile == 0);

  // Past 64 choices a cell (several words of them)
  TileSet many;
  for (int i = 0; i < 40; ++i)
    many.tiles.push_back(
        _Tile("T" + std::to_string(i), i % 2 ? "a" : "b", TileTurns::Quarter));
  many.pairs = {{"a", "b"}};
  assert(SolveTiles(many, {8, 2, 8}, 2, {}, grid, error));
  _CheckGrid(many, grid);

  // Dead ends and wrong inputs say why
  TileSet blocked;
  blocked.tiles = {_Tile("A", "a")};
  blocked.boundary[PosX] = "b";
  assert(!SolveTiles(blocked, {4, 1, 4}, 1, {}, grid, error));
  assert(error.find("No tile fits") != std::string::npos);
  assert(!SolveTiles(roads, {4, 1, 4}, 1, {{{9, 0, 0}, {0, 0}}}, grid, error));
  assert(error.find("outside") != std::string::npos);
  assert(!SolveTiles(roads, {4, 1, 4}, 1, {{{0, 0, 0}, {1, 1}}}, grid, error));
  assert(error.find("doesn't allow") != std::string::npos);
  assert(!SolveTiles({}, {4, 1, 4}, 1, {}, grid, error));
  assert(!SolveTiles(roads, {0, 1, 4}, 1, {}, grid, error));
  // Corners alone close into loops, which cover an even count of cells: a
  // 3 x 3 grid has no way through
  TileSet loops = roads;
  loops.tiles = {roads.tiles[2]};
  assert(!SolveTiles(loops, {3, 1, 3}, 1, {}, grid, error));
  assert(!error.empty());
  assert(SolveTiles(loops, {4, 1, 6}, 1, {}, grid, error));
  _CheckGrid(loops, grid);

  // The file: written and read back the same
  PCG::TileSetFile file;
  file.set = roads;
  file.set.pairs = {{"road", "path"}};
  file.models = {"", "primitive:cube", "models/corner.glb"};
  PCG::TileSetFile read;
  assert(PCG::ReadTileSet(PCG::WriteTileSet(file), read, error));
  assert(PCG::WriteTileSet(read) == PCG::WriteTileSet(file));
  assert(read.set.tiles[2].turns == TileTurns::Quarter);
  assert(read.set.tiles[1].sockets[PosX] == "road");
  assert(read.set.boundary[NegZ] == "grass");
  assert(read.models[2] == "models/corner.glb");
  assert(!PCG::ReadTileSet(nlohmann::json::object(), read, error));

  // Points: one per tile with a model (grass is air), centred, turned
  TileGrid small;
  small.size = {2, 1, 2};
  small.cells = {{0, 0}, {1, 0}, {2, 1}, {0, 0}};
  std::vector<PCG::Point> points;
  PCG::TilePoints(file, small, glm::vec3(4.0f, 3.0f, 4.0f), points);
  assert(points.size() == 2);
  assert(points[0].attributes["tile"] == "Straight");
  assert(points[0].position == glm::vec3(2.0f, 0.0f, -2.0f));
  assert(points[1].attributes["model"] == "models/corner.glb");
  assert(points[1].attributes["turn"] == 1);
  const glm::vec3 turned = points[1].rotation * glm::vec3(1.0f, 0.0f, 0.0f);
  assert(std::abs(turned.z + 1.0f) < 1e-5f && std::abs(turned.x) < 1e-5f);

  // The source: from a .tileset under its root, its settings round trip
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / "tile_solver_test";
  std::filesystem::create_directories(root);
  assert(PCG::SaveTileSet(root / "roads.tileset", file, error));
  PCG::TileSolverSource source;
  source.tile_set = "roads.tileset";
  source.size = {10, 1, 6};
  source.seed = 4;
  points.clear();
  assert(source.Build(root, points, error));
  assert(!points.empty() && points.size() <= 60);
  PCG::TileSolverSource copy;
  copy.Read(source.Write());
  assert(copy.Write() == source.Write());
  source.tile_set = "missing.tileset";
  assert(!source.Build(root, points, error));
  std::filesystem::remove_all(root);

  std::cerr << "Tile solver: OK\n";
}

}  // namespace Tests
