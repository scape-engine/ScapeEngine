#ifndef SKY_WEATHER_COMPONENT_H
#define SKY_WEATHER_COMPONENT_H

#include <vector>

#include "engine/ecs/components/sky_grade.h"
#include <entt/entt.hpp>

// How the sky on the same entity reacts to the weather of a linked entity
// (its WeatherComponent): while an event is under way the sky's graded
// colours move toward the kind's by the event's intensity
struct SkyWeatherComponent {
  bool enabled_ = true;
  entt::entity weather_ = entt::null;  // the Weather it follows; none: no weather
  // Per weather kind, by index; kinds past the end leave the sky as it is
  std::vector<SkyGrade> grades_;

  bool operator==(const SkyWeatherComponent&) const = default;
};

#endif  // SKY_WEATHER_COMPONENT_H
