#include "curve.h"

#include <algorithm>
#include <cmath>

namespace Math {

CurveSampler::CurveSampler(const Curve& curve) : points_(curve.points) {
  std::stable_sort(points_.begin(), points_.end(),
                   [](glm::vec2 a, glm::vec2 b) { return a.x < b.x; });
  const size_t n = points_.size();
  tangents_.assign(n, 0.0f);
  if (n < 2)
    return;
  // Each span's slope; points at one x make a step (slope 0)
  std::vector<float> slopes(n - 1);
  for (size_t i = 0; i + 1 < n; ++i) {
    const glm::vec2 d = points_[i + 1] - points_[i];
    slopes[i] = d.x > 0.0f ? d.y / d.x : 0.0f;
  }
  tangents_[0] = slopes[0];
  tangents_[n - 1] = slopes[n - 2];
  for (size_t i = 1; i + 1 < n; ++i)
    // Flat at a peak or a trough, else between its two spans' slopes
    tangents_[i] = slopes[i - 1] * slopes[i] <= 0.0f
                       ? 0.0f
                       : (slopes[i - 1] + slopes[i]) * 0.5f;
  // Tangents too steep for their span would overshoot it: scaled down
  for (size_t i = 0; i + 1 < n; ++i) {
    if (slopes[i] == 0.0f) {
      tangents_[i] = tangents_[i + 1] = 0.0f;
      continue;
    }
    const float a = tangents_[i] / slopes[i];
    const float b = tangents_[i + 1] / slopes[i];
    const float length = a * a + b * b;
    if (length > 9.0f) {
      const float scale = 3.0f / std::sqrt(length);
      tangents_[i] = scale * a * slopes[i];
      tangents_[i + 1] = scale * b * slopes[i];
    }
  }
}

float CurveSampler::Sample(float x) const {
  if (points_.empty())
    return 0.0f;
  if (x <= points_.front().x)
    return points_.front().y;
  if (x >= points_.back().x)
    return points_.back().y;
  // The span holding x: the last point at or before it, and the next
  const size_t i =
      std::upper_bound(points_.begin(), points_.end(), x,
                       [](float at, glm::vec2 p) { return at < p.x; }) -
      points_.begin() - 1;
  const glm::vec2 a = points_[i], b = points_[i + 1];
  const float h = b.x - a.x;
  if (h <= 0.0f)
    return b.y;
  // Cubic Hermite between the two
  const float t = (x - a.x) / h;
  const float t2 = t * t, t3 = t2 * t;
  return (2.0f * t3 - 3.0f * t2 + 1.0f) * a.y +
         (t3 - 2.0f * t2 + t) * h * tangents_[i] +
         (-2.0f * t3 + 3.0f * t2) * b.y + (t3 - t2) * h * tangents_[i + 1];
}

void to_json(nlohmann::json& json, const Curve& curve) {
  json = nlohmann::json::array();
  for (const glm::vec2 p : curve.points)
    json.push_back({p.x, p.y});
}

void from_json(const nlohmann::json& json, Curve& curve) {
  curve.points.clear();
  if (!json.is_array())
    return;
  for (const auto& p : json)
    if (p.is_array() && p.size() == 2 && p[0].is_number() &&
        p[1].is_number())
      curve.points.emplace_back(p[0].get<float>(), p[1].get<float>());
}

}  // namespace Math
