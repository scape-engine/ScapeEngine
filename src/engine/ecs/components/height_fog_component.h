#ifndef HEIGHT_FOG_COMPONENT_H
#define HEIGHT_FOG_COMPONENT_H

#include <glm/glm.hpp>
#include <vector>

// A colour by the view's direction to the sun: base_ side on, toward
// toward_ facing the sun and toward away_ facing from it, by |cos|^power_.
// Linear
struct DirectionalGradient {
  glm::vec3 base_ = glm::vec3(0.00578f, 0.02227f, 0.0291f);
  glm::vec3 toward_ = glm::vec3(0.00838f, 0.05474f, 0.06845f);
  glm::vec3 away_ = glm::vec3(0.00245f, 0.00822f, 0.0153f);
  float power_ = 2.5f;

  bool operator==(const DirectionalGradient&) const = default;
};

// A fog layer drawn over the fog, on the scene (not the sky): it thickens
// with the distance to the scene as 1 - exp(-(distance x density)^2), up to
// its max (ground_max_opacity_ on the ground the fog's haze sits on), drawn
// only with the viewer over min_height_. Its colour: low_gradient_ near the
// ground, toward gradient_ as the viewer rises from colour_start_ over
// colour_length_, giving way near the viewer to near_colour_ and nearer
// still to nearest_colour_, each over its distance (0: none). Following the
// haze, it fades in with the fog's hand-over to the haze and its far
// hand-over, its density from the fog's: on the ground by how dark the fog
// there is, elsewhere as the height fog is capped. The defaults are the
// reference game's space fog in one of its systems
struct FogLayer {
  bool enabled_ = true;
  float density_ = 0.0004f;  // per metre
  float max_opacity_ = 0.7f;
  float ground_max_opacity_ = 0.6f;
  float min_height_ = 3000.0f;
  DirectionalGradient gradient_;
  DirectionalGradient low_gradient_;
  float colour_start_ = 500.0f;
  float colour_length_ = 500.0f;
  glm::vec3 near_colour_ = glm::vec3(0.00245f, 0.00822f, 0.0153f);
  float near_distance_ = 0.0f;
  glm::vec3 nearest_colour_ = glm::vec3(0.00245f, 0.00822f, 0.0153f);
  float nearest_distance_ = 0.0f;
  bool follow_haze_ = true;

  bool operator==(const FogLayer&) const = default;
};

// Fog round a planet, drawn over the scene (HeightFogPass): a distance fog
// along the view ray inside a sphere of shell_scale_ times the ground
// radius, turning toward the sky behind it with distance (the sky light's
// capture; without a sky light, far_colour_), and a height fog that
// is thickest while the viewer is near the ground (or the sea). Both thicken
// as 1 - exp(-(distance x density)^2). It sits on the planet of a Sky
// Atmosphere on the same entity, else on a planet of planet_radius_ with its
// ground at the entity. Lengths are in metres, colours linear. The defaults
// are the reference game's on a lush planet at noon.
// Seen from higher up the fog turns into the planet's haze from space: thin,
// per planet radius, in the haze colour, lit by the sun from the side it is
// on (the reference game's fog pass, 0x141704ff0's fade heights; the
// defaults are its small planets')
// Layers draw over it in order (the first kMaxLayers)
// TODO: the haze of another planet than the fog's
struct HeightFogComponent {
  static constexpr int kMaxLayers = 4;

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
  // The sky light's capture is read at this mip (blurred: its one-texel
  // stars and horizon edge would show as specks on far ground)
  float sky_mip_ = 3.0f;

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

  // Haze from space. Each hand-over runs as the viewer rises from its start
  // over its length above the ground (0 length: a step at the start)
  // Density and colour from the fog's to the haze's
  float haze_start_ = 700.0f;
  float haze_length_ = 2000.0f;
  // Colour from the sky's toward the haze colour, and the max opacity to 1
  float haze_colour_start_ = 500.0f;
  float haze_colour_length_ = 500.0f;
  // The height fog's opacity capped to (1 - x)^height_cap_power_
  float height_cap_start_ = 6000.0f;
  float height_cap_length_ = 2600.0f;
  float height_cap_power_ = 3.0f;
  // Density from haze_density_ to haze_far_density_, and the sun's light on
  // the haze in full
  float haze_far_start_ = 10000.0f;
  float haze_far_length_ = 10000.0f;
  float haze_density_ = 5.0f;      // per planet radius
  float haze_far_density_ = 4.0f;  // per planet radius
  glm::vec3 haze_colour_ = glm::vec3(0.8369f, 0.9217f, 0.93925f);
  // The sun's light on the haze: scattered through a shell this thick (of
  // the radius), out by haze_extinction_, times the sun's strength and the
  // multiplier, through a smoothstep (the reference game's system space sky)
  float haze_thickness_ = 0.07f;
  float haze_extinction_ = 1.0f;
  float haze_multiplier_ = 1.0f;
  float haze_sun_strength_ = 60.0f;
  float planet_radius_ = 6360000.0f;  // without a Sky Atmosphere

  std::vector<FogLayer> layers_;

  bool operator==(const HeightFogComponent&) const = default;
};

#endif  // HEIGHT_FOG_COMPONENT_H
