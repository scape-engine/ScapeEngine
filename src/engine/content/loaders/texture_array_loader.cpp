#include "texture_array_loader.h"

#include <algorithm>
#include <fstream>

#include "engine/content/loaders/image_loader.h"
#include "stb/stb_image_resize2.h"
#include "stb/stb_image_write.h"

namespace Content {

nlohmann::json WriteTextureArray(const TextureArray& array) {
  return {{"width", array.width},
          {"height", array.height},
          {"compression",
           kCompressionNames[static_cast<int>(array.compression)]},
          {"mips", array.mips},
          {"layers", array.layers}};
}

bool ReadTextureArray(const nlohmann::json& in, TextureArray& array) {
  if (!in.is_object() || !in.contains("layers") || !in["layers"].is_array())
    return false;
  array.width = std::clamp(in.value("width", array.width), 1, 8192);
  array.height = std::clamp(in.value("height", array.height), 1, 8192);
  array.compression = CompressionNamed(in.value(
      "compression",
      std::string(kCompressionNames[static_cast<int>(array.compression)])));
  array.mips = in.value("mips", array.mips);
  array.layers.clear();
  for (const nlohmann::json& layer : in["layers"])
    array.layers.push_back(layer.is_string() ? layer.get<std::string>()
                                             : std::string());
  return true;
}

bool LoadTextureArray(const std::filesystem::path& file, TextureArray& array,
                      std::string& error) {
  std::ifstream in(file);
  if (!in) {
    error = "Can't open " + file.string();
    return false;
  }
  const nlohmann::json json = nlohmann::json::parse(in, nullptr, false);
  if (!ReadTextureArray(json, array)) {
    error = file.string() + " is not a texture array";
    return false;
  }
  return true;
}

bool SaveTextureArray(const std::filesystem::path& file,
                      const TextureArray& array, std::string& error) {
  std::ofstream out(file, std::ios::binary);
  if (!out) {
    error = "Can't write " + file.string();
    return false;
  }
  out << WriteTextureArray(array).dump(2) << "\n";
  return true;
}

ImageData LoadArrayLayer(const TextureArray& array, size_t layer,
                         const std::filesystem::path& root,
                         std::string& error) {
  if (layer >= array.layers.size() || array.layers[layer].empty())
    return {};
  const std::filesystem::path path = root / array.layers[layer];
  ImageData image = ImageLoader::LoadFile(path);
  if (!image.Valid() || image.faces != 1) {
    error += "Can't load " + path.string() + "\n";
    return {};
  }
  if (image.format != ImageFormat::RGBA8) {
    error += path.string() + " is not 8-bit RGBA\n";
    return {};
  }
  if (image.width != array.width || image.height != array.height)
    return ResizeImage(image, array.width, array.height);
  return image;
}

ImageData ResizeImage(const ImageData& image, int width, int height) {
  ImageData out;
  out.width = static_cast<uint16_t>(width);
  out.height = static_cast<uint16_t>(height);
  out.pixels.resize(size_t(width) * height * 4);
  stbir_resize_uint8_linear(image.pixels.data(), image.width, image.height, 0,
                            out.pixels.data(), width, height, 0, STBIR_4CHANNEL);
  return out;
}

bool SavePng(const ImageData& image, const std::filesystem::path& file) {
  return image.Valid() && image.format == ImageFormat::RGBA8 &&
         stbi_write_png(file.string().c_str(), image.width, image.height, 4,
                        image.pixels.data(), image.width * 4) != 0;
}

}  // namespace Content
