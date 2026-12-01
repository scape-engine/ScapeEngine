#include "motion.h"

#include <cmath>

#include <glm/gtc/constants.hpp>

#include "engine/ecs/components/motion_component.h"
#include "engine/transform/transform.h"

namespace Motion {
namespace {

// The turn about `axis` a cycle has made at `clock`; none for a zero axis or
// period
glm::quat Turn(const glm::vec3& axis, double clock, double period,
               double offset, float phase) {
  if (period <= 0.0 || glm::length(axis) <= 0.0f)
    return glm::identity<glm::quat>();
  const double angle =
      Fraction(clock, period, offset, phase) * glm::two_pi<double>();
  return glm::angleAxis(static_cast<float>(angle), glm::normalize(axis));
}

}  // namespace

double Fraction(double clock, double period, double offset, float phase) {
  if (period <= 0.0)
    return 0.0;
  const double turns = (clock + offset) / period + phase / 360.0;
  return turns - std::floor(turns);
}

double OffsetFor(double clock, double period, float phase, double fraction) {
  if (period <= 0.0)
    return 0.0;
  const double now = Fraction(clock, period, 0.0, phase);
  double offset = (fraction - now) * period;
  return offset - std::floor(offset / period) * period;
}

void Update(ECS& ecs, double clock, double delta) {
  for (auto [entity, spin, transform] :
       ecs.View<SpinComponent, TransformComponent>().each()) {
    if (!spin.enabled_)
      continue;
    if (spin.paused_)
      spin.offset_ -= delta;
    if (!spin.started_) {
      spin.start_ = transform.rotation_;
      spin.started_ = true;
    }
    Transform::SetRotation(transform,
                           Turn(spin.axis_, clock, spin.period_,
                                spin.offset_, spin.phase_) *
                               spin.start_);
  }

  for (auto [entity, orbit, transform] :
       ecs.View<OrbitComponent, TransformComponent>().each()) {
    if (!orbit.enabled_)
      continue;
    if (orbit.paused_)
      orbit.offset_ -= delta;
    if (!orbit.started_) {
      orbit.start_ = transform.position_;
      orbit.started_ = true;
    }
    Transform::SetPosition(transform,
                           Turn(orbit.axis_, clock, orbit.period_,
                                orbit.offset_, orbit.phase_) *
                               orbit.start_);
  }

  for (auto [entity, look, transform] :
       ecs.View<LookAtComponent, TransformComponent>().each()) {
    if (!look.enabled_ || transform.position_ == look.target_)
      continue;
    Transform::SetRotation(
        transform, Transform::LookAt(transform.position_, look.target_));
  }
}

}  // namespace Motion
