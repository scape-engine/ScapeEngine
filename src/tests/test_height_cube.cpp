// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>

#include "content_json.h"
#include "engine/pcg/procworld/height_cube.h"
#include "terrain/voxel_generator.h"

namespace Tests {

// A planet's height cube for drawing it from far: an R8 cube map whose
// texel (x, y) of a face is CubemapTexel of CubemapHeights' value there (as
// the game writes its faces, untransposed), showing both land and sea on the
// example planet
void TestHeightCube() {
  std::ifstream file("projects/example-project/worldgen/region.json");
  std::stringstream text;
  text << file.rdbuf();
  Worldgen::RegionContent region;
  assert(Worldgen::Json::LoadRegionContent(text.str(), region));
  const Content::ImageData cube =
      ProcWorld::HeightCube(region.terrain, region.radius);
  assert(cube.faces == 6 && cube.width == 512 && cube.height == 512);
  assert(cube.format == Content::ImageFormat::R8);
  assert(cube.pixels.size() == 6 * 512 * 512);

  // One tile per face, read back from the port
  uint32_t heights[64 * 64];
  for (int face = 0; face < 6; ++face) {
    const int x0 = 64 * face, y0 = 448 - 64 * face;
    Worldgen::VoxelGenerator::CubemapHeights(face, x0, y0, region.radius,
                                             region.terrain, heights, 64);
    for (int i = 0; i < 64; ++i)
      for (int j = 0; j < 64; ++j)
        assert(cube.pixels[(face * 512 + y0 + j) * 512 + x0 + i] ==
               Worldgen::VoxelGenerator::CubemapTexel(heights[i * 64 + j]));
  }

  // Liquid where the level is over a texel's height, as the far shader reads
  const float scale = ProcWorld::HeightCubeScale(region.terrain);
  size_t wet = 0;
  for (uint8_t texel : cube.pixels)
    wet += region.terrain.sea_level > texel / 255.0f * scale;
  const double share = double(wet) / double(cube.pixels.size());
  assert(share > 0.05 && share < 0.95);
  std::cout << "Height cube: " << int(share * 100.0) << "% sea" << std::endl;
}

}  // namespace Tests
