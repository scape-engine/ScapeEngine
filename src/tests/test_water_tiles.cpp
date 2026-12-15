// The cube height grid (faces round trip, lowest heights never above the
// texels within reach, across face edges too) and the sea's tile cull by it

#undef NDEBUG
#include <cassert>
#include <cmath>
#include <iostream>
#include <random>

#include "engine/math/cube_height_grid.h"
#include "engine/pcg/water/water_subsystem.h"

namespace Tests {

void TestWaterTiles() {
  using Math::CubeHeightGrid;

  // Every texel's direction falls back in that texel
  for (int face = 0; face < 6; ++face)
    for (int y = 0; y < 8; ++y)
      for (int x = 0; x < 8; ++x) {
        float u, v;
        assert(CubeHeightGrid::Locate(CubeHeightGrid::Direction(face, x, y, 8),
                                      u, v) == face);
        assert(int((u + 1.0f) * 4.0f) == x && int((v + 1.0f) * 4.0f) == y);
      }

  // Heights with pits; Lowest is never above a texel within reach
  CubeHeightGrid grid;
  grid.Reset(64);
  const int n = grid.size;
  for (int f = 0; f < 6; ++f)
    for (int y = 0; y < n; ++y)
      for (int x = 0; x < n; ++x) {
        const glm::vec3 d = CubeHeightGrid::Direction(f, x, y, n);
        grid.levels[0][(size_t(f) * n + y) * n + x] =
            100.0f + 10.0f * std::sin(9.0f * d.x) * std::cos(7.0f * d.y + d.z);
      }
  grid.BuildLevels();
  assert(grid.levels.size() == 7 && grid.levels.back().size() == 6);

  std::mt19937 random(7);
  std::uniform_real_distribution<float> any(-1.0f, 1.0f);
  for (int k = 0; k < 400; ++k) {
    glm::vec3 d(any(random), any(random), any(random));
    // Half the queries on a face edge or corner
    if (k % 2) {
      d[k % 3] = 1.0f;
      d[(k + 1) % 3] = k % 4 == 1 ? -1.0f : 1.0f;
    }
    d = glm::normalize(d);
    const float reach = 0.002f + 0.3f * std::abs(any(random));
    const float lowest = grid.Lowest(d, reach);
    for (int f = 0; f < 6; ++f)
      for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
          const glm::vec3 t = CubeHeightGrid::Direction(f, x, y, n);
          if (std::acos(std::clamp(glm::dot(t, d), -1.0f, 1.0f)) <= reach)
            assert(lowest <= grid.levels[0][(size_t(f) * n + y) * n + x]);
        }
  }

  // A sea of radius 1000 over land at 1010 with water (990) where x > 0:
  // a row of 8 tiles 200 m wide from x = -800 under the viewer at +y
  CubeHeightGrid ground;
  ground.Reset(128);
  for (int f = 0; f < 6; ++f)
    for (int y = 0; y < 128; ++y)
      for (int x = 0; x < 128; ++x)
        ground.levels[0][(size_t(f) * 128 + y) * 128 + x] =
            CubeHeightGrid::Direction(f, x, y, 128).x > 0.0f ? 990.0f
                                                             : 1010.0f;
  ground.BuildLevels();
  std::vector<Water::Subsystem::Tile> tiles;
  for (int i = 0; i < 8; ++i)
    tiles.push_back({{-800.0f + 200.0f * i, -100.0f},
                     {-600.0f + 200.0f * i, 100.0f}, uint32_t(6 * i), 6});
  const auto drawn = [&](const std::vector<DrawRangesComponent::Range>& runs,
                         int tile) {
    for (const auto& run : runs)
      if (run.first <= uint32_t(6 * tile) &&
          uint32_t(6 * tile) < run.first + run.count)
        return true;
    return false;
  };
  std::vector<DrawRangesComponent::Range> ranges;
  Water::Subsystem::CullTiles(tiles, nullptr, 1000.0f, 5.0f, glm::mat3(1.0f),
                              ranges);
  assert(ranges.size() == 1 && ranges[0].first == 0 && ranges[0].count == 48);
  Water::Subsystem::CullTiles(tiles, &ground, 1000.0f, 5.0f, glm::mat3(1.0f),
                              ranges);
  // Every tile over water draws, the farthest over land doesn't
  for (int i = 4; i < 8; ++i)
    assert(drawn(ranges, i));
  // Land tiles at least a tile's width from the water don't
  assert(!drawn(ranges, 0) && !drawn(ranges, 1) && !drawn(ranges, 2));
  // Turned so the grid's x is the planet's -x: the other way round
  const glm::mat3 turned(glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0),
                         glm::vec3(0, 0, -1));
  Water::Subsystem::CullTiles(tiles, &ground, 1000.0f, 5.0f, turned, ranges);
  for (int i = 0; i < 4; ++i)
    assert(drawn(ranges, i));
  assert(!drawn(ranges, 5) && !drawn(ranges, 6) && !drawn(ranges, 7));
  // Ground under the sea everywhere: every tile, as one run
  Water::Subsystem::CullTiles(tiles, &ground, 1020.0f, 5.0f, glm::mat3(1.0f),
                              ranges);
  assert(ranges.size() == 1 && ranges[0].count == 48);

  std::cout << "Water tiles: grid and cull checks passed\n";
}

}  // namespace Tests
