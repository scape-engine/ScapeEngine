#ifndef MATH_SUPER_FORMULA_H
#define MATH_SUPER_FORMULA_H

#include <glm/glm.hpp>

namespace Math {

// Gielis's superformula: a closed curve's radius by angle,
//   r(angle) = (|cos(m angle / 4) / a|^n2 + |sin(m angle / 4) / b|^n3)^(-1 / n1)
// m sets the symmetry (lobes or corners), n1 to n3 how round or pinched
// they are, a and b stretch the two halves. m 0 is a circle (radius 1),
// whatever the rest
struct SuperFormula {
  float m = 0.0f;
  float n1 = 2.0f;
  float n2 = 2.0f;
  float n3 = 2.0f;
  float a = 1.0f;
  float b = 1.0f;

  bool operator==(const SuperFormula&) const = default;
};

// The curve's radius at `angle` (radians); finite, kept below 1e4
float SuperRadius(const SuperFormula& formula, float angle);

// A point's distance from the curve scaled to `radius` round the origin:
// negative inside, exact along rays from the centre
float SuperDistance(const SuperFormula& formula, float radius, glm::vec2 p);

// The supershape: `longitude`'s curve round the y axis times `latitude`'s
// from pole to pole, scaled to `radius` (Bourke's spherical product, y up).
// The same along rays from the centre: negative inside
float SuperDistance(const SuperFormula& longitude, const SuperFormula& latitude,
                    float radius, glm::vec3 p);

// The supershape's surface point at longitude in [-pi, pi] (round y, 0 on
// +x) and latitude in [-pi/2, pi/2] (+y at the top), radius 1
glm::vec3 SuperPoint(const SuperFormula& longitude,
                     const SuperFormula& latitude, float lon, float lat);

}  // namespace Math

#endif  // MATH_SUPER_FORMULA_H
