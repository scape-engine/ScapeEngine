#include "time_of_day.h"

#include <cmath>
#include <cstdio>

#include <glm/gtc/constants.hpp>

#include "engine/ecs/components/light_component.h"
#include "engine/ecs/components/motion_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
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

Entity Find(ECS& ecs, Entity preferred, const glm::vec3& viewpoint) {
  if (HasCycle(ecs, preferred))
    return preferred;
  // The planet's own day there, else its sun's cycle
  const AtmosphereView view = Atmosphere::Gather(ecs, viewpoint);
  if (HasCycle(ecs, view.day))
    return view.day;
  if (HasCycle(ecs, view.sun_light))
    return view.sun_light;
  for (auto [entity, spin] : ecs.View<SpinComponent>().each())
    return entity;
  for (auto [entity, orbit] : ecs.View<OrbitComponent>().each())
    return entity;
  return entt::null;
}

std::vector<Entity> System(ECS& ecs, Entity entity) {
  std::vector<Entity> cycles = {entity};
  const auto* light = ecs.Reg().try_get<DirectionalLightComponent>(entity);
  if (!light || light->sun_index_ < 0)
    return cycles;
  const auto source = [&](Entity e) {
    const auto* instance = ecs.Reg().try_get<ProceduralInstanceComponent>(e);
    return instance ? instance->source_ : entt::null;
  };
  for (auto [other, sun] : ecs.View<DirectionalLightComponent>().each())
    if (other != entity && sun.sun_index_ >= 0 &&
        source(other) == source(entity) && HasCycle(ecs, other))
      cycles.push_back(other);
  return cycles;
}

double Get(ECS& ecs, Entity entity) {
  double fraction = 0.0;
  _Visit(ecs, entity, [&](auto& cycle) {
    fraction = Motion::Fraction(Time::World(), cycle.period_, cycle.offset_,
                                cycle.phase_);
  });
  return fraction;
}

void Set(ECS& ecs, Entity entity, double fraction, bool whole_system) {
  for (Entity each :
       whole_system ? System(ecs, entity) : std::vector<Entity>{entity})
    _Visit(ecs, each, [&](auto& cycle) {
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

void SetPeriod(ECS& ecs, Entity entity, double period, bool whole_system) {
  // Each kept where it is in its cycle
  for (Entity each :
       whole_system ? System(ecs, entity) : std::vector<Entity>{entity}) {
    const double fraction = Get(ecs, each);
    _Visit(ecs, each, [&](auto& cycle) { cycle.period_ = period; });
    Set(ecs, each, fraction);
  }
}

bool Paused(ECS& ecs, Entity entity) {
  bool paused = false;
  _Visit(ecs, entity, [&](auto& cycle) { paused = cycle.paused_; });
  return paused;
}

void SetPaused(ECS& ecs, Entity entity, bool paused, bool whole_system) {
  for (Entity each :
       whole_system ? System(ecs, entity) : std::vector<Entity>{entity})
    _Visit(ecs, each, [&](auto& cycle) { cycle.paused_ = paused; });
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
