#ifndef MOTION_COMPONENT_H
#define MOTION_COMPONENT_H

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// Motion driven by the world clock (Time::World), so every viewer of a world
// sees it at the same place. A cycle's angle is
// 360 * fract((clock + offset_) / period_) + phase_ degrees; paused, its
// offset takes back the clock's advance, so the angle holds. Its start is its
// entity's pose at angle 0, taken from the entity when first moved

// Turns its entity about axis_ (its parent's space): a day for a planet, or
// for a light that stands for the sun in a scene without one
struct SpinComponent {
  bool enabled_ = true;
  glm::vec3 axis_ = glm::vec3(0.0f, 1.0f, 0.0f);
  double period_ = 86400.0;  // seconds a turn takes
  double offset_ = 0.0;      // seconds added to the clock
  float phase_ = 0.0f;       // degrees
  bool paused_ = false;
  glm::quat start_ = glm::identity<glm::quat>();
  bool started_ = false;
};

// Carries its entity round its parent's origin about axis_: its position at
// angle 0 (start_) turned by the angle
struct OrbitComponent {
  bool enabled_ = true;
  glm::vec3 axis_ = glm::vec3(0.0f, 1.0f, 0.0f);
  double period_ = 86400.0;
  double offset_ = 0.0;
  float phase_ = 0.0f;
  bool paused_ = false;
  glm::vec3 start_ = glm::vec3(0.0f);
  bool started_ = false;
};

// Turns its entity's forward axis (+Z) toward target_, a point in its
// parent's space, after it has moved: a sun's light toward its system's
// centre
struct LookAtComponent {
  bool enabled_ = true;
  glm::vec3 target_ = glm::vec3(0.0f);
};

#endif  // MOTION_COMPONENT_H
