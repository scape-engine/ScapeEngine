#ifndef SKY_ATMOSPHERE_COMPONENT_H
#define SKY_ATMOSPHERE_COMPONENT_H

#include <glm/glm.hpp>

// Where an atmosphere's sphere sits (UE: Transform Mode)
enum class AtmosphereTransformMode {
  PlanetTopAtComponentTransform,    // the ground at the entity (flat scenes)
  PlanetCenterAtComponentTransform  // the centre at the entity (planets)
};

// A planet-sized shell of air drawn as the sky, like UE's Sky Atmosphere:
// Rayleigh and Mie scattering thinning out exponentially with altitude, lit
// by the atmosphere sun (DirectionalLightComponent::atmosphere_sun_). The
// sky uses the one nearest the camera; with none, these defaults (Earth's)
// with the ground at the world origin. Scattering is a colour times a scale
// per kilometre, as in UE; lengths are in metres
struct SkyAtmosphereComponent {
  bool enabled_ = true;
  AtmosphereTransformMode transform_mode_ =
      AtmosphereTransformMode::PlanetTopAtComponentTransform;

  float ground_radius_ = 6360000.0f;
  float atmosphere_height_ = 60000.0f;
  // The light the ground bounces back into the air
  // TODO: used once the sky has multiple scattering
  glm::vec3 ground_albedo_ = glm::vec3(0.4f);

  // Molecules: blue scattered most
  glm::vec3 rayleigh_scattering_ = glm::vec3(0.175287f, 0.409607f, 1.0f);
  float rayleigh_scattering_scale_ = 0.0331f;  // per km
  float rayleigh_scale_height_ = 8000.0f;      // density / e every this many

  // Aerosols: haze round the sun
  glm::vec3 mie_scattering_ = glm::vec3(1.0f);
  float mie_scattering_scale_ = 0.003996f;  // per km
  float mie_absorption_scale_ = 0.000444f;  // per km
  float mie_anisotropy_ = 0.8f;             // forward scattering, 0..1
  float mie_scale_height_ = 1200.0f;

  bool operator==(const SkyAtmosphereComponent&) const = default;
};

#endif  // SKY_ATMOSPHERE_COMPONENT_H
