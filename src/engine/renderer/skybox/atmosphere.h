#ifndef ATMOSPHERE_H
#define ATMOSPHERE_H

#include <optional>
#include <vector>

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include "engine/ecs/components/sky_atmosphere_component.h"
#include "engine/ecs/components/space_sky_component.h"
#include "engine/ecs/world.h"

// The sky as seen from a viewpoint: the atmosphere nearest it and the sun
// lighting it, as UE pairs a Sky Atmosphere with its atmosphere sun light
struct AtmosphereView {
  // The defaults (ground at the world origin) when the scene has none
  SkyAtmosphereComponent settings;
  glm::vec3 centre = glm::vec3(0.0f, -settings.ground_radius_, 0.0f);

  // The main sun: the system's sun the atmosphere picks (its sun_index_),
  // else the directional light flagged Atmosphere Sun, else any enabled one;
  // none: no sun (a night sky)
  Entity sun_light = entt::null;
  glm::vec3 sun_direction = glm::vec3(0.0f, 1.0f, 0.0f);  // towards the sun
  glm::vec3 sun_radiance = glm::vec3(0.0f);               // colour * intensity
  // The same before the sky's sun_tint_: the light's own
  glm::vec3 sun_own_radiance = glm::vec3(0.0f);

  // The star system's suns, each as this planet's sky shows it; those
  // lighting it (by its SunLighting) include the main one
  struct Sun {
    Entity light = entt::null;
    glm::vec3 direction = glm::vec3(0.0f, 1.0f, 0.0f);  // towards it
    glm::vec3 radiance = glm::vec3(0.0f);
    glm::vec3 own_radiance = glm::vec3(0.0f);  // before the sky's tint
    bool lights = true;
  };
  std::vector<Sun> suns;

  // The entity whose Spin turns this planet's lighting (its own day); none:
  // the suns' own cycles make the day
  Entity day = entt::null;

  // The sky behind the air; none: black and the stars. Its intensity is
  // already dimmed by `darkness`
  std::optional<SpaceSkyComponent> space;
  // How dark the space sky is near a sun, 0..1: the darkest
  // SunDarkeningComponent's at the viewpoint
  float darkness = 0.0f;
};

namespace Atmosphere {

// The view from `viewpoint` (world space) over the enabled, shown atmospheres
// and directional lights; reads the world matrices (model_)
AtmosphereView Gather(ECS& ecs, const glm::vec3& viewpoint);

// Makes `light` the sky's sun: flagged Atmosphere Sun, the other directional
// lights not
void SetSun(ECS& ecs, Entity light);

// The atmosphere's centre for an entity with this world matrix
glm::vec3 Centre(const SkyAtmosphereComponent& atmosphere,
                 const glm::mat4& model);

// Scattering per metre (Rayleigh's, Mie's, and Mie's extinction)
glm::vec3 RayleighScattering(const SkyAtmosphereComponent& atmosphere);
glm::vec3 MieScattering(const SkyAtmosphereComponent& atmosphere);
glm::vec3 MieExtinction(const SkyAtmosphereComponent& atmosphere);

// How much light is left after travelling from `position` (relative to the
// centre) along `direction` out of the atmosphere: 1 above it, 0 when the
// ground is in the way. What the sky shader computes for sunlight
glm::vec3 Transmittance(const SkyAtmosphereComponent& atmosphere,
                        const glm::vec3& position, const glm::vec3& direction);

// The sky's light on a level surface (cosine weighted, single scattering as
// the sky shader's), per unit of the sun's radiance, at `height` above the
// ground with the sun at `cos_sun` from the zenith: what lights a point in
// the air besides the sun (UE's distant sky light, at every height)
// TODO: multiple scattering, with the ground's bounce
glm::vec3 SkyIrradiance(const SkyAtmosphereComponent& atmosphere,
                        float height, float cos_sun);

// SkyIrradiance as a table: cos_sun -1..1 across, height 0..the top down,
// texel centres; RGB rows of kIrradianceWidth
constexpr int kIrradianceWidth = 32;
constexpr int kIrradianceHeight = 16;
std::vector<glm::vec3> IrradianceTable(
    const SkyAtmosphereComponent& atmosphere);

// The sun's radiance in the sky per unit of its light's colour * intensity
// (the sky's brightness, before exposure): intensity 1 is full sun, as the
// scene's lit shaders take it (display-referred)
// TODO: one exposure for the sky and the scene (physical light units)
constexpr float kSunRadianceScale = 125.0f;

// The atmosphere and its sun as shader inputs (atmosphere.sh), shared by
// what draws in it (the sky, clouds)
class Uniforms {
public:
  void Create();
  void Destroy();
  // For a view seen from `viewpoint` (world space)
  void Set(const AtmosphereView& view, const glm::vec3& viewpoint) const;

private:
  bgfx::UniformHandle sun_direction_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sun_luminance_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle scatter_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle rayleigh_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle mie_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle position_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle shape_ = BGFX_INVALID_HANDLE;
};

}  // namespace Atmosphere

#endif  // ATMOSPHERE_H
