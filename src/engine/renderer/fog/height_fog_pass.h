#ifndef HEIGHT_FOG_PASS_H
#define HEIGHT_FOG_PASS_H

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include "engine/ecs/components/height_fog_component.h"
#include "engine/ecs/world.h"
#include "engine/renderer/skybox/atmosphere.h"

// The fog seen from a viewpoint and the planet it wraps
struct HeightFogView {
  bool enabled = false;  // none in the scene
  HeightFogComponent settings;
  glm::vec3 centre = glm::vec3(0.0f);
  float ground_radius = 0.0f;
};

namespace HeightFog {

// The enabled, shown fog whose sphere is nearest `viewpoint` (inside it: 0),
// on the planet of the Sky Atmosphere on its entity, else its own
// planet_radius_ with the ground at the entity; reads the world matrices
HeightFogView Gather(ECS& ecs, const glm::vec3& viewpoint);

}  // namespace HeightFog

// Draws a planet's fog (HeightFogComponent) over the scene framebuffer, at
// full resolution against the pre-pass depth
// TODO: fog on the water and blended surfaces (drawn after the pre-pass)
class HeightFogPass {
public:
  void Create();
  void Destroy();

  // Over the top left width x height of `scene`; the depth (linear view
  // depth, PrePass) is target_width x target_height; the haze lit by the
  // sky's main sun
  void Render(const HeightFogView& fog, const AtmosphereView& sky,
              const glm::mat4& view,
              const glm::mat4& projection, bgfx::TextureHandle depth,
              uint16_t width, uint16_t height, uint16_t target_width,
              uint16_t target_height, bgfx::FrameBufferHandle scene);

private:
  bgfx::ProgramHandle program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle camera_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle basis_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle screen_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle colour_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle far_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle params_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle height_colour_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle height_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle fade_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle haze_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle haze_colour_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle haze_light_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sun_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle layers_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle layer_count_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle depth_sampler_ = BGFX_INVALID_HANDLE;
};

#endif  // HEIGHT_FOG_PASS_H
