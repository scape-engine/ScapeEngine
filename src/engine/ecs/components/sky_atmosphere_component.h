#ifndef SKY_ATMOSPHERE_COMPONENT_H
#define SKY_ATMOSPHERE_COMPONENT_H

#include <glm/glm.hpp>

#include "engine/ecs/components/sky_grade.h"

// How a star system's suns (lights with a sun_index_) light a planet
enum class SunLighting {
  // From where each sun is, seen from the planet's centre: planets on
  // either side of a sun have their days on opposite sides, and each planet's
  // own day comes from a Spin that turns its lighting (SpinTarget::Lighting)
  Position,
  // Along each sun light's own direction, the same for every planet: one day
  // per system, from the sun light's cycle (the reference game's rule)
  Direction
};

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
  // The scattered sky fades to space as the viewer climbs over this band of
  // heights above the ground (the reference game's planets: their haze's
  // fade band, 700 m over 2000 m on a small one; from space a far sky's
  // shell shows the air); length 0: never, it shows from anywhere
  float space_fade_start_ = 0.0f;
  float space_fade_length_ = 0.0f;
  // The space sky's colour (SpaceSkyComponent) seen through the air from
  // anywhere, dimmed by it; off, only as the air fades to space over the
  // band above, none under it (the reference game's: a planet's sky shows no
  // space colour near the ground, only its stars). Without a band (length
  // 0), through the air either way. The stars show either way
  bool space_through_air_ = false;
  // How much of the sky is coloured by `grade_` (authored colours graded
  // over its light, as the reference game's planet skies) in place of the
  // scattering below: 0 the scattered sky, 1 the graded one. It fades to
  // space with the scattered one
  float graded_ = 0.0f;
  SkyGrade grade_;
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

  // The planet's main sun, the one its sky draws and shadows come from: the
  // directional light with this sun_index_ (0, the system's first, by
  // default; another gives a planet a sun of its own, e.g. a scene with one
  // planet). Without such a light, the Atmosphere Sun as before
  int sun_index_ = 0;
  // Times the light of its suns wherever this sky is the one shown (the
  // nearest): a planet's own light colour, e.g. the reference game's
  glm::vec3 sun_tint_ = glm::vec3(1.0f);
  SunLighting sun_lighting_ = SunLighting::Position;
  // With Position, every sun of the system lights it (a planet of a binary
  // system lit by both); off, only the main one. With Direction only the
  // main one does, as in the reference game
  bool all_suns_ = true;
  // TODO: planets going round their sun (an Orbit on the planet, through
  // its spawner's components) once the terrain is checked under a moving
  // planet

  bool operator==(const SkyAtmosphereComponent&) const = default;
};

#endif  // SKY_ATMOSPHERE_COMPONENT_H
