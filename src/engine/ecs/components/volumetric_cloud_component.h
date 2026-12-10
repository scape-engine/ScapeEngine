#ifndef VOLUMETRIC_CLOUD_COMPONENT_H
#define VOLUMETRIC_CLOUD_COMPONENT_H

#include <glm/glm.hpp>

// A shell of clouds round a planet, ray-marched (VolumetricCloudPass), like
// UE's Volumetric Cloud with its default cloud material's settings folded in
// (coverage, density, noise scales, wind, albedo, phase, multiple
// scattering). It sits on the planet of a Sky Atmosphere on the same entity,
// else on a planet of planet_radius_ with its ground at the entity; lit by
// the atmosphere's sun and the sky light. Lengths are in metres
// TODO: a volume material in place of the settings (UE's cloud material)
struct VolumetricCloudComponent {
  bool enabled_ = true;

  // Layer
  float layer_bottom_altitude_ = 5000.0f;  // above the ground
  float layer_height_ = 10000.0f;          // from the bottom to the top
  // Density over the layer's height (0 its bottom, 1 its top): rising from
  // x to y, falling from z to w (Schneider's height gradients); the default
  // has flat bottoms and rounded tops (cumulus)
  glm::vec4 height_profile_ = glm::vec4(0.0f, 0.1f, 0.4f, 1.0f);
  float planet_radius_ = 6360000.0f;       // without a Sky Atmosphere

  // Shape
  float coverage_ = 0.5f;           // of the sky, 0..1
  float density_ = 0.04f;           // extinction per metre at full density
  float shape_scale_ = 30000.0f;    // metres a cloud pattern repeats over
  float detail_scale_ = 1500.0f;    // metres the eroding detail repeats over
  float detail_strength_ = 0.35f;   // how much the detail wears edges away
  glm::vec3 wind_ = glm::vec3(10.0f, 0.0f, 3.0f);  // metres per second

  // Lighting
  glm::vec3 albedo_ = glm::vec3(1.0f);
  // On: the light from the sky round the clouds is this colour per unit of
  // the sun's (a planet's cloud colours, as the reference game lights its
  // clouds); off: the air's sky light
  bool fixed_ambient_ = false;
  glm::vec3 ambient_colour_ = glm::vec3(0.1f);
  // The sun's light the ambient is per unit of: as the sky tints it (its
  // sun_tint_, e.g. a planet's night light colour); off, the light's own, so
  // the tint leaves the ambient alone (the reference game's)
  bool ambient_tinted_ = false;
  float phase_g_ = 0.6f;    // forward lobe
  float phase_g2_ = -0.2f;  // back lobe
  float phase_blend_ = 0.5f;
  float multi_scattering_contribution_ = 0.5f;
  float multi_scattering_occlusion_ = 0.5f;
  float multi_scattering_eccentricity_ = 0.5f;

  // Tracing
  float tracing_max_distance_ = 50000.0f;  // along a view ray in the layer
  float view_sample_count_scale_ = 1.0f;   // of 64 samples per view ray
  // Faded out (a smootherstep) as the viewer rises from fade_altitude_ to
  // fade_altitude_ + fade_length_ above the ground; 0 length: never
  float fade_altitude_ = 2000.0f;
  float fade_length_ = 0.0f;

  bool operator==(const VolumetricCloudComponent&) const = default;
};

#endif  // VOLUMETRIC_CLOUD_COMPONENT_H
