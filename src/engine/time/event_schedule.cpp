#include "event_schedule.h"

#include <algorithm>

#include "world/planet_weather_events.h"

namespace EventSchedule {

void Advance(const EventScheduleComponent& schedule,
             EventScheduleStateComponent& state, double clock) {
  if (!(state.from == schedule)) {
    state.from = schedule;
    state.events.clear();
    state.picked_warning = UINT64_MAX;
  }
  state.previous = state.stage;
  state.previous_option_id = state.option_id;
  state.stage = EventStage::None;
  state.under_way = state.warning = false;
  state.option = -1;
  state.option_id = 0;
  state.intensity = state.strength = 0.0f;
  state.change = -1.0;
  if (!schedule.enabled_ || clock < 0.0)
    return;

  const uint64_t time = static_cast<uint64_t>(clock);
  if (state.events.empty() || state.events.back().ends <= time ||
      time < state.events.front().warning) {
    const Worldgen::WeatherEventSchedule timing{
        .never = false,
        .min_length = schedule.min_length_,
        .max_length = schedule.max_length_,
        .interval = schedule.interval_,
        .jitter = schedule.jitter_,
        .warning = schedule.warning_,
        .transition = schedule.transition_};
    state.events.clear();
    for (const Worldgen::WeatherEvent& e :
         Worldgen::WeatherEvents(timing, schedule.seed_, time, time))
      state.events.push_back({e.warning, e.starts, e.full, e.fades, e.ends});
  }
  for (const auto& e : state.events) {
    if (e.ends <= time)
      continue;
    if (time < e.warning) {
      state.change = static_cast<double>(e.warning) - clock;
      return;
    }
    if (e.warning != state.picked_warning) {
      state.picked_warning = e.warning;
      std::vector<Worldgen::WeatherEventKind> options;
      for (const EventOption& option : schedule.options_)
        options.push_back({.weight = option.weight_,
                           .intensity_min = option.intensity_min_,
                           .intensity_max = option.intensity_max_});
      const int usable = schedule.usable_ < 0
                             ? static_cast<int>(options.size())
                             : schedule.usable_;
      Worldgen::PickWeatherEventKind(options, usable, e.warning,
                                     state.picked_option,
                                     state.picked_intensity);
    }
    state.under_way = true;
    state.warning = time < e.starts;
    state.option = state.picked_option;
    if (state.option >= 0 &&
        state.option < static_cast<int>(schedule.options_.size()))
      state.option_id = schedule.options_[state.option].id_;
    state.intensity = state.picked_intensity;
    const double starts = static_cast<double>(e.starts),
                 full = static_cast<double>(e.full),
                 fades = static_cast<double>(e.fades),
                 ends = static_cast<double>(e.ends);
    double strength = 1.0;
    if (clock < starts)
      strength = 0.0;
    else if (clock < full)
      strength = (clock - starts) / (full - starts);
    else if (clock >= fades)
      strength = (ends - clock) / (ends - fades);
    state.strength = static_cast<float>(std::clamp(strength, 0.0, 1.0));
    state.stage = clock < starts  ? EventStage::Warning
                  : clock < full  ? EventStage::Rising
                  : clock < fades ? EventStage::Full
                                  : EventStage::Falling;
    for (const uint64_t stage : {e.starts, e.full, e.fades, e.ends})
      if (time < stage) {
        state.change = static_cast<double>(stage) - clock;
        break;
      }
    return;
  }
}

void Update(ECS& ecs, double clock) {
  for (auto [entity, schedule] : ecs.View<EventScheduleComponent>().each())
    Advance(schedule, ecs.Reg().get_or_emplace<EventScheduleStateComponent>(entity),
            clock);
}

}  // namespace EventSchedule
