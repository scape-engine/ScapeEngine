#ifndef CLOUD_NOISE_H
#define CLOUD_NOISE_H

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

// Tileable 3D noise for ray-marched clouds (Schneider, "The real-time
// volumetric cloudscapes of Horizon Zero Dawn", 2015): each function repeats
// over the unit cube, so the volumes wrap without seams
namespace CloudNoise {

// Gradient noise, about -1..1, with `period` lattice cells per unit
float Perlin(const glm::vec3& p, int period, uint32_t seed);

// Inverted cellular noise: 1 on a feature point, 0 a cell or more away;
// `cells` feature cells per unit
float Worley(const glm::vec3& p, int cells, uint32_t seed);

// Three Worley octaves from `cells` up (weights 0.625, 0.25, 0.125)
float WorleyFbm(const glm::vec3& p, int cells, uint32_t seed);

// The base shape, size³ RGBA8 (x fastest): R = Perlin-Worley, GBA = Worley
// octaves of rising frequency that erode it
std::vector<uint8_t> Shape(int size);

// The eroding detail, size³ RGBA8: RGB = Worley octaves, A = 255
std::vector<uint8_t> Detail(int size);

// A size³ RGBA8 volume followed by its mips, each the last halved (2x2x2
// texels averaged), down to 1³
std::vector<uint8_t> WithMips(std::vector<uint8_t> texels, int size);

}  // namespace CloudNoise

#endif  // CLOUD_NOISE_H
