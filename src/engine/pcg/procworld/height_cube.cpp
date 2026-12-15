#include "height_cube.h"

#include <cstdint>

#include "engine/paging/jobs.h"
#include "terrain/voxel_generator.h"

namespace ProcWorld {

Content::ImageData HeightCube(const Worldgen::TerrainSettings& terrain,
                              float radius) {
  constexpr int size = 512, tile = 64, tiles = size / tile;
  Content::ImageData cube;
  cube.width = cube.height = size;
  cube.format = Content::ImageFormat::R8;
  cube.faces = 6;
  cube.pixels.resize(6 * size * size);
  // CubemapHeights' face points (+X: (1, -v, -u), ...) are the D3D/Vulkan
  // cube orientation, so its texels go in as they are
  Jobs::ForEach(6 * tiles * tiles, [&](size_t at) {
    if (Jobs::Stopping())
      return;
    const int face = static_cast<int>(at) / (tiles * tiles);
    const int x0 = static_cast<int>(at) % tiles * tile;
    const int y0 = static_cast<int>(at) / tiles % tiles * tile;
    uint32_t heights[tile * tile];
    Worldgen::VoxelGenerator::CubemapHeights(face, x0, y0, radius, terrain,
                                             heights, tile);
    uint8_t* out = &cube.pixels[size_t(face) * size * size];
    for (int i = 0; i < tile; ++i)
      for (int j = 0; j < tile; ++j)
        out[(y0 + j) * size + x0 + i] =
            Worldgen::VoxelGenerator::CubemapTexel(heights[i * tile + j]);
  });
  return cube;
}

std::shared_ptr<Math::CubeHeightGrid> GroundGrid(
    const Worldgen::TerrainSettings& terrain, float radius, int size) {
  auto grid = std::make_shared<Math::CubeHeightGrid>();
  grid->Reset(size);
  const int n = grid->size;
  std::vector<float>& heights = grid->levels[0];
  Jobs::ForEach(size_t(6) * n, [&](size_t row) {
    if (Jobs::Stopping())
      return;
    const int face = static_cast<int>(row) / n, y = static_cast<int>(row) % n;
    for (int x = 0; x < n; ++x) {
      const glm::vec3 point =
          Math::CubeHeightGrid::Direction(face, x, y, n) * radius;
      heights[(size_t(face) * n + y) * n + x] =
          radius + Worldgen::VoxelGenerator::TerrainHeight(&point.x, terrain);
    }
  });
  grid->BuildLevels();
  return grid;
}

float HeightCubeScale(const Worldgen::TerrainSettings& terrain) {
  float scale = 128.0f;
  if (terrain.noise_layers[6].active)
    scale += terrain.noise_layers[6].height;
  if (terrain.noise_layers[7].active)
    scale += terrain.noise_layers[7].height;
  return scale;
}

}  // namespace ProcWorld
