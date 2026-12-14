#ifndef TEXTURE_ARRAY_LOADER_H
#define TEXTURE_ARRAY_LOADER_H

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "engine/content/image_data.h"

namespace Content {

// A texture array asset (.texarray): images that become one array texture,
// a layer each in order (terrain tiles: layer i is tile i). Each layer is an
// image file or a file ImageLoader makes (a .texture graph), project-
// relative; one of another size is resized to the array's
struct TextureArray {
  int width = 512;
  int height = 512;
  std::vector<std::string> layers;
  // How it goes to the GPU (ImageData::compression, use_mips)
  Compression compression = Compression::None;
  bool mips = true;

  bool operator==(const TextureArray&) const = default;
};

nlohmann::json WriteTextureArray(const TextureArray& array);
// False when it isn't a texture array's; missing values keep the defaults
bool ReadTextureArray(const nlohmann::json& in, TextureArray& array);
bool LoadTextureArray(const std::filesystem::path& file, TextureArray& array,
                      std::string& error);
bool SaveTextureArray(const std::filesystem::path& file,
                      const TextureArray& array, std::string& error);

// Layer `layer`'s image (under `root`) at the array's size, RGBA8; invalid,
// with `error` saying why, when it has no file, can't load or isn't 8-bit
ImageData LoadArrayLayer(const TextureArray& array, size_t layer,
                         const std::filesystem::path& root,
                         std::string& error);

// An RGBA8 image at another size (stb_image_resize2, linear)
ImageData ResizeImage(const ImageData& image, int width, int height);
// An RGBA8 image written as a PNG
bool SavePng(const ImageData& image, const std::filesystem::path& file);

}  // namespace Content

#endif  // TEXTURE_ARRAY_LOADER_H
