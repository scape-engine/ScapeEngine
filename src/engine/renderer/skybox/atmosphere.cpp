#include "atmosphere.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "engine/ecs/components/light_component.h"
#include "engine/ecs/components/motion_component.h"
#include "engine/ecs/components/sky_weather_component.h"
#include "engine/ecs/components/weather_component.h"
#include "engine/fade/fade_system.h"

namespace Atmosphere {
namespace {

// Where a ray from `origin` along unit `direction` meets a sphere at the
// origin: near and far distances; (-1, -1) when it misses
glm::vec2 _Sphere(const glm::vec3& origin, const glm::vec3& direction,
                  float radius) {
  const float b = glm::dot(origin, direction);
  const float c = glm::dot(origin, origin) - radius * radius;
  const float d = b * b - c;
  if (d < 0.0f)
    return glm::vec2(-1.0f);
  const float root = std::sqrt(d);
  return glm::vec2(-b - root, -b + root);
}

// Transmittance's optical depth in `steps` midpoint steps
glm::vec3 _Transmittance(const SkyAtmosphereComponent& atmosphere,
                         const glm::vec3& position, const glm::vec3& dir,
                         int steps) {
  const float ground = atmosphere.ground_radius_;
  const float top = ground + atmosphere.atmosphere_height_;
  if (_Sphere(position, dir, ground).x > 0.0f)
    return glm::vec3(0.0f);
  const glm::vec2 shell = _Sphere(position, dir, top);
  const float start = std::max(shell.x, 0.0f);
  if (shell.y <= start)
    return glm::vec3(1.0f);

  const float step = (shell.y - start) / steps;
  float rayleigh = 0.0f, mie = 0.0f;
  for (int i = 0; i < steps; ++i) {
    const glm::vec3 p = position + dir * (start + step * (i + 0.5f));
    const float height = std::max(glm::length(p) - ground, 0.0f);
    rayleigh += std::exp(-height / atmosphere.rayleigh_scale_height_) * step;
    mie += std::exp(-height / atmosphere.mie_scale_height_) * step;
  }
  return glm::exp(-(RayleighScattering(atmosphere) * rayleigh +
                    MieExtinction(atmosphere) * mie));
}

}  // namespace

glm::vec3 Centre(const SkyAtmosphereComponent& atmosphere,
                 const glm::mat4& model) {
  const glm::vec3 position(model[3]);
  if (atmosphere.transform_mode_ ==
      AtmosphereTransformMode::PlanetCenterAtComponentTransform)
    return position;
  // The ground at the entity, below it along its up axis
  const glm::vec3 up = glm::length(glm::vec3(model[1])) > 0.0f
                           ? glm::normalize(glm::vec3(model[1]))
                           : glm::vec3(0.0f, 1.0f, 0.0f);
  return position - up * atmosphere.ground_radius_;
}

glm::vec3 RayleighScattering(const SkyAtmosphereComponent& atmosphere) {
  return atmosphere.rayleigh_scattering_ *
         (atmosphere.rayleigh_scattering_scale_ / 1000.0f);
}

glm::vec3 MieScattering(const SkyAtmosphereComponent& atmosphere) {
  return atmosphere.mie_scattering_ *
         (atmosphere.mie_scattering_scale_ / 1000.0f);
}

glm::vec3 MieExtinction(const SkyAtmosphereComponent& atmosphere) {
  return MieScattering(atmosphere) +
         glm::vec3(atmosphere.mie_absorption_scale_ / 1000.0f);
}

glm::vec3 Transmittance(const SkyAtmosphereComponent& atmosphere,
                        const glm::vec3& position, const glm::vec3& direction) {
  return _Transmittance(atmosphere, position, glm::normalize(direction), 32);
}

glm::vec3 SkyIrradiance(const SkyAtmosphereComponent& atmosphere,
                        float height, float cos_sun) {
  // The sky's directions by equal steps of cos(zenith) and of azimuth; along
  // each, the sky shader's single scattering, coarser. The sky is the same
  // either side of the sun's plane: half the azimuths, counted twice
  // TODO: made on a worker when the air changes (~30 ms), not in the frame
  constexpr int kRings = 6, kAzimuths = 8, kSteps = 12, kSunSteps = 6;
  const float ground = atmosphere.ground_radius_;
  const float top = ground + atmosphere.atmosphere_height_;
  const glm::vec3 point(0.0f, ground + std::max(height, 0.0f), 0.0f);
  cos_sun = std::clamp(cos_sun, -1.0f, 1.0f);
  const glm::vec3 sun(std::sqrt(1.0f - cos_sun * cos_sun), cos_sun, 0.0f);
  const glm::vec3 beta_r = RayleighScattering(atmosphere);
  const glm::vec3 beta_m = MieScattering(atmosphere);
  const glm::vec3 extinction_m = MieExtinction(atmosphere);
  const float g = atmosphere.mie_anisotropy_;
  constexpr float pi = 3.14159265f;

  glm::vec3 irradiance(0.0f);
  for (int ring = 0; ring < kRings; ++ring) {
    const float cos_zenith = (ring + 0.5f) / kRings;
    const float sin_zenith = std::sqrt(1.0f - cos_zenith * cos_zenith);
    for (int a = 0; a < kAzimuths / 2; ++a) {
      const float azimuth = 2.0f * pi * (a + 0.5f) / kAzimuths;
      const glm::vec3 dir(sin_zenith * std::cos(azimuth), cos_zenith,
                          sin_zenith * std::sin(azimuth));
      const float length = _Sphere(point, dir, top).y;
      if (length <= 0.0f)
        continue;
      const float step = length / kSteps;
      glm::vec3 sum_r(0.0f), sum_m(0.0f);
      float depth_r = 0.0f, depth_m = 0.0f;
      for (int i = 0; i < kSteps; ++i) {
        const glm::vec3 p = point + dir * (step * (i + 0.5f));
        const float h = std::max(glm::length(p) - ground, 0.0f);
        const float d_r = std::exp(-h / atmosphere.rayleigh_scale_height_);
        const float d_m = std::exp(-h / atmosphere.mie_scale_height_);
        depth_r += d_r * step;
        depth_m += d_m * step;
        const glm::vec3 light =
            _Transmittance(atmosphere, p, sun, kSunSteps) *
            glm::exp(-(beta_r * depth_r + extinction_m * depth_m));
        sum_r += light * (d_r * step);
        sum_m += light * (d_m * step);
      }
      const float mu = glm::dot(dir, sun);
      const float phase_r = 3.0f / (16.0f * pi) * (1.0f + mu * mu);
      const float phase_m =
          3.0f / (8.0f * pi) * ((1.0f - g * g) * (1.0f + mu * mu)) /
          ((2.0f + g * g) * std::pow(1.0f + g * g - 2.0f * g * mu, 1.5f));
      const glm::vec3 radiance =
          sum_r * beta_r * phase_r + sum_m * beta_m * phase_m;
      // Each direction stands for an equal solid angle
      irradiance += radiance * (2.0f * cos_zenith);
    }
  }
  return irradiance * (2.0f * pi / (kRings * kAzimuths));
}

std::vector<glm::vec3> IrradianceTable(
    const SkyAtmosphereComponent& atmosphere) {
  std::vector<glm::vec3> table(kIrradianceWidth * kIrradianceHeight);
  for (int y = 0; y < kIrradianceHeight; ++y)
    for (int x = 0; x < kIrradianceWidth; ++x)
      table[y * kIrradianceWidth + x] = SkyIrradiance(
          atmosphere,
          atmosphere.atmosphere_height_ * (y + 0.5f) / kIrradianceHeight,
          2.0f * (x + 0.5f) / kIrradianceWidth - 1.0f);
  return table;
}

void SetSun(ECS& ecs, Entity light) {
  for (auto [entity, directional] :
       ecs.View<DirectionalLightComponent>().each())
    directional.atmosphere_sun_ = entity == light;
}

AtmosphereView Gather(ECS& ecs, const glm::vec3& viewpoint) {
  AtmosphereView view;

  // The atmosphere whose top is nearest (negative inside it)
  Entity planet = entt::null;
  float nearest = std::numeric_limits<float>::infinity();
  for (auto [entity, atmosphere, transform] :
       ecs.View<SkyAtmosphereComponent, TransformComponent>().each()) {
    if (!atmosphere.enabled_ || FadeSystem::Visibility(ecs, entity) <= 0.0f)
      continue;
    const glm::vec3 centre = Centre(atmosphere, transform.model_);
    const float away = glm::length(viewpoint - centre) -
                       atmosphere.ground_radius_ -
                       atmosphere.atmosphere_height_;
    if (away < nearest) {
      nearest = away;
      view.settings = atmosphere;
      view.centre = centre;
      planet = entity;
    }
  }
  // A weather event under way on the Weather the sky follows moves its
  // graded colours toward the sky's own for that kind
  if (planet != entt::null)
    if (auto* sky = ecs.Reg().try_get<SkyWeatherComponent>(planet);
        sky && sky->enabled_ && Resolve(ecs, sky->weather_) != entt::null)
      if (const auto* weather =
              ecs.Reg().try_get<WeatherComponent>(sky->weather_.entity_);
          weather && weather->enabled_ && weather->active_ != 0)
        for (const SkyWeatherComponent::KindGrade& kind : sky->grades_)
          if (kind.kind_ == weather->active_)
            view.settings.grade_ =
                Mix(view.settings.grade_, kind.grade_,
                    glm::clamp(weather->intensity_, 0.0f, 1.0f));
  for (auto [entity, space] : ecs.View<SpaceSkyComponent>().each()) {
    if (space.enabled_ && FadeSystem::Visibility(ecs, entity) > 0.0f) {
      view.space = space;
      break;
    }
  }
  // Near a sun the space sky darkens: 1 - clamp((distance to it - its
  // distance_) / max(its distance to the centre - extent_ x extent_scale_ -
  // distance_, 1), 0, 1), the darkest of them
  for (auto [entity, darkening, transform] :
       ecs.View<SunDarkeningComponent, TransformComponent>().each()) {
    if (!darkening.enabled_ || darkening.distance_ <= 0.0f)
      continue;
    const glm::vec3 at(transform.model_[3]);
    const glm::vec3 centre =
        transform.parent_ != entt::null
            ? glm::vec3(ecs.Get<TransformComponent>(transform.parent_).model_[3])
            : glm::vec3(0.0f);
    const float across =
        std::max(glm::length(at - centre) -
                     darkening.extent_ * darkening.extent_scale_ -
                     darkening.distance_,
                 1.0f);
    const float clear = glm::clamp(
        (glm::length(viewpoint - at) - darkening.distance_) / across, 0.0f,
        1.0f);
    view.darkness = std::max(view.darkness, 1.0f - clear);
  }
  if (view.space)
    view.space->intensity_ *= 1.0f - view.darkness;
  // In space with no atmosphere: no air, not the default one (its ground
  // would hide the sky and the sun), and the viewer its centre, so the suns
  // are seen, and light, from where the viewer is
  if (planet == entt::null && view.space) {
    view.centre = viewpoint;
    view.settings.ground_radius_ = 0.0f;
    view.settings.atmosphere_height_ = 0.0f;
    view.settings.rayleigh_scattering_scale_ = 0.0f;
    view.settings.mie_scattering_scale_ = 0.0f;
    view.settings.mie_absorption_scale_ = 0.0f;
  }

  // The planet's own day: a Spin turning its lighting, on its sky or an
  // entity it is under (the planet); its suns turn the other way
  glm::quat back = glm::identity<glm::quat>();
  for (Entity at = planet; at != entt::null;
       at = ecs.Get<TransformComponent>(at).parent_) {
    const auto* spin = ecs.Reg().try_get<SpinComponent>(at);
    if (spin && spin->enabled_ && spin->target_ == SpinTarget::Lighting) {
      back = glm::inverse(spin->turn_);
      view.day = at;
      break;
    }
  }

  // A star system's suns (lights with a sun index), each where its sky
  // shows it: toward it from the planet's centre (Position) or against its
  // light's direction. The main one (the planet's sun_index_) is the sky's
  // sun; the others light it too when it takes all suns by Position
  const SkyAtmosphereComponent& air = view.settings;
  const bool by_position = air.sun_lighting_ == SunLighting::Position;
  auto lights = ecs.View<DirectionalLightComponent, TransformComponent>();
  for (auto [entity, light, transform] : lights.each()) {
    if (light.sun_index_ < 0 || !light.enabled_ ||
        FadeSystem::Visibility(ecs, entity) <= 0.0f)
      continue;
    const bool main = light.sun_index_ == air.sun_index_;
    glm::vec3 toward = -glm::vec3(transform.model_[2]);
    glm::vec3 own = light.color_ * light.intensity_;
    const glm::vec3 out = glm::vec3(transform.model_[3]) - view.centre;
    const float distance = glm::length(out);
    if (by_position && distance > 0.0f) {
      toward = out;
      if (light.reference_distance_ > 0.0f)
        own *= std::pow(light.reference_distance_ / distance, 2.0f);
    }
    if (glm::length(toward) <= 0.0f)
      continue;
    const AtmosphereView::Sun sun = {entity, back * glm::normalize(toward),
                                     own * air.sun_tint_, own,
                                     main || (by_position && air.all_suns_)};
    view.suns.push_back(sun);
    if (main) {
      view.sun_light = sun.light;
      view.sun_direction = sun.direction;
      view.sun_radiance = sun.radiance;
      view.sun_own_radiance = sun.own_radiance;
    }
  }
  for (const AtmosphereView::Sun& sun : view.suns) {
    if (view.sun_light != entt::null || !sun.lights)
      continue;
    view.sun_light = sun.light;
    view.sun_direction = sun.direction;
    view.sun_radiance = sun.radiance;
    view.sun_own_radiance = sun.own_radiance;
  }
  if (view.sun_light != entt::null)
    return view;

  // Otherwise the light flagged Atmosphere Sun, else the first; light
  // travels along a directional light's forward axis (+Z)
  for (auto [entity, light, transform] : lights.each()) {
    if (!light.enabled_ || FadeSystem::Visibility(ecs, entity) <= 0.0f)
      continue;
    if (view.sun_light != entt::null && !light.atmosphere_sun_)
      continue;
    const glm::vec3 forward(transform.model_[2]);
    if (glm::length(forward) <= 0.0f)
      continue;
    view.sun_light = entity;
    view.sun_direction = back * -glm::normalize(forward);
    view.sun_radiance = view.sun_own_radiance = light.color_ * light.intensity_;
    if (light.atmosphere_sun_)
      break;
  }
  return view;
}

void Uniforms::Create() {
  const auto vec4 = [](const char* name) {
    return bgfx::createUniform(name, bgfx::UniformType::Vec4);
  };
  sun_direction_ = vec4("u_sunDirection");
  sun_luminance_ = vec4("u_sunLuminance");
  scatter_ = vec4("u_scatterParams");
  rayleigh_ = vec4("u_betaR");
  mie_ = vec4("u_betaM");
  position_ = vec4("u_atmosphere");
  shape_ = vec4("u_atmosphereShape");
}

void Uniforms::Destroy() {
  for (bgfx::UniformHandle* handle :
       {&sun_direction_, &sun_luminance_, &scatter_, &rayleigh_, &mie_,
        &position_, &shape_}) {
    if (bgfx::isValid(*handle))
      bgfx::destroy(*handle);
    *handle = BGFX_INVALID_HANDLE;
  }
}

void Uniforms::Set(const AtmosphereView& view,
                   const glm::vec3& viewpoint) const {
  const SkyAtmosphereComponent& atmosphere = view.settings;
  const glm::vec3 camera = viewpoint - view.centre;
  const glm::vec3 radiance = view.sun_radiance * kSunRadianceScale;
  const glm::vec3 rayleigh = RayleighScattering(atmosphere);
  const glm::vec3 mie = MieScattering(atmosphere);
  const float sun_direction[4] = {view.sun_direction.x, view.sun_direction.y,
                                  view.sun_direction.z, 0.0f};
  const float sun_luminance[4] = {radiance.r, radiance.g, radiance.b, 1.0f};
  const float scatter[4] = {atmosphere.mie_anisotropy_,
                            atmosphere.mie_absorption_scale_ / 1000.0f,
                            atmosphere.space_fade_start_,
                            atmosphere.space_fade_length_};
  const float beta_r[4] = {rayleigh.r, rayleigh.g, rayleigh.b, 0.0f};
  const float beta_m[4] = {mie.r, mie.g, mie.b, 0.0f};
  const float position[4] = {camera.x, camera.y, camera.z,
                             atmosphere.ground_radius_};
  const float shape[4] = {
      atmosphere.ground_radius_ + atmosphere.atmosphere_height_,
      atmosphere.rayleigh_scale_height_, atmosphere.mie_scale_height_, 0.0f};
  bgfx::setUniform(sun_direction_, sun_direction);
  bgfx::setUniform(sun_luminance_, sun_luminance);
  bgfx::setUniform(scatter_, scatter);
  bgfx::setUniform(rayleigh_, beta_r);
  bgfx::setUniform(mie_, beta_m);
  bgfx::setUniform(position_, position);
  bgfx::setUniform(shape_, shape);
}

}  // namespace Atmosphere
