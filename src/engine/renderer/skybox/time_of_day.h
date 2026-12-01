#ifndef TIME_OF_DAY_H
#define TIME_OF_DAY_H

#include <string>

#include <glm/glm.hpp>

#include "engine/ecs/world.h"

// A day cycle that turns the sky's sun light (Atmosphere::Gather's) about
// the world's up axis: the sky and the scene's lighting follow that light,
// so this only moves it. Applied while running or when set; paused, the
// light keeps whatever rotation it is given
// TODO: on a planet, the sun's place from the star system instead
namespace TimeOfDay {

// 0 midnight, 0.25 sunrise, 0.5 noon, 0.75 sunset
float Get();
void Set(ECS& ecs, float time);

// Radians of the cycle per second: a day every 2 pi / speed seconds
float Speed();
void SetSpeed(float speed);
bool Paused();
void SetPaused(bool paused);

// Advances the cycle and turns the sun light
void Update(ECS& ecs, float dt);

// Towards the sun at a time
glm::vec3 SunDirection(float time);

// "hh:mm"
std::string Text(float time);

}  // namespace TimeOfDay

#endif  // TIME_OF_DAY_H
