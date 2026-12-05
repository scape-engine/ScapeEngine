// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <iostream>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/pcg/procworld/planet_generator.h"
#include "engine/renderer/clouds/cloud_noise.h"
#include "engine/renderer/clouds/volumetric_cloud_pass.h"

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
  // The same optical depth through the layer
  assert(std::abs(tiny.density_ * tiny.layer_height_ -
                  game.density_ * game.layer_height_) < 1e-3f);

  std::cout << "Volumetric clouds: OK" << std::endl;
}

}  // namespace Tests
