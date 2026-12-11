#include "weather.h"

#include "engine/ecs/components/event_schedule_component.h"
#include "engine/ecs/components/weather_component.h"

namespace Weather {

void Update(ECS& ecs) {
  for (auto [entity, weather] : ecs.View<WeatherComponent>().each()) {
    const Entity linked = Resolve(ecs, weather.schedule_);
    if (linked == entt::null)
      continue;
    const auto* state =
        ecs.Reg().try_get<EventScheduleStateComponent>(linked);
    weather.active_ = 0;
    if (state && state->under_way && state->option_id != 0)
      for (const WeatherKind& kind : weather.kinds_)
        if (kind.option_ == state->option_id)
          weather.active_ = kind.id_;
    weather.intensity_ = state ? state->strength : 0.0f;
  }
}

}  // namespace Weather
