#include "time_of_day.h"

#include <cmath>
#include <cstdio>

#include <glm/gtc/constants.hpp>

#include "engine/renderer/skybox/atmosphere.h"
#include "engine/transform/transform.h"

namespace TimeOfDay {
namespace {

float time_ = 0.5f;
float speed_ = 0.05f;
bool paused_ = true;

void _Apply(ECS& ecs) {
  const Entity sun = Atmosphere::Gather(ecs, glm::vec3(0.0f)).sun_light;
  if (sun == entt::null)
    return;
  // The light shines away from the sun, along its forward axis
  Transform::SetRotation(ecs.Get<TransformComponent>(sun),
                         Transform::LookAt(glm::vec3(0.0f),
                                           -SunDirection(time_)),
                         Space::WORLD);
}

}  // namespace

float Get() {
  return time_;
}

void Set(ECS& ecs, float time) {
  time_ = time - std::floor(time);
  _Apply(ecs);
}

float Speed() {
  return speed_;
}

void SetSpeed(float speed) {
  speed_ = speed;
}

bool Paused() {
  return paused_;
}

void SetPaused(bool paused) {
  paused_ = paused;
}

void Update(ECS& ecs, float dt) {
  if (paused_)
    return;
  Set(ecs, time_ + dt * speed_ / glm::two_pi<float>());
}

glm::vec3 SunDirection(float time) {
  // Rises in +x, overhead at noon, sets in -x, tilted a little off the
  // zenith so it never lines up with the up axis
  const float angle = (time - 0.25f) * glm::two_pi<float>();
  return glm::normalize(
      glm::vec3(std::cos(angle), std::sin(angle), 0.1f));
}

std::string Text(float time) {
  const int minutes = static_cast<int>(time * 24.0f * 60.0f) % (24 * 60);
  char text[8];
  std::snprintf(text, sizeof(text), "%02d:%02d", minutes / 60, minutes % 60);
  return text;
}

}  // namespace TimeOfDay
