// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <cmath>
#include <iostream>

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
  sky.air.scattering = glm::vec4(0.1f, 0.2f, 0.3f, 0.4f);
  sky.air.edge_scale = 2.0f;
  sky.sky_colours = false;
  sky.dusk.sky.r = 0.25f;
  sky.night.gradient_speed[1] = 3.0f;
  sky.shading.sun_size = 0.5f;
  sky.blend.night_low = 0.6f;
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
  assert(!read.sky_colours && read.day == sky.day && read.dusk == sky.dusk &&
         read.night == sky.night);
  assert(read.shading.sun_size == 0.5f && read.blend.night_low == 0.6f);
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
  std::cout << "Sky shell: passed\n";
}

}  // namespace Tests
