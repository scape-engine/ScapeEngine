#ifndef SAMPLE_H
#define SAMPLE_H

#include <array>

#include <glm/glm.hpp>

#include "../constraints/constraint_system.h"  // ! remove dependency

namespace PCG {

//=============================================================================
// SAMPLE RESULT - What generators produce at a point
//=============================================================================
struct Sample {
  // Material layers a graph can weigh (its Output Weight nodes)
  static constexpr int kLayers = 8;

  float height = 0.0f;
  float slope = 0.0f;
  float curvature = 0.0f;
  glm::vec2 gradient{0.0f};
  Properties properties;
  // How much of each material layer shows here; a graph without Output
  // Weight nodes leaves them 0
  std::array<float, kLayers> weights{};
  const Rule* matched_rule = nullptr;
};

}  // namespace PCG

#endif  // SAMPLE_H