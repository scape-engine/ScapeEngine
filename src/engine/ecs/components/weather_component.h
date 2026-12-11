#ifndef WEATHER_COMPONENT_H
#define WEATHER_COMPONENT_H

#include <string>
#include <vector>

#include "engine/ecs/components/sky_grade.h"

// A kind of weather event: what it changes while under way
struct WeatherEventKind {
  std::string name_;
  // The sky's graded colours (SkyAtmosphereComponent::grade_) move toward
  // these by the event's intensity
  bool grades_sky_ = true;
  SkyGrade sky_grade_;

  bool operator==(const WeatherEventKind&) const = default;
};

// Weather events on the sky on the same entity: the kinds there are, the
// one under way and how strong it is. Set by hand, a script or a
// generator's schedule
// TODO: events changing fog, clouds and lighting too
struct WeatherComponent {
  bool enabled_ = true;
  std::vector<WeatherEventKind> kinds_;
  int active_ = -1;  // the kind under way; -1: none
  float intensity_ = 0.0f;  // 0 clear, 1 the kind's alone

  bool operator==(const WeatherComponent&) const = default;
};

#endif  // WEATHER_COMPONENT_H
