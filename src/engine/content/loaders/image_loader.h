#ifndef IMAGE_LOADER_H
#define IMAGE_LOADER_H

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>

#include "engine/content/image_data.h"

namespace Content {

// Decodes image files with stb_image (PNG, JPG, TGA, BMP, HDR, ...), and
// DDS and KTX with bimg. Images
// are always expanded to 4 channels, so the renderer gets one layout
// An image file's GPU settings (ImageData::compression, use_mips), kept in
// the body of its .meta as Unity keeps import settings: "compression" and
// "mips"; defaults when it has none
struct ImageSettings {
  Compression compression = Compression::None;
  bool mips = true;

  bool operator==(const ImageSettings&) const = default;
};
ImageSettings ReadImageSettings(const std::filesystem::path& image);
// Into its .meta, keeping its header (the guid) and other values
bool WriteImageSettings(const std::filesystem::path& image,
                        const ImageSettings& settings);

class ImageLoader {
public:
  // hdr: keep the full range as RGBA16F (e.g. .hdr). LDR files load too,
  // converted to linear floats by stb. Its GPU settings come from its .meta
  // (ReadImageSettings)
  static ImageData LoadFile(const std::filesystem::path& path,
                            bool hdr = false);

  // Encoded image in memory, e.g. embedded in a .glb
  static ImageData LoadMemory(const void* data, size_t size);

  // Makes the images of files with `extension` (".texture") in place of
  // decoding them: files that describe an image rather than hold one (the
  // PCG's texture graphs). Set at start up, before any load
  using Maker = std::function<ImageData(const std::filesystem::path&)>;
  static void SetMaker(const std::string& extension, Maker maker);
};

}  // namespace Content

#endif  // IMAGE_LOADER_H
