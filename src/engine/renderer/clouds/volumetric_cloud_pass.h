#ifndef VOLUMETRIC_CLOUD_PASS_H
#define VOLUMETRIC_CLOUD_PASS_H

#include <optional>

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include "engine/ecs/components/volumetric_cloud_component.h"
#include "engine/ecs/components/weather_map_component.h"
#include "engine/renderer/skybox/atmosphere.h"

// The cloud layer seen from a viewpoint and the planet it wraps
struct CloudLayerView {
  bool enabled = false;  // none in the scene
  VolumetricCloudComponent settings;
  glm::vec3 centre = glm::vec3(0.0f);
  float ground_radius = 0.0f;
  // The Sky Atmosphere on its entity: the clouds are lit through this air,
  // not the sky's (which may be another planet's); none: the sky's
  std::optional<SkyAtmosphereComponent> atmosphere;
  // The Weather Map on its entity; none: the layer's own weather noise
  std::optional<WeatherMapComponent> weather;
};

namespace VolumetricClouds {

// The enabled, shown cloud layer whose top is nearest `viewpoint`, on the
// planet of the Sky Atmosphere on its entity, else its own planet_radius_
// with the ground at the entity; reads the world matrices (model_)
CloudLayerView Gather(ECS& ecs, const glm::vec3& viewpoint);

// Where the wind has moved a noise volume repeating over `scale` metres by
// `time` (Time::Now), in tiles, wrapped into one
glm::vec3 WindOffset(const glm::vec3& wind, float scale, double time);

// The base shape noise volume (CloudNoise::Shape, kShapeSize³ with its
// mips), made on first use: the layer and whatever shows it from far read
// the same one. Released by the cloud pass
constexpr uint16_t kShapeSize = 128;  // UE's default cloud material's
bgfx::TextureHandle ShapeVolume();
void ReleaseShapeVolume();

}  // namespace VolumetricClouds

// Draws a cloud layer over the scene, as UE's Volumetric Cloud: ray-marched
// at half resolution against the pre-pass depth, lit by the atmosphere's sun
// (through the air and the cloud, with multiple scattering octaves) and the
// sky light, its jitter changing each frame and blended with the last
// frames' (reprojected to where the cloud was, clamped to this frame's
// neighbours), then blended over the scene framebuffer
// TODO: clouds in sky light captures, aerial perspective, several layers
class VolumetricCloudPass {
public:
  void Create();
  void Destroy();

  // Over the top left width x height of `scene`; the depth (linear view
  // depth, PrePass) is target_width x target_height. `exposure` is the
  // sky's (SkyboxParams), so clouds and sky match
  void Render(const CloudLayerView& layer, const AtmosphereView& sky,
              float exposure, const glm::mat4& view,
              const glm::mat4& projection, bgfx::TextureHandle depth,
              uint16_t width, uint16_t height, uint16_t target_width,
              uint16_t target_height, bgfx::FrameBufferHandle scene);

private:
  void CreateTarget(uint16_t width, uint16_t height);

  // The detail noise volume's size (CloudNoise), UE's default cloud
  // material's (the shape's: ShapeVolume)
  static constexpr uint16_t kDetailSize = 32;

  bgfx::ProgramHandle march_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle composite_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle temporal_program_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle detail_ = BGFX_INVALID_HANDLE;
  // Bound in place of a missing weather map
  bgfx::TextureHandle no_weather_ = BGFX_INVALID_HANDLE;
  // The air's sky light (Atmosphere::IrradianceTable), remade when the
  // layer's air changes
  bgfx::TextureHandle sky_ambient_ = BGFX_INVALID_HANDLE;
  SkyAtmosphereComponent sky_ambient_air_;
  // This frame's march: light and transmittance, and the distance to the
  // cloud along each ray (where its light comes from, for reprojection)
  bgfx::FrameBufferHandle target_ = BGFX_INVALID_HANDLE;
  // The accumulated result, read last frame and written this one
  bgfx::FrameBufferHandle history_[2] = {BGFX_INVALID_HANDLE,
                                         BGFX_INVALID_HANDLE};
  int history_index_ = 0;
  bool history_valid_ = false;
  glm::mat4 last_view_projection_ = glm::mat4(1.0f);
  uint32_t frame_ = 0;
  uint16_t target_width_ = 0;
  uint16_t target_height_ = 0;

  bgfx::UniformHandle layer_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle shape_params_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle wind_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle albedo_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ambient_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle phase_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle camera_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle basis_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle screen_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle profile_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle weather_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle weather_reads_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle weather_shape_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle weather_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle depth_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle shape_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle detail_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ambient_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle cloud_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle distance_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle history_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle temporal_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle reproject_ = BGFX_INVALID_HANDLE;
  Atmosphere::Uniforms atmosphere_;
};

#endif  // VOLUMETRIC_CLOUD_PASS_H
