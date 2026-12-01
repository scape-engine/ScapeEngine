// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <iostream>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/ecs/components/light_component.h"
#include "engine/renderer/skybox/atmosphere.h"
#include "engine/renderer/skybox/time_of_day.h"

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

  std::cout << "Atmosphere: OK" << std::endl;
}

}  // namespace Tests
