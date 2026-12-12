#ifndef MATH_GRADIENT_H
#define MATH_GRADIENT_H

#include <algorithm>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

namespace Math {

// Colours at stops from 0 to 1, as Blender's Color Ramp: between two stops
// the colour blends (or holds the first's, Constant); before the first and
// after the last it holds theirs
struct Gradient {
  struct Stop {
    float at = 0.0f;
    glm::vec4 colour{0.0f, 0.0f, 0.0f, 1.0f};

    bool operator==(const Stop&) const = default;
  };
  enum class Interpolation { Linear, Constant, Ease };

  std::vector<Stop> stops = {{0.0f, {0.0f, 0.0f, 0.0f, 1.0f}},
                             {1.0f, {1.0f, 1.0f, 1.0f, 1.0f}}};
  Interpolation interpolation = Interpolation::Linear;

  bool operator==(const Gradient&) const = default;
};

// The colour at `t`; stops in any order. No stops: transparent black
inline glm::vec4 Evaluate(const Gradient& gradient, float t) {
  const Gradient::Stop* below = nullptr;
  const Gradient::Stop* above = nullptr;
  for (const Gradient::Stop& stop : gradient.stops) {
    if (stop.at <= t && (!below || stop.at >= below->at))
      below = &stop;
    if (stop.at > t && (!above || stop.at < above->at))
      above = &stop;
  }
  if (!below && !above)
    return glm::vec4(0.0f);
  if (!below)
    return above->colour;
  if (!above || gradient.interpolation == Gradient::Interpolation::Constant)
    return below->colour;
  float f = (t - below->at) / (above->at - below->at);
  if (gradient.interpolation == Gradient::Interpolation::Ease)
    f = f * f * (3.0f - 2.0f * f);
  return glm::mix(below->colour, above->colour, f);
}

// {"interpolation": "Linear", "stops": [[at, r, g, b, a], ...]}
inline void to_json(nlohmann::json& json, const Gradient& gradient) {
  static const char* names[] = {"Linear", "Constant", "Ease"};
  json = {{"interpolation", names[static_cast<int>(gradient.interpolation)]},
          {"stops", nlohmann::json::array()}};
  for (const Gradient::Stop& stop : gradient.stops)
    json["stops"].push_back({stop.at, stop.colour.r, stop.colour.g,
                             stop.colour.b, stop.colour.a});
}

inline void from_json(const nlohmann::json& json, Gradient& gradient) {
  const std::string interpolation = json.value("interpolation", "Linear");
  gradient.interpolation = interpolation == "Constant"
                               ? Gradient::Interpolation::Constant
                           : interpolation == "Ease"
                               ? Gradient::Interpolation::Ease
                               : Gradient::Interpolation::Linear;
  gradient.stops.clear();
  for (const nlohmann::json& stop : json.value("stops", nlohmann::json::array()))
    if (stop.is_array() && stop.size() == 5)
      gradient.stops.push_back(
          {stop[0].get<float>(),
           {stop[1].get<float>(), stop[2].get<float>(), stop[3].get<float>(),
            stop[4].get<float>()}});
}

}  // namespace Math

#endif  // MATH_GRADIENT_H
