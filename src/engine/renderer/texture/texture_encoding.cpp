#include "texture_encoding.h"

#include <algorithm>

#include <bimg/encode.h>
#include <bx/allocator.h>
#include <bx/error.h>

bgfx::TextureFormat::Enum CompressedFormat(Content::Compression compression) {
  switch (compression) {
    case Content::Compression::BC1:
      return bgfx::TextureFormat::BC1;
    case Content::Compression::BC3:
      return bgfx::TextureFormat::BC3;
    case Content::Compression::BC5:
      return bgfx::TextureFormat::BC5;
    default:
      return bgfx::TextureFormat::RGBA8;
  }
}

bool CompressChain(std::vector<uint8_t>& chain, int width, int height,
                   int levels, int layers, Content::Compression compression) {
  const bgfx::TextureFormat::Enum format = CompressedFormat(compression);
  if (format == bgfx::TextureFormat::RGBA8)
    return false;
  // Before bgfx starts (tests, tools) any format may be made
  if (const bgfx::Caps* caps = bgfx::getCaps();
      caps && caps->rendererType != bgfx::RendererType::Noop &&
      !(caps->formats[format] & BGFX_CAPS_FORMAT_TEXTURE_2D))
    return false;
  static bx::DefaultAllocator allocator;
  std::vector<uint8_t> out;
  std::vector<uint8_t> padded;
  size_t at = 0;
  for (int layer = 0; layer < layers; ++layer)
    for (int m = 0; m < levels; ++m) {
      const int w = std::max(width >> m, 1), h = std::max(height >> m, 1);
      // Whole 4 x 4 blocks: the edge texels repeated
      const int pw = (w + 3) & ~3, ph = (h + 3) & ~3;
      padded.resize(size_t(pw) * ph * 4);
      for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x)
          std::copy_n(&chain[at + (size_t(std::min(y, h - 1)) * w +
                                   std::min(x, w - 1)) * 4],
                      4, &padded[(size_t(y) * pw + x) * 4]);
      at += size_t(w) * h * 4;
      const size_t size = bimg::imageGetSize(
          nullptr, uint16_t(pw), uint16_t(ph), 1, false, false, 1,
          bimg::TextureFormat::Enum(format));
      const size_t start = out.size();
      out.resize(start + size);
      // Its error scope reads the error: one must be given
      bx::Error error;
      bimg::imageEncodeFromRgba8(
          &allocator, out.data() + start, padded.data(), uint32_t(pw),
          uint32_t(ph), 1, bimg::TextureFormat::Enum(format),
          compression == Content::Compression::BC5
              ? bimg::Quality::NormalMapDefault
              : bimg::Quality::Default,
          &error);
      if (!error.isOk())
        return false;
    }
  chain = std::move(out);
  return true;
}
