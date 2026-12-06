#ifndef SELECTION_OUTLINE_PASS_H
#define SELECTION_OUTLINE_PASS_H

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

// An outline round selected meshes, a fixed width on screen wherever their
// own shaders draw them (shells their shaders place, skinned meshes): their
// silhouettes go into a mask, then the mask's edge over the view
class SelectionOutlinePass {
public:
  void Create();
  void Destroy();

  // Starts the mask for a width x height view: each draw submitted to
  // ViewID::SELECTION_MASK with MaskStencil() set marks its silhouette
  void Begin(uint16_t width, uint16_t height, const float* view,
             const float* projection);
  static uint32_t MaskStencil();
  // The mask's edge over `view` (the same width x height at its top left),
  // `width` pixels wide in `colour`; after the mask's draws
  void Draw(bgfx::ViewId view, float width, const glm::vec4& colour);

private:
  void DestroyTarget();

  bgfx::ProgramHandle fill_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle edge_program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_mask_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_edge_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_colour_ = BGFX_INVALID_HANDLE;
  // The R8 mask (1: a selected mesh) with its depth-stencil
  bgfx::FrameBufferHandle target_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle mask_ = BGFX_INVALID_HANDLE;
  uint16_t width_ = 0;
  uint16_t height_ = 0;
};

#endif  // SELECTION_OUTLINE_PASS_H
