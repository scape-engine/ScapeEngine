#include "engine/renderer/skybox/skybox.h"

#include <cmath>

#include "engine/context/engine_context.h"
#include "engine/renderer/graphics_renderer.h"
#include "engine/resources/shader_utils.h"
#include "engine/time/time.h"

// Static member definition
bgfx::VertexLayout Skybox::ScreenPosVertex::layout;

void Skybox::Create(ShaderManager* ShaderManager) {
  _skyProgram = ShaderManager->LoadProgram("skybox_proc", "vs_skybox.bin",
                                           "fs_skybox.bin");

  // TODO: move uniform ownership to GraphicsRenderer
  _paramsUniform = bgfx::createUniform("u_parameters", bgfx::UniformType::Vec4);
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

  // Display: tonemapped with sun disk; capture: linear, no sun disk
  const float output[4] = {capture ? 0.0f : 1.0f,
                           capture || !sun_disk_ ? 0.0f : 1.0f, 0.0f, 0.0f};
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
