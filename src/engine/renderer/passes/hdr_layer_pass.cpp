#include "hdr_layer_pass.h"

#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
#include "engine/core/view_ids.h"
#include "engine/renderer/primitives/global_quad.h"

void HdrLayerPass::Create() {
  program_ = EngineContext::Shader().LoadProgram(
      "hdr_layer_composite", "vs_hdr_layer.bin", "fs_hdr_layer_composite.bin");
  if (!bgfx::isValid(program_))
    Logger::getInstance().Log(LogLevel::Error,
                              "HdrLayerPass: Failed to load shaders");
  s_layer_ = bgfx::createUniform("s_hdrLayer", bgfx::UniformType::Sampler);
  u_layer_screen_ =
      bgfx::createUniform("u_hdrLayerScreen", bgfx::UniformType::Vec4);
}

void HdrLayerPass::Destroy() {
  DestroyTarget();
  for (bgfx::UniformHandle* uniform : {&s_layer_, &u_layer_screen_}) {
    if (bgfx::isValid(*uniform))
      bgfx::destroy(*uniform);
    *uniform = BGFX_INVALID_HANDLE;
  }
}

void HdrLayerPass::Begin(uint16_t width, uint16_t height,
                         uint16_t target_width, uint16_t target_height,
                         bgfx::TextureHandle depth, const float* view,
                         const float* projection) {
  if (target_width != width_ || target_height != height_ ||
      depth.idx != depth_.idx) {
    DestroyTarget();
    if (target_width == 0 || target_height == 0 || !bgfx::isValid(depth))
      return;
    colour_ = bgfx::createTexture2D(
        target_width, target_height, false, 1, bgfx::TextureFormat::RGBA16F,
        BGFX_TEXTURE_RT | BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP |
            BGFX_SAMPLER_V_CLAMP);
    const bgfx::TextureHandle textures[] = {colour_, depth};
    // The scene owns its depth: the colour is destroyed with the target
    target_ = bgfx::createFrameBuffer(2, textures, false);
    depth_ = depth;
    width_ = target_width;
    height_ = target_height;
  }
  bgfx::setViewRect(ViewID::HDR_LAYER, 0, 0, width, height);
  bgfx::setViewFrameBuffer(ViewID::HDR_LAYER, target_);
  // Its colour only: the depth is the opaque scene's
  bgfx::setViewClear(ViewID::HDR_LAYER, BGFX_CLEAR_COLOR, 0x00000000);
  bgfx::setViewTransform(ViewID::HDR_LAYER, view, projection);
  bgfx::setViewMode(ViewID::HDR_LAYER, bgfx::ViewMode::Sequential);
  bgfx::touch(ViewID::HDR_LAYER);
}

void HdrLayerPass::Composite(bgfx::ViewId view) {
  if (!bgfx::isValid(target_) || !bgfx::isValid(program_))
    return;
  const float screen[4] = {0.0f, 0.0f, 1.0f / width_, 1.0f / height_};
  bgfx::setUniform(u_layer_screen_, screen);
  bgfx::setTexture(0, s_layer_, colour_);
  // Over the scene by its alpha; the scene's alpha kept as the layer covers
  GlobalQuad::Submit(
      view, program_,
      BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
          BGFX_STATE_BLEND_FUNC_SEPARATE(
              BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_INV_SRC_ALPHA,
              BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA));
}

void HdrLayerPass::DestroyTarget() {
  if (bgfx::isValid(target_))
    bgfx::destroy(target_);
  if (bgfx::isValid(colour_))
    bgfx::destroy(colour_);
  target_ = BGFX_INVALID_HANDLE;
  colour_ = BGFX_INVALID_HANDLE;
  depth_ = BGFX_INVALID_HANDLE;
  width_ = 0;
  height_ = 0;
}
