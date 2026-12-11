#include "engine/renderer/skybox/skybox.h"

#include <cmath>

#include "engine/context/engine_context.h"
#include "engine/renderer/graphics_renderer.h"
#include "engine/renderer/material/sky_shell_material.h"
#include "engine/resources/shader_utils.h"
#include "engine/time/time.h"

// Static member definition
bgfx::VertexLayout Skybox::ScreenPosVertex::layout;

void Skybox::Create(ShaderManager* ShaderManager) {
  _skyProgram = ShaderManager->LoadProgram("skybox_proc", "vs_skybox.bin",
                                           "fs_skybox.bin");

  // TODO: move uniform ownership to GraphicsRenderer
  _paramsUniform = bgfx::createUniform("u_parameters", bgfx::UniformType::Vec4);
  space_uniform_ =
      bgfx::createUniform("u_spaceSky", bgfx::UniformType::Vec4, 3);
  grade_suns_uniform_ =
      bgfx::createUniform("u_gradeSuns", bgfx::UniformType::Vec4, 3);
  atmosphere_uniforms_.Create();
  _viewInvUniform = bgfx::createUniform("u_viewInv", bgfx::UniformType::Mat4);
  _projInvUniform = bgfx::createUniform("u_projInv", bgfx::UniformType::Mat4);

  CreateFullscreenQuad();
}

void Skybox::Destroy() {
  auto destroy = [](auto& h) {
    if (bgfx::isValid(h)) {
      bgfx::destroy(h);
      h = BGFX_INVALID_HANDLE;
    }
  };

  destroy(_skyProgram);
  destroy(_skyVbh);
  destroy(_skyIbh);

  destroy(_paramsUniform);
  destroy(space_uniform_);
  destroy(grade_suns_uniform_);
  destroy(_viewInvUniform);
  destroy(_projInvUniform);
  atmosphere_uniforms_.Destroy();
}

void Skybox::SetView(const AtmosphereView& view, const glm::vec3& viewpoint) {
  view_ = view;
  viewpoint_ = viewpoint;
}

void Skybox::Submit(bgfx::ViewId viewId, const float* viewMatrix,
                    const float* projMatrix, bool useInverseViewProj,
                    bool capture) {
  if (!bgfx::isValid(_skyProgram) || !bgfx::isValid(_skyVbh) ||
      !bgfx::isValid(_skyIbh))
    return;

  // Set view/proj for the target view
  bgfx::setViewTransform(viewId, viewMatrix, projMatrix);

  // Model = identity (fullscreen quad)
  float model[16];
  bx::mtxIdentity(model);
  bgfx::setTransform(model);

  // Geometry
  bgfx::setVertexBuffer(0, _skyVbh);
  bgfx::setIndexBuffer(_skyIbh);

  // View/proj uniforms
  if (useInverseViewProj) {
    float invView[16], invProj[16];
    bx::mtxInverse(invView, viewMatrix);
    bx::mtxInverse(invProj, projMatrix);
    bgfx::setUniform(_viewInvUniform, invView);
    bgfx::setUniform(_projInvUniform, invProj);
  } else {
    // Reflection path: pass rotation-only "view" directly,
    // and the non-inverted projection into the *Inv uniforms*.
    bgfx::setUniform(_viewInvUniform, viewMatrix);
    bgfx::setUniform(_projInvUniform, projMatrix);
  }

  // The atmosphere, around the viewpoint (fs_skybox.sc); the stars twinkle
  atmosphere_uniforms_.Set(view_, viewpoint_);
  const float time = static_cast<float>(std::fmod(Time::Now(), 3600.0));
  const float parameters[4] = {params_.sun_angular_radius, params_.bloom,
                               params_.exposure, time};
  bgfx::setUniform(_paramsUniform, parameters);

  // Behind the air: the space sky's gradient (none: black) and its stars
  const SpaceSkyComponent space = view_.space.value_or(
      SpaceSkyComponent{.gradient_ = {.base_ = glm::vec3(0.0f),
                                      .toward_ = glm::vec3(0.0f),
                                      .away_ = glm::vec3(0.0f)}});
  const DirectionalGradient& gradient = space.gradient_;
  const glm::vec3 base = gradient.base_ * space.intensity_;
  const glm::vec3 toward = gradient.toward_ * space.intensity_;
  const glm::vec3 away = gradient.away_ * space.intensity_;
  const float space_sky[12] = {base.r,   base.g,   base.b,   gradient.power_,
                               toward.r, toward.g, toward.b, space.stars_,
                               away.r,   away.g,   away.b,   0.0f};
  bgfx::setUniform(space_uniform_, space_sky, 3);

  // The graded sky's colours and suns: the main one first, then the others
  // lighting it
  const SkyAtmosphereComponent& settings = view_.settings;
  if (settings.graded_ > 0.0f) {
    for (const MaterialParam& param : SkyGradeParams(settings.grade_))
      bgfx::setUniform(param.uniform, &param.value);
    glm::vec4 suns[3] = {glm::vec4(view_.sun_direction, 1.0f)};
    int count = 1;
    for (const AtmosphereView::Sun& sun : view_.suns)
      if (count < 3 && sun.lights && sun.light != view_.sun_light)
        suns[count++] = glm::vec4(sun.direction, 0.0f);
    suns[0].w = static_cast<float>(count);
    bgfx::setUniform(grade_suns_uniform_, suns, 3);
  }

  // Display: tonemapped with sun disk; capture: linear, no sun disk
  // and the space sky's colour through the air, or only as it fades; and
  // the graded sky's share
  const float output[4] = {capture ? 0.0f : 1.0f,
                           capture || !sun_disk_ ? 0.0f : 1.0f,
                           settings.space_through_air_ ? 1.0f : 0.0f,
                           glm::clamp(settings.graded_, 0.0f, 1.0f)};
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());
  bgfx::setUniform(graphics.GetSkyOutputUniform(), output);

  // Capture targets have no depth attachment
  uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A;
  if (!capture) {
    state |= BGFX_STATE_DEPTH_TEST_GEQUAL;
  }

  bgfx::setState(state);

  bgfx::submit(viewId, _skyProgram);
}

void Skybox::CreateFullscreenQuad() {
  ScreenPosVertex::initLayout();

  static const ScreenPosVertex quadVertices[] = {
      {-1.0f, -1.0f},
      {1.0f, -1.0f},
      {-1.0f, 1.0f},
      {1.0f, 1.0f},
  };

  static const uint16_t quadIndices[] = {0, 2, 1, 1, 2, 3};

  _skyVbh = bgfx::createVertexBuffer(
      bgfx::makeRef(quadVertices, sizeof(quadVertices)),
      ScreenPosVertex::layout);
  _skyIbh =
      bgfx::createIndexBuffer(bgfx::makeRef(quadIndices, sizeof(quadIndices)));
}
