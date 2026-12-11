// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <iostream>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/ecs/components/light_component.h"
#include "engine/ecs/components/motion_component.h"
#include "engine/ecs/components/cloud_weather_component.h"
#include "engine/ecs/components/fog_weather_component.h"
#include "engine/ecs/components/sky_weather_component.h"
#include "engine/ecs/components/weather_component.h"
#include "engine/renderer/clouds/volumetric_cloud_pass.h"
#include "engine/renderer/fog/height_fog_pass.h"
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

  // A weather event on the Weather the sky follows moves its graded colours
  // toward the sky's own for that kind by its intensity; no link, none under
  // way, or off: the sky's own
  auto [weather_entity, weather_transform] = ecs.CreateEntity("Weather");
  WeatherComponent& weather = ecs.Add<WeatherComponent>(weather_entity);
  weather.kinds_ = {{.id_ = 3, .name_ = "Rain"}, {.id_ = 7, .name_ = "Storm"}};
  SkyWeatherComponent& follows = ecs.Add<SkyWeatherComponent>(near_entity);
  SkyGrade storm;
  storm.sky_colour = glm::vec4(1.0f);
  storm.march_steps = 16;
  follows.grades_ = {{.kind_ = 7, .grade_ = storm}};
  weather.active_ = 7;
  weather.intensity_ = 0.5f;
  assert(Atmosphere::Gather(ecs, glm::vec3(10, 0, 0)).settings == planet);
  follows.weather_ = LinkTo(ecs, weather_entity);
  const SkyGrade half = Atmosphere::Gather(ecs, glm::vec3(10, 0, 0)).settings.grade_;
  assert(half.sky_colour ==
         glm::mix(planet.grade_.sky_colour, glm::vec4(1.0f), 0.5f));
  assert(half.march_steps == 12);
  assert(half.air_depth == planet.grade_.air_depth);
  weather.intensity_ = 1.0f;
  assert(Atmosphere::Gather(ecs, glm::vec3(10, 0, 0)).settings.grade_ == storm);
  weather.active_ = 0;
  assert(Atmosphere::Gather(ecs, glm::vec3(10, 0, 0)).settings == planet);
  // A kind with no colours of the sky's: the sky's own
  weather.active_ = 3;
  assert(Atmosphere::Gather(ecs, glm::vec3(10, 0, 0)).settings == planet);
  // The colours follow the kind's id, not its place: removing the first
  // kind leaves Storm's colours on Storm
  weather.kinds_.erase(weather.kinds_.begin());
  weather.active_ = 7;
  assert(Atmosphere::Gather(ecs, glm::vec3(10, 0, 0)).settings.grade_ == storm);
  // Fog and clouds follow it the same way, each through its own link
  const HeightFogComponent& fog = ecs.Add<HeightFogComponent>(near_entity);
  FogGrade thick = GradeOf(fog);
  thick.density_ = 0.01f;
  ecs.Add<FogWeatherComponent>(near_entity).grades_ = {
      {.kind_ = 7, .grade_ = thick}};
  const VolumetricCloudComponent& clouds =
      ecs.Add<VolumetricCloudComponent>(near_entity);
  CloudGrade overcast = GradeOf(clouds);
  overcast.coverage_ = 1.0f;
  ecs.Add<CloudWeatherComponent>(near_entity).grades_ = {
      {.kind_ = 7, .grade_ = overcast}};
  const glm::vec3 inside(10, 0, 0);
  assert(HeightFog::Gather(ecs, inside).settings == fog);
  assert(VolumetricClouds::Gather(ecs, inside).settings == clouds);
  ecs.Get<FogWeatherComponent>(near_entity).weather_ =
      LinkTo(ecs, weather_entity);
  ecs.Get<CloudWeatherComponent>(near_entity).weather_ =
      LinkTo(ecs, weather_entity);
  weather.intensity_ = 0.5f;
  assert(HeightFog::Gather(ecs, inside).settings.density_ ==
         glm::mix(fog.density_, 0.01f, 0.5f));
  assert(HeightFog::Gather(ecs, inside).settings.colour_ == fog.colour_);
  assert(VolumetricClouds::Gather(ecs, inside).settings.coverage_ ==
         glm::mix(clouds.coverage_, 1.0f, 0.5f));
  weather.intensity_ = 1.0f;
  weather.enabled_ = false;
  assert(Atmosphere::Gather(ecs, glm::vec3(10, 0, 0)).settings == planet);
  assert(HeightFog::Gather(ecs, inside).settings == fog);
  assert(VolumetricClouds::Gather(ecs, inside).settings == clouds);
  ecs.Remove<HeightFogComponent>(near_entity);
  ecs.Remove<FogWeatherComponent>(near_entity);
  ecs.Remove<VolumetricCloudComponent>(near_entity);
  ecs.Remove<CloudWeatherComponent>(near_entity);
  ecs.Remove<SkyWeatherComponent>(near_entity);
  ecs.DestroyEntity(weather_entity);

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

  // A system's suns lit by Direction (the reference game's one day per
  // system): each planet's atmosphere picks one by its Sun Index (0 by
  // default), whatever is flagged; a missing index falls back to the flag.
  // The Time of Day follows the viewer's sun, and sets the system's suns
  // alike or one alone
  {
    ECS system;
    const auto planet_at = [&](float x, int sun_index) {
      auto [entity, transform] = system.CreateEntity("Planet");
      SkyAtmosphereComponent air = planet;
      air.sun_index_ = sun_index;
      air.sun_lighting_ = SunLighting::Direction;
      system.Add<SkyAtmosphereComponent>(entity, air);
      transform.model_ = glm::translate(glm::mat4(1.0f), {x, 0.0f, 0.0f});
      return entity;
    };
    const Entity home = planet_at(0.0f, 0), away = planet_at(1.0e6f, 1);
    Entity suns[3];
    for (int i = 0; i < 3; ++i) {
      auto [light, transform] = system.CreateEntity("Sun");
      system.Add<DirectionalLightComponent>(light).sun_index_ = i;
      transform.model_ = glm::rotate(glm::mat4(1.0f), glm::radians(10.0f * i),
                                     glm::vec3(1.0f, 0.0f, 0.0f));
      TimeOfDay::AddDay(system, light, 1200.0, 0.25);
      suns[i] = light;
    }
    system.Get<DirectionalLightComponent>(suns[2]).atmosphere_sun_ = true;
    const glm::vec3 at_home(10.0f, 0.0f, 0.0f), at_away(1.0e6f, 10.0f, 0.0f);
    assert(Atmosphere::Gather(system, at_home).sun_light == suns[0]);
    assert(Atmosphere::Gather(system, at_away).sun_light == suns[1]);
    system.Get<SkyAtmosphereComponent>(away).sun_index_ = 5;
    assert(Atmosphere::Gather(system, at_away).sun_light == suns[2]);
    system.Get<SkyAtmosphereComponent>(away).sun_index_ = 1;
    (void)home;

    assert(TimeOfDay::Find(system, entt::null, at_home) == suns[0]);
    assert(TimeOfDay::Find(system, entt::null, at_away) == suns[1]);
    assert(TimeOfDay::System(system, suns[1]).size() == 3);
    TimeOfDay::Set(system, suns[1], 0.6, true);
    for (Entity sun : suns)
      assert(std::abs(TimeOfDay::Get(system, sun) - 0.6) < 1e-6);
    TimeOfDay::Set(system, suns[1], 0.9);
    assert(std::abs(TimeOfDay::Get(system, suns[1]) - 0.9) < 1e-6);
    assert(std::abs(TimeOfDay::Get(system, suns[0]) - 0.6) < 1e-6);
    TimeOfDay::SetPeriod(system, suns[0], 600.0, true);
    for (Entity sun : suns)
      assert(TimeOfDay::Period(system, sun) == 600.0);
    // An ordinary light is a system of its own
    auto [lamp, lamp_transform] = system.CreateEntity("Lamp");
    system.Add<DirectionalLightComponent>(lamp);
    assert(TimeOfDay::System(system, lamp).size() == 1);
  }

  // Lit by Position (the default): each planet sees its suns from where it
  // is, so planets on either side of a sun face it with opposite sides; past
  // its Reference Distance a sun dims with the square; All Suns adds the
  // system's others. A Spin turning a planet's lighting is its own day: the
  // suns turn the other way round it while its ground stays put
  {
    ECS system;
    const auto planet_at = [&](float x) {
      auto [entity, transform] = system.CreateEntity("Planet");
      system.Add<SkyAtmosphereComponent>(entity, planet);
      transform.model_ = glm::translate(glm::mat4(1.0f), {x, 0.0f, 0.0f});
      return entity;
    };
    const Entity east = planet_at(2.0e6f), west = planet_at(-4.0e6f);
    Entity suns[2];
    for (int i = 0; i < 2; ++i) {
      auto [light, transform] = system.CreateEntity("Sun");
      auto& sun = system.Add<DirectionalLightComponent>(light);
      sun.sun_index_ = i;
      sun.reference_distance_ = 2.0e6f;
      transform.model_ =
          glm::translate(glm::mat4(1.0f), {0.0f, 0.0f, 1.0e6f * i});
      suns[i] = light;
    }
    const glm::vec3 at_east(2.0e6f, 1100.0f, 0.0f);
    const glm::vec3 at_west(-4.0e6f, 1100.0f, 0.0f);
    AtmosphereView seen = Atmosphere::Gather(system, at_east);
    assert(seen.sun_light == suns[0] && seen.suns.size() == 2);
    assert(glm::length(seen.sun_direction - glm::vec3(-1, 0, 0)) < 1e-5f);
    assert(glm::length(seen.sun_radiance - glm::vec3(1.0f)) < 1e-5f);
    const glm::vec3 second =
        glm::normalize(glm::vec3(-2.0e6f, 0.0f, 1.0e6f));
    const AtmosphereView::Sun& other =
        seen.suns[seen.suns[0].light == suns[0] ? 1 : 0];
    assert(other.light == suns[1]);
    assert(glm::length(other.direction - second) < 1e-5f);
    assert(std::abs(other.radiance.x - 0.8f) < 1e-5f);
    seen = Atmosphere::Gather(system, at_west);
    assert(glm::length(seen.sun_direction - glm::vec3(1, 0, 0)) < 1e-5f);
    assert(std::abs(seen.sun_radiance.x - 0.25f) < 1e-5f);
    // Without All Suns the other only shows in its sky
    system.Get<SkyAtmosphereComponent>(west).all_suns_ = false;
    seen = Atmosphere::Gather(system, at_west);
    assert(seen.suns.size() == 2);
    for (const AtmosphereView::Sun& each : seen.suns)
      assert(each.lights == (each.light == suns[0]));
    // Its own day: a quarter turn of its lighting a quarter period on
    auto& day = system.Add<SpinComponent>(east);
    day.target_ = SpinTarget::Lighting;
    day.period_ = 1200.0;
    Motion::Update(system, 300.0, 0.0);
    const glm::quat turn = glm::angleAxis(glm::half_pi<float>(), up);
    assert(std::abs(std::abs(glm::dot(day.turn_, turn)) - 1.0f) < 1e-5f);
    assert(system.Get<TransformComponent>(east).rotation_ ==
           glm::identity<glm::quat>());
    seen = Atmosphere::Gather(system, at_east);
    assert(seen.day == east);
    assert(glm::length(seen.sun_direction -
                       glm::inverse(turn) * glm::vec3(-1, 0, 0)) < 1e-5f);
    assert(TimeOfDay::Find(system, entt::null, at_east) == east);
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
