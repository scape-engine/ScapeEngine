#ifndef WEATHER_H
#define WEATHER_H

#include "engine/ecs/world.h"

// Weather that follows an event schedule (its WeatherComponent's schedule_
// link): the kind under way is the one standing for the event's option,
// the intensity the event's strength
namespace Weather {

void Update(ECS& ecs);

}  // namespace Weather

#endif  // WEATHER_H
