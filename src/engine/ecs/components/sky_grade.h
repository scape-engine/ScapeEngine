#ifndef SKY_GRADE_H
#define SKY_GRADE_H

#include <glm/glm.hpp>

// A sky coloured by authored colours graded over its scattered light, as
// the reference game shades a planet's (includes/sky_grade.sh): light marched
// through an atmosphere air_depth of the radius deep picks between the upper and
// lower sky colours, the solar colour round the sun and the horizon colour
// where it is brightest, plus the sun's halo. Its colours near the ground
// (sky_*, horizon, sun) and seen from space (space_*), blended by the
// viewer's height over the fog fade heights. Shared by the far atmosphere
// shell and the near sky (SkyAtmosphereComponent::graded_)
struct SkyGrade {
  // The air's top over the ground, a share of the radius (the reference
  // game's 0.08), and the steps the light is marched in through it
  float air_depth = 0.08f;
  int march_steps = 8;
  // Heights over the radius the ground colours fade into space's over
  float fog_fade_height = 2000.0f;
  float fog_fade_length = 400.0f;
  // x: the horizon's reach, y: the air's density, z: the scattering's
  // brightness, w: the rayleigh weight; and the same from space
  glm::vec4 scattering{0.0f, 0.0798f, 1.555f, 1.0f};
  glm::vec4 space_scattering{5.0f, 0.07f, 1.0f, 1.0f};
  float space_far_density = 0.1f;  // the density from 300 km up
  glm::vec4 sky_colour{0.00266f, 0.0128f, 0.0242f, 0.1f};  // w: alpha
  glm::vec4 sky_upper_colour{0.0105f, 0.1123f, 0.4039f, 0.7f};  // w: mie g
  float sky_upper_start = 0.1f;
  glm::vec4 sky_solar_colour{0.00318f, 0.0136f, 0.025f, 12.0f};  // w: scale
  glm::vec4 sky_gradient_speed{1.0f, 1.0f, 1.0f, 4.0f};
  glm::vec4 horizon_colour{0.000486f, 0.000698f, 0.0176f, 1.0f};  // w: alpha
  // The sun's: rgb, w the mie g (near the ground); from space
  glm::vec4 sun_colour{0.0f, 0.0f, 0.0f, 0.9925f};
  glm::vec4 space_sun_colour{0.0f, 0.0f, 0.0f, 0.99985f};
  float sun_strength = 22.58f;  // the rayleigh term's scale
  float space_sun_strength = 60.0f;
  // The second and third suns' mie g from space
  float space_sun2_g = 0.99985f;
  float space_sun3_g = 0.99985f;

  bool operator==(const SkyGrade&) const = default;
};

// `from` moved toward `to` by `t` (0 to 1), field by field
inline SkyGrade Mix(const SkyGrade& from, const SkyGrade& to, float t) {
  SkyGrade out;
  out.air_depth = glm::mix(from.air_depth, to.air_depth, t);
  out.march_steps = static_cast<int>(glm::round(glm::mix(
      static_cast<float>(from.march_steps),
      static_cast<float>(to.march_steps), t)));
  out.fog_fade_height = glm::mix(from.fog_fade_height, to.fog_fade_height, t);
  out.fog_fade_length = glm::mix(from.fog_fade_length, to.fog_fade_length, t);
  out.scattering = glm::mix(from.scattering, to.scattering, t);
  out.space_scattering = glm::mix(from.space_scattering, to.space_scattering, t);
  out.space_far_density =
      glm::mix(from.space_far_density, to.space_far_density, t);
  out.sky_colour = glm::mix(from.sky_colour, to.sky_colour, t);
  out.sky_upper_colour = glm::mix(from.sky_upper_colour, to.sky_upper_colour, t);
  out.sky_upper_start = glm::mix(from.sky_upper_start, to.sky_upper_start, t);
  out.sky_solar_colour = glm::mix(from.sky_solar_colour, to.sky_solar_colour, t);
  out.sky_gradient_speed =
      glm::mix(from.sky_gradient_speed, to.sky_gradient_speed, t);
  out.horizon_colour = glm::mix(from.horizon_colour, to.horizon_colour, t);
  out.sun_colour = glm::mix(from.sun_colour, to.sun_colour, t);
  out.space_sun_colour = glm::mix(from.space_sun_colour, to.space_sun_colour, t);
  out.sun_strength = glm::mix(from.sun_strength, to.sun_strength, t);
  out.space_sun_strength =
      glm::mix(from.space_sun_strength, to.space_sun_strength, t);
  out.space_sun2_g = glm::mix(from.space_sun2_g, to.space_sun2_g, t);
  out.space_sun3_g = glm::mix(from.space_sun3_g, to.space_sun3_g, t);
  return out;
}

#endif  // SKY_GRADE_H
