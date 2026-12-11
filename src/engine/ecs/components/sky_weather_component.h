#ifndef SKY_WEATHER_COMPONENT_H
#define SKY_WEATHER_COMPONENT_H

#include <vector>

#include "engine/ecs/components/sky_grade.h"
#include "engine/ecs/entity_link.h"

// How the sky on the same entity reacts to the weather of a linked entity
// (its WeatherComponent): while an event is under way the sky's graded
// colours move toward the kind's by the event's intensity
struct SkyWeatherComponent {
  bool enabled_ = true;
  EntityLink weather_;  // the Weather it follows; none: no weather
  // Per weather kind (its id); kinds without one leave the sky as it is
  struct KindGrade {
    uint32_t kind_ = 0;
    SkyGrade grade_;

    bool operator==(const KindGrade&) const = default;
  };
  std::vector<KindGrade> grades_;

  bool operator==(const SkyWeatherComponent&) const = default;
};

#endif  // SKY_WEATHER_COMPONENT_H
