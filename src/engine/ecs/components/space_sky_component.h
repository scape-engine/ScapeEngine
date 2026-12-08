#ifndef SPACE_SKY_COMPONENT_H
#define SPACE_SKY_COMPONENT_H

#include "engine/ecs/components/height_fog_component.h"

// The sky behind the air (Skybox): a colour about the sky's sun (e.g. a star
// system's space sky colours) and the stars over it. A scene with one and no
// atmosphere has no air at all, not the default one
// TODO: the reference game's nebula (its space sky shader is unread)
struct SpaceSkyComponent {
  bool enabled_ = true;
  DirectionalGradient gradient_;
  float intensity_ = 1.0f;  // times the gradient
  float stars_ = 1.0f;      // the stars' brightness; 0: none

  bool operator==(const SpaceSkyComponent&) const = default;
};

// Darkens the space sky near this entity, a sun: black with the viewer
// within distance_ of it, clearing as the viewer gets farther, clear from its
// distance to its system's centre (its parent, else the origin) less
// extent_scale_ times extent_ (the system's farthest body's distance). The
// darkest sun's darkening dims the space sky (SpaceSkyComponent) and its
// fog's over layers. The defaults are the reference game's star (its
// SpawnDistance; extent_ is per system, 0 here)
struct SunDarkeningComponent {
  bool enabled_ = true;
  float distance_ = 1310000.0f;
  float extent_ = 0.0f;
  float extent_scale_ = 1.5f;

  bool operator==(const SunDarkeningComponent&) const = default;
};

#endif  // SPACE_SKY_COMPONENT_H
