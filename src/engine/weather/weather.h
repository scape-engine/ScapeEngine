#ifndef WEATHER_H
#define WEATHER_H

#include <algorithm>
#include <vector>

#include "engine/ecs/components/weather_component.h"
#include "engine/ecs/entity_link.h"
#include "engine/ecs/world.h"

// Weather that follows an event schedule (its WeatherComponent's schedule_
// link): the kind under way is the one standing for the event's option,
// the intensity the event's strength
namespace Weather {

void Update(ECS& ecs);

// For a system reacting to weather: of `grades` (each with a kind_ id), the
// one for the kind under way on the Weather `link` finds, `intensity` set to
// the event's (0 to 1); null: none under way, or none for its kind
template <typename Grade>
const Grade* Active(ECS& ecs, EntityLink& link,
                    const std::vector<Grade>& grades, float& intensity) {
  const Entity linked = Resolve(ecs, link);
  if (linked == entt::null)
    return nullptr;
  const auto* weather = ecs.Reg().try_get<WeatherComponent>(linked);
  if (!weather || !weather->enabled_ || weather->active_ == 0)
    return nullptr;
  for (const Grade& grade : grades)
    if (grade.kind_ == weather->active_) {
      intensity = std::clamp(weather->intensity_, 0.0f, 1.0f);
      return &grade;
    }
  return nullptr;
}

}  // namespace Weather

#endif  // WEATHER_H
