#include "sky_shell_material.h"

#include <algorithm>

#include "engine/context/engine_context.h"
#include "engine/renderer/clouds/volumetric_cloud_pass.h"
#include "engine/renderer/graphics_renderer.h"

// Bound while a map is missing: black (no clouds), or flat
static bgfx::TextureHandle _Texel(uint8_t r, uint8_t g) {
  const uint8_t texel[4] = {r, g, 255, 255};
  return bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8,
                               BGFX_SAMPLER_NONE,
                               bgfx::copy(texel, sizeof(texel)));
}

Material CloudShellMaterial::Build(const CloudShellMaterialData& data,
                                   TextureId cloud_map, TextureId normal_map,
                                   bool shade) {
  static bgfx::TextureHandle no_clouds = _Texel(0, 0);
  static bgfx::TextureHandle flat = _Texel(128, 128);
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());
  auto vec4 = [&](const char* name, glm::vec4 value) {
    return MaterialParam{graphics.CreateUniform(name, bgfx::UniformType::Vec4),
                         value};
  };

  Material material;
  material.name = shade ? "Cloud Shade" : "Cloud Shell";
  material.program = EngineContext::Shader().LoadProgram(
      "cloud_shell", "vs_cloud_shell.bin", "fs_cloud_shell.bin");
  material.blend = data.blend;
  material.order = shade ? data.shade_order : data.order;

  // Must match fs_cloud_shell.sc
  const float height =
      shade ? std::max(data.height - data.shade_gap, 0.0f) : data.height;
  const VolumetricCloudComponent& layer = data.layer;
  const float samples = float(std::clamp(data.layer_samples, 1, 16));
  material.params = {
      vec4("u_cloudShell", glm::vec4(data.radius, data.fade_altitude,
                                     data.fade_length,
                                     data.radius * (1.0f + height))),
      vec4("u_cloudLayers", data.layers),
      vec4("u_cloudShape", data.shape),
      vec4("u_cloudColour", glm::vec4(data.colour, data.tint)),
      vec4("u_cloudAmbient", glm::vec4(data.ambient, 0.0f)),
      vec4("u_cloudTintMix", glm::vec4(data.tint_mix, 0.0f)),
      vec4("u_cloudShade", glm::vec4(data.shade, data.shade_cover,
                                     shade ? 1.0f : 0.0f, data.map_scale)),
      vec4("u_cloudDetail",
           glm::vec4(data.detail, 1.0f / std::max(data.detail_size, 1.0f),
                     data.detail_near,
                     std::max(data.detail_far, data.detail_near + 1.0f))),
      vec4("u_cloudFollow",
           glm::vec4(layer.enabled_ ? data.follow_layer : 0.0f, samples,
                     layer.coverage_, 1.0f / layer.shape_scale_)),
      vec4("u_cloudSpan",
           glm::vec4(data.layer_ground + layer.layer_bottom_altitude_,
                     layer.layer_height_,
                     layer.density_ * layer.layer_height_ / samples,
                     float(VolumetricClouds::kShapeSize))),
      vec4("u_cloudProfile", layer.height_profile_),
      vec4("u_cloudWind", glm::vec4(data.layer_offset, 0.0f)),
  };
  // (UINT32_MAX: the textures' own sampling)
  const uint32_t filtering =
      data.anisotropic
          ? BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC
          : UINT32_MAX;
  material.textures = {
      MaterialTexture{
          graphics.CreateUniform("s_cloudMap", bgfx::UniformType::Sampler), 0,
          cloud_map, no_clouds, filtering},
      MaterialTexture{graphics.CreateUniform("s_cloudNormalMap",
                                             bgfx::UniformType::Sampler),
                      1, normal_map, flat, filtering},
      MaterialTexture{
          graphics.CreateUniform("s_cloudShape", bgfx::UniformType::Sampler),
          2, INVALID_TEXTURE, VolumetricClouds::ShapeVolume()},
  };
  return material;
}

Material AtmosphereShellMaterial::Build(
    const AtmosphereShellMaterialData& data) {
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());
  auto vec4 = [&](const char* name, glm::vec4 value) {
    return MaterialParam{graphics.CreateUniform(name, bgfx::UniformType::Vec4),
                         value};
  };

  Material material;
  material.name = "Atmosphere Shell";
  material.program = EngineContext::Shader().LoadProgram(
      "atmosphere_shell", "vs_atmosphere_shell.bin", "fs_atmosphere_shell.bin");
  material.blend = data.blend;
  material.order = data.order;
  material.inside = data.far_side;
  material.hdr_layer = data.hdr_layer;

  // Must match fs_atmosphere_shell.sc; its colours SkyGradeParams
  material.params = {
      vec4("u_atmosphereShell", glm::vec4(data.radius, data.fade_altitude,
                                          data.fade_length, data.edge_scale)),
      vec4("u_atmosphereShow", glm::vec4(data.fade_in ? 1.0f : 0.0f,
                                         data.hdr_layer ? 1.0f : 0.0f,
                                         data.faded_depth, data.far_depth)),
  };
  for (const MaterialParam& param : SkyGradeParams(data))
    material.params.push_back(param);
  return material;
}

std::vector<MaterialParam> SkyGradeParams(const SkyGrade& grade) {
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());
  auto vec4 = [&](const char* name, glm::vec4 value) {
    return MaterialParam{graphics.CreateUniform(name, bgfx::UniformType::Vec4),
                         value};
  };
  // Must match includes/sky_grade.sh
  return {
      vec4("u_atmosphereAir",
           glm::vec4(grade.air_depth, static_cast<float>(grade.march_steps),
                     0.0f, 0.0f)),
      vec4("u_atmosphereFade",
           glm::vec4(grade.fog_fade_height, grade.fog_fade_length,
                     grade.space_far_density, grade.sky_upper_start)),
      vec4("u_atmosphereScattering", grade.scattering),
      vec4("u_atmosphereSpaceScattering", grade.space_scattering),
      vec4("u_atmosphereSky", grade.sky_colour),
      vec4("u_atmosphereSkyUpper", grade.sky_upper_colour),
      vec4("u_atmosphereSkySolar", grade.sky_solar_colour),
      vec4("u_atmosphereSkyGradient", grade.sky_gradient_speed),
      vec4("u_atmosphereHorizon", grade.horizon_colour),
      vec4("u_atmosphereSun", grade.sun_colour),
      vec4("u_atmosphereSpaceSun", grade.space_sun_colour),
      vec4("u_atmosphereSunParams",
           glm::vec4(grade.sun_strength, grade.space_sun_strength,
                     grade.space_sun2_g, grade.space_sun3_g)),
  };
}
