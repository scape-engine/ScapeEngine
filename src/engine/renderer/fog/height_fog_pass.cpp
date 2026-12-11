#include "height_fog_pass.h"

#include <algorithm>
#include <limits>

#include "engine/core/logger.h"
#include "engine/core/view_ids.h"
#include "engine/context/engine_context.h"
#include "engine/ecs/components/fog_weather_component.h"
#include "engine/fade/fade_system.h"
#include "engine/renderer/lighting/sky_light.h"
#include "engine/renderer/primitives/global_quad.h"
#include "engine/renderer/skybox/atmosphere.h"
#include "engine/weather/weather.h"

namespace HeightFog {

HeightFogView Gather(ECS& ecs, const glm::vec3& viewpoint) {
  HeightFogView view;
  struct Candidate {
    float away;
    const HeightFogComponent* fog;
    Entity entity;
    glm::vec3 centre;
    float ground;
  };
  std::vector<Candidate> candidates;
  for (auto [entity, fog, transform] :
       ecs.View<HeightFogComponent, TransformComponent>().each()) {
    if (!fog.enabled_ || FadeSystem::Visibility(ecs, entity) <= 0.0f)
      continue;

    glm::vec3 centre;
    float ground;
    if (fog.space_) {
      // No planet: ground radius 0 at the entity (fs_height_fog: space)
      centre = glm::vec3(transform.model_[3]);
      ground = 0.0f;
    } else if (const auto* atmosphere =
            ecs.Reg().try_get<SkyAtmosphereComponent>(entity)) {
      centre = Atmosphere::Centre(*atmosphere, transform.model_);
      ground = atmosphere->ground_radius_;
    } else {
      // The ground at the entity, below it along its up axis
      const glm::vec3 up = glm::length(glm::vec3(transform.model_[1])) > 0.0f
                               ? glm::normalize(glm::vec3(transform.model_[1]))
                               : glm::vec3(0.0f, 1.0f, 0.0f);
      centre = glm::vec3(transform.model_[3]) - up * fog.planet_radius_;
      ground = fog.planet_radius_;
    }

    // In space: nearer than any planet's sphere the viewer is outside of
    // when over_planets_, else only without a planet's fog (the reference
    // game's: the nearest planet's fog is seen from anywhere, its layers
    // following its haze over its ground)
    const float away =
        fog.space_ ? (fog.over_planets_ ? 1.0f : std::numeric_limits<float>::max())
                   : std::max(glm::length(viewpoint - centre) -
                                  ground * fog.shell_scale_,
                              0.0f);
    candidates.push_back({away, &fog, entity, centre, ground});
  }
  // Stable: of equally near fogs, the first in the view
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const Candidate& a, const Candidate& b) {
                     return a.away < b.away;
                   });
  for (const Candidate& c : candidates) {
    if (!view.enabled) {
      view.enabled = true;
      view.settings = *c.fog;
      // A weather event under way on the Weather it follows moves it
      // toward its grade for that kind
      if (auto* weather = ecs.Reg().try_get<FogWeatherComponent>(c.entity);
          weather && weather->enabled_) {
        float t = 0.0f;
        if (const auto* kind =
                Weather::Active(ecs, weather->weather_, weather->grades_, t))
          Mix(view.settings, kind->grade_, t);
      }
      view.centre = c.centre;
      view.ground_radius = c.ground;
      continue;
    }
    if (c.fog->space_ || int(view.others.size()) == HeightFogView::kMaxOthers)
      continue;
    HeightFogPlanet& other = view.others.emplace_back();
    other.centre = c.centre;
    other.ground_radius = c.ground;
    other.sphere_radius = c.ground * c.fog->shell_scale_;
    for (const FogLayer& layer : c.fog->layers_)
      if (layer.enabled_ && layer.blend_ == FogBlend::Replace) {
        other.haze = layer.gradient_.base_;
        other.hazes = true;
        break;
      }
  }
  return view;
}

}  // namespace HeightFog

namespace {
// Vectors per fog layer in u_fogLayers (fs_height_fog's layout)
constexpr int kLayerVectors = 11;
}  // namespace

void HeightFogPass::Create() {
  program_ = EngineContext::Shader().LoadProgram(
      "height_fog", "vs_volumetric_cloud.bin", "fs_height_fog.bin");
  if (!bgfx::isValid(program_))
    Logger::getInstance().Log(LogLevel::Error,
                              "HeightFogPass: Failed to load shaders");
  const auto vec4 = [](const char* name, uint16_t count = 1) {
    return bgfx::createUniform(name, bgfx::UniformType::Vec4, count);
  };
  camera_ = vec4("u_fogCamera");
  basis_ = vec4("u_fogBasis", 3);
  screen_ = vec4("u_fogScreen");
  colour_ = vec4("u_fogColour");
  far_ = vec4("u_fogFar");
  params_ = vec4("u_fogParams");
  height_colour_ = vec4("u_fogHeightColour");
  height_ = vec4("u_fogHeight");
  cap_ = vec4("u_fogCap");
  sun_ = vec4("u_fogSun");
  layers_ = vec4("u_fogLayers", kLayerVectors * HeightFogComponent::kMaxLayers);
  layer_count_ = vec4("u_fogLayerCount");
  planets_ = vec4("u_fogPlanets", 2 * HeightFogView::kMaxOthers);
  depth_sampler_ =
      bgfx::createUniform("s_fogDepth", bgfx::UniformType::Sampler);
}

void HeightFogPass::Destroy() {
  for (bgfx::UniformHandle* handle :
       {&camera_, &basis_, &screen_, &colour_, &far_, &params_,
        &height_colour_, &height_, &cap_, &sun_, &layers_, &layer_count_,
        &planets_, &depth_sampler_})
    if (bgfx::isValid(*handle)) {
      bgfx::destroy(*handle);
      *handle = BGFX_INVALID_HANDLE;
    }
  if (bgfx::isValid(program_))
    bgfx::destroy(program_);
  program_ = BGFX_INVALID_HANDLE;
}

void HeightFogPass::Render(const HeightFogView& fog, const AtmosphereView& sky,
                           const glm::mat4& view,
                           const glm::mat4& projection,
                           bgfx::TextureHandle depth, uint16_t width,
                           uint16_t height, uint16_t target_width,
                           uint16_t target_height,
                           bgfx::FrameBufferHandle scene) {
  if (!fog.enabled || !bgfx::isValid(program_) || !bgfx::isValid(depth) ||
      !bgfx::isValid(scene) || width == 0 || height == 0)
    return;

  const HeightFogComponent& f = fog.settings;
  const glm::mat4 camera = glm::inverse(view);
  const glm::vec3 from_centre = glm::vec3(camera[3]) - fog.centre;
  // A pixel's ray: forward + ndc.x * right + ndc.y * up
  const glm::vec3 right = glm::vec3(camera[0]) / projection[0][0];
  const glm::vec3 up = glm::vec3(camera[1]) / projection[1][1];
  const glm::vec3 forward = glm::normalize(glm::vec3(camera[2]));
  const float camera_params[4] = {from_centre.x, from_centre.y, from_centre.z,
                                  fog.ground_radius};
  const float basis[12] = {right.x,   right.y,   right.z,   0.0f,
                           up.x,      up.y,      up.z,      0.0f,
                           forward.x, forward.y, forward.z, 0.0f};
  const float screen[4] = {1.0f / float(target_width),
                           1.0f / float(target_height),
                           f.fog_sky_ ? 1.0f : 0.0f, 0.0f};
  const float colour[4] = {f.colour_.r, f.colour_.g, f.colour_.b, f.density_};
  const float far[4] = {f.far_colour_.r, f.far_colour_.g, f.far_colour_.b,
                        f.far_density_};
  const float params[4] = {f.max_opacity_, f.far_max_,
                           fog.ground_radius * f.shell_scale_, f.sea_level_};
  const float height_colour[4] = {f.height_colour_.r, f.height_colour_.g,
                                  f.height_colour_.b, f.height_density_};
  const float height_params[4] = {f.height_offset_, f.height_band_,
                                  f.height_max_, f.height_fade_out_};
  const float cap[4] = {f.height_cap_start_, f.height_cap_length_,
                        f.height_cap_power_, f.ground_reach_};
  const glm::vec3 to_sun = glm::length(sky.sun_direction) > 0.0f
                               ? glm::normalize(sky.sun_direction)
                               : glm::vec3(0.0f, 1.0f, 0.0f);
  const float sun[4] = {to_sun.x, to_sun.y, to_sun.z, f.sky_mip_};
  // The enabled layers, in order, and the first replacing one
  float layers[kLayerVectors * HeightFogComponent::kMaxLayers * 4] = {};
  int count = 0;
  int replacing = -1;
  for (const FogLayer& layer : f.layers_) {
    if (!layer.enabled_ || count == HeightFogComponent::kMaxLayers)
      continue;
    const bool replaces = layer.blend_ == FogBlend::Replace;
    if (replaces && replacing < 0)
      replacing = count;
    float* at = layers + count++ * kLayerVectors * 4;
    const auto put = [&at](const glm::vec3& rgb, float w) {
      *at++ = rgb.r;
      *at++ = rgb.g;
      *at++ = rgb.b;
      *at++ = w;
    };
    // Over layers (the space fog) dim with the space sky near a sun
    const float keep = replaces ? 1.0f : 1.0f - sky.darkness;
    put(glm::vec3(layer.density_, layer.max_opacity_,
                  layer.ground_max_opacity_),
        layer.min_height_);
    put(layer.gradient_.base_ * keep, layer.gradient_.power_);
    put(layer.gradient_.toward_ * keep,
        (layer.follow_replace_ ? 1.0f : 0.0f) + (replaces ? 2.0f : 0.0f) +
            (layer.per_radius_ ? 4.0f : 0.0f) +
            (layer.sunlight_.enabled_ ? 8.0f : 0.0f));
    put(layer.gradient_.away_ * keep, layer.colour_start_);
    put(layer.low_gradient_.base_ * keep, layer.low_gradient_.power_);
    put(layer.low_gradient_.toward_ * keep, layer.colour_length_);
    put(layer.low_gradient_.away_ * keep, layer.near_distance_);
    put(layer.near_colour_ * keep, layer.nearest_distance_);
    put(layer.nearest_colour_ * keep, layer.far_density_);
    *at++ = layer.fade_start_;
    *at++ = layer.fade_length_;
    *at++ = layer.far_start_;
    *at++ = layer.far_length_;
    *at++ = layer.sunlight_.thickness_;
    *at++ = layer.sunlight_.extinction_;
    *at++ = layer.sunlight_.multiplier_;
    *at++ = layer.sunlight_.strength_;
  }
  // The other planets, from the fog's centre: (centre, ground radius),
  // (haze colour, sphere radius; 0: no haze)
  float planets[2 * HeightFogView::kMaxOthers * 4] = {};
  for (size_t i = 0; i < fog.others.size(); i++) {
    const HeightFogPlanet& other = fog.others[i];
    const glm::vec3 at = other.centre - fog.centre;
    float* p = planets + 8 * i;
    p[0] = at.x;
    p[1] = at.y;
    p[2] = at.z;
    p[3] = other.ground_radius;
    p[4] = other.haze.r;
    p[5] = other.haze.g;
    p[6] = other.haze.b;
    p[7] = other.hazes ? other.sphere_radius : 0.0f;
  }
  const float layer_count[4] = {float(count), float(replacing),
                                float(fog.others.size()), 0.0f};

  bgfx::setViewRect(ViewID::FOG, 0, 0, width, height);
  bgfx::setViewFrameBuffer(ViewID::FOG, scene);
  bgfx::setUniform(camera_, camera_params);
  bgfx::setUniform(basis_, basis, 3);
  bgfx::setUniform(screen_, screen);
  bgfx::setUniform(colour_, colour);
  bgfx::setUniform(far_, far);
  bgfx::setUniform(params_, params);
  bgfx::setUniform(height_colour_, height_colour);
  bgfx::setUniform(height_, height_params);
  bgfx::setUniform(cap_, cap);
  bgfx::setUniform(sun_, sun);
  bgfx::setUniform(layers_, layers, kLayerVectors * HeightFogComponent::kMaxLayers);
  bgfx::setUniform(layer_count_, layer_count);
  bgfx::setUniform(planets_, planets, 2 * HeightFogView::kMaxOthers);
  bgfx::setTexture(0, depth_sampler_, depth,
                   BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP |
                       BGFX_SAMPLER_V_CLAMP);
  // The sky behind the fog over the scene (fs_height_fog reads the sky
  // light's capture and u_skyLight, set by SkyLight for the frame)
  SkyLight::BindTextures();
  // Premultiplied: over the sky the fog keeps part of what is drawn
  GlobalQuad::Submit(
      ViewID::FOG, program_,
      BGFX_STATE_WRITE_RGB |
          BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                BGFX_STATE_BLEND_INV_SRC_ALPHA));
}
