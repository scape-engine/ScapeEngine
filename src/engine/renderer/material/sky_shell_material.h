#ifndef SKY_SHELL_MATERIAL_H
#define SKY_SHELL_MATERIAL_H

#include <glm/glm.hpp>

#include "engine/ecs/components/volumetric_cloud_component.h"
#include "engine/renderer/material/material.h"

// Shells round a sphere's centre (the model's origin) that show its sky from
// far, as the reference game draws a planet's from space: a shell of clouds
// and one of scattered light. Both are drawn blended over the scene, at any
// distance, and fade in as the viewer rises over `fade_altitude`

// A cloud map (red: cloud) read three times across the shell, each scrolled
// and shaped by a layer, lit through a normal map (red and green: x and y)
struct CloudShellMaterialData {
  float radius = 1.0f;  // the sphere's
  // The shell's height over the radius, a share of it (the game's: 1.01
  // times out)
  float height = 0.01f;
  // On a planet: the height scaled as the volumetric cloud layer is, so the
  // shell meets the layer it replaces (small planets show it past their
  // edge); off, `height` as it is (the game's proportion)
  bool height_with_layer = true;
  // How much of the cloud map's width one turn round the shell reads, and
  // of its height pole to pole: 1 the whole map (the game's); under 1 a
  // part round its middle, bigger clouds, read out and mirrored back so it
  // meets itself
  float map_scale = 1.0f;
  // On a planet: the map scaled as the volumetric cloud layer is too, so
  // the shell's clouds keep the size they have next to the layer's on the
  // reference planet; off, `map_scale` as it is
  bool map_with_layer = true;
  // The map and its normal map filtered anisotropically, as the game samples
  // them: the shell is mostly seen at a grazing angle, where plain mips blur
  bool anisotropic = true;
  // xyz: each layer's scroll along the map's width; w: the cover term
  // (cover x 1.5 - 0.5, -1 without an atmosphere)
  glm::vec4 layers{0.0f, 0.0f, 0.0f, -1.0f};
  // xyz: each layer's exponent; w: the weather event's cover x 0.8
  glm::vec4 shape{1.0f, 1.0f, 1.0f, -0.8f};
  // Tinted by these (only their hue: each over its largest channel)
  glm::vec3 colour{1.0f};
  glm::vec3 ambient{1.0f};
  float tint = 0.4f;  // how much the tint shows where the light doesn't
  // x: the colour and ambient each from white, y: from colour to ambient,
  // z: the result from white
  glm::vec3 tint_mix{0.65f, 0.35f, 0.45f};
  // Altitudes over the radius: shown from fade_altitude + fade_length up.
  // On a planet, its volumetric cloud layer's fade band (not saved with
  // the stage)
  float fade_altitude = 2000.0f;
  float fade_length = 1500.0f;
  // How it covers what is behind, and when it draws among blended draws
  // (the game's: blended by alpha, after the atmosphere shell and the shade)
  Content::MaterialBlend blend = Content::MaterialBlend::Blend;
  int order = 2;
  // The shade drawn first under the clouds, black: its alpha at most
  // `shade` (0: no shade), full from `shade_cover` cover up; drawn with the
  // clouds' blend at `shade_order` (the game's: 0.7, 0.4, before them)
  float shade = 0.7f;
  float shade_cover = 0.4f;
  int shade_order = 1;
  // How far under the clouds the shade is, a share of the radius (the
  // game's: 0.005, 1.005 times the radius under clouds at 1.01), wherever
  // the clouds are; never under the radius
  float shade_gap = 0.005f;
  // How much its cover follows the volumetric cloud layer's clouds: 0 the
  // cloud map's alone (the game's); 1 the layer's, seen from above through
  // `layer_samples` heights of it (at most 16), so the shell has clouds
  // where the layer has them. From the layer's settings, not its drawing:
  // shown from anywhere, the layer drawn or not
  float follow_layer = 0.0f;
  int layer_samples = 4;
  // Detail over the cloud map where it is seen close (not the game's: its
  // map is about 200 m a texel round a game-size planet, soft from near):
  // the cloud layer's shape volume, at its tile and a quarter of it, wears
  // the clouds' edges and shades within them by up to `detail`. 0: none
  // (the game's)
  float detail = 0.0f;
  float detail_size = 2000.0f;  // metres a tile of the volume spans
  // Full within `detail_near` metres of the viewer, gone past `detail_far`
  float detail_near = 10000.0f;
  float detail_far = 30000.0f;
  // On a planet, each frame: its layer (scaled, as drawn), the ground
  // radius under it, and the wind's offset of its shape volume
  // (VolumetricClouds::WindOffset)
  VolumetricCloudComponent layer;
  float layer_ground = 0.0f;
  glm::vec3 layer_offset{0.0f};

  bool operator==(const CloudShellMaterialData&) const = default;
};

// Light scattered by the air from the shell's edge to the viewer, marched
// through an atmosphere 0.08 of the radius deep. Its colours: near the
// ground (sky_*, horizon, sun) and seen from space (space_*), blended by
// the viewer's height over the fog fade heights
struct AtmosphereShellMaterialData {
  float radius = 1.0f;
  float fade_altitude = 2000.0f;
  float fade_length = 1500.0f;
  // Shown from fade_altitude + fade_length up, as the cloud shell (the near
  // sky draws the air below). Off: at every height, as the game's shader;
  // on a planet much smaller than the game's the viewer then rises out of
  // its 1.08 radii near the ground and sees its edge as a band
  bool fade_in = true;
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
  float sun_strength = 22.58f;        // the rayleigh term's scale
  float space_sun_strength = 60.0f;
  // The second and third suns' mie g from space
  float space_sun2_g = 0.99985f;
  float space_sun3_g = 0.99985f;
  // Above 1, the shell widens on screen to about this many pixels of a
  // 2160 high frame (the edge's resolution)
  float edge_scale = 1.0f;
  // How it covers what is behind, and when it draws among blended draws
  // (the game's: its colour times alpha added, before the cloud shell)
  Content::MaterialBlend blend = Content::MaterialBlend::AlphaAdditive;
  int order = 0;
  // Its far side drawn, behind the planet: its light shows past the
  // planet's edge only (the game's); off, its near side, over the planet too
  bool far_side = true;
  // Its light added up in the HDR layer and tone mapped over the scene by
  // its alpha (the game's: its own float target, then over the scene), so
  // the band keeps its gradient and covers space behind it; off, its
  // display colour added over the scene, where it clips
  bool hdr_layer = true;

  bool operator==(const AtmosphereShellMaterialData&) const = default;
};

// Cloud shell material, shaded by vs_cloud_shell / fs_cloud_shell, on a
// sphere mesh round the model's origin: the clouds, or with `shade` their
// shade. Without a cloud map it shows no clouds
class CloudShellMaterial {
public:
  static Material Build(const CloudShellMaterialData& data,
                        TextureId cloud_map, TextureId normal_map,
                        bool shade = false);
};

// Atmosphere shell material, shaded by vs_atmosphere_shell /
// fs_atmosphere_shell, on a sphere mesh round the model's origin; lit by the
// directional lights (the first three are the suns)
class AtmosphereShellMaterial {
public:
  static Material Build(const AtmosphereShellMaterialData& data);
};

#endif  // SKY_SHELL_MATERIAL_H
