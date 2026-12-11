#ifndef CLOUD_WEATHER_COMPONENT_H
#define CLOUD_WEATHER_COMPONENT_H

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "engine/ecs/components/volumetric_cloud_component.h"
#include "engine/ecs/entity_link.h"

// The cloud settings a weather kind moves toward (VolumetricCloudComponent's).
// Not the wind: the clouds' offset is wind x time, so changing it jumps them
struct CloudGrade {
  float coverage_ = 0.5f;
  float density_ = 0.04f;
  float detail_strength_ = 0.35f;
  glm::vec3 albedo_ = glm::vec3(1.0f);

  bool operator==(const CloudGrade&) const = default;
};

// The grade a cloud layer has now
inline CloudGrade GradeOf(const VolumetricCloudComponent& clouds) {
  return {clouds.coverage_, clouds.density_, clouds.detail_strength_,
          clouds.albedo_};
}

// `clouds`' graded settings moved toward `to` by `t` (0 to 1)
inline void Mix(VolumetricCloudComponent& clouds, const CloudGrade& to,
                float t) {
  clouds.coverage_ = glm::mix(clouds.coverage_, to.coverage_, t);
  clouds.density_ = glm::mix(clouds.density_, to.density_, t);
  clouds.detail_strength_ =
      glm::mix(clouds.detail_strength_, to.detail_strength_, t);
  clouds.albedo_ = glm::mix(clouds.albedo_, to.albedo_, t);
}

// How the Volumetric Cloud on the same entity reacts to the weather of a
// linked entity (its WeatherComponent): while an event is under way the
// layer moves toward the kind's grade by the event's intensity
struct CloudWeatherComponent {
  bool enabled_ = true;
  EntityLink weather_;  // the Weather it follows; none: no weather
  // Per weather kind (its id); kinds without one leave the layer as it is
  struct KindGrade {
    uint32_t kind_ = 0;
    CloudGrade grade_;

    bool operator==(const KindGrade&) const = default;
  };
  std::vector<KindGrade> grades_;

  bool operator==(const CloudWeatherComponent&) const = default;
};

#endif  // CLOUD_WEATHER_COMPONENT_H
