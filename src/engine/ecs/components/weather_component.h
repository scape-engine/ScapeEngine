#ifndef WEATHER_COMPONENT_H
#define WEATHER_COMPONENT_H

#include <cstdint>
#include <string>
#include <vector>

#include "engine/ecs/entity_link.h"

// A kind of weather event. Other components refer to it by its id
// (NewItemId), never its index
struct WeatherKind {
  uint32_t id_ = 0;
  std::string name_;
  // The option of the linked event schedule it stands for (its id); 0: none
  uint32_t option_ = 0;

  bool operator==(const WeatherKind&) const = default;
};

// Weather events: the kinds there are, the one under way and how strong it
// is. Set by hand or a script, or by an event schedule it links to (each
// kind standing for one of its options). It changes nothing by itself:
// other systems link to it and react (SkyWeatherComponent)
struct WeatherComponent {
  bool enabled_ = true;
  std::vector<WeatherKind> kinds_;
  uint32_t active_ = 0;     // the id of the kind under way; 0: none
  float intensity_ = 0.0f;  // 0 clear, 1 the kind at full strength
  // An EventScheduleComponent that sets the two above (Weather::Update);
  // none: they are set by hand
  EntityLink schedule_;

  bool operator==(const WeatherComponent&) const = default;
};

// The kind with `id`; null: none
inline const WeatherKind* FindKind(const WeatherComponent& weather,
                                   uint32_t id) {
  for (const WeatherKind& kind : weather.kinds_)
    if (id != 0 && kind.id_ == id)
      return &kind;
  return nullptr;
}

#endif  // WEATHER_COMPONENT_H
