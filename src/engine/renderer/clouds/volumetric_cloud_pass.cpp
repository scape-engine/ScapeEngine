#include "volumetric_cloud_pass.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <bx/math.h>

#include "engine/core/logger.h"
#include "engine/core/view_ids.h"
#include "engine/context/engine_context.h"
#include "engine/fade/fade_system.h"
#include "engine/renderer/clouds/cloud_noise.h"
#include "engine/renderer/primitives/global_quad.h"
#include "engine/time/time.h"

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
      view.centre = centre;
      view.ground_radius = ground;
      view.atmosphere.reset();
      if (atmosphere)
        view.atmosphere = *atmosphere;
    }
  }
  return view;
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
  if (!bgfx::isValid(march_program_) || !bgfx::isValid(composite_program_)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "VolumetricCloudPass: Failed to load shaders");
  }

  // Tiled noise volumes, made once
  const auto volume = [](uint16_t size, std::vector<uint8_t> texels) {
    return bgfx::createTexture3D(
        size, size, size, false, bgfx::TextureFormat::RGBA8, 0,
        bgfx::copy(texels.data(), uint32_t(texels.size())));
  };
  shape_ = volume(kShapeSize, CloudNoise::Shape(kShapeSize));
  detail_ = volume(kDetailSize, CloudNoise::Detail(kDetailSize));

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
  phase_ = vec4("u_cloudPhase");
  camera_ = vec4("u_cloudCamera");
  basis_ = vec4("u_cloudBasis", 4);
  screen_ = vec4("u_cloudScreen");
  profile_ = vec4("u_cloudProfile");
  depth_sampler_ = sampler("s_cloudDepth");
  shape_sampler_ = sampler("s_cloudShape");
  detail_sampler_ = sampler("s_cloudDetail");
  ambient_sampler_ = sampler("s_cloudAmbient");
  cloud_sampler_ = sampler("s_cloud");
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
  destroy(shape_);
  destroy(detail_);
  destroy(sky_ambient_);
  destroy(target_);
  for (bgfx::UniformHandle* handle :
       {&layer_, &shape_params_, &wind_, &albedo_, &phase_, &camera_, &basis_,
        &screen_, &profile_, &depth_sampler_, &shape_sampler_, &detail_sampler_,
        &ambient_sampler_, &cloud_sampler_})
    destroy(*handle);
  atmosphere_.Destroy();
  target_width_ = target_height_ = 0;
}

void VolumetricCloudPass::CreateTarget(uint16_t width, uint16_t height) {
  if (bgfx::isValid(target_))
    bgfx::destroy(target_);
  target_ = bgfx::createFrameBuffer(
      width, height, bgfx::TextureFormat::RGBA16F,
      BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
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
      !bgfx::isValid(composite_program_) || !bgfx::isValid(depth) ||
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

  // The wind moves the noise, wrapped into a tile of each volume
  const double time = Time::Now();
  const auto offset = [&](float scale) {
    const glm::dvec3 moved = glm::dvec3(clouds.wind_) * time / double(scale);
    return glm::vec3(moved - glm::floor(moved));
  };
  const glm::vec3 shape_offset = offset(clouds.shape_scale_);
  const glm::vec3 detail_offset = offset(clouds.detail_scale_);

  const float bottom = layer.ground_radius + clouds.layer_bottom_altitude_;
  const float samples =
      std::clamp(std::round(128.0f * clouds.view_sample_count_scale_), 8.0f,
                 128.0f);
  const float layer_params[4] = {bottom, bottom + clouds.layer_height_,
                                 layer.ground_radius,
                                 clouds.tracing_max_distance_};
  const float shape[4] = {clouds.coverage_, clouds.density_,
                          1.0f / clouds.shape_scale_,
                          1.0f / clouds.detail_scale_};
  const float wind[4] = {shape_offset.x, shape_offset.y, shape_offset.z,
                         clouds.detail_strength_};
  const float albedo[4] = {clouds.albedo_.r, clouds.albedo_.g,
                           clouds.albedo_.b, clouds.phase_blend_};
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

  // Ray march into the half size target
  bgfx::setViewRect(ViewID::CLOUDS, 0, 0, uint16_t((width + 1) / 2),
                    uint16_t((height + 1) / 2));
  bgfx::setViewFrameBuffer(ViewID::CLOUDS, target_);
  AtmosphereView air = sky;
  if (layer.atmosphere) {
    air.settings = *layer.atmosphere;
    air.centre = layer.centre;
  }
  atmosphere_.Set(air, viewpoint);
  if (!bgfx::isValid(sky_ambient_) || air.settings != sky_ambient_air_) {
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
    sky_ambient_air_ = air.settings;
  }
  bgfx::setUniform(layer_, layer_params);
  bgfx::setUniform(shape_params_, shape);
  bgfx::setUniform(wind_, wind);
  bgfx::setUniform(albedo_, albedo);
  bgfx::setUniform(phase_, phase);
  bgfx::setUniform(camera_, camera_params);
  bgfx::setUniform(basis_, basis, 4);
  bgfx::setUniform(screen_, screen);
  bgfx::setUniform(profile_, &clouds.height_profile_.x);
  bgfx::setTexture(0, depth_sampler_, depth, point_clamp);
  bgfx::setTexture(1, shape_sampler_, shape_);
  bgfx::setTexture(2, detail_sampler_, detail_);
  bgfx::setTexture(3, ambient_sampler_, sky_ambient_);
  GlobalQuad::Submit(ViewID::CLOUDS, march_program_);

  // Over the scene: its colour times the cloud's transmittance, plus the
  // cloud's light
  bgfx::setViewRect(ViewID::CLOUD_COMPOSITE, 0, 0, width, height);
  bgfx::setViewFrameBuffer(ViewID::CLOUD_COMPOSITE, scene);
  bgfx::setUniform(screen_, screen);
  bgfx::setTexture(0, cloud_sampler_, bgfx::getTexture(target_),
                   point_clamp);
  // Which surface each cloud texel was marched against
  bgfx::setTexture(1, depth_sampler_, depth, point_clamp);
  GlobalQuad::Submit(ViewID::CLOUD_COMPOSITE, composite_program_,
                     BGFX_STATE_WRITE_RGB |
                         BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                                               BGFX_STATE_BLEND_SRC_ALPHA));
}
