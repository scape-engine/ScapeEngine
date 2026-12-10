// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <cmath>
#include <iostream>
#include <limits>
#include <vector>

#include "engine/paging/level_bands.h"
#include "engine/pcg/procworld/generator_settings.h"
#include "engine/pcg/procworld/planet_generator.h"

namespace Tests {

// Bands hold over their ranges, stay within their margins, wait for their
// gates; the assets and the Terrain stage's references survive a save
void TestLevelBands() {
  using namespace LevelBands;
  constexpr float inf = std::numeric_limits<float>::infinity();
  BandSet set;
  set.bands = {{"ground", "ground.levelmask", -inf, 700.0f, 50.0f, {}},
               {"low", "low.levelmask", 700.0f, 2000.0f, 50.0f, {}},
               {"far", "far.levelmask", 2000.0f, inf, 0.0f,
                {{4, Gate::Kind::Ready}, {1, Gate::Kind::Idle}}}};
  bool gates_hold = true;
  const auto holds = [&](const Gate&) { return gates_hold; };

  assert(Select(set, -1, 100.0f, holds) == 0);
  assert(Select(set, 0, 720.0f, holds) == 0);   // within ground's margin
  assert(Select(set, 0, 760.0f, holds) == 1);   // past it
  assert(Select(set, 1, 680.0f, holds) == 1);   // back within low's margin
  gates_hold = false;
  assert(Select(set, 1, 5000.0f, holds) == 1);  // far waits for its gates
  assert(Select(set, -1, 5000.0f, holds) == 2);  // a first pick has no gates
  gates_hold = true;
  assert(Select(set, 1, 5000.0f, holds) == 2);
  // Outside every band: none holds
  BandSet gap;
  gap.bands = {{"a", "a.levelmask", 0.0f, 10.0f, 0.0f, {}}};
  assert(Select(gap, 0, 20.0f, holds) == -1);

  Mask mask;
  mask.streamed = {false, false, true, true, true};
  mask.replaces_parent = {false, false, false, true, true};
  assert(mask.Finest() == 2 && mask.Coarsest() == 4);
  assert(mask.Streamed(3) && !mask.Streamed(7) && !mask.ReplacesParent(2));
  assert(Mask{}.Finest() == -1);
  // Hiding the levels that don't replace their parent, when set
  BandSet hiding;
  assert(hiding.Shows(mask, 2));
  hiding.hide_unreplacing = true;
  assert(!hiding.Shows(mask, 2) && hiding.Shows(mask, 3));

  // The assets' JSON keeps everything, infinite ends included
  BandSet read_set;
  Read(Write(set), read_set);
  assert(read_set.bands.size() == 3 && read_set.measure == set.measure);
  assert(read_set.bands[0].from == -inf && read_set.bands[2].to == inf);
  assert(read_set.bands[2].gates.size() == 2 &&
         read_set.bands[2].gates[1].kind == Gate::Kind::Idle);
  assert(Write(read_set) == Write(set));
  BandSet read_hiding;
  Read(Write(hiding), read_hiding);
  assert(read_hiding.hide_unreplacing);
  Mask read_mask;
  Read(Write(mask), read_mask);
  assert(read_mask.streamed == mask.streamed &&
         read_mask.replaces_parent == mask.replaces_parent);
  Ladder ladder{Ladder::Centre::Ground, {7, 10, 16, 12, 10, 10}}, read_ladder;
  Read(Write(ladder), read_ladder);
  assert(read_ladder.reach == ladder.reach &&
         read_ladder.centre == Ladder::Centre::Ground &&
         read_ladder.shape == Ladder::Shape::Round);
  ladder.shape = Ladder::Shape::Square;
  ladder.most_cells = 1500;
  Read(Write(ladder), read_ladder);
  assert(read_ladder.shape == Ladder::Shape::Square &&
         read_ladder.most_cells == 1500);

  // Square: (2 x reach)^2 cells up to the limit, ring by ring, side middles
  // first and corners last
  assert(SquareCount(ladder, 7.0f) == 196 && SquareCount(ladder, 20.0f) == 1500);
  const int first[][2] = {{0, 0},   {0, 1},  {0, -1}, {1, 0},  {-1, 0},
                          {1, 1},   {1, -1}, {-1, -1}, {-1, 1}, {0, 2},
                          {0, -2},  {2, 0},  {-2, 0}, {1, 2},  {1, -2},
                          {-1, -2}, {-1, 2}, {2, 1},  {-2, 1}, {-2, -1},
                          {2, -1},  {2, 2},  {2, -2}, {-2, -2}, {-2, 2}};
  for (int n = 0; n < 25; ++n)
    assert(SquareOrder(first[n][0], first[n][1]) == n);
  std::vector<bool> seen(41 * 41, false);
  for (int x = -20; x <= 20; ++x)
    for (int y = -20; y <= 20; ++y) {
      const int order = SquareOrder(x, y);
      assert(order >= 0 && order < 41 * 41 && !seen[order]);
      seen[order] = true;
    }
  // 196 cells: the full 13 x 13 square and 27 of ring 7
  assert(SquareRings(196) == 7 && SquareRings(169) == 6);

  assert(Check(set).empty());
  BandSet bad = set;
  bad.cover_share = 0.5f;
  bad.bands[1].from = 600.0f;  // overlaps ground
  bad.bands[2].mask.clear();
  assert(Check(bad).size() == 3);

  // The Terrain stage keeps its selection and assets through a save
  ProcWorld::PlanetGenerator planet;
  planet.terrain.selection = ProcWorld::TerrainStage::Selection::Rings;
  planet.terrain.ladder = "lod/game.levelladder";
  planet.terrain.bands = "lod/game.levelbands";
  assert(planet.terrain.walk_root_cells == 4 &&
         planet.terrain.cell_margin == 1.5f && planet.worker_meshing);
  planet.terrain.walk_root_cells = 8;
  planet.terrain.cell_margin = 2.0f;
  planet.worker_meshing = false;
  const nlohmann::json settings = ProcWorld::WriteSettings(planet);
  const auto copy = ProcWorld::CreateGenerator(settings);
  assert(copy);
  const auto& terrain =
      static_cast<ProcWorld::PlanetGenerator&>(*copy).terrain;
  assert(terrain.selection == ProcWorld::TerrainStage::Selection::Rings);
  assert(terrain.ladder == planet.terrain.ladder &&
         terrain.bands == planet.terrain.bands);
  assert(terrain.walk_root_cells == 8 && terrain.cell_margin == 2.0f &&
         !static_cast<ProcWorld::PlanetGenerator&>(*copy).worker_meshing);
  std::cout << "Level bands: passed" << std::endl;
}

}  // namespace Tests
