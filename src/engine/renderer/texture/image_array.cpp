#include "image_array.h"

#include "engine/renderer/texture/texture_encoding.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

#include <bx/math.h>

// `texels` (width x height, `channels` per texel, bytes or half floats when
// `half`) followed by its mips down to 1 x 1, each a box filter of the one
// before (odd edges repeat their last texel), as bgfx takes a mip chain;
// averaged as stored, sRGB too
std::vector<uint8_t> MipChain(std::vector<uint8_t> chain, uint32_t width,
                              uint32_t height, uint32_t channels, bool half) {
  size_t from = 0;
  const uint32_t size = half ? 2 : 1;
  const auto read = [&](size_t at) {
    if (!half)
      return float(chain[at]);
    uint16_t h;
    std::memcpy(&h, &chain[at], 2);
    return bx::halfToFloat(h);
  };
  while (width > 1 || height > 1) {
    const uint32_t w = std::max(width / 2, 1u), h = std::max(height / 2, 1u);
    const size_t to = chain.size();
    chain.resize(to + size_t(w) * h * channels * size);
    for (uint32_t y = 0; y < h; ++y)
      for (uint32_t x = 0; x < w; ++x)
        for (uint32_t c = 0; c < channels; ++c) {
          float sum = 0.0f;
          for (uint32_t dy = 0; dy < 2; ++dy)
            for (uint32_t dx = 0; dx < 2; ++dx) {
              const uint32_t sx = std::min(x * 2 + dx, width - 1);
              const uint32_t sy = std::min(y * 2 + dy, height - 1);
              sum += read(from + ((size_t(sy) * width + sx) * channels + c) *
                                     size);
            }
          const size_t at = to + ((size_t(y) * w + x) * channels + c) * size;
          if (half) {
            const uint16_t value = bx::halfFromFloat(sum * 0.25f);
            std::memcpy(&chain[at], &value, 2);
          } else {
            chain[at] = uint8_t((uint32_t(sum) + 2) / 4);
          }
        }
    from = to;
    width = w;
    height = h;
  }
  return chain;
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
    const std::vector<uint8_t> mipped =
        use_mips ? MipChain(std::move(level), width, height, 4, false)
                 : std::move(level);
    texels.insert(texels.end(), mipped.begin(), mipped.end());
  }
  // Not cached yet: uncompressed meanwhile; TextureRegistry::Reloads counts
  // up once it is, and whoever made it makes it again
  bgfx::TextureFormat::Enum format = bgfx::TextureFormat::RGBA8;
  bool queued = false;
  if (!Content::CompressionForHalf(compression) &&
      CompressChain(texels, width, height, mips, int(layers.size()),
                    compression, &queued))
    format = CompressedFormat(compression);
  return bgfx::createTexture2D(
      static_cast<uint16_t>(width), static_cast<uint16_t>(height), use_mips,
      static_cast<uint16_t>(layers.size()), format,
      BGFX_TEXTURE_NONE,
      bgfx::copy(texels.data(), static_cast<uint32_t>(texels.size())));
}
