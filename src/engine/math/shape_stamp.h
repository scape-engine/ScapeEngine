#ifndef MATH_SHAPE_STAMP_H
#define MATH_SHAPE_STAMP_H

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/math/super_formula.h"

namespace Math {

// A shape added to or carved from a density field (a voxel terrain) where
// it stands, as a sculpting brush or a placed boulder: a distance field in
// its own frame (y up), scaled by `size` (half its extent along each axis),
// turned and moved. Blended into the field over `blend` metres
struct ShapeStamp {
  enum class Shape { Sphere, Box, SuperShape };
  enum class Operation { Add, Carve };

  Shape shape = Shape::Sphere;
  Operation operation = Operation::Add;
  glm::vec3 position{0.0f};
  glm::quat rotation = glm::identity<glm::quat>();
  glm::vec3 size{1.0f};
  // SuperShape's curves (Math::SuperDistance at radius 1)
  SuperFormula longitude;
  SuperFormula latitude;
  float blend = 0.0f;
  // The material it leaves where it adds; -1: the field's own
  int material = -1;
};

// `point`'s distance from the stamp's surface, in metres: negative inside.
// Exact for spheres and boxes scaled evenly; scaled unevenly or a
// supershape, no more than the true distance (along rays from its centre)
float StampDistance(const ShapeStamp& stamp, const glm::vec3& point);

// How far from its position the stamp reaches, its blend included: a sphere
// holding all it changes
float StampReach(const ShapeStamp& stamp);

// A density field's value (positive inside the solid) with the stamp
// applied at `distance` (StampDistance), the field changing `slope` per
// metre across a surface: the shape's own value is -distance * slope, joined
// by a smooth max (Add) or min with its inverse (Carve) over the blend
float StampDensity(const ShapeStamp& stamp, float density, float distance,
                   float slope);

}  // namespace Math

#endif  // MATH_SHAPE_STAMP_H
