// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include "engine/content/loaders/image_loader.h"

namespace Tests {

// An uncompressed 4 x 4 RGBA8 DDS with `levels` mips, texel bytes counting up
static void _WriteDds(const std::filesystem::path& path, uint32_t levels) {
  uint32_t header[31] = {};
  header[0] = 124;                                // size
  header[1] = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000; // caps, height, width,
                                                  // pixel format, mip count
  header[2] = 4;                                  // height
  header[3] = 4;                                  // width
  header[6] = levels;
  header[18] = 32;                                // pixel format size
  header[19] = 0x41;                              // RGB, alpha
  header[21] = 32;                                // bits
  header[22] = 0x000000ff;
  header[23] = 0x0000ff00;
  header[24] = 0x00ff0000;
  header[25] = 0xff000000;
  header[26] = 0x1000 | 0x400000 | 0x8;           // texture, mipmap, complex
  std::vector<uint8_t> texels;
  for (uint32_t m = 0, size = 4; m < levels; ++m, size /= 2)
    for (uint32_t t = 0; t < size * size * 4; ++t)
      texels.push_back(uint8_t(texels.size()));
  std::ofstream out(path, std::ios::binary);
  out.write("DDS ", 4);
  out.write(reinterpret_cast<const char*>(header), sizeof header);
  out.write(reinterpret_cast<const char*>(texels.data()),
            std::streamsize(texels.size()));
}

// A DDS keeps its own mips when they reach 1 x 1 (2 x 2 and 1 x 1 after the
// 4 x 4 base); a chain that stops short keeps none, for the renderer to build
void TestImageLoader() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "scape_test_mips.dds";

  _WriteDds(path, 3);
  const Content::ImageData full = Content::ImageLoader::LoadFile(path);
  assert(full.width == 4 && full.height == 4);
  assert(full.pixels.size() == 4 * 4 * 4);
  assert(full.mips.size() == 2 * 2 * 4 + 1 * 1 * 4);
  for (size_t i = 0; i < full.mips.size(); ++i)
    assert(full.mips[i] == uint8_t(full.pixels.size() + i));

  _WriteDds(path, 2);
  const Content::ImageData partial = Content::ImageLoader::LoadFile(path);
  assert(partial.pixels.size() == 4 * 4 * 4 && partial.mips.empty());

  std::filesystem::remove(path);
}

}  // namespace Tests
