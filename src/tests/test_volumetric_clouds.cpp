// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/pcg/procworld/planet_generator.h"
#include "engine/renderer/clouds/cloud_noise.h"
#include "engine/renderer/clouds/volumetric_cloud_pass.h"
#include "engine/renderer/fog/height_fog_pass.h"
#include "engine/scene/sky_json.h"

namespace Tests {

// Cloud noise tiles over the unit cube, and which cloud layer is drawn on
// which planet
void TestVolumetricClouds() {
  // Each noise repeats one unit on, so the volumes wrap without seams
  for (const glm::vec3 p : {glm::vec3(0.13f, 0.71f, 0.42f),
                            glm::vec3(0.99f, 0.01f, 0.5f)}) {
    for (const glm::vec3 step : {glm::vec3(1, 0, 0), glm::vec3(0, 1, 0),
                                 glm::vec3(0, 0, 1)}) {
      assert(std::abs(CloudNoise::Perlin(p, 4, 7) -
                      CloudNoise::Perlin(p + step, 4, 7)) < 1e-4f);
      assert(std::abs(CloudNoise::Worley(p, 5, 7) -
                      CloudNoise::Worley(p + step, 5, 7)) < 1e-4f);
    }
  }

  // Values in range, and not flat
  const std::vector<uint8_t> shape = CloudNoise::Shape(16);
  assert(shape.size() == 16u * 16u * 16u * 4u);
  for (int channel = 0; channel < 4; ++channel) {
    int low = 255, high = 0;
    for (size_t i = channel; i < shape.size(); i += 4) {
      low = std::min<int>(low, shape[i]);
      high = std::max<int>(high, shape[i]);
    }
    assert(high - low > 64);
  }
  const std::vector<uint8_t> detail = CloudNoise::Detail(8);
  assert(detail.size() == 8u * 8u * 8u * 4u && detail[3] == 255);
  // Its mips: 8³ + 4³ + 2³ + 1³, the last each channel's mean of the 2³ above
  const std::vector<uint8_t> mips = CloudNoise::WithMips(detail, 8);
  assert(mips.size() == (512u + 64u + 8u + 1u) * 4u);
  for (int c = 0; c < 4; ++c) {
    int sum = 4;
    for (int i = 0; i < 8; ++i)
      sum += mips[(512 + 64 + i) * 4 + c];
    assert(mips[(512 + 64 + 8) * 4 + c] == sum / 8);
  }
  assert(mips[(512 + 64 + 8) * 4 + 3] == 255);

  ECS ecs;
  assert(!VolumetricClouds::Gather(ecs, glm::vec3(0.0f)).enabled);

  // Alone: the ground at the entity, its own radius
  auto [alone, alone_transform] = ecs.CreateEntity("Alone");
  VolumetricCloudComponent small;
  small.planet_radius_ = 1000.0f;
  ecs.Add<VolumetricCloudComponent>(alone, small);
  alone_transform.model_ = glm::translate(glm::mat4(1.0f), glm::vec3(0, 5, 0));
  CloudLayerView view = VolumetricClouds::Gather(ecs, glm::vec3(0.0f));
  assert(view.enabled && view.settings == small);
  assert(view.centre == glm::vec3(0, 5 - 1000, 0));
  assert(view.ground_radius == 1000.0f);

  // With a Sky Atmosphere: on its planet
  auto [planet, planet_transform] = ecs.CreateEntity("Planet");
  SkyAtmosphereComponent atmosphere;
  atmosphere.transform_mode_ =
      AtmosphereTransformMode::PlanetCenterAtComponentTransform;
  atmosphere.ground_radius_ = 3000.0f;
  ecs.Add<SkyAtmosphereComponent>(planet, atmosphere);
  VolumetricCloudComponent planet_clouds;
  planet_clouds.coverage_ = 0.8f;
  ecs.Add<VolumetricCloudComponent>(planet, planet_clouds);
  planet_transform.model_ =
      glm::translate(glm::mat4(1.0f), glm::vec3(1.0e7f, 0, 0));
  view = VolumetricClouds::Gather(ecs, glm::vec3(1.0e7f, 4000, 0));
  assert(view.settings == planet_clouds);
  assert(view.centre == glm::vec3(1.0e7f, 0, 0));
  assert(view.ground_radius == 3000.0f);

  // The nearest layer; disabled ones are skipped
  assert(VolumetricClouds::Gather(ecs, glm::vec3(0.0f)).settings == small);
  ecs.Get<VolumetricCloudComponent>(alone).enabled_ = false;
  assert(VolumetricClouds::Gather(ecs, glm::vec3(0.0f)).settings ==
         planet_clouds);

  // A planet's layer in proportion to its radius, kept off the ground by
  // the least gap; unscaled without a reference radius
  const ProcWorld::SkyStage stage;
  const VolumetricCloudComponent game = stage.clouds;
  assert(ProcWorld::ScaledClouds(game, 1000.0f, 0.0f, 150.0f) == game);
  const VolumetricCloudComponent big =
      ProcWorld::ScaledClouds(game, 129024.0f, 64512.0f, 150.0f);
  assert(std::abs(big.layer_bottom_altitude_ - 1200.0f) < 1e-2f);
  assert(std::abs(big.layer_height_ - 1352.0f) < 1e-2f);
  assert(std::abs(big.shape_scale_ - 2550.0f) < 1e-2f);
  assert(std::abs(big.density_ * 2.0f - game.density_) < 1e-6f);
  // Faded out where the cloud shell fades in, scaled with the layer
  assert(game.fade_altitude_ == 2000.0f && game.fade_length_ == 1500.0f);
  assert(std::abs(big.fade_altitude_ - 4000.0f) < 1e-2f &&
         std::abs(big.fade_length_ - 3000.0f) < 1e-2f);
  const VolumetricCloudComponent tiny =
      ProcWorld::ScaledClouds(game, 1000.0f, 64512.0f, 150.0f);
  assert(std::abs(tiny.layer_bottom_altitude_ - 150.0f) < 1e-3f);
  assert(std::abs(tiny.layer_height_ / tiny.layer_bottom_altitude_ -
                  676.0f / 600.0f) < 1e-4f);
  assert(std::abs(tiny.fade_altitude_ - 500.0f) < 1e-2f &&
         std::abs(tiny.fade_length_ - 375.0f) < 1e-2f);
  // One transition band for the layer and both far shells (the game's),
  // scaled as the layer; 0 length never shows the shells
  assert(stage.transition_altitude == 2000.0f &&
         stage.transition_length == 1500.0f &&
         stage.layer_follows_transition);
  const ProcWorld::FarSkyStage far_sky;
  assert(far_sky.cloud_follows_transition && far_sky.air_follows_transition);
  const glm::vec2 band = ProcWorld::ShellBand(2000.0f, 1500.0f, 2.0f);
  assert(band.x == 4000.0f && band.y == 3000.0f);
  assert(ProcWorld::ShellBand(2000.0f, 0.0f, 1.0f).x ==
         std::numeric_limits<float>::max());
  // The same optical depth through the layer
  assert(std::abs(tiny.density_ * tiny.layer_height_ -
                  game.density_ * game.layer_height_) < 1e-3f);
  // The fog scaled with it
  const HeightFogComponent scaled_fog =
      ProcWorld::ScaledFog(stage.fog_settings, 0.25f);
  assert(scaled_fog.height_band_ == 128.0f && scaled_fog.density_ == 0.0016f &&
         scaled_fog.height_fade_out_ == 0.01f &&
         scaled_fog.shell_scale_ == 1.08f &&
         scaled_fog.height_cap_start_ == 1500.0f);
  // And its layers: the haze's bands, its density per radius kept
  const FogLayer& scaled_haze = scaled_fog.layers_.at(0);
  assert(scaled_haze.blend_ == FogBlend::Replace &&
         scaled_haze.fade_start_ == 175.0f &&
         scaled_haze.far_length_ == 2500.0f && scaled_haze.density_ == 5.0f);
  HeightFogComponent layered = stage.fog_settings;
  layered.layers_.push_back({});
  layered.layers_.back().near_distance_ = 100.0f;
  const FogLayer& scaled_layer =
      ProcWorld::ScaledFog(layered, 0.25f).layers_.back();
  assert(scaled_layer.density_ == 0.0016f && scaled_layer.min_height_ == 750.0f &&
         scaled_layer.colour_start_ == 125.0f &&
         scaled_layer.near_distance_ == 25.0f &&
         scaled_layer.nearest_distance_ == 0.0f &&
         scaled_layer.max_opacity_ == 0.7f);

  // A set ambient colour, kept through JSON
  VolumetricCloudComponent lit;
  assert(!lit.fixed_ambient_);
  lit.fixed_ambient_ = true;
  lit.ambient_colour_ = glm::vec3(0.25f, 0.5f, 1.0f);
  assert(!lit.ambient_tinted_);
  lit.ambient_tinted_ = true;
  assert(nlohmann::json(lit).get<VolumetricCloudComponent>() == lit);

  // The graded sky: off by default, its share and colours kept
  SkyAtmosphereComponent graded;
  assert(graded.graded_ == 0.0f);
  graded.graded_ = 0.75f;
  graded.grade_.sky_colour = glm::vec4(1.0f, 0.56f, 0.19f, 1.0f);
  graded.grade_.fog_fade_height = 3500.0f;
  graded.grade_.air_depth = 0.2f;
  graded.grade_.march_steps = 16;
  const nlohmann::json graded_json = graded;
  assert(graded_json.at("grade_").at("sky_colour").size() == 4);
  assert(graded_json.get<SkyAtmosphereComponent>() == graded);

  // The fog nearest the viewer: inside a sphere counts as nearest
  assert(!HeightFog::Gather(ecs, glm::vec3(0.0f)).enabled);
  HeightFogComponent fog;
  fog.planet_radius_ = 1000.0f;
  ecs.Add<HeightFogComponent>(alone, fog);
  HeightFogComponent planet_fog;
  planet_fog.density_ = 0.002f;
  planet_fog.layers_.at(0).gradient_.base_ = glm::vec3(0.25f, 0.5f, 1.0f);
  planet_fog.height_cap_power_ = 2.0f;
  planet_fog.layers_.push_back({});
  planet_fog.layers_.back().gradient_.toward_ = glm::vec3(1.0f, 0.5f, 0.25f);
  planet_fog.layers_.back().follow_replace_ = false;
  ecs.Add<HeightFogComponent>(planet, planet_fog);
  HeightFogView fogged = HeightFog::Gather(ecs, glm::vec3(1.0e7f, 3100, 0));
  assert(fogged.enabled && fogged.settings == planet_fog &&
         fogged.centre == glm::vec3(1.0e7f, 0, 0) &&
         fogged.ground_radius == 3000.0f);
  fogged = HeightFog::Gather(ecs, glm::vec3(0.0f));
  assert(fogged.settings == fog && fogged.centre == glm::vec3(0, 5 - 1000, 0));
  // The other planets' fogs, for the scene on them: their sphere and haze
  assert(fogged.others.size() == 1 &&
         fogged.others[0].centre == glm::vec3(1.0e7f, 0, 0) &&
         fogged.others[0].ground_radius == 3000.0f &&
         fogged.others[0].sphere_radius == 3000.0f * planet_fog.shell_scale_ &&
         fogged.others[0].hazes &&
         fogged.others[0].haze == glm::vec3(0.25f, 0.5f, 1.0f));
  ecs.Get<HeightFogComponent>(alone).enabled_ = false;
  assert(HeightFog::Gather(ecs, glm::vec3(0.0f)).settings == planet_fog);
  assert(nlohmann::json(planet_fog).get<HeightFogComponent>() == planet_fog);

  // In space: no planet, only when no planet's fog is shown, however far
  ecs.Get<HeightFogComponent>(alone).enabled_ = true;
  ecs.Get<HeightFogComponent>(alone).space_ = true;
  fogged = HeightFog::Gather(ecs, glm::vec3(0.0f));
  assert(fogged.settings == planet_fog && fogged.others.empty());
  fogged = HeightFog::Gather(ecs, glm::vec3(1.0e7f, 3100, 0));
  assert(fogged.settings == planet_fog && fogged.others.empty());
  ecs.Get<HeightFogComponent>(planet).enabled_ = false;
  fogged = HeightFog::Gather(ecs, glm::vec3(0.0f));
  assert(fogged.settings.space_ && fogged.ground_radius == 0.0f &&
         fogged.centre == glm::vec3(0, 5, 0));
  ecs.Get<HeightFogComponent>(planet).enabled_ = true;
  // Set over planets: nearer than a planet's sphere the viewer is outside
  // of, never than the one it is in
  ecs.Get<HeightFogComponent>(alone).over_planets_ = true;
  assert(HeightFog::Gather(ecs, glm::vec3(0.0f)).settings.space_);
  assert(HeightFog::Gather(ecs, glm::vec3(1.0e7f, 3100, 0)).settings ==
         planet_fog);
  ecs.Get<HeightFogComponent>(alone).over_planets_ = false;
  ecs.Get<HeightFogComponent>(alone).enabled_ = false;
  assert(nlohmann::json(ecs.Get<HeightFogComponent>(alone))
             .get<HeightFogComponent>()
             .space_);

  // A planet's sun tint colours its suns' light where its sky is shown
  auto [light, light_transform] = ecs.CreateEntity("Sun");
  auto& sun = ecs.Add<DirectionalLightComponent>(light);
  sun.sun_index_ = 0;
  sun.intensity_ = 2.0f;
  light_transform.model_ = glm::mat4(1.0f);
  ecs.Get<SkyAtmosphereComponent>(planet).sun_tint_ =
      glm::vec3(1.0f, 0.5f, 0.25f);
  assert(Atmosphere::Gather(ecs, glm::vec3(1.0e7f, 4000, 0)).sun_radiance ==
         glm::vec3(2.0f, 1.0f, 0.5f));

  // Near a sun the space sky darkens: black within its distance, clear from
  // its distance to the centre less 1.5 extents (2e7 - 1.5e6 - 1e6 = 1.75e7
  // across the band), half way at 1e6 + 8.75e6 from it
  auto [space, space_transform] = ecs.CreateEntity("Space Sky");
  ecs.Add<SpaceSkyComponent>(space).intensity_ = 2.0f;
  auto [star, star_transform] = ecs.CreateEntity("Star");
  star_transform.model_ =
      glm::translate(glm::mat4(1.0f), glm::vec3(2.0e7f, 0.0f, 0.0f));
  auto& darkening = ecs.Add<SunDarkeningComponent>(star);
  darkening.distance_ = 1.0e6f;
  darkening.extent_ = 1.0e6f;
  const AtmosphereView near_star =
      Atmosphere::Gather(ecs, glm::vec3(2.0e7f - 5.0e5f, 0.0f, 0.0f));
  assert(near_star.darkness == 1.0f && near_star.space &&
         near_star.space->intensity_ == 0.0f);
  const AtmosphereView half =
      Atmosphere::Gather(ecs, glm::vec3(2.0e7f - 9.75e6f, 0.0f, 0.0f));
  assert(std::abs(half.darkness - 0.5f) < 1e-3f &&
         std::abs(half.space->intensity_ - 1.0f) < 2e-3f);
  assert(Atmosphere::Gather(ecs, glm::vec3(0.0f)).darkness == 0.0f);
  darkening.distance_ = 0.0f;  // never
  assert(Atmosphere::Gather(ecs, glm::vec3(2.0e7f - 5.0e5f, 0.0f, 0.0f)).darkness == 0.0f);
  ecs.DestroyEntity(space);
  ecs.DestroyEntity(star);

  std::cout << "Volumetric clouds: OK" << std::endl;
}

}  // namespace Tests
