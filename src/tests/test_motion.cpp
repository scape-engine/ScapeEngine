// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>

#include <entt/locator/locator.hpp>

#include "engine/ecs/components/motion_component.h"
#include "engine/ecs/components/transform_component.h"
#include "engine/transform/motion.h"
#include "engine/transform/transform_system.h"
#include "world/day_cycle.h"

namespace Tests {

static bool Near(double a, double b, double e = 1e-5) {
  return std::abs(a - b) < e;
}
static bool Near(const glm::vec3& a, const glm::vec3& b) {
  return glm::length(a - b) < 1e-4f;
}

static float _Bits(uint32_t bits) {
  float value;
  std::memcpy(&value, &bits, 4);
  return value;
}

// A star system's suns as the spawner makes them (on the day's angle-0
// direction, an Orbit about the day's axis, a Spread, looking at the
// centre) against the reference game's star positions: worldgen's DayAngle,
// SunDirection and SunOffset, which match the game's live stars. The axis
// and distance are a live binary system's (00040700f9940113)
static void TestSystemSuns() {
  const Worldgen::Vec4 axis = {_Bits(0x3e58393d), _Bits(0xbebf1430),
                               _Bits(0x3f674552), 1.0f};
  const float distance = _Bits(0x4bcf29fb), spread = 0.225f;
  const int day = 1800;
  const Worldgen::Vec4 noon = Worldgen::SunDirection(axis, 0.0f);
  const glm::vec3 start =
      glm::normalize(glm::vec3(noon.x, noon.y, noon.z)) * distance;

  ECS ecs;
  Entity suns[3];
  for (int i = 0; i < 3; ++i) {
    auto [sun, transform] = ecs.CreateEntity("Sun");
    transform.position_ = start;
    auto& orbit = ecs.Reg().emplace<OrbitComponent>(sun);
    orbit.axis_ = glm::vec3(axis.x, axis.y, axis.z);
    orbit.period_ = day;
    ecs.Reg().emplace<SpreadComponent>(sun).index_ = i;
    ecs.Reg().emplace<LookAtComponent>(sun);
    suns[i] = sun;
  }
  const auto position = [&](int i) {
    return ecs.Get<TransformComponent>(suns[i]).position_;
  };

  double previous = 0.0;
  for (double clock :
       {0.0, 123.4, 900.0, 1799.9, 1764806400.25, 1764807333.5}) {
    Motion::Update(ecs, clock, clock - previous);
    previous = clock;
    // The cycle's angle is the game's day angle
    const int64_t whole = static_cast<int64_t>(std::floor(clock));
    const float angle = Worldgen::DayAngle(
        whole, static_cast<float>(clock - whole), 0, day);
    assert(Near(Motion::Fraction(clock, day, 0.0, 0.0f) * 360.0, angle,
                1e-3));
    for (int i = 0; i < 3; ++i) {
      const Worldgen::Vec4 d = Worldgen::SunOffset(
          Worldgen::SunDirection(axis, angle), i, spread);
      const glm::vec3 star = glm::vec3(d.x, d.y, d.z) * distance;
      assert(glm::length(position(i) - star) < distance * 2e-5f);
      // Its light shines at the centre
      assert(Near(ecs.Get<TransformComponent>(suns[i]).rotation_ *
                      glm::vec3(0.0f, 0.0f, 1.0f),
                  -glm::normalize(position(i))));
    }
  }
  // The suns sit apart, as far out as each other
  assert(glm::length(position(1) - position(0)) > distance * 0.2f);
  assert(std::abs(glm::length(position(2)) - distance) <
         distance * 1e-5f);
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

  TestSystemSuns();

  // A moved child updates itself and its own children, not the clean
  // ancestors above it (the root's unflagged change stays unapplied)
  {
    if (!entt::locator<ECS>::has_value())
      entt::locator<ECS>::emplace();
    ECS& main = ECS::Main();
    auto [root, root_transform] = main.CreateEntity("Root");
    auto [child, child_transform] = main.CreateEntity("Child", root);
    auto [leaf, leaf_transform] = main.CreateEntity("Leaf", child);
    root_transform.position_ = glm::vec3(1.0f, 0.0f, 0.0f);
    leaf_transform.position_ = glm::vec3(0.0f, 0.0f, 3.0f);
    TransformSystem system;
    system.Perform(glm::mat4(1.0f));
    root_transform.position_ = glm::vec3(100.0f, 0.0f, 0.0f);
    child_transform.position_ = glm::vec3(0.0f, 2.0f, 0.0f);
    child_transform.modified_ = true;
    system.Perform(glm::mat4(1.0f));
    assert(Near(glm::vec3(root_transform.model_[3]), glm::vec3(1, 0, 0)));
    assert(Near(glm::vec3(leaf_transform.model_[3]), glm::vec3(1, 2, 3)));
    main.DestroyEntity(root);
  }
  std::cout << "Motion: OK" << std::endl;
}

}  // namespace Tests
