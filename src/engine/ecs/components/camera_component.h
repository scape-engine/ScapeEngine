#ifndef CAMERA_COMPONENT_H
#define CAMERA_COMPONENT_H

#include <glm/glm.hpp>

struct CameraComponent {
  // Set if camera is enabled
  bool enabled_ = true;

  // Cameras y fov in degrees
  float fov_ = 70.0f;

  // Near clipping
  float near_plane_ = 0.3f;

  // Far clipping. Far by default, so planets and suns show from space: the
  // reversed float depth keeps its precision near the camera at any range
  float far_plane_ = 1.0e7f;
};

#endif  // CAMERA_COMPONENT_H
