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

// The sun's light on a layer where it meets the ground: scattered through a
// shell thickness_ of the planet radius thick, out by extinction_, times
// strength_ and multiplier_, through a smoothstep (the reference game's
// system space sky)
struct FogSunlight {
  bool enabled_ = false;
  float thickness_ = 0.07f;
  float extinction_ = 1.0f;
  float multiplier_ = 1.0f;
  float strength_ = 60.0f;

  bool operator==(const FogSunlight&) const = default;
};

enum class FogBlend {
  Over,     // drawn over the fog, on the scene
  Replace,  // the fog turns into it as it fades in
};

// A fog layer drawn with the fog: it thickens with the distance as
// 1 - exp(-(distance x density)^2), up to its max (ground_max_opacity_ on
// the ground: the scene within the fog's ground_reach_), eased in as the
// viewer rises over its fade band (heights over the ground; 0 length: a
// step), drawn only with the viewer over min_height_. Its density turns to
// far_density_ over its far band, per metre or per planet radius. Its
// colour: low_gradient_ near the ground, toward gradient_ as the viewer
// rises over its colour band, giving way near the viewer to near_colour_ and
// nearer still to nearest_colour_, each over its distance (0: none), lit by
// the sun over the far band where sunlight_ is on.
// Over the fog it draws on the scene. Replacing it (the first such layer;
// the rest draw over), the fog turns into it over its fade band: on the
// ground only, and the fog's colour toward the layer's and its max to 1 over
// the colour band. Following the replacing layer, an over layer fades in
// with its fade and far bands, its density from the fog's: on the ground by
// how dark the fog there is, elsewhere as the height fog is capped.
// The defaults are the reference game's space fog in one of its systems
struct FogLayer {
  bool enabled_ = true;
  FogBlend blend_ = FogBlend::Over;
  float density_ = 0.0004f;
  bool per_radius_ = false;  // density per planet radius, not per metre
  float max_opacity_ = 0.7f;
  float ground_max_opacity_ = 0.6f;
  float min_height_ = 3000.0f;
  float fade_start_ = 0.0f;
  float fade_length_ = 0.0f;
  float far_density_ = 0.0004f;
  float far_start_ = 0.0f;
  float far_length_ = 0.0f;
  DirectionalGradient gradient_;
  DirectionalGradient low_gradient_;
  float colour_start_ = 500.0f;
  float colour_length_ = 500.0f;
  glm::vec3 near_colour_ = glm::vec3(0.00245f, 0.00822f, 0.0153f);
  float near_distance_ = 0.0f;
  glm::vec3 nearest_colour_ = glm::vec3(0.00245f, 0.00822f, 0.0153f);
  float nearest_distance_ = 0.0f;
  FogSunlight sunlight_;
  bool follow_replace_ = true;

  bool operator==(const FogLayer&) const = default;
};

// The haze from space a small planet's fog turns into (the reference game's
// fog pass, 0x141704ff0's fade heights): replacing the fog from 700 m over
// 2000 m, its max to 1 from 500 m over 500 m, 5 per radius toward 4 and lit
// by the sun from 10 km over 10 km, in its horizon colour
inline FogLayer HazeLayer() {
  FogLayer haze;
  haze.blend_ = FogBlend::Replace;
  haze.density_ = 5.0f;
  haze.per_radius_ = true;
  haze.max_opacity_ = haze.ground_max_opacity_ = 1.0f;
  haze.min_height_ = 0.0f;
  haze.fade_start_ = 700.0f;
  haze.fade_length_ = 2000.0f;
  haze.far_density_ = 4.0f;
  haze.far_start_ = 10000.0f;
  haze.far_length_ = 10000.0f;
  const glm::vec3 horizon(0.8369f, 0.9217f, 0.93925f);
  haze.gradient_ = haze.low_gradient_ = {horizon, horizon, horizon, 1.0f};
  haze.near_colour_ = haze.nearest_colour_ = horizon;
  haze.sunlight_.enabled_ = true;
  haze.follow_replace_ = false;
  return haze;
}

// Fog round a planet, drawn over the scene (HeightFogPass): a distance fog
// along the view ray inside a sphere of shell_scale_ times the ground
// radius, turning toward the sky behind it with distance (the sky light's
// capture; without a sky light, far_colour_), and a height fog that
// is thickest while the viewer is near the ground (or the sea), capped away
// as the viewer rises. Both thicken as 1 - exp(-(distance x density)^2). It
// sits on the planet of a Sky Atmosphere on the same entity, else on a
// planet of planet_radius_ with its ground at the entity. Its layers draw
// with it in order (the first kMaxLayers enabled); by default the haze from
// space it turns into. In space (no planet) only its layers draw, on the
// scene by its distance, with the viewer far above any ground. Lengths are
// in metres, colours linear. The scene on another planet takes that
// planet's fog's haze (HeightFogPass). The defaults are the reference game's
// on a lush planet at noon
struct HeightFogComponent {
  static constexpr int kMaxLayers = 5;

  bool enabled_ = true;
  // No planet: only the layers draw, their fade and far bands at their ends
  bool space_ = false;
  // In space: seen over a planet's fog whose sphere the viewer is outside of
  // (else only when no planet's fog is shown, the reference game's: the
  // nearest planet's fog is seen from anywhere)
  bool over_planets_ = false;
  // Draws over the sky (the far plane) too; the reference game's leaves it
  // clear
  bool fog_sky_ = false;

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
  // Capped to (1 - x)^height_cap_power_ as the viewer rises over the band
  float height_cap_start_ = 6000.0f;
  float height_cap_length_ = 2600.0f;
  float height_cap_power_ = 3.0f;

  float shell_scale_ = 1.08f;  // of the ground radius: no fog beyond it
  // Of the ground radius: the scene this far above the ground is the ground
  // (layers' ground max; a replacing layer draws only there)
  float ground_reach_ = 0.08f;
  float planet_radius_ = 6360000.0f;  // without a Sky Atmosphere

  std::vector<FogLayer> layers_ = {HazeLayer()};

  bool operator==(const HeightFogComponent&) const = default;
};

#endif  // HEIGHT_FOG_COMPONENT_H
