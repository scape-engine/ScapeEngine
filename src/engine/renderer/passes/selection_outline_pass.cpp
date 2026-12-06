#include "selection_outline_pass.h"

#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
#include "engine/core/view_ids.h"
#include "engine/renderer/primitives/global_quad.h"

void SelectionOutlinePass::Create() {
  fill_program_ = EngineContext::Shader().LoadProgram(
      "selection_fill", "vs_selection_outline.bin", "fs_selection_fill.bin");
  edge_program_ = EngineContext::Shader().LoadProgram(
      "selection_edge", "vs_selection_outline.bin", "fs_selection_edge.bin");
  if (!bgfx::isValid(fill_program_) || !bgfx::isValid(edge_program_))
    Logger::getInstance().Log(LogLevel::Error,
                              "SelectionOutlinePass: Failed to load shaders");
  s_mask_ = bgfx::createUniform("s_selectionMask", bgfx::UniformType::Sampler);
  u_edge_ = bgfx::createUniform("u_selectionEdge", bgfx::UniformType::Vec4);
  u_colour_ =
      bgfx::createUniform("u_selectionColour", bgfx::UniformType::Vec4);
}

void SelectionOutlinePass::Destroy() {
  DestroyTarget();
  for (bgfx::UniformHandle* uniform : {&s_mask_, &u_edge_, &u_colour_}) {
    if (bgfx::isValid(*uniform))
      bgfx::destroy(*uniform);
    *uniform = BGFX_INVALID_HANDLE;
  }
}

void SelectionOutlinePass::Begin(uint16_t width, uint16_t height,
                                 const float* view, const float* projection) {
  if (width != width_ || height != height_) {
    DestroyTarget();
    if (width == 0 || height == 0)
      return;
    mask_ = bgfx::createTexture2D(
        width, height, false, 1, bgfx::TextureFormat::R8,
        BGFX_TEXTURE_RT | BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP |
            BGFX_SAMPLER_V_CLAMP);
    const bgfx::TextureHandle textures[] = {
        mask_, bgfx::createTexture2D(width, height, false, 1,
                                     bgfx::TextureFormat::D24S8,
                                     BGFX_TEXTURE_RT_WRITE_ONLY)};
    // The framebuffer destroys both
    target_ = bgfx::createFrameBuffer(2, textures, true);
    width_ = width;
    height_ = height;
  }
  bgfx::setViewRect(ViewID::SELECTION_MASK, 0, 0, width, height);
  bgfx::setViewFrameBuffer(ViewID::SELECTION_MASK, target_);
  // Reversed depth, as the scene's
  bgfx::setViewClear(ViewID::SELECTION_MASK,
                     BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL,
                     0x00000000, 0.0f, 0);
  bgfx::setViewTransform(ViewID::SELECTION_MASK, view, projection);
  // The fill reads the stencil the draws before it write
  bgfx::setViewMode(ViewID::SELECTION_MASK, bgfx::ViewMode::Sequential);
  bgfx::touch(ViewID::SELECTION_MASK);
}

uint32_t SelectionOutlinePass::MaskStencil() {
  // Wherever it rasterises, whatever its depth test
  return BGFX_STENCIL_TEST_ALWAYS | BGFX_STENCIL_FUNC_REF(1) |
         BGFX_STENCIL_FUNC_RMASK(0xFF) | BGFX_STENCIL_OP_FAIL_S_REPLACE |
         BGFX_STENCIL_OP_FAIL_Z_REPLACE | BGFX_STENCIL_OP_PASS_Z_REPLACE;
}

void SelectionOutlinePass::Draw(bgfx::ViewId view, float width,
                                const glm::vec4& colour) {
  if (!bgfx::isValid(target_) || !bgfx::isValid(fill_program_) ||
      !bgfx::isValid(edge_program_))
    return;
  // The draws wrote their materials' colours: the mask is 1 wherever they
  // marked the stencil
  bgfx::setStencil(BGFX_STENCIL_TEST_EQUAL | BGFX_STENCIL_FUNC_REF(1) |
                   BGFX_STENCIL_FUNC_RMASK(0xFF) |
                   BGFX_STENCIL_OP_FAIL_S_KEEP | BGFX_STENCIL_OP_FAIL_Z_KEEP |
                   BGFX_STENCIL_OP_PASS_Z_KEEP);
  GlobalQuad::Submit(ViewID::SELECTION_MASK, fill_program_,
                     BGFX_STATE_WRITE_RGB);

  const float edge[4] = {width, 0.0f, 1.0f / width_, 1.0f / height_};
  bgfx::setUniform(u_edge_, edge);
  bgfx::setUniform(u_colour_, &colour.x);
  bgfx::setTexture(0, s_mask_, mask_);
  GlobalQuad::Submit(view, edge_program_,
                     BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
                         BGFX_STATE_BLEND_ALPHA);
}

void SelectionOutlinePass::DestroyTarget() {
  if (bgfx::isValid(target_))
    bgfx::destroy(target_);
  target_ = BGFX_INVALID_HANDLE;
  mask_ = BGFX_INVALID_HANDLE;
  width_ = 0;
  height_ = 0;
}
