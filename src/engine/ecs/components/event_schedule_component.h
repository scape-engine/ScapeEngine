#ifndef EVENT_SCHEDULE_COMPONENT_H
#define EVENT_SCHEDULE_COMPONENT_H

#include <cstdint>
#include <vector>

// One of the outcomes an event can take, picked by weight when it warns.
// Other components refer to it by its id (NewItemId), never its index
struct EventOption {
  uint32_t id_ = 0;
  float weight_ = 1.0f;
  // The event's intensity: 1 + a point drawn in this range
  float intensity_min_ = 0.0f;
  float intensity_max_ = 0.0f;

  bool operator==(const EventOption&) const = default;
};

// Events recurring on the world clock (seconds), the same for every viewer
// of a world: time cut into periods of interval + max length, one event per
// period, its start moved back by up to jitter of a period and its length
// drawn between the min and max, each from a stream of the seed. Each event
// warns, starts, rises to full strength over the transition, holds, falls
// and ends, and takes an option. It changes nothing by itself: other
// systems link to it and read its state (EventScheduleStateComponent)
struct EventScheduleComponent {
  bool enabled_ = true;
  uint64_t seed_ = 0;
  int min_length_ = 300;
  int max_length_ = 600;
  int interval_ = 1800;
  float jitter_ = 0.0f;
  uint32_t warning_ = 30;     // warning to start
  uint32_t transition_ = 30;  // start to full strength, and fall to end
  std::vector<EventOption> options_;
  // Options from this one on are never picked: a draw landing on one takes
  // option 0 instead; -1: all can be
  int usable_ = -1;

  bool operator==(const EventScheduleComponent&) const = default;
};

// Where an event is: none under way, warning (before it starts), rising to
// full strength, at full strength, falling to its end
enum class EventStage : uint8_t { None, Warning, Rising, Full, Falling };

// An event schedule's state at the world clock, kept by the event schedule
// system (EventSchedule::Update) beside each EventScheduleComponent; never
// saved. Its stage and the one before it are triggers for any system that
// polls it each update (Entered)
struct EventScheduleStateComponent {
  EventStage stage = EventStage::None;
  // The stage and option id at the update before; the stage changes on one
  // update only. A jump of the clock can skip stages
  EventStage previous = EventStage::None;
  uint32_t previous_option_id = 0;
  bool under_way = false;  // from its warning to its end
  bool warning = false;    // between its warning and its start
  int option = -1;         // its index; -1: none under way, or no options
  uint32_t option_id = 0;  // its id; 0: none
  float intensity = 0.0f;  // the option's drawn intensity
  float strength = 0.0f;   // 0 to 1 over its rise and fall
  // Seconds to the event's next stage, else to the next event; -1: none
  double change = -1.0;

  // What it was worked out from, and the events round the clock then
  struct Event {
    uint64_t warning, starts, full, fades, ends;
  };
  EventScheduleComponent from;
  std::vector<Event> events;
  uint64_t picked_warning = UINT64_MAX;
  int picked_option = -1;
  float picked_intensity = 0.0f;
};

// True on the update `state` entered `stage` (None: an event ended, its
// option previous_option_id). A state just made enters the stage it is in
inline bool Entered(const EventScheduleStateComponent& state,
                    EventStage stage) {
  return state.stage == stage && state.previous != stage;
}

#endif  // EVENT_SCHEDULE_COMPONENT_H
