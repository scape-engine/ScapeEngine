// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <iostream>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/ecs/components/light_component.h"
#include "engine/renderer/lighting/light.h"
#include "engine/renderer/skybox/atmosphere.h"
#include "engine/renderer/skybox/time_of_day.h"
#include "engine/time/time.h"
#include "engine/transform/motion.h"

namespace Tests {

// The sky's atmosphere and sun: light through the air, which atmosphere
// and which light the sky takes, and the day cycle's sun
void TestAtmosphere() {
  const SkyAtmosphereComponent earth;
  const glm::vec3 ground(0.0f, earth.ground_radius_ + 1.0f, 0.0f);
  const glm::vec3 up(0.0f, 1.0f, 0.0f);
  const glm::vec3 horizon = glm::normalize(glm::vec3(1.0f, 0.02f, 0.0f));

  // Straight up keeps more than towards the horizon, which reddens
  const glm::vec3 overhead = Atmosphere::Transmittance(earth, ground, up);
  const glm::vec3 low = Atmosphere::Transmittance(earth, ground, horizon);
  assert(overhead.b > 0.6f && overhead.b < 1.0f);
  for (int c = 0; c < 3; ++c)
    assert(low[c] < overhead[c]);
  assert(low.r > low.g && low.g > low.b);
  // Into the ground: nothing; above the air, looking away: everything
  assert(Atmosphere::Transmittance(earth, ground, -up) == glm::vec3(0.0f));
  const glm::vec3 space = ground + up * 200000.0f;
  assert(Atmosphere::Transmittance(earth, space, up) == glm::vec3(1.0f));

  // The ground at the entity, or the centre there
  SkyAtmosphereComponent planet = earth;
  planet.transform_mode_ =
      AtmosphereTransformMode::PlanetCenterAtComponentTransform;
  planet.ground_radius_ = 1000.0f;
  const glm::mat4 at = glm::translate(glm::mat4(1.0f), glm::vec3(5, 6, 7));
  assert(Atmosphere::Centre(planet, at) == glm::vec3(5, 6, 7));
  assert(Atmosphere::Centre(earth, at) ==
         glm::vec3(5, 6 - earth.ground_radius_, 7));

  ECS ecs;
  // No atmosphere: Earth's, ground at the origin; no light: no sun
  AtmosphereView none = Atmosphere::Gather(ecs, glm::vec3(0.0f));
  assert(none.settings == earth && none.sun_light == entt::null);
  assert(none.centre == glm::vec3(0.0f, -earth.ground_radius_, 0.0f));

  // The nearest of two atmospheres
  auto [near_entity, near_transform] = ecs.CreateEntity("Near");
  ecs.Add<SkyAtmosphereComponent>(near_entity, planet);
  near_transform.model_ = glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, 0));
  auto [far_entity, far_transform] = ecs.CreateEntity("Far");
  SkyAtmosphereComponent big = planet;
  big.ground_radius_ = 2000.0f;
  ecs.Add<SkyAtmosphereComponent>(far_entity, big);
  far_transform.model_ =
      glm::translate(glm::mat4(1.0f), glm::vec3(1.0e6f, 0, 0));
  assert(Atmosphere::Gather(ecs, glm::vec3(10, 0, 0)).settings == planet);
  assert(Atmosphere::Gather(ecs, glm::vec3(9.9e5f, 0, 0)).settings == big);
  ecs.Get<SkyAtmosphereComponent>(far_entity).enabled_ = false;
  assert(Atmosphere::Gather(ecs, glm::vec3(9.9e5f, 0, 0)).settings == planet);

  // An unflagged light is the sun while none is flagged; it shines along +Z
  auto [first, first_transform] = ecs.CreateEntity("First");
  ecs.Add<DirectionalLightComponent>(first);
  first_transform.model_ = glm::mat4(1.0f);
  AtmosphereView view = Atmosphere::Gather(ecs, glm::vec3(0.0f));
  assert(view.sun_light == first);
  assert(view.sun_direction == glm::vec3(0.0f, 0.0f, -1.0f));
  auto [flagged, flagged_transform] = ecs.CreateEntity("Flagged");
  auto& sun = ecs.Add<DirectionalLightComponent>(flagged);
  sun.color_ = glm::vec3(1.0f, 0.5f, 0.25f);
  sun.intensity_ = 2.0f;
  sun.atmosphere_sun_ = true;
  flagged_transform.model_ = glm::rotate(
      glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
  view = Atmosphere::Gather(ecs, glm::vec3(0.0f));
  assert(view.sun_light == flagged);
  assert(glm::length(view.sun_direction - glm::vec3(0, 1, 0)) < 1e-5f);
  assert(view.sun_radiance == glm::vec3(2.0f, 1.0f, 0.5f));
  sun.enabled_ = false;
  assert(Atmosphere::Gather(ecs, glm::vec3(0.0f)).sun_light == first);
  // Setting the sun flags it alone
  sun.enabled_ = true;
  Atmosphere::SetSun(ecs, first);
  assert(!sun.atmosphere_sun_ &&
         ecs.Get<DirectionalLightComponent>(first).atmosphere_sun_);
  assert(Atmosphere::Gather(ecs, glm::vec3(0.0f)).sun_light == first);
  Atmosphere::SetSun(ecs, flagged);
  assert(Atmosphere::Gather(ecs, glm::vec3(0.0f)).sun_light == flagged);
  sun.enabled_ = false;

  // A day added to the sun light turns it with the world clock: its sky
  // sun at SunDirection's, held while paused
  {
    ECS days;
    auto [light, light_transform] = days.CreateEntity("Sun");
    days.Add<DirectionalLightComponent>(light);
    assert(TimeOfDay::Find(days) == entt::null);
    TimeOfDay::AddDay(days, light, 1200.0, 0.25);
    assert(TimeOfDay::Find(days) == light);
    assert(std::abs(TimeOfDay::Get(days, light) - 0.25) < 1e-6);
    for (float time : {0.0f, 0.25f, 0.4f, 0.5f, 0.75f}) {
      TimeOfDay::Set(days, light, time);
      Motion::Update(days, Time::World(), 0.0);
      // The sky's sun is against the light's forward axis
      const glm::vec3 sun =
          -(light_transform.rotation_ * glm::vec3(0.0f, 0.0f, 1.0f));
      assert(glm::length(sun - TimeOfDay::SunDirection(time)) < 1e-4f);
    }
    TimeOfDay::SetPeriod(days, light, 600.0);
    assert(std::abs(TimeOfDay::Get(days, light) - 0.75) < 1e-6);
  }

  // Sunrise in +x, noon overhead, sunset in -x, midnight below
  assert(TimeOfDay::SunDirection(0.25f).x > 0.99f);
  assert(TimeOfDay::SunDirection(0.5f).y > 0.99f);
  assert(TimeOfDay::SunDirection(0.75f).x < -0.99f);
  assert(TimeOfDay::SunDirection(0.0f).y < -0.99f);
  assert(TimeOfDay::Text(0.5f) == "12:00");
  assert(TimeOfDay::Text(0.75f) == "18:00");

  // The sky's light: blue by day, less at sunset, a little in twilight,
  // none at night or above the air; the table holds it by texel centres
  const glm::vec3 noon = Atmosphere::SkyIrradiance(earth, 0.0f, 1.0f);
  const glm::vec3 sunset = Atmosphere::SkyIrradiance(earth, 0.0f, 0.05f);
  const glm::vec3 twilight = Atmosphere::SkyIrradiance(earth, 0.0f, -0.05f);
  assert(noon.b > noon.r && noon.b > 0.0f);
  assert(sunset.b < noon.b && twilight.b < sunset.b && twilight.b > 0.0f);
  assert(Atmosphere::SkyIrradiance(earth, 0.0f, -1.0f) == glm::vec3(0.0f));
  assert(Atmosphere::SkyIrradiance(earth, earth.atmosphere_height_, 1.0f) ==
         glm::vec3(0.0f));
  assert(Atmosphere::SkyIrradiance(planet, 0.0f, 1.0f).b > 0.0f);
  const std::vector<glm::vec3> table = Atmosphere::IrradianceTable(planet);
  assert(table.size() ==
         size_t(Atmosphere::kIrradianceWidth * Atmosphere::kIrradianceHeight));
  const float last = 2.0f * (Atmosphere::kIrradianceWidth - 0.5f) /
                         Atmosphere::kIrradianceWidth -
                     1.0f;
  const float bottom_row = planet.atmosphere_height_ * 0.5f /
                    Atmosphere::kIrradianceHeight;
  assert(table[Atmosphere::kIrradianceWidth - 1] ==
         Atmosphere::SkyIrradiance(planet, bottom_row, last));

  // A held light: within its clamp it is unchanged; past it up turns toward
  // it by the clamp, mirrored once set, and the hold fades out with height
  const auto from_up = [](float degrees) {
    const float r = glm::radians(degrees);
    return glm::vec3(std::sin(r), std::cos(r), 0.0f);
  };
  const auto near = [](glm::vec3 a, glm::vec3 b) {
    return glm::length(a - b) < 1e-4f;
  };
  assert(near(Light::Held(from_up(40.0f), up, 0.0f, 55.0f, 4000.0f, 5000.0f),
              from_up(40.0f)));
  assert(near(Light::Held(from_up(80.0f), up, 0.0f, 55.0f, 4000.0f, 5000.0f),
              from_up(55.0f)));
  assert(near(Light::Held(from_up(120.0f), up, 0.0f, 55.0f, 4000.0f, 5000.0f),
              from_up(55.0f)));
  assert(near(Light::Held(from_up(160.0f), up, 0.0f, 55.0f, 4000.0f, 5000.0f),
              from_up(20.0f)));
  assert(near(Light::Held(from_up(80.0f), up, 9000.0f, 55.0f, 4000.0f, 5000.0f),
              from_up(80.0f)));
  assert(near(Light::Held(from_up(80.0f), up, 0.0f, 180.0f, 0.0f, 0.0f),
              from_up(80.0f)));

  std::cout << "Atmosphere: OK" << std::endl;
}

}  // namespace Tests
