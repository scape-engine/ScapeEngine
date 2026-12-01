// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <iostream>

#include "engine/ecs/components/motion_component.h"
#include "engine/ecs/components/transform_component.h"
#include "engine/transform/motion.h"

namespace Tests {

static bool Near(double a, double b, double e = 1e-5) {
  return std::abs(a - b) < e;
}
static bool Near(const glm::vec3& a, const glm::vec3& b) {
  return glm::length(a - b) < 1e-4f;
}

// The cycle fraction and the offset that sets it, an orbit and a spin a
// quarter round, pausing, and a light looking at the centre
void TestMotion() {
  assert(Near(Motion::Fraction(450.0, 1800.0, 0.0, 0.0f), 0.25));
  assert(Near(Motion::Fraction(450.0, 1800.0, 900.0, 0.0f), 0.75));
  assert(Near(Motion::Fraction(0.0, 1800.0, 0.0, 90.0f), 0.25));
  assert(Near(Motion::Fraction(-450.0, 1800.0, 0.0, 0.0f), 0.75));
  assert(Motion::Fraction(5.0, 0.0, 0.0, 0.0f) == 0.0);
  for (double f : {0.0, 0.1, 0.5, 0.99}) {
    const double offset = Motion::OffsetFor(1e9 + 123.0, 1800.0, 30.0f, f);
    assert(offset >= 0.0 && offset < 1800.0);
    assert(Near(Motion::Fraction(1e9 + 123.0, 1800.0, offset, 30.0f), f));
  }

  ECS ecs;
  auto [sun, sun_transform] = ecs.CreateEntity("Sun");
  sun_transform.position_ = glm::vec3(10.0f, 0.0f, 0.0f);
  auto& orbit = ecs.Reg().emplace<OrbitComponent>(sun);
  orbit.period_ = 100.0;
  ecs.Reg().emplace<LookAtComponent>(sun);
  auto [planet, planet_transform] = ecs.CreateEntity("Planet");
  auto& spin = ecs.Reg().emplace<SpinComponent>(planet);
  spin.period_ = 100.0;

  // At angle 0 the start is taken from the entity
  Motion::Update(ecs, 0.0, 0.0);
  assert(orbit.started_ && Near(orbit.start_, glm::vec3(10.0f, 0.0f, 0.0f)));
  assert(Near(sun_transform.position_, glm::vec3(10.0f, 0.0f, 0.0f)));
  // Its forward (+Z) points at the origin
  assert(Near(sun_transform.rotation_ * glm::vec3(0.0f, 0.0f, 1.0f),
              glm::vec3(-1.0f, 0.0f, 0.0f)));

  // A quarter turn about +Y carries +X to -Z
  Motion::Update(ecs, 25.0, 25.0);
  assert(Near(sun_transform.position_, glm::vec3(0.0f, 0.0f, -10.0f)));
  assert(Near(sun_transform.rotation_ * glm::vec3(0.0f, 0.0f, 1.0f),
              glm::vec3(0.0f, 0.0f, 1.0f)));
  assert(Near(planet_transform.rotation_ * glm::vec3(1.0f, 0.0f, 0.0f),
              glm::vec3(0.0f, 0.0f, -1.0f)));

  // Paused, the clock's advance goes into the offset
  orbit.paused_ = true;
  Motion::Update(ecs, 50.0, 25.0);
  assert(Near(sun_transform.position_, glm::vec3(0.0f, 0.0f, -10.0f)));
  orbit.paused_ = false;
  Motion::Update(ecs, 75.0, 25.0);
  assert(Near(sun_transform.position_, glm::vec3(-10.0f, 0.0f, 0.0f)));

  std::cout << "Motion: OK" << std::endl;
}

}  // namespace Tests
