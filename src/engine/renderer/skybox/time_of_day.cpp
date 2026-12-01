#include "time_of_day.h"

#include <cmath>
#include <cstdio>

#include <glm/gtc/constants.hpp>

#include "engine/ecs/components/motion_component.h"
#include "engine/renderer/skybox/atmosphere.h"
#include "engine/time/time.h"
#include "engine/transform/motion.h"
#include "engine/transform/transform.h"

namespace TimeOfDay {
namespace {

// Calls `visit` with the entity's Spin, else its Orbit; false with neither
template <typename Visit>
bool _Visit(ECS& ecs, Entity entity, Visit&& visit) {
  if (!ecs.Reg().valid(entity))
    return false;
  if (auto* spin = ecs.Reg().try_get<SpinComponent>(entity)) {
    visit(*spin);
    return true;
  }
  if (auto* orbit = ecs.Reg().try_get<OrbitComponent>(entity)) {
    visit(*orbit);
    return true;
  }
  return false;
}

}  // namespace

bool HasCycle(ECS& ecs, Entity entity) {
  return _Visit(ecs, entity, [](auto&) {});
}

Entity Find(ECS& ecs, Entity preferred) {
  if (HasCycle(ecs, preferred))
    return preferred;
  const Entity sun = Atmosphere::Gather(ecs, glm::vec3(0.0f)).sun_light;
  if (HasCycle(ecs, sun))
    return sun;
  for (auto [entity, spin] : ecs.View<SpinComponent>().each())
    return entity;
  for (auto [entity, orbit] : ecs.View<OrbitComponent>().each())
    return entity;
  return entt::null;
}

double Get(ECS& ecs, Entity entity) {
  double fraction = 0.0;
  _Visit(ecs, entity, [&](auto& cycle) {
    fraction = Motion::Fraction(Time::World(), cycle.period_, cycle.offset_,
                                cycle.phase_);
  });
  return fraction;
}

void Set(ECS& ecs, Entity entity, double fraction) {
  _Visit(ecs, entity, [&](auto& cycle) {
    cycle.offset_ = Motion::OffsetFor(Time::World(), cycle.period_,
                                      cycle.phase_,
                                      fraction - std::floor(fraction));
  });
}

double Period(ECS& ecs, Entity entity) {
  double period = 0.0;
  _Visit(ecs, entity, [&](auto& cycle) { period = cycle.period_; });
  return period;
}

void SetPeriod(ECS& ecs, Entity entity, double period) {
  // Kept where it is in the cycle
  const double fraction = Get(ecs, entity);
  _Visit(ecs, entity, [&](auto& cycle) { cycle.period_ = period; });
  Set(ecs, entity, fraction);
}

bool Paused(ECS& ecs, Entity entity) {
  bool paused = false;
  _Visit(ecs, entity, [&](auto& cycle) { paused = cycle.paused_; });
  return paused;
}

void SetPaused(ECS& ecs, Entity entity, bool paused) {
  _Visit(ecs, entity, [&](auto& cycle) { cycle.paused_ = paused; });
}

void AddDay(ECS& ecs, Entity light, double period, double fraction) {
  // SunDirection's path is a cone about +z: the light's midnight rotation
  // (shining away from the sun along its forward axis) turned about it
  SpinComponent& spin = ecs.Reg().emplace_or_replace<SpinComponent>(light);
  spin.axis_ = glm::vec3(0.0f, 0.0f, 1.0f);
  spin.period_ = period;
  spin.start_ = Transform::LookAt(glm::vec3(0.0f), -SunDirection(0.0f));
  spin.started_ = true;
  Set(ecs, light, fraction);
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
