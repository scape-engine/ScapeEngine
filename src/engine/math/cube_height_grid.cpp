#include "cube_height_grid.h"

#include <algorithm>
#include <cmath>

namespace Math {
namespace {

int _Texel(float t, int n) {
  return std::clamp(static_cast<int>((t + 1.0f) * 0.5f * float(n)), 0, n - 1);
}

float _Centre(int i, int n) { return -1.0f + (float(i) + 0.5f) * 2.0f / float(n); }

glm::vec3 _FacePoint(int face, float u, float v) {
  const int a = face / 2;
  glm::vec3 p;
  p[a] = face % 2 == 0 ? 1.0f : -1.0f;
  p[(a + 1) % 3] = u;
  p[(a + 2) % 3] = v;
  return p;
}

}  // namespace

void CubeHeightGrid::Reset(int n, float fill) {
  size = std::max(n, 1);
  levels.assign(1, std::vector<float>(size_t(6) * size * size, fill));
}

void CubeHeightGrid::BuildLevels() {
  levels.resize(1);
  for (int n = size; n > 1;) {
    const int m = (n + 1) / 2;
    const std::vector<float>& fine = levels.back();
    std::vector<float> coarse(size_t(6) * m * m);
    for (int f = 0; f < 6; ++f)
      for (int y = 0; y < m; ++y)
        for (int x = 0; x < m; ++x) {
          float low = fine[(size_t(f) * n + 2 * y) * n + 2 * x];
          for (int dy = 0; dy < 2; ++dy)
            for (int dx = 0; dx < 2; ++dx) {
              const int fx = std::min(2 * x + dx, n - 1);
              const int fy = std::min(2 * y + dy, n - 1);
              low = std::min(low, fine[(size_t(f) * n + fy) * n + fx]);
            }
          coarse[(size_t(f) * m + y) * m + x] = low;
        }
    levels.push_back(std::move(coarse));
    n = m;
  }
}

glm::vec3 CubeHeightGrid::Direction(int face, int x, int y, int n) {
  return glm::normalize(_FacePoint(face, _Centre(x, n), _Centre(y, n)));
}

int CubeHeightGrid::Locate(const glm::vec3& d, float& u, float& v) {
  const glm::vec3 a = glm::abs(d);
  const int axis = a.x >= a.y && a.x >= a.z ? 0 : a.y >= a.z ? 1 : 2;
  const float major = std::max(a[axis], 1e-30f);
  u = d[(axis + 1) % 3] / major;
  v = d[(axis + 2) % 3] / major;
  return 2 * axis + (d[axis] >= 0.0f ? 0 : 1);
}

float CubeHeightGrid::Lowest(const glm::vec3& direction, float reach) const {
  if (levels.empty())
    return 0.0f;
  // A point nearer the query than the narrowest texel round it lies in the
  // query's texel or one of the eight round it. At (u, v) a texel h across
  // is h / (r sqrt(1 + u^2)) radians between its u sides, h / (r sqrt(1 +
  // v^2)) between its v sides (r^2 = 1 + u^2 + v^2): h at a face's middle,
  // 0.41 h at its corners. Taken where the neighbours' far sides are, the
  // edge widths on the next face being the same
  float u, v;
  const int face = Locate(direction, u, v);
  const auto narrowest = [&](int n) {
    const float h = 2.0f / float(n);
    const float a = std::min(std::abs(u) + 1.5f * h, 1.0f);
    const float b = std::min(std::abs(v) + 1.5f * h, 1.0f);
    const float r = std::sqrt(1.0f + a * a + b * b);
    return 0.95f * h / (r * std::sqrt(1.0f + std::max(a * a, b * b)));
  };
  size_t level = 0;
  int n = size;
  while (level + 1 < levels.size() && narrowest(n) < reach) {
    ++level;
    n = (n + 1) / 2;
  }
  const std::vector<float>& heights = levels[level];
  if (narrowest(n) < reach)  // reach wider than a face: the lowest of all
    return *std::min_element(heights.begin(), heights.end());

  const int x = _Texel(u, n), y = _Texel(v, n);
  float low = heights[(size_t(face) * n + y) * n + x];
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      int f = face, tx = x + dx, ty = y + dy;
      if (tx < 0 || ty < 0 || tx >= n || ty >= n) {
        // Over the face's edge: the texel that direction falls in
        float nu, nv;
        f = Locate(_FacePoint(face, _Centre(tx, n), _Centre(ty, n)), nu, nv);
        tx = _Texel(nu, n);
        ty = _Texel(nv, n);
      }
      low = std::min(low, heights[(size_t(f) * n + ty) * n + tx]);
    }
  return low;
}

}  // namespace Math
