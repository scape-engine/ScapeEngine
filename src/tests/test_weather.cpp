// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <iostream>

#include "engine/ecs/components/event_schedule_component.h"
#include "engine/ecs/components/weather_component.h"
#include "engine/ecs/world.h"
#include "engine/time/event_schedule.h"
#include "engine/weather/weather.h"
#include "world/planet_weather_events.h"

namespace Tests {

// An event schedule follows the worldgen events and picks over a day of
// clock, the option once per event; a Weather linked to it takes its
// option and strength
void TestWeather() {
  EventScheduleComponent schedule;
  schedule.seed_ = 1234;
  schedule.options_ = {{.weight_ = 1.0f, .intensity_max_ = 0.5f},
                       {.weight_ = 3.0f, .intensity_min_ = 0.2f,
                        .intensity_max_ = 0.9f}};
  const Worldgen::WeatherEventSchedule timing{
      .min_length = schedule.min_length_,
      .max_length = schedule.max_length_,
      .interval = schedule.interval_,
      .jitter = schedule.jitter_,
      .warning = schedule.warning_,
      .transition = schedule.transition_};
  const std::vector<Worldgen::WeatherEventKind> kinds = {
      {.weight = 1.0f, .intensity_max = 0.5f},
      {.weight = 3.0f, .intensity_min = 0.2f, .intensity_max = 0.9f}};
  EventScheduleStateComponent state;
  int under_way = 0;
  for (uint64_t time = 1700000000; time < 1700000000 + 86400; time += 37) {
    EventSchedule::Advance(schedule, state, static_cast<double>(time));
    const auto events = Worldgen::WeatherEvents(timing, 1234, time, time);
    bool found = false;
    for (const Worldgen::WeatherEvent& e : events) {
      if (e.ends <= time || time < e.warning)
        continue;
      found = true;
      int option = -1;
      float intensity = 0.0f;
      Worldgen::PickWeatherEventKind(kinds, 2, e.warning, option, intensity);
      assert(state.under_way && state.option == option &&
             state.intensity == intensity);
      assert(state.warning == (time < e.starts));
      break;
    }
    assert(found == state.under_way);
    under_way += found;
  }
  assert(under_way > 0);

  // Off: no event
  schedule.enabled_ = false;
  EventSchedule::Advance(schedule, state, 1700000000.0);
  assert(!state.under_way && state.option == -1);
  schedule.enabled_ = true;

  // Weather follows a linked schedule; unlinked, it keeps its own
  ECS ecs;
  auto [clock, clock_transform] = ecs.CreateEntity("Clock");
  ecs.Add<EventScheduleComponent>(clock, schedule);
  auto [weather_entity, weather_transform] = ecs.CreateEntity("Weather");
  WeatherComponent& weather = ecs.Add<WeatherComponent>(weather_entity);
  weather.kinds_ = {"Rain", "Storm"};
  weather.active_ = 1;
  weather.intensity_ = 0.25f;
  EventSchedule::Update(ecs, 1700000000.0);
  Weather::Update(ecs);
  assert(weather.active_ == 1 && weather.intensity_ == 0.25f);
  weather.schedule_ = LinkTo(ecs, clock);
  for (uint64_t time = 1700000000; time < 1700000000 + 86400; time += 61) {
    EventSchedule::Update(ecs, static_cast<double>(time));
    Weather::Update(ecs);
    const auto& now = ecs.Get<EventScheduleStateComponent>(clock);
    assert(weather.active_ == (now.under_way ? now.option : -1));
    assert(weather.intensity_ == now.strength);
  }

  std::cout << "Weather: OK" << std::endl;
}

}  // namespace Tests
