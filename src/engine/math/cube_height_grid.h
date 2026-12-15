#ifndef CUBE_HEIGHT_GRID_H
#define CUBE_HEIGHT_GRID_H

#include <glm/glm.hpp>

#include <vector>

namespace Math {

// Heights over a sphere on the six faces of a cube (`size` texels across
// each), with coarser levels each holding the lowest of the four texels
// under it, to ask "how low does the ground get near this direction?"
// cheaply at any scale. Face f is axis f / 2 (x, y, z), + for even f; on it,
// u runs along the next axis and v along the one after
struct CubeHeightGrid {
  int size = 0;
  // levels[0]: size x size per face, face-major then row-major (v, u);
  // levels[k]: size >> k across
  std::vector<std::vector<float>> levels;

  // `size` texels across each face, every height `fill`
  void Reset(int size, float fill = 0.0f);
  // Levels 1.. from level 0, after it is filled
  void BuildLevels();

  // The direction through texel (x, y) of `face` at `n` texels across
  static glm::vec3 Direction(int face, int x, int y, int n);
  // The face a direction falls on and where (u, v in [-1, 1])
  static int Locate(const glm::vec3& direction, float& u, float& v);

  // At most the lowest texel height within `reach` radians of `direction`:
  // the lowest of the texel under it and its eight neighbours (across face
  // edges too) at the finest level whose texels are all at least `reach`
  // wide. Texels hold samples at their centres, so the ground between them
  // can dip lower: callers add a margin
  float Lowest(const glm::vec3& direction, float reach) const;
};

}  // namespace Math

#endif  // CUBE_HEIGHT_GRID_H
