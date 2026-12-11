#include "volumetric_cloud_pass.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <bx/math.h>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/logger.h"
#include "engine/core/view_ids.h"
#include "engine/context/engine_context.h"
#include "engine/ecs/components/cloud_weather_component.h"
#include "engine/fade/fade_system.h"
#include "engine/renderer/clouds/cloud_noise.h"
#include "engine/renderer/primitives/global_quad.h"
#include "engine/renderer/texture/texture_registry.h"
#include "engine/time/time.h"
#include "engine/weather/weather.h"

namespace VolumetricClouds {

CloudLayerView Gather(ECS& ecs, const glm::vec3& viewpoint) {
  CloudLayerView view;
  float nearest = std::numeric_limits<float>::infinity();
  for (auto [entity, clouds, transform] :
       ecs.View<VolumetricCloudComponent, TransformComponent>().each()) {
    if (!clouds.enabled_ || FadeSystem::Visibility(ecs, entity) <= 0.0f)
      continue;

    glm::vec3 centre;
    float ground;
    const auto* atmosphere =
        ecs.Reg().try_get<SkyAtmosphereComponent>(entity);
    if (atmosphere) {
      centre = Atmosphere::Centre(*atmosphere, transform.model_);
      ground = atmosphere->ground_radius_;
    } else {
      // The ground at the entity, below it along its up axis
      const glm::vec3 up = glm::length(glm::vec3(transform.model_[1])) > 0.0f
                               ? glm::normalize(glm::vec3(transform.model_[1]))
                               : glm::vec3(0.0f, 1.0f, 0.0f);
      centre = glm::vec3(transform.model_[3]) - up * clouds.planet_radius_;
      ground = clouds.planet_radius_;
    }

    const float away = glm::length(viewpoint - centre) - ground -
                       clouds.layer_bottom_altitude_ - clouds.layer_height_;
    if (away < nearest) {
      nearest = away;
      view.enabled = true;
      view.settings = clouds;
      // A weather event under way on the Weather it follows moves it
      // toward its grade for that kind
      if (auto* weather = ecs.Reg().try_get<CloudWeatherComponent>(entity);
          weather && weather->enabled_) {
        float t = 0.0f;
        if (const auto* kind =
                Weather::Active(ecs, weather->weather_, weather->grades_, t))
          Mix(view.settings, kind->grade_, t);
      }
      view.centre = centre;
      view.ground_radius = ground;
      view.atmosphere.reset();
      if (atmosphere)
        view.atmosphere = *atmosphere;
      view.weather.reset();
      if (const auto* weather = ecs.Reg().try_get<WeatherMapComponent>(entity))
        view.weather = *weather;
    }
  }
  return view;
}

glm::vec3 WindOffset(const glm::vec3& wind, float scale, double time) {
  const glm::dvec3 moved = glm::dvec3(wind) * time / double(scale);
  return glm::vec3(moved - glm::floor(moved));
}

static bgfx::TextureHandle shape_volume = BGFX_INVALID_HANDLE;

bgfx::TextureHandle ShapeVolume() {
  if (!bgfx::isValid(shape_volume)) {
    const std::vector<uint8_t> texels =
        CloudNoise::WithMips(CloudNoise::Shape(kShapeSize), kShapeSize);
    shape_volume = bgfx::createTexture3D(
        kShapeSize, kShapeSize, kShapeSize, true, bgfx::TextureFormat::RGBA8,
        0, bgfx::copy(texels.data(), uint32_t(texels.size())));
  }
  return shape_volume;
}

void ReleaseShapeVolume() {
  if (bgfx::isValid(shape_volume))
    bgfx::destroy(shape_volume);
  shape_volume = BGFX_INVALID_HANDLE;
}

}  // namespace VolumetricClouds

void VolumetricCloudPass::Create() {
  auto& shaders = EngineContext::Shader();
  march_program_ = shaders.LoadProgram(
      "volumetric_cloud", "vs_volumetric_cloud.bin", "fs_volumetric_cloud.bin");
  composite_program_ =
      shaders.LoadProgram("volumetric_cloud_composite",
                          "vs_volumetric_cloud.bin",
                          "fs_volumetric_cloud_composite.bin");
  temporal_program_ =
      shaders.LoadProgram("volumetric_cloud_temporal",
                          "vs_volumetric_cloud.bin",
                          "fs_volumetric_cloud_temporal.bin");
  if (!bgfx::isValid(march_program_) || !bgfx::isValid(composite_program_) ||
      !bgfx::isValid(temporal_program_)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "VolumetricCloudPass: Failed to load shaders");
  }

  // Tiled noise volumes, made once
  VolumetricClouds::ShapeVolume();
  const std::vector<uint8_t> detail = CloudNoise::Detail(kDetailSize);
  detail_ = bgfx::createTexture3D(
      kDetailSize, kDetailSize, kDetailSize, false,
      bgfx::TextureFormat::RGBA8, 0,
      bgfx::copy(detail.data(), uint32_t(detail.size())));
  const uint8_t no_weather[4] = {0, 0, 0, 255};
  no_weather_ = bgfx::createTexture2D(1, 1, false, 1,
                                      bgfx::TextureFormat::RGBA8, 0,
                                      bgfx::copy(no_weather, 4));

  const auto vec4 = [](const char* name, uint16_t count = 1) {
    return bgfx::createUniform(name, bgfx::UniformType::Vec4, count);
  };
  const auto sampler = [](const char* name) {
    return bgfx::createUniform(name, bgfx::UniformType::Sampler);
  };
  layer_ = vec4("u_cloudLayer");
  shape_params_ = vec4("u_cloudShape");
  wind_ = vec4("u_cloudWind");
  albedo_ = vec4("u_cloudAlbedo");
  ambient_ = vec4("u_cloudAmbient");
  phase_ = vec4("u_cloudPhase");
  camera_ = vec4("u_cloudCamera");
  basis_ = vec4("u_cloudBasis", 4);
  screen_ = vec4("u_cloudScreen");
  profile_ = vec4("u_cloudProfile");
  weather_ = vec4("u_cloudWeather");
  weather_reads_ = vec4("u_cloudWeatherReads");
  weather_shape_ = vec4("u_cloudWeatherShape");
  weather_sampler_ = sampler("s_cloudWeather");
  depth_sampler_ = sampler("s_cloudDepth");
  shape_sampler_ = sampler("s_cloudShape");
  detail_sampler_ = sampler("s_cloudDetail");
  ambient_sampler_ = sampler("s_cloudAmbient");
  cloud_sampler_ = sampler("s_cloud");
  distance_sampler_ = sampler("s_cloudDistance");
  history_sampler_ = sampler("s_cloudHistory");
  temporal_ = vec4("u_cloudTemporal");
  reproject_ = bgfx::createUniform("u_cloudReproject", bgfx::UniformType::Mat4);
  atmosphere_.Create();
}

void VolumetricCloudPass::Destroy() {
  const auto destroy = [](auto& handle) {
    if (bgfx::isValid(handle))
      bgfx::destroy(handle);
    handle = BGFX_INVALID_HANDLE;
  };
  destroy(march_program_);
  destroy(composite_program_);
  destroy(temporal_program_);
  VolumetricClouds::ReleaseShapeVolume();
  destroy(detail_);
  destroy(no_weather_);
  destroy(sky_ambient_);
  destroy(target_);
  destroy(history_[0]);
  destroy(history_[1]);
  for (bgfx::UniformHandle* handle :
       {&layer_, &shape_params_, &wind_, &albedo_, &ambient_, &phase_,
        &camera_, &basis_,
        &screen_, &profile_, &weather_, &weather_reads_, &weather_shape_,
        &weather_sampler_, &depth_sampler_, &shape_sampler_, &detail_sampler_,
        &ambient_sampler_, &cloud_sampler_, &distance_sampler_,
        &history_sampler_, &temporal_, &reproject_})
    destroy(*handle);
  atmosphere_.Destroy();
  target_width_ = target_height_ = 0;
}

void VolumetricCloudPass::CreateTarget(uint16_t width, uint16_t height) {
  for (bgfx::FrameBufferHandle* handle : {&target_, &history_[0], &history_[1]})
    if (bgfx::isValid(*handle))
      bgfx::destroy(*handle);
  constexpr uint64_t flags =
      BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
  bgfx::TextureHandle march[2] = {
      bgfx::createTexture2D(width, height, false, 1,
                            bgfx::TextureFormat::RGBA16F, flags),
      bgfx::createTexture2D(width, height, false, 1, bgfx::TextureFormat::R32F,
                            flags)};
  target_ = bgfx::createFrameBuffer(2, march, true);
  for (bgfx::FrameBufferHandle& history : history_)
    history = bgfx::createFrameBuffer(width, height,
                                      bgfx::TextureFormat::RGBA16F, flags);
  history_valid_ = false;
  target_width_ = width;
  target_height_ = height;
}

void VolumetricCloudPass::Render(const CloudLayerView& layer,
                                 const AtmosphereView& sky, float exposure,
                                 const glm::mat4& view,
                                 const glm::mat4& projection,
                                 bgfx::TextureHandle depth, uint16_t width,
                                 uint16_t height, uint16_t target_width,
                                 uint16_t target_height,
                                 bgfx::FrameBufferHandle scene) {
  if (!layer.enabled || !bgfx::isValid(march_program_) ||
      !bgfx::isValid(composite_program_) ||
      !bgfx::isValid(temporal_program_) || !bgfx::isValid(depth) ||
      !bgfx::isValid(scene) || width == 0 || height == 0)
    return;

  // Half the pre-pass size
  const uint16_t half_width = uint16_t((target_width + 1) / 2);
  const uint16_t half_height = uint16_t((target_height + 1) / 2);
  if (half_width != target_width_ || half_height != target_height_)
    CreateTarget(half_width, half_height);
  if (!bgfx::isValid(target_))
    return;

  const VolumetricCloudComponent& clouds = layer.settings;
  const glm::mat4 camera = glm::inverse(view);
  const glm::vec3 viewpoint(camera[3]);

  // Faded out with the viewer's height over the ground (gone: not marched,
  // and the history starts again)
  float fade = 1.0f;
  if (clouds.fade_length_ > 0.0f) {
    const float t = std::clamp(
        (glm::length(viewpoint - layer.centre) - layer.ground_radius -
         clouds.fade_altitude_) / clouds.fade_length_,
        0.0f, 1.0f);
    fade = 1.0f - ((t * 6.0f - 15.0f) * t + 10.0f) * t * t * t;
  }
  if (fade <= 0.0f) {
    history_valid_ = false;
    return;
  }

  // The wind moves the noise, wrapped into a tile of each volume
  const double time = Time::Now();
  const glm::vec3 shape_offset =
      VolumetricClouds::WindOffset(clouds.wind_, clouds.shape_scale_, time);
  const glm::vec3 detail_offset =
      VolumetricClouds::WindOffset(clouds.wind_, clouds.detail_scale_, time);

  const float bottom = layer.ground_radius + clouds.layer_bottom_altitude_;
  const float samples =
      std::clamp(std::round(128.0f * clouds.view_sample_count_scale_), 8.0f,
                 128.0f);
  const float layer_params[4] = {bottom, bottom + clouds.layer_height_,
                                 layer.ground_radius,
                                 clouds.tracing_max_distance_};
  const float shape[4] = {clouds.coverage_, clouds.density_ * fade,
                          1.0f / clouds.shape_scale_,
                          1.0f / clouds.detail_scale_};
  const float wind[4] = {shape_offset.x, shape_offset.y, shape_offset.z,
                         clouds.detail_strength_};
  const float albedo[4] = {clouds.albedo_.r, clouds.albedo_.g,
                           clouds.albedo_.b, clouds.phase_blend_};
  // The fixed ambient as light: per unit of the sun's, tinted or its own
  const glm::vec3 ambient_light =
      clouds.ambient_colour_ * Atmosphere::kSunRadianceScale *
      (clouds.ambient_tinted_ ? sky.sun_radiance : sky.sun_own_radiance);
  const float ambient[4] = {ambient_light.r, ambient_light.g, ambient_light.b,
                            clouds.fixed_ambient_ ? 1.0f : 0.0f};
  const float phase[4] = {clouds.phase_g_, clouds.phase_g2_,
                          clouds.multi_scattering_contribution_,
                          clouds.multi_scattering_occlusion_};
  const glm::vec3 from_centre = viewpoint - layer.centre;
  const float camera_params[4] = {from_centre.x, from_centre.y, from_centre.z,
                                  exposure};
  // A pixel's ray: forward + ndc.x * right + ndc.y * up (view space is +z
  // forward); the last row has the detail offset and the samples
  const glm::vec3 right = glm::vec3(camera[0]) / projection[0][0];
  const glm::vec3 up = glm::vec3(camera[1]) / projection[1][1];
  const glm::vec3 forward = glm::normalize(glm::vec3(camera[2]));
  const float basis[16] = {right.x,         right.y,
                           right.z,         0.0f,
                           up.x,            up.y,
                           up.z,            0.0f,
                           forward.x,       forward.y,
                           forward.z,       clouds.multi_scattering_eccentricity_,
                           detail_offset.x, detail_offset.y,
                           detail_offset.z, samples};
  // Depth texels per cloud pixel, and cloud texels per scene pixel
  const float screen[4] = {2.0f / float(target_width),
                           2.0f / float(target_height),
                           0.5f / float(target_width_),
                           0.5f / float(target_height_)};
  const uint32_t point_clamp =
      BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;

  // Ray march into the half size target, its jitter moved on each frame
  // (by the golden ratio, so frames fill in between each other)
  const uint16_t rect_width = uint16_t((width + 1) / 2);
  const uint16_t rect_height = uint16_t((height + 1) / 2);
  bgfx::setViewRect(ViewID::CLOUDS, 0, 0, rect_width, rect_height);
  bgfx::setViewFrameBuffer(ViewID::CLOUDS, target_);
  AtmosphereView air = sky;
  if (layer.atmosphere) {
    air.settings = *layer.atmosphere;
    air.centre = layer.centre;
  }
  atmosphere_.Set(air, viewpoint);
  // Keyed on what the table reads: not the colours a planet sets each frame
  SkyAtmosphereComponent ambient_key = air.settings;
  ambient_key.sun_tint_ = glm::vec3(1.0f);
  ambient_key.grade_ = {};
  if (!bgfx::isValid(sky_ambient_) || ambient_key != sky_ambient_air_) {
    const std::vector<glm::vec3> table =
        Atmosphere::IrradianceTable(air.settings);
    std::vector<uint16_t> texels(table.size() * 4);
    for (size_t i = 0; i < table.size(); ++i)
      for (int c = 0; c < 4; ++c)
        texels[i * 4 + c] = bx::halfFromFloat(c < 3 ? table[i][c] : 1.0f);
    if (!bgfx::isValid(sky_ambient_))
      sky_ambient_ = bgfx::createTexture2D(
          Atmosphere::kIrradianceWidth, Atmosphere::kIrradianceHeight, false,
          1, bgfx::TextureFormat::RGBA16F,
          BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    bgfx::updateTexture2D(
        sky_ambient_, 0, 0, 0, 0, Atmosphere::kIrradianceWidth,
        Atmosphere::kIrradianceHeight,
        bgfx::copy(texels.data(), uint32_t(texels.size() * sizeof(uint16_t))));
    sky_ambient_air_ = ambient_key;
  }
  bgfx::setUniform(layer_, layer_params);
  bgfx::setUniform(shape_params_, shape);
  bgfx::setUniform(wind_, wind);
  bgfx::setUniform(albedo_, albedo);
  bgfx::setUniform(ambient_, ambient);
  bgfx::setUniform(phase_, phase);
  bgfx::setUniform(camera_, camera_params);
  bgfx::setUniform(basis_, basis, 4);
  bgfx::setUniform(screen_, screen);
  bgfx::setUniform(profile_, &clouds.height_profile_.x);
  // The weather map: its weight, scale, and texels per metre of distance
  // per march pixel (for its mips: the map wraps once round the layer's
  // middle, a march pixel spans 2 / (P00 x its width) of a radian)
  bgfx::TextureHandle weather_map = no_weather_;
  float weather[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  if (layer.weather) {
    const WeatherMapComponent& map = *layer.weather;
    const bgfx::TextureHandle handle = TextureRegistry::Instance().Get(map.map_);
    if (bgfx::isValid(handle) && map.weight_ > 0.0f) {
      weather_map = handle;
      const float middle =
          bottom + 0.5f * clouds.layer_height_;
      const float pixel = 2.0f / (projection[0][0] * float(rect_width));
      weather[0] = std::min(map.weight_, 1.0f);
      weather[1] = map.map_scale_;
      weather[2] = float(TextureRegistry::Instance().Width(map.map_)) *
                   map.map_scale_ * pixel /
                   (6.2831853f * std::max(middle, 1.0f));
    }
    bgfx::setUniform(weather_reads_, &map.reads_.x);
    bgfx::setUniform(weather_shape_, &map.shape_.x);
  }
  bgfx::setUniform(weather_, weather);
  frame_ = (frame_ + 1) % 1024;
  const float march_temporal[4] = {
      std::fmod(float(frame_) * 0.618034f, 1.0f), 0.0f, 0.0f, 0.0f};
  bgfx::setUniform(temporal_, march_temporal);
  bgfx::setTexture(0, depth_sampler_, depth, point_clamp);
  bgfx::setTexture(1, shape_sampler_, VolumetricClouds::ShapeVolume());
  bgfx::setTexture(2, detail_sampler_, detail_);
  bgfx::setTexture(3, ambient_sampler_, sky_ambient_);
  bgfx::setTexture(4, weather_sampler_, weather_map);
  GlobalQuad::Submit(ViewID::CLOUDS, march_program_);

  // Blended with the last frames' result where this frame's cloud was then
  // (its texture coordinates per NDC unit: half the view's share of the
  // target, y flipped where the origin is the top)
  const int read = history_index_;
  const int write = 1 - history_index_;
  const float flip = bgfx::getCaps()->originBottomLeft ? 1.0f : -1.0f;
  const float temporal[4] = {
      history_valid_ ? 0.9f : 0.0f, 0.0f,
      0.5f * float(rect_width) / float(target_width_),
      0.5f * flip * float(rect_height) / float(target_height_)};
  const float texel[4] = {1.0f / float(target_width_),
                          1.0f / float(target_height_), 0.0f, 0.0f};
  // From this frame's camera-relative position to last frame's clip space
  const glm::mat4 reproject =
      last_view_projection_ * glm::translate(glm::mat4(1.0f), viewpoint);
  bgfx::setViewRect(ViewID::CLOUD_TEMPORAL, 0, 0, rect_width, rect_height);
  bgfx::setViewFrameBuffer(ViewID::CLOUD_TEMPORAL, history_[write]);
  bgfx::setUniform(temporal_, temporal);
  bgfx::setUniform(screen_, texel);
  bgfx::setUniform(basis_, basis, 4);
  bgfx::setUniform(reproject_, &reproject[0][0]);
  bgfx::setTexture(0, cloud_sampler_, bgfx::getTexture(target_, 0),
                   point_clamp);
  bgfx::setTexture(1, distance_sampler_, bgfx::getTexture(target_, 1),
                   point_clamp);
  bgfx::setTexture(2, history_sampler_, bgfx::getTexture(history_[read]),
                   BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
  GlobalQuad::Submit(ViewID::CLOUD_TEMPORAL, temporal_program_);
  history_index_ = write;
  history_valid_ = true;
  last_view_projection_ = projection * view;

  // Over the scene: its colour times the cloud's transmittance, plus the
  // cloud's light
  bgfx::setViewRect(ViewID::CLOUD_COMPOSITE, 0, 0, width, height);
  bgfx::setViewFrameBuffer(ViewID::CLOUD_COMPOSITE, scene);
  bgfx::setUniform(screen_, screen);
  bgfx::setTexture(0, cloud_sampler_, bgfx::getTexture(history_[write]),
                   point_clamp);
  // Which surface each cloud texel was marched against
  bgfx::setTexture(1, depth_sampler_, depth, point_clamp);
  GlobalQuad::Submit(ViewID::CLOUD_COMPOSITE, composite_program_,
                     BGFX_STATE_WRITE_RGB |
                         BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                               BGFX_STATE_BLEND_SRC_ALPHA));
}
