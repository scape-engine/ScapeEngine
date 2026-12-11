#ifndef FOG_WEATHER_COMPONENT_H
#define FOG_WEATHER_COMPONENT_H

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "engine/ecs/components/height_fog_component.h"
#include "engine/ecs/entity_link.h"

// The fog settings a weather kind moves toward (HeightFogComponent's)
struct FogGrade {
  glm::vec3 colour_ = glm::vec3(0.1103f, 0.17568f, 0.3237f);
  float density_ = 0.0004f;
  float max_opacity_ = 0.5f;
  glm::vec3 height_colour_ = glm::vec3(0.8369f, 0.9217f, 0.93925f);
  float height_density_ = 0.0004f;
  float height_max_ = 0.8f;

  bool operator==(const FogGrade&) const = default;
};

// The grade a fog has now
inline FogGrade GradeOf(const HeightFogComponent& fog) {
  return {fog.colour_,        fog.density_,        fog.max_opacity_,
          fog.height_colour_, fog.height_density_, fog.height_max_};
}

// `fog`'s graded settings moved toward `to` by `t` (0 to 1)
inline void Mix(HeightFogComponent& fog, const FogGrade& to, float t) {
  fog.colour_ = glm::mix(fog.colour_, to.colour_, t);
  fog.density_ = glm::mix(fog.density_, to.density_, t);
  fog.max_opacity_ = glm::mix(fog.max_opacity_, to.max_opacity_, t);
  fog.height_colour_ = glm::mix(fog.height_colour_, to.height_colour_, t);
  fog.height_density_ = glm::mix(fog.height_density_, to.height_density_, t);
  fog.height_max_ = glm::mix(fog.height_max_, to.height_max_, t);
}

// How the Height Fog on the same entity reacts to the weather of a linked
// entity (its WeatherComponent): while an event is under way the fog moves
// toward the kind's grade by the event's intensity
struct FogWeatherComponent {
  bool enabled_ = true;
  EntityLink weather_;  // the Weather it follows; none: no weather
  // Per weather kind (its id); kinds without one leave the fog as it is
  struct KindGrade {
    uint32_t kind_ = 0;
    FogGrade grade_;

    bool operator==(const KindGrade&) const = default;
  };
  std::vector<KindGrade> grades_;

  bool operator==(const FogWeatherComponent&) const = default;
};

#endif  // FOG_WEATHER_COMPONENT_H
