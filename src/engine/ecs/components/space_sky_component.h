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

#endif  // SPACE_SKY_COMPONENT_H
