#include "shape_stamp.h"

#include <algorithm>
#include <cmath>

namespace Math {

namespace {

// The largest radius a superformula curve reaches (sampled)
float _CurveReach(const SuperFormula& formula) {
  float reach = 0.0f;
  for (int i = 0; i < 64; ++i)
    reach = std::max(reach, SuperRadius(formula, 6.2831853f * i / 64.0f));
  return reach;
}

// Polynomial smooth max over `k` (Quilez's smin, mirrored)
float _SmoothMax(float a, float b, float k) {
  if (k <= 0.0f)
    return std::max(a, b);
  const float h = std::max(k - std::abs(a - b), 0.0f) / k;
  return std::max(a, b) + h * h * k * 0.25f;
}

}  // namespace

float StampDistance(const ShapeStamp& stamp, const glm::vec3& point) {
  // In its unit frame, then back to metres by its smallest half size
  const glm::vec3 local =
      glm::inverse(stamp.rotation) * (point - stamp.position) /
      glm::max(stamp.size, glm::vec3(1e-6f));
  const float scale = std::min({stamp.size.x, stamp.size.y, stamp.size.z});
  float unit = 0.0f;
  switch (stamp.shape) {
    case ShapeStamp::Shape::Sphere:
      unit = glm::length(local) - 1.0f;
      break;
    case ShapeStamp::Shape::Box: {
      const glm::vec3 q = glm::abs(local) - glm::vec3(1.0f);
      unit = glm::length(glm::max(q, glm::vec3(0.0f))) +
             std::min(std::max({q.x, q.y, q.z}), 0.0f);
      break;
    }
    case ShapeStamp::Shape::SuperShape:
      unit = SuperDistance(stamp.longitude, stamp.latitude, 1.0f, local);
      break;
  }
  return unit * scale;
}

float StampReach(const ShapeStamp& stamp) {
  const float size = std::max({stamp.size.x, stamp.size.y, stamp.size.z});
  float extent = 1.0f;
  if (stamp.shape == ShapeStamp::Shape::Box)
    extent = std::sqrt(3.0f);
  else if (stamp.shape == ShapeStamp::Shape::SuperShape)
    extent = _CurveReach(stamp.longitude) * _CurveReach(stamp.latitude);
  return size * extent + std::max(stamp.blend, 0.0f);
}

float StampDensity(const ShapeStamp& stamp, float density, float distance,
                   float slope) {
  const float shape = -distance * slope;
  const float k = std::max(stamp.blend, 0.0f) * slope;
  if (stamp.operation == ShapeStamp::Operation::Add)
    return _SmoothMax(density, shape, k);
  // Solid where it was and outside the shape: a smooth min
  return -_SmoothMax(-density, shape, k);
}

}  // namespace Math
