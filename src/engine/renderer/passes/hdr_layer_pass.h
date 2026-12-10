#ifndef HDR_LAYER_PASS_H
#define HDR_LAYER_PASS_H

#include <bgfx/bgfx.h>

// A float layer for blended draws whose light must add up past 1 before it
// is tone mapped (Material::hdr_layer): they draw into it (cleared to
// nothing, tested against the opaque scene's depth), then it is tone mapped
// and blended over the scene once, by its alpha. So light added to light
// keeps its gradients where it would clip over the display-colour scene,
// and the layer covers what is behind it by its alpha
class HdrLayerPass {
public:
  void Create();
  void Destroy();

  // Starts the layer for a width x height view at the top left of a
  // target_width x target_height scene whose depth is `depth`: draws
  // submitted to ViewID::HDR_LAYER go into it
  void Begin(uint16_t width, uint16_t height, uint16_t target_width,
             uint16_t target_height, bgfx::TextureHandle depth,
             const float* view, const float* projection);
  // The layer over `view` (the same view rect); once a frame, after its
  // draws are submitted
  void Composite(bgfx::ViewId view);

private:
  void DestroyTarget();

  bgfx::ProgramHandle program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_layer_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_layer_screen_ = BGFX_INVALID_HANDLE;
  // RGBA16F colour (the scene's depth attached, not owned)
  bgfx::FrameBufferHandle target_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle colour_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle depth_ = BGFX_INVALID_HANDLE;
  uint16_t width_ = 0;
  uint16_t height_ = 0;
};

#endif  // HDR_LAYER_PASS_H
