#ifndef TIME_OF_DAY_H
#define TIME_OF_DAY_H

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "engine/ecs/world.h"

// A view of a day cycle: an entity's Spin or Orbit (motion_component.h),
// which turns it (or a planet's lighting) by the world clock. The sky and the scene's lighting follow
// the sky's sun light (Atmosphere::Gather's), so a day is that light (or
// what carries it) on a cycle; this reads and sets where the cycle is
namespace TimeOfDay {

// The entity whose cycle is the day: `preferred` when it has one, else, as
// seen from `viewpoint`, the planet's own day (a Spin turning its lighting)
// or its sun light's, else the first with one; null when none has
Entity Find(ECS& ecs, Entity preferred = entt::null,
            const glm::vec3& viewpoint = glm::vec3(0.0f));
bool HasCycle(ECS& ecs, Entity entity);

// The cycles of `entity`'s star system: with it, the other suns (lights with
// a sun_index_) with a cycle made by the same spawner; just `entity` when it
// isn't a system's sun
std::vector<Entity> System(ECS& ecs, Entity entity);

// How far round its cycle is, 0..1, and setting it (by its offset). The
// setters change the whole system's suns alike when `whole_system`, so
// they keep together; else only `entity`'s (a planet's own day)
double Get(ECS& ecs, Entity entity);
void Set(ECS& ecs, Entity entity, double fraction, bool whole_system = false);

// Seconds a turn takes
double Period(ECS& ecs, Entity entity);
void SetPeriod(ECS& ecs, Entity entity, double period,
               bool whole_system = false);
bool Paused(ECS& ecs, Entity entity);
void SetPaused(ECS& ecs, Entity entity, bool paused,
               bool whole_system = false);

// Gives a directional light a Spin that turns it as a day of `period`
// seconds, at `fraction`: midnight at 0, rising in +x at 0.25, overhead at
// noon (0.5), setting in -x at 0.75 (SunDirection)
void AddDay(ECS& ecs, Entity light, double period, double fraction);

// Towards the sun at a time of AddDay's day
glm::vec3 SunDirection(float time);

// "hh:mm" of a cycle's fraction as a day of 24 h
std::string Text(float time);

}  // namespace TimeOfDay

#endif  // TIME_OF_DAY_H
