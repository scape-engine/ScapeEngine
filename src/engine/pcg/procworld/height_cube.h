#ifndef HEIGHT_CUBE_H
#define HEIGHT_CUBE_H

#include <memory>

#include "engine/content/image_data.h"
#include "engine/math/cube_height_grid.h"
#include "terrain/terrain_settings.h"

namespace ProcWorld {

// A planet's low-detail height map for drawing it from far: an R8 cube map
// (512 per face) of Worldgen::VoxelGenerator::CubemapHeights + CubemapTexel,
// the reference game's far-planet water map. Its faces are laid out as
// cube maps sample them, so a direction from the planet's centre reads it;
// a texel is the height there / HeightCubeScale. Spreads over the job
// workers
Content::ImageData HeightCube(const Worldgen::TerrainSettings& terrain,
                              float radius);

// The height of a texel of 1: 128 + the heights of layers 6 and 7 when
// active (what CubemapHeights divides by)
float HeightCubeScale(const Worldgen::TerrainSettings& terrain);

// The planet's ground as distances from its centre (radius +
// VoxelGenerator::TerrainHeight: no grid layers, features or caves), `size`
// texels across each cube face, with its lowest-height levels built. Spreads
// over the job workers
std::shared_ptr<Math::CubeHeightGrid> GroundGrid(
    const Worldgen::TerrainSettings& terrain, float radius, int size);

}  // namespace ProcWorld

#endif  // HEIGHT_CUBE_H
