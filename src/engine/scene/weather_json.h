#ifndef WEATHER_JSON_H
#define WEATHER_JSON_H

#include <nlohmann/json.hpp>

#include "engine/ecs/components/event_schedule_component.h"
#include "engine/ecs/components/weather_component.h"

// JSON of event schedules and weather, for scenes and generator settings
// alike. Links are written by what saves them (SceneSerializer)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EventOption, id_, weight_,
                                                intensity_min_, intensity_max_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WeatherKind, id_, name_,
                                                option_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EventScheduleComponent,
                                                enabled_, seed_, min_length_,
                                                max_length_, interval_,
                                                jitter_, warning_, transition_,
                                                options_, usable_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WeatherComponent, enabled_,
                                                kinds_, active_, intensity_)

#endif  // WEATHER_JSON_H
