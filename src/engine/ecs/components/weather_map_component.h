#ifndef WEATHER_MAP_COMPONENT_H
#define WEATHER_MAP_COMPONENT_H

#include <glm/glm.hpp>

#include "engine/renderer/texture/texture_registry.h"

// Where the Volumetric Cloud on the same entity grows its clouds, from a map
// (red: cloud) wrapped once round the layer's centre, longitude across and
// latitude down (UE's weather map, as a sphere). Read as a cloud shell reads
// its map (fs_cloud_shell): three times, each scrolled across and shaped by
// an exponent, then the cover term, so the layer's clouds stand where the
// shell's are. Its directions are the world's axes round the layer's centre
struct WeatherMapComponent {
  TextureId map_ = INVALID_TEXTURE;
  // How much the map's cover replaces the layer's own weather noise: 0
  // none, 1 all
  float weight_ = 1.0f;
  // How much of the map's width one turn reads (fs_cloud_shell's map
  // scale): under 1 a part round its middle, mirrored back
  float map_scale_ = 1.0f;
  // xyz: each read's scroll across the map; w: the cover term
  glm::vec4 reads_{0.0f, 0.0f, 0.0f, -1.0f};
  // xyz: each read's exponent; w: the weather event's cover x 0.8
  glm::vec4 shape_{1.0f, 1.0f, 1.0f, -0.8f};
};

#endif  // WEATHER_MAP_COMPONENT_H
