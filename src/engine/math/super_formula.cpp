#include "super_formula.h"

#include <algorithm>
#include <cmath>

namespace Math {

namespace {

// Away from 0 by `least`, keeping its sign
float _Away(float v, float least) {
  return std::abs(v) < least ? (v < 0.0f ? -least : least) : v;
}

}  // namespace

float SuperRadius(const SuperFormula& f, float angle) {
  const float t = f.m * angle * 0.25f;
  const float c = std::abs(std::cos(t) / _Away(f.a, 1e-4f));
  const float s = std::abs(std::sin(t) / _Away(f.b, 1e-4f));
  const float sum = std::pow(c, f.n2) + std::pow(s, f.n3);
  const float r = std::pow(sum, -1.0f / _Away(f.n1, 1e-4f));
  return std::isfinite(r) ? std::min(r, 1e4f) : 1e4f;
}

float SuperDistance(const SuperFormula& formula, float radius, glm::vec2 p) {
  return glm::length(p) -
         radius * SuperRadius(formula, std::atan2(p.y, p.x));
}

glm::vec3 SuperPoint(const SuperFormula& longitude,
                     const SuperFormula& latitude, float lon, float lat) {
  const float r1 = SuperRadius(longitude, lon);
  const float r2 = SuperRadius(latitude, lat);
  return {r1 * std::cos(lon) * r2 * std::cos(lat), r2 * std::sin(lat),
          r1 * std::sin(lon) * r2 * std::cos(lat)};
}

float SuperDistance(const SuperFormula& longitude, const SuperFormula& latitude,
                    float radius, glm::vec3 p) {
  const float length = glm::length(p);
  if (length < 1e-6f)
    return -radius * glm::length(SuperPoint(longitude, latitude, 0.0f, 0.0f));
  // The surface where the ray through p meets it: longitude straight from
  // p; latitude where the point's height over its distance from the axis
  // matches (tan lat' = tan lat / r1)
  const float lon = std::atan2(p.z, p.x);
  const float r1 = SuperRadius(longitude, lon);
  const float axis = std::sqrt(p.x * p.x + p.z * p.z);
  const float lat = std::atan2(p.y * r1, axis);
  return length -
         radius * glm::length(SuperPoint(longitude, latitude, lon, lat));
}

}  // namespace Math
