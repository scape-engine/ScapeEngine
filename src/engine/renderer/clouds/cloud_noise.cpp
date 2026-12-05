#include "cloud_noise.h"

#include <algorithm>
#include <cmath>

#include "engine/paging/jobs.h"

namespace CloudNoise {
namespace {

uint32_t _Hash(const glm::ivec3& cell, uint32_t seed) {
  uint32_t h = seed ^ (uint32_t(cell.x) * 0x8da6b343u) ^
               (uint32_t(cell.y) * 0xd8163841u) ^
               (uint32_t(cell.z) * 0xcb1ab31fu);
  h ^= h >> 16;
  h *= 0x7feb352du;
  h ^= h >> 15;
  h *= 0x846ca68bu;
  h ^= h >> 16;
  return h;
}

float _Unit(uint32_t h) { return float(h & 0xffffffu) / 16777216.0f; }

// The lattice cell wrapped into 0..n per axis, so the noise tiles
glm::ivec3 _Wrap(const glm::ivec3& cell, int n) {
  return ((cell % n) + n) % n;
}

float _Fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }

float _Gradient(const glm::ivec3& cell, const glm::vec3& offset, int period,
                uint32_t seed) {
  // One of the 12 cube edge directions (Perlin 2002)
  static constexpr int8_t kEdges[12][3] = {
      {1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1},
      {1, 0, -1}, {-1, 0, -1}, {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1}};
  const int8_t* g = kEdges[_Hash(_Wrap(cell, period), seed) % 12];
  return g[0] * offset.x + g[1] * offset.y + g[2] * offset.z;
}

uint8_t _Byte(float value) {
  return uint8_t(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// Perlin octaves from `period` up, 0..1
float _PerlinFbm(const glm::vec3& p, int period, uint32_t seed) {
  float sum = 0.0f, amplitude = 1.0f, total = 0.0f;
  for (int octave = 0; octave < 3; ++octave) {
    sum += Perlin(p, period << octave, seed + octave) * amplitude;
    total += amplitude;
    amplitude *= 0.5f;
  }
  return sum / total * 0.5f + 0.5f;
}

}  // namespace

float Perlin(const glm::vec3& p, int period, uint32_t seed) {
  const glm::vec3 q = p * float(period);
  const glm::vec3 floor = glm::floor(q);
  const glm::ivec3 cell(floor);
  const glm::vec3 f = q - floor;
  const glm::vec3 u(_Fade(f.x), _Fade(f.y), _Fade(f.z));

  float corners[8];
  for (int i = 0; i < 8; ++i) {
    const glm::ivec3 corner(i & 1, (i >> 1) & 1, (i >> 2) & 1);
    corners[i] = _Gradient(cell + corner, f - glm::vec3(corner), period, seed);
  }
  const auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
  const float x00 = mix(corners[0], corners[1], u.x);
  const float x10 = mix(corners[2], corners[3], u.x);
  const float x01 = mix(corners[4], corners[5], u.x);
  const float x11 = mix(corners[6], corners[7], u.x);
  return mix(mix(x00, x10, u.y), mix(x01, x11, u.y), u.z);
}

float Worley(const glm::vec3& p, int cells, uint32_t seed) {
  const glm::vec3 q = p * float(cells);
  const glm::ivec3 cell(glm::floor(q));
  float nearest = 1.0f;
  for (int z = -1; z <= 1; ++z)
    for (int y = -1; y <= 1; ++y)
      for (int x = -1; x <= 1; ++x) {
        const glm::ivec3 neighbour = cell + glm::ivec3(x, y, z);
        const glm::ivec3 wrapped = _Wrap(neighbour, cells);
        const glm::vec3 feature =
            glm::vec3(neighbour) + glm::vec3(_Unit(_Hash(wrapped, seed)),
                                             _Unit(_Hash(wrapped, seed + 1)),
                                             _Unit(_Hash(wrapped, seed + 2)));
        nearest = std::min(nearest, glm::length(q - feature));
      }
  return 1.0f - nearest;
}

float WorleyFbm(const glm::vec3& p, int cells, uint32_t seed) {
  return Worley(p, cells, seed) * 0.625f +
         Worley(p, cells * 2, seed + 3) * 0.25f +
         Worley(p, cells * 4, seed + 6) * 0.125f;
}

std::vector<uint8_t> Shape(int size) {
  std::vector<uint8_t> texels(size_t(size) * size * size * 4);
  // A slice per call, across the workers
  Jobs::ForEach(size_t(size), [&](size_t z) {
    for (int y = 0; y < size; ++y)
      for (int x = 0; x < size; ++x) {
        const glm::vec3 p = (glm::vec3(x, y, z) + 0.5f) / float(size);
        // Perlin-Worley: billowy Perlin, its gaps cut by Worley cells
        const float perlin = _PerlinFbm(p, 4, 11);
        const float worley = WorleyFbm(p, 4, 23);
        const float perlin_worley =
            (perlin - (worley - 1.0f)) / (1.0f - (worley - 1.0f));
        uint8_t* texel = &texels[((size_t(z) * size + y) * size + x) * 4];
        texel[0] = _Byte(perlin_worley);
        texel[1] = _Byte(WorleyFbm(p, 4, 31));
        texel[2] = _Byte(WorleyFbm(p, 8, 41));
        texel[3] = _Byte(WorleyFbm(p, 16, 53));
      }
  });
  return texels;
}

std::vector<uint8_t> WithMips(std::vector<uint8_t> texels, int size) {
  size_t from = 0;
  for (int s = size; s > 1; s /= 2) {
    const int half = s / 2;
    const size_t to = texels.size();
    texels.resize(to + size_t(half) * half * half * 4);
    for (int z = 0; z < half; ++z)
      for (int y = 0; y < half; ++y)
        for (int x = 0; x < half; ++x)
          for (int c = 0; c < 4; ++c) {
            int sum = 4;
            for (int i = 0; i < 8; ++i)
              sum += texels[from + ((size_t(z * 2 + (i >> 2)) * s +
                                     (y * 2 + ((i >> 1) & 1))) *
                                        s +
                                    (x * 2 + (i & 1))) *
                                       4 +
                                   c];
            texels[to + ((size_t(z) * half + y) * half + x) * 4 + c] =
                uint8_t(sum / 8);
          }
    from = to;
  }
  return texels;
}

std::vector<uint8_t> Detail(int size) {
  std::vector<uint8_t> texels(size_t(size) * size * size * 4);
  Jobs::ForEach(size_t(size), [&](size_t z) {
    for (int y = 0; y < size; ++y)
      for (int x = 0; x < size; ++x) {
        const glm::vec3 p = (glm::vec3(x, y, z) + 0.5f) / float(size);
        uint8_t* texel = &texels[((size_t(z) * size + y) * size + x) * 4];
        texel[0] = _Byte(WorleyFbm(p, 2, 61));
        texel[1] = _Byte(WorleyFbm(p, 4, 71));
        texel[2] = _Byte(WorleyFbm(p, 8, 83));
        texel[3] = 255;
      }
  });
  return texels;
}

}  // namespace CloudNoise
