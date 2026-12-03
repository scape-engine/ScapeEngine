#ifndef MOTION_H
#define MOTION_H

#include "engine/ecs/world.h"

// Moves the entities with a SpinComponent, OrbitComponent, SpreadComponent
// or LookAtComponent by the world clock (motion_component.h)
namespace Motion {

// How far round a cycle is at `clock`, 0..1:
// fract((clock + offset) / period + phase / 360)
double Fraction(double clock, double period, double offset, float phase);

// The offset that puts a cycle at `fraction` (0..1) at `clock`
double OffsetFor(double clock, double period, float phase, double fraction);

// Spins and orbits at `clock`, spreads, then turns what looks at a point
// toward it.
// Paused cycles take `delta` (the clock's advance since the last update) into
// their offset
void Update(ECS& ecs, double clock, double delta);

}  // namespace Motion

#endif  // MOTION_H
