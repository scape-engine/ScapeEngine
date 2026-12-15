#ifndef HEIGHT_GRID_COMPONENT_H
#define HEIGHT_GRID_COMPONENT_H

#include <memory>

#include "engine/math/cube_height_grid.h"

// Coarse ground heights over a sphere round the entity's origin (a planet's
// ground, distances from its centre), for systems asking how low the ground
// gets somewhere without reading its voxels (a water surface culling its
// tiles). Null until made
struct HeightGridComponent {
  std::shared_ptr<const Math::CubeHeightGrid> grid;
};

#endif  // HEIGHT_GRID_COMPONENT_H
