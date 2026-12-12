#ifndef MATH_CURVE_H
#define MATH_CURVE_H

#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

namespace Math {

// A 1D curve through points (x, y), kept in order of x: a shape for a
// value, as Unity's AnimationCurve or godot's Curve without hand tangents
struct Curve {
  std::vector<glm::vec2> points;

  bool operator==(const Curve&) const = default;
};

// A curve made ready to sample: smooth through its points without passing
// above or below them between two (monotone cubic, Fritsch-Carlson), level
// past its ends; 0 with no points
class CurveSampler {
public:
  explicit CurveSampler(const Curve& curve);

  float Sample(float x) const;

  // Its points in order of x, and dy/dx at each (for a copy on the GPU)
  const std::vector<glm::vec2>& Points() const { return points_; }
  const std::vector<float>& Tangents() const { return tangents_; }

private:
  std::vector<glm::vec2> points_;
  std::vector<float> tangents_;  // dy/dx at each point
};

// [[x, y], ...]
void to_json(nlohmann::json& json, const Curve& curve);
void from_json(const nlohmann::json& json, Curve& curve);

}  // namespace Math

#endif  // MATH_CURVE_H
