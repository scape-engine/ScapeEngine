// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "engine/content/loaders/image_loader.h"
#include "engine/pcg/procworld/generator_settings.h"
#include "engine/pcg/procworld/planet_generator.h"

namespace Tests {

// A planet's Far Sky and Far Terrain stages keep their settings through a
// save, and its cloud cover settles on the target the clock gives
void TestSkyShell() {
  ProcWorld::PlanetGenerator planet;
  ProcWorld::FarSkyStage& sky = planet.far_sky;
  sky.segments = 64;
  sky.atmosphere = false;
  sky.cloud_map = "textures/clouds.png";
  sky.cover_rules.cover_smooth_time = 3.0f;
  sky.cloud.tint = 0.7f;
  sky.cloud.height = 0.02f;
  sky.cloud.height_with_layer = false;
  assert(sky.cloud.map_scale == 1.0f && sky.cloud.map_with_layer);
  sky.cloud.map_scale = 0.5f;
  sky.cloud.map_with_layer = false;
  assert(sky.cloud.anisotropic);
  sky.cloud.anisotropic = false;
  assert(!sky.shells_from_sea);
  sky.shells_from_sea = true;
  assert(sky.layer_weather == 0.0f);
  sky.layer_weather = 0.75f;
  sky.air.scattering = glm::vec4(0.1f, 0.2f, 0.3f, 0.4f);
  sky.air.edge_scale = 2.0f;
  // The game's draw: the air added before the clouds blend over it
  assert(sky.air.blend == Content::MaterialBlend::AlphaAdditive &&
         sky.cloud.blend == Content::MaterialBlend::Blend &&
         sky.air.order < sky.cloud.shade_order &&
         sky.cloud.shade_order < sky.cloud.order && sky.cloud.shade == 0.7f &&
         sky.cloud.shade_cover == 0.4f);
  sky.air.blend = Content::MaterialBlend::Blend;
  assert(sky.air.far_side && sky.air.fade_in);
  sky.air.far_side = false;
  sky.air.fade_in = false;
  sky.cloud.order = -2;
  sky.cloud.shade = 0.25f;
  assert(sky.weather_colours);
  sky.weather_colours = false;
  assert(sky.cloud.shade_gap == 0.005f);
  sky.cloud.shade_gap = 0.01f;
  assert(sky.cloud.follow_layer == 0.0f && sky.cloud.layer_samples == 4);
  sky.cloud.follow_layer = 0.5f;
  sky.cloud.layer_samples = 8;
  assert(sky.cloud.detail == 0.0f);
  sky.cloud.detail = 0.5f;
  sky.cloud.detail_size = 2000.0f;
  sky.cloud.detail_near = 5000.0f;
  sky.cloud.detail_far = 20000.0f;
  sky.sky_colours = false;
  sky.dusk.sky.r = 0.25f;
  sky.night.gradient_speed[1] = 3.0f;
  sky.shading.sun_size = 0.5f;
  sky.weather_shading = false;
  sky.blend.night_low = 0.6f;
  sky.night_variation = false;
  sky.dark.sky_upper.g = 0.4f;
  sky.darkness_variation = 0.2f;
  sky.night_hue.r = 0.9f;
  sky.night_rules.ramp_width = 0.2f;
  ProcWorld::SkyStage& stage = planet.sky;
  assert(stage.cloud_colours && stage.light_colour && stage.fog &&
         stage.fog_colours && stage.cloud_ambient.scale == 1.721854f);
  stage.cloud_colours = false;
  stage.cloud_ambient.gamma = 2.0f;
  stage.cloud_ambient_scale = 0.25f;
  assert(stage.cloud_ambient_from_cover);
  stage.cloud_ambient_from_cover = false;
  stage.cloud_ambient_factor = 0.75f;
  stage.light_colour = false;
  stage.fog_colours = false;
  stage.fog_settings.height_band_ = 100.0f;
  assert(stage.sky_weather);
  stage.sky_weather = false;
  stage.sky_weather_settings.grades_.push_back({});
  stage.sky_weather_settings.grades_.back().air_depth = 0.1f;
  planet.weather.kind_names = {"Storm", "Blizzard"};
  planet.weather.enabled = false;
  planet.weather.content_schedule = false;
  planet.weather.schedule.interval_ = 900;
  planet.weather.schedule.options_ = {{.weight_ = 2.0f}};
  ProcWorld::FarTerrainStage& far = planet.far_terrain;
  far.normal_map = "textures/tile1.normal.png";
  far.noise_map = "textures/noise.png";
  far.look.tile = 3;
  far.look.far_size = 1000.0f;
  far.look.bump = 0.5f;
  far.look.noise_strength = 0.25f;
  const nlohmann::json settings = ProcWorld::WriteSettings(planet);
  const auto copy = ProcWorld::CreateGenerator(settings);
  assert(copy);
  const ProcWorld::FarSkyStage& read =
      static_cast<ProcWorld::PlanetGenerator&>(*copy).far_sky;
  assert(read.segments == 64 && !read.atmosphere && read.clouds);
  assert(read.cloud_map == sky.cloud_map);
  assert(read.cover_rules.cover_smooth_time == 3.0f);
  assert(read.cloud == sky.cloud && read.air == sky.air);
  const ProcWorld::SkyStage& read_stage =
      static_cast<ProcWorld::PlanetGenerator&>(*copy).sky;
  assert(!read_stage.cloud_colours && read_stage.cloud_ambient.gamma == 2.0f &&
         read_stage.cloud_ambient_scale == 0.25f &&
         !read_stage.cloud_ambient_from_cover &&
         read_stage.cloud_ambient_factor == 0.75f && !read_stage.light_colour &&
         read_stage.fog && !read_stage.fog_colours &&
         read_stage.fog_settings == stage.fog_settings);
  assert(!read_stage.sky_weather &&
         read_stage.sky_weather_settings == stage.sky_weather_settings);
  const ProcWorld::WeatherStage& read_weather =
      static_cast<ProcWorld::PlanetGenerator&>(*copy).weather;
  assert(!read_weather.enabled &&
         read_weather.kind_names == planet.weather.kind_names &&
         !read_weather.content_schedule &&
         read_weather.schedule == planet.weather.schedule);
  assert(read.shells_from_sea && read.layer_weather == 0.75f);
  assert(!read.sky_colours && read.day == sky.day && read.dusk == sky.dusk &&
         read.night == sky.night);
  assert(read.shading.sun_size == 0.5f && read.blend.night_low == 0.6f &&
         !read.weather_shading && !read.weather_colours);
  assert(!read.night_variation && read.dark == sky.dark &&
         read.darkness_variation == 0.2f && read.night_hue.r == 0.9f &&
         read.night_rules.ramp_width == 0.2f);
  const ProcWorld::FarTerrainStage& far_read =
      static_cast<ProcWorld::PlanetGenerator&>(*copy).far_terrain;
  assert(far_read.normal_map == far.normal_map &&
         far_read.noise_map == far.noise_map);
  assert(far_read.look == far.look);
  assert(ProcWorld::WriteSettings(*copy) == settings);

  // From far up a sky shows its day colours; on the ground with the sun
  // straight below, its night ones
  const ProcWorld::FarSkyStage defaults;
  const Worldgen::SkyBlend space =
      Worldgen::SkyBlendAt(1.0f, 1e5f, defaults.blend);
  const Worldgen::SkyBlend ground =
      Worldgen::SkyBlendAt(1.0f, 0.0f, defaults.blend);
  assert(space.night == 0.0f && space.dusk == 0.0f && ground.night == 1.0f);
  const Worldgen::SkyColours night = Worldgen::BlendSkyColours(
      defaults.day, defaults.dusk, defaults.night, ground, true);
  assert(std::fabs(night.sky.b - defaults.night.sky.b) < 1e-6f);

  // The dark weight: largest at local midnight, only the seed's share at
  // noon; a varied night darker than the plain one
  const float u = 0.5f;
  const float midnight =
      Worldgen::DarkWeight(u, 0.0f, 1.0f, defaults.night_rules);
  const float noon = Worldgen::DarkWeight(u, 0.5f, 1.0f, defaults.night_rules);
  assert(std::fabs(midnight - 0.7f) < 1e-6f && std::fabs(noon - 0.3f) < 1e-6f);
  assert(Worldgen::DarkWeight(u, 1.0f, 1.0f, defaults.night_rules) ==
         midnight);
  const Worldgen::SkyColours varied =
      Worldgen::VaryNight(defaults.night, defaults.dark, midnight, u,
                          defaults.night_hue, 1.0f, defaults.night_rules);
  assert(varied.sky.r < defaults.night.sky.r);

  // The cover starts at its target and smooths toward it as the clock runs
  Worldgen::Clouds clouds;
  clouds.coverage_range = {0.2f, 0.6f};
  clouds.rate_of_change = 0.5f;
  clouds.secondary_rate_of_change = 0.3f;
  clouds.ratio = 0.5f;
  Worldgen::CloudCoverState state;
  Worldgen::StepCloudCover(state, clouds, 100.0, 0.0f, true, sky.cover_rules,
                           0.016f);
  assert(!state.restart && state.event_cover == -1.0f);
  assert(state.cover ==
         Worldgen::CloudCoverTarget(clouds, 100.0, -1.0f,
                                    sky.cover_rules.max_cover));
  for (int i = 0; i < 2000; ++i)
    Worldgen::StepCloudCover(state, clouds, 400.0, 0.0f, true,
                             sky.cover_rules, 0.1f);
  const float target = Worldgen::CloudCoverTarget(clouds, 400.0, -1.0f,
                                                  sky.cover_rules.max_cover);
  assert(std::abs(state.cover - target) < 1e-4f);
  const Worldgen::CloudShellParams params =
      Worldgen::CloudShell(clouds, state.cover, state.event_cover, true);
  assert(params.layers[3] == state.cover * 1.5f - 0.5f);
  assert(params.shape[3] == -0.8f);
  assert(Worldgen::CloudShell(clouds, state.cover, -1.0f, false).layers[3] ==
         -1.0f);

  // The content's colours follow a kind only while it is still the
  // content's at its index
  {
    const std::vector<Worldgen::WeatherEventKind> kinds = {
        {.weight = 1.0f, .intensity_max = 0.5f},
        {.weight = 3.0f, .intensity_min = 0.2f, .intensity_max = 0.9f}};
    EventScheduleComponent schedule;
    schedule.options_ = {{.weight_ = 1.0f, .intensity_max_ = 0.5f},
                         {.weight_ = 3.0f, .intensity_min_ = 0.2f,
                          .intensity_max_ = 0.9f}};
    assert(ProcWorld::ContentKind(schedule, kinds, 0) &&
           ProcWorld::ContentKind(schedule, kinds, 1));
    schedule.options_.erase(schedule.options_.begin());  // the first removed
    assert(!ProcWorld::ContentKind(schedule, kinds, 0) &&
           !ProcWorld::ContentKind(schedule, kinds, 1));
    schedule.options_.insert(schedule.options_.begin(), {.weight_ = 1.0f});
    assert(!ProcWorld::ContentKind(schedule, kinds, 0) &&
           ProcWorld::ContentKind(schedule, kinds, 1));
    schedule.options_.push_back({});  // one added past the content's
    assert(!ProcWorld::ContentKind(schedule, kinds, 2));
  }
  std::cout << "Sky shell: passed\n";
}

}  // namespace Tests
