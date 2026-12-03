#ifndef FADE_SYSTEM_H
#define FADE_SYSTEM_H

#include <vector>

#include "engine/ecs/world.h"

// Steps FadeComponents and answers how visible an entity is
namespace FadeSystem {

// Moves each FadeComponent's visibility toward its target by `delta` seconds,
// and destroys the faded-out ones that ask for it
void Update(ECS& ecs, float delta);

// The entity's visibility: its FadeComponent's times its parents' (1 without
// any); 0 when it or a parent is hidden (HiddenTag)
float Visibility(ECS& ecs, Entity entity);

// Every entity's visibility at once, for callers asking about many entities
// in a frame: one pass down from the hidden and fading ones instead of a
// walk up from each. Read it with Visibility(all, entity)
struct Visibilities {
  std::vector<float> by_index;  // < 0: under nothing hidden or fading
};
Visibilities AllVisibilities(ECS& ecs);
float Visibility(const Visibilities& all, Entity entity);

}  // namespace FadeSystem

#endif  // FADE_SYSTEM_H
