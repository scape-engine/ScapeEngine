#ifndef WEATHER_COMPONENT_H
#define WEATHER_COMPONENT_H

#include <string>
#include <vector>

#include "engine/ecs/entity_link.h"

// Weather events: the kinds there are, the one under way and how strong it
// is. Set by hand or a script, or by an event schedule it links to (its
// options are its kinds, by index). It changes nothing by itself: other
// systems link to it and react (SkyWeatherComponent)
struct WeatherComponent {
  bool enabled_ = true;
  std::vector<std::string> kinds_;  // their names
  int active_ = -1;  // the kind under way; -1: none
  float intensity_ = 0.0f;  // 0 clear, 1 the kind at full strength
  // An EventScheduleComponent that sets the two above (Weather::Update);
  // none: they are set by hand
  EntityLink schedule_;

  bool operator==(const WeatherComponent&) const = default;
};

#endif  // WEATHER_COMPONENT_H
