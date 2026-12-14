#include "image_array.h"

#include "engine/renderer/texture/texture_encoding.h"

#include <algorithm>
#include <cstdint>

// Half the size (at least 1), each texel the mean of up to 2 x 2
static std::vector<uint8_t> _HalfSize(const std::vector<uint8_t>& texels,
                                      int width, int height) {
  const int w = std::max(width / 2, 1), h = std::max(height / 2, 1);
  std::vector<uint8_t> out(static_cast<size_t>(w) * h * 4);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int x0 = std::min(x * 2, width - 1);
      const int x1 = std::min(x * 2 + 1, width - 1);
      const int y0 = std::min(y * 2, height - 1);
      const int y1 = std::min(y * 2 + 1, height - 1);
      for (int c = 0; c < 4; ++c) {
        auto at = [&](int xx, int yy) {
          return texels[(static_cast<size_t>(yy) * width + xx) * 4 + c];
        };
        out[(static_cast<size_t>(y) * w + x) * 4 + c] = static_cast<uint8_t>(
            (at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1) + 2) / 4);
      }
    }
  }
  return out;
}

bgfx::TextureHandle CreateImageArray(
    const std::vector<Content::ImageData>& layers, int width, int height,
    glm::u8vec4 fill, Content::Compression compression, bool use_mips) {
  int mips = 1;
  while (use_mips && (std::max(width, height) >> mips) > 0)
    ++mips;
  const size_t layer_size = size_t(width) * height * 4;
  std::vector<uint8_t> texels;
  for (const Content::ImageData& image : layers) {
    std::vector<uint8_t> level;
    if (use_mips && image.Valid() && image.pixels.size() == layer_size &&
        !image.mips.empty()) {  // the file's own mips
      texels.insert(texels.end(), image.pixels.begin(), image.pixels.end());
      texels.insert(texels.end(), image.mips.begin(), image.mips.end());
      continue;
    }
    if (image.Valid() && image.pixels.size() == layer_size) {
      level = image.pixels;
    } else {
      level.resize(layer_size);
      for (size_t t = 0; t < layer_size; t += 4)
        std::copy_n(&fill.x, 4, level.begin() + t);
    }
    int w = width, h = height;
    for (int m = 0; m < mips; ++m) {
      texels.insert(texels.end(), level.begin(), level.end());
      if (m + 1 < mips) {
        level = _HalfSize(level, w, h);
        w = std::max(w / 2, 1);
        h = std::max(h / 2, 1);
      }
    }
  }
  bgfx::TextureFormat::Enum format = bgfx::TextureFormat::RGBA8;
  if (!Content::CompressionForHalf(compression) &&
      CompressChain(texels, width, height, mips, int(layers.size()),
                    compression))
    format = CompressedFormat(compression);
  return bgfx::createTexture2D(
      static_cast<uint16_t>(width), static_cast<uint16_t>(height), use_mips,
      static_cast<uint16_t>(layers.size()), format,
      BGFX_TEXTURE_NONE,
      bgfx::copy(texels.data(), static_cast<uint32_t>(texels.size())));
}
