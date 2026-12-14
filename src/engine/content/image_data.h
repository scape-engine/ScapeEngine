#ifndef IMAGE_DATA_H
#define IMAGE_DATA_H

#include <cstdint>
#include <string>
#include <vector>

//
// IMAGE_DATA_H
// Decoded image, CPU side: what the content layer hands to the renderer
//

namespace Content {

enum class ImageFormat {
  RGBA8,   // 8 bits per channel (PNG, JPG, TGA, ...)
  RGBA16F, // half floats, keeps the range of HDR images
  R8       // one 8-bit channel (heights, masks), read as linear
};

// Block compression an image is uploaded with (its asset's setting, as
// Unity's import format or UE's compression settings): BC1 colour, BC3
// colour and alpha, BC5 two channels (normals), for 8-bit images; BC6H
// colour past 0 to 1, for 16-bit float ones. One that doesn't fit the
// image's format uploads it as it is. TODO: BC7 (bimg's encoder has none)
enum class Compression { None, BC1, BC3, BC5, BC6H };
inline constexpr int kCompressionCount = 5;
inline constexpr const char* kCompressionNames[kCompressionCount] = {
    "None", "BC1", "BC3", "BC5", "BC6H"};
// Whether it compresses images of 16-bit floats (BC6H) or of 8 bits
inline bool CompressionForHalf(Compression compression) {
  return compression == Compression::BC6H;
}
// By name (kCompressionNames); None when unknown
inline Compression CompressionNamed(const std::string& name) {
  for (int i = 0; i < kCompressionCount; ++i)
    if (name == kCompressionNames[i])
      return static_cast<Compression>(i);
  return Compression::None;
}

struct ImageData {
  uint16_t width = 0;
  uint16_t height = 0;
  ImageFormat format = ImageFormat::RGBA8;
  std::vector<uint8_t> pixels;  // tightly packed rows, top row first
  // 6: a cube map, as Unity's Cubemap: square faces +X -X +Y -Y +Z -Z back
  // to back in pixels, each oriented as D3D and Vulkan sample them (+X: u
  // along -z, v along -y)
  uint8_t faces = 1;
  // The file's own lower mips (DDS, KTX), back to back from half size down
  // to 1 x 1, in `format`; empty when the file has none or stops short,
  // and the renderer builds them
  std::vector<uint8_t> mips;
  // How it goes to the GPU, as its asset asks: block compressed, and with
  // mips (false: only its full size, as a UI image)
  Compression compression = Compression::None;
  bool use_mips = true;

  bool Valid() const { return width > 0 && height > 0 && !pixels.empty(); }
};

}  // namespace Content

#endif  // IMAGE_DATA_H
