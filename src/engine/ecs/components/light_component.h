#ifndef LIGHT_COMPONENT_H
#define LIGHT_COMPONENT_H

#include <cstdint>
#include <glm/glm.hpp>
#include <string>

enum class ShadowResolution : uint16_t {
  NONE = 0,
  LOW = 1024,
  MEDIUM = 2048,
  HIGH = 4096
};

// Directional light: Direction comes from Transform's forward vector
struct DirectionalLightComponent {
  bool enabled_ = true;
  glm::vec3 color_ = glm::vec3(1.0f);
  // Radiance scale: 1 lights a white surface facing it fully (the scene's
  // shaders are display-referred, brighter clips)
  float intensity_ = 1.0f;

  // The sky's sun (UE: Atmosphere Sun Light): its disk, the sky's scattering
  // and the day cycle follow this light; with none flagged, any enabled
  // directional light is the sun
  bool atmosphere_sun_ = false;
  // Which sun of a star system this light is (-1: none, an ordinary light).
  // A planet's atmosphere picks its sun by this index (its sun_index_), and
  // a system's other suns light nothing there: they only show in its sky
  int sun_index_ = -1;
  // A system's sun lighting by Position: its intensity is the one at this
  // distance, falling off with the square of a planet's distance to it
  // beyond (0: no falloff)
  float reference_distance_ = 0.0f;

  // Held light: near the ground the light that reaches surfaces keeps
  // within light_clamp_ degrees of the viewer's up (180: never held), turned
  // toward the light and mirrored once it sets, so nights stay lit; the hold
  // fades out from clamp_fade_start_ m up over clamp_fade_length_ m. The sky
  // still shows the light where it is
  float light_clamp_ = 180.0f;
  float clamp_fade_start_ = 0.0f;
  float clamp_fade_length_ = 0.0f;

  // Shadows
  // light-specific parameters
  bool cast_shadows_ = true;
  float shadow_bias_ = 0.0005f;
  float normal_bias_ = 0.03f;
  ShadowResolution shadow_resolution_ = ShadowResolution::MEDIUM;
  float shadow_softness_ = 1.0f;  // PCF radius in texels
};

// Shows its entity's directional light in the sky, as HDRP's celestial
// body: a mesh drawn at the far plane where the camera's planet sees the
// light (AtmosphereView), angular_diameter_ across, with any material (lit
// ones are lit by the scene's suns, e.g. a moon's phases). The sky's own sun
// disk is left out for a sun showing one
// TODO: dimmed and reddened by the air, as the sky's own disk
// TODO: a size from the body's radius and distance, for suns placed in a
// system
struct SkyDiskComponent {
  bool enabled_ = true;
  float angular_diameter_ = 5.33f;  // degrees
  // A project-relative model, or "primitive:<shape>"
  std::string mesh_ = "primitive:sphere";
  // A project-relative .material; empty: unlit white
  std::string material_;
};

// Point light: position comes from Transform.position
struct PointLightComponent {
  bool enabled_ = true;
  glm::vec3 color_ = glm::vec3(1.0f);
  float intensity_ = 1.0f;
  float range_ = 10.0f;  // meters
  float falloff_ = 5.0f;

  bool cast_shadows_ = false;
  float shadow_bias_ = 0.0005f;
  ShadowResolution shadow_resolution_ = ShadowResolution::LOW;
  float shadow_softness_ = 1.0f;
};

// Spot light: position+direction come from Transform
struct SpotlightComponent {
  bool enabled_ = true;
  glm::vec3 color_ = glm::vec3(1.0f);
  float intensity_ = 1.0f;
  float range_ = 10.0f;
  float falloff_ = 5.0f;
  float inner_angle_ = 45.0f;  // degrees
  float outer_angle_ = 60.0f;  // degrees

  bool cast_shadows_ = false;
  float shadow_bias_ = 0.0005f;
  ShadowResolution shadow_resolution_ = ShadowResolution::LOW;
  float shadow_softness_ = 1.0f;
};

// Where the sky light gets its lighting from (UE: Source Type)
enum class SkyLightSource {
  CaptureScene,  // the sky rendered by the skybox
  SourceCubemap  // an equirect (latitude/longitude) image, e.g. an HDRI
};

// Captures the sky and lights the scene with it (diffuse + reflections), like
// UE's Sky Light. Only one sky light is used per scene
struct SkyLightComponent {
  bool enabled_ = true;
  glm::vec3 color_ = glm::vec3(1.0f);  // tint of the captured sky
  float intensity_ = 1.0f;             // ambient radiance scale

  bool cast_shadows_ = true;

  // Source of the lighting
  SkyLightSource source_type_ = SkyLightSource::CaptureScene;
  std::string cubemap_path_;           // absolute path, SourceCubemap only
  float source_cubemap_angle_ = 0.0f;  // degrees around the up axis

  // Recapture every frame (CaptureScene only), otherwise only when recapture_
  // is set
  bool real_time_capture_ = false;
  bool recapture_ = false;  // consumed by the next capture

  // Replace light from below the horizon (applied when captured)
  bool lower_hemisphere_is_solid_color_ = true;
  glm::vec3 lower_hemisphere_color_ = glm::vec3(0.0f);

  // TODO: cubemap res, affects world, volumetric scattering intensity
};

#endif  // LIGHT_COMPONENT_H
