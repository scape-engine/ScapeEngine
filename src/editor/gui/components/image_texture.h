#ifndef IMAGE_TEXTURE_H
#define IMAGE_TEXTURE_H

#include <cstdint>
#include <vector>

#include <bgfx/bgfx.h>
#include <imgui.h>

// An image made on the CPU (RGBA8, row by row from the top) for
// ImGui::Image: uploaded by Set, freed with it. `flags`: bgfx texture
// flags (BGFX_TEXTURE_SRGB for a 3D view to decode it)
class ImageTexture {
public:
  ImageTexture() = default;
  ImageTexture(const ImageTexture&) = delete;
  ImageTexture& operator=(const ImageTexture&) = delete;
  ~ImageTexture() {
    if (bgfx::isValid(handle_))
      bgfx::destroy(handle_);
  }

  void Set(uint16_t width, uint16_t height,
           const std::vector<uint32_t>& pixels, uint64_t flags = 0) {
    if (!bgfx::isValid(handle_) || width != width_ || height != height_ ||
        flags != flags_) {
      if (bgfx::isValid(handle_))
        bgfx::destroy(handle_);
      handle_ = bgfx::createTexture2D(width, height, false, 1,
                                      bgfx::TextureFormat::RGBA8, flags);
      width_ = width;
      height_ = height;
      flags_ = flags;
    }
    bgfx::updateTexture2D(
        handle_, 0, 0, 0, 0, width, height,
        bgfx::copy(pixels.data(),
                   static_cast<uint32_t>(pixels.size() * sizeof(uint32_t))));
  }

  bool Valid() const { return bgfx::isValid(handle_); }
  bgfx::TextureHandle Handle() const { return handle_; }
  ImTextureID Id() const { return (ImTextureID)(uintptr_t)handle_.idx; }

private:
  bgfx::TextureHandle handle_ = BGFX_INVALID_HANDLE;
  uint16_t width_ = 0;
  uint16_t height_ = 0;
  uint64_t flags_ = 0;
};

#endif  // IMAGE_TEXTURE_H
