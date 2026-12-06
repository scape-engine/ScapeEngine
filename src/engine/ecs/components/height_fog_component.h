#ifndef HEIGHT_FOG_COMPONENT_H
#define HEIGHT_FOG_COMPONENT_H

#include <glm/glm.hpp>

// Fog round a planet, drawn over the scene (HeightFogPass): a distance fog
// along the view ray inside a sphere of shell_scale_ times the ground
// radius, turning toward the sky behind it with distance (the sky light's
// capture; without a sky light, far_colour_), and a height fog that
// is thickest while the viewer is near the ground (or the sea). Both thicken
// as 1 - exp(-(distance x density)^2). It sits on the planet of a Sky
// Atmosphere on the same entity, else on a planet of planet_radius_ with its
// ground at the entity. Lengths are in metres, colours linear. The defaults
// are the reference game's on a lush planet at noon
// TODO: the reference game's fog from space (its own colours and fade
// heights)
struct HeightFogComponent {
  bool enabled_ = true;

  // Distance fog
  glm::vec3 colour_ = glm::vec3(0.1103f, 0.17568f, 0.3237f);
  float density_ = 0.0004f;    // per metre
  float max_opacity_ = 0.5f;   // 0..1
  // Far off, the fog's colour turns toward the sky behind it, or this one
  // without a sky light
  glm::vec3 far_colour_ = glm::vec3(0.8369f, 0.9217f, 0.93925f);
  float far_density_ = 0.001f;  // per metre
  float far_max_ = 1.0f;        // how far it turns, 0..1

  // Height fog: in full with the viewer at the ground (or at sea level, when
  // higher), gone height_band_ above or below it
  glm::vec3 height_colour_ = glm::vec3(0.8369f, 0.9217f, 0.93925f);
  float height_density_ = 0.0004f;  // per metre
  float height_offset_ = 0.0f;      // taken off the exponent: thicker near
  float height_band_ = 512.0f;
  float height_max_ = 0.8f;          // 0..1
  float height_fade_out_ = 0.0025f;  // per metre: its colour fades in by
  float sea_level_ = 0.0f;           // over the ground radius

  float shell_scale_ = 1.08f;  // of the ground radius: no fog beyond it
  // Gone as the viewer rises from fade_altitude_ to fade_altitude_ +
  // fade_length_ over the ground (the reference game's fog fade heights,
  // where its ground fog turns to its space fog); 0 length: never
  float fade_altitude_ = 2000.0f;
  float fade_length_ = 400.0f;
  float planet_radius_ = 6360000.0f;  // without a Sky Atmosphere

  bool operator==(const HeightFogComponent&) const = default;
};

#endif  // HEIGHT_FOG_COMPONENT_H
