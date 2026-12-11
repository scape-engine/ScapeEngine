#ifndef EVENT_SCHEDULE_H
#define EVENT_SCHEDULE_H

#include "engine/ecs/components/event_schedule_component.h"
#include "engine/ecs/world.h"

// Keeps each EventScheduleComponent's state (EventScheduleStateComponent)
// at the world clock
namespace EventSchedule {

// `state` at `clock` (seconds on the world clock): the event under way, its
// option and strength. The events list is rebuilt once its last event has
// ended, the clock is set back before it or the schedule changes; the
// option is picked once per event
void Advance(const EventScheduleComponent& schedule,
             EventScheduleStateComponent& state, double clock);

// Every enabled schedule at `clock`, its state added where missing
void Update(ECS& ecs, double clock);

}  // namespace EventSchedule

#endif  // EVENT_SCHEDULE_H
