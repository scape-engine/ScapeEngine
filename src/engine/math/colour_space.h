#ifndef MATH_COLOUR_SPACE_H
#define MATH_COLOUR_SPACE_H

#include <array>
#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>

// sRGB's transfer curve (IEC 61966-2-1): colours as stored in 8-bit images
// and shown on screens, against linear light, where light adds and mixes.
// Alpha is linear in both
namespace Math {

inline float SRGBToLinear(float c) {
  return c <= 0.04045f ? c / 12.92f
                       : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline float LinearToSRGB(float c) {
  return c <= 0.0031308f ? c * 12.92f
                         : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

inline glm::vec4 SRGBToLinear(const glm::vec4& c) {
  return {SRGBToLinear(c.r), SRGBToLinear(c.g), SRGBToLinear(c.b), c.a};
}

inline glm::vec4 LinearToSRGB(const glm::vec4& c) {
  return {LinearToSRGB(c.r), LinearToSRGB(c.g), LinearToSRGB(c.b), c.a};
}

// An sRGB byte's linear value, from a table
inline float SRGBByteToLinear(uint8_t byte) {
  static const std::array<float, 256> table = [] {
    std::array<float, 256> t{};
    for (int i = 0; i < 256; ++i)
      t[i] = SRGBToLinear(i / 255.0f);
    return t;
  }();
  return table[byte];
}

}  // namespace Math

#endif  // MATH_COLOUR_SPACE_H
