#include "image_loader.h"

#include <unordered_map>

#include <bimg/decode.h>
#include <nlohmann/json.hpp>
#include <bx/allocator.h>
#include <bx/math.h>
#include <stb/stb_image.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/logger.h"

namespace Content {

namespace {

// stb may be built without failure strings
std::string FailureReason() {
  const char* reason = stbi_failure_reason();
  return reason ? reason : "unknown error";
}

ImageData FromRGBA8(stbi_uc* pixels, int width, int height) {
  ImageData image;
  image.width = static_cast<uint16_t>(width);
  image.height = static_cast<uint16_t>(height);
  image.format = ImageFormat::RGBA8;

  const size_t size = size_t(width) * size_t(height) * 4;
  image.pixels.resize(size);
  memcpy(image.pixels.data(), pixels, size);
  return image;
}

// RGBA16F: filterable on every backend, unlike RGBA32F
ImageData FromRGBA32F(float* pixels, int width, int height) {
  ImageData image;
  image.width = static_cast<uint16_t>(width);
  image.height = static_cast<uint16_t>(height);
  image.format = ImageFormat::RGBA16F;

  const size_t count = size_t(width) * size_t(height) * 4;
  image.pixels.resize(count * sizeof(uint16_t));
  uint16_t* halfs = reinterpret_cast<uint16_t*>(image.pixels.data());
  for (size_t i = 0; i < count; ++i) {
    halfs[i] = bx::halfFromFloat(pixels[i]);
  }
  return image;
}

// What stb can't read (DDS, KTX), decoded by bimg to RGBA8 with the file's
// mips when they reach 1 x 1
// TODO: keep compressed formats on the GPU
ImageData FromContainer(const std::string& file) {
  std::ifstream in(file, std::ios::binary);
  const std::vector<char> bytes((std::istreambuf_iterator<char>(in)),
                                std::istreambuf_iterator<char>());
  if (bytes.empty())
    return {};
  // The file's own mip count: the RGBA8 copy below always has a full chain,
  // its levels past the file's left unwritten
  bimg::ImageContainer header;
  if (!bimg::imageParse(header, bytes.data(), uint32_t(bytes.size())))
    return {};
  bx::DefaultAllocator allocator;
  bimg::ImageContainer* container =
      bimg::imageParse(&allocator, bytes.data(), uint32_t(bytes.size()),
                       bimg::TextureFormat::RGBA8);
  if (!container)
    return {};
  ImageData image;
  if (container->m_depth == 1 && container->m_numLayers == 1 &&
      !container->m_cubeMap) {
    image = FromRGBA8(static_cast<stbi_uc*>(container->m_data),
                      container->m_width, container->m_height);
    uint8_t full = 1;
    while ((std::max(container->m_width, container->m_height) >> full) > 0)
      ++full;
    const auto* data = static_cast<const uint8_t*>(container->m_data);
    if (header.m_numMips == full && container->m_numMips == full)
      image.mips.assign(data + image.pixels.size(), data + container->m_size);
  }
  bimg::imageFree(container);
  return image;
}

}  // namespace

static std::unordered_map<std::string, ImageLoader::Maker>& _Makers() {
  static std::unordered_map<std::string, ImageLoader::Maker> makers;
  return makers;
}

void ImageLoader::SetMaker(const std::string& extension, Maker maker) {
  _Makers()[extension] = std::move(maker);
}

ImageData ImageLoader::LoadFile(const std::filesystem::path& path, bool hdr) {
  if (const auto it = _Makers().find(path.extension().string());
      it != _Makers().end())
    return it->second(path);
  int width{}, height{}, channels{};
  const std::string file = path.string();

  ImageData image;
  if (hdr) {
    float* pixels = stbi_loadf(file.c_str(), &width, &height, &channels, 4);
    if (pixels) {
      image = FromRGBA32F(pixels, width, height);
      stbi_image_free(pixels);
    }
  } else {
    stbi_uc* pixels = stbi_load(file.c_str(), &width, &height, &channels, 4);
    if (pixels) {
      image = FromRGBA8(pixels, width, height);
      stbi_image_free(pixels);
    } else {
      image = FromContainer(file);
    }
  }

  if (!image.Valid()) {
    Logger::getInstance().Log(LogLevel::Error,
                              "[ImageLoader] Failed to load '" + file +
                                  "': " + FailureReason());
    return image;
  }
  const ImageSettings settings = ReadImageSettings(path);
  image.compression = settings.compression;
  image.use_mips = settings.mips;
  return image;
}

namespace {

// A .meta's text split at its header ("guid: ...", "---") and the rest
std::pair<std::string, std::string> _MetaParts(const std::string& text) {
  const size_t separator = text.find("---");
  if (separator == std::string::npos)
    return {std::string(), text};
  const size_t body = text.find('\n', separator);
  if (body == std::string::npos)
    return {text + "\n", std::string()};
  return {text.substr(0, body + 1), text.substr(body + 1)};
}

std::filesystem::path _MetaOf(const std::filesystem::path& image) {
  std::filesystem::path meta = image;
  meta += ".meta";
  return meta;
}

}  // namespace

ImageSettings ReadImageSettings(const std::filesystem::path& image) {
  ImageSettings settings;
  std::ifstream in(_MetaOf(image), std::ios::binary);
  if (!in)
    return settings;
  const std::string text((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  const nlohmann::json body =
      nlohmann::json::parse(_MetaParts(text).second, nullptr, false);
  if (!body.is_object())
    return settings;
  settings.compression =
      CompressionNamed(body.value("compression", std::string("None")));
  settings.mips = body.value("mips", true);
  return settings;
}

bool WriteImageSettings(const std::filesystem::path& image,
                        const ImageSettings& settings) {
  std::string text;
  if (std::ifstream in(_MetaOf(image), std::ios::binary); in)
    text.assign(std::istreambuf_iterator<char>(in),
                std::istreambuf_iterator<char>());
  auto [header, rest] = _MetaParts(text);
  nlohmann::json body = nlohmann::json::parse(rest, nullptr, false);
  if (!body.is_object())
    body = nlohmann::json::object();
  body["compression"] =
      kCompressionNames[static_cast<int>(settings.compression)];
  body["mips"] = settings.mips;
  std::ofstream out(_MetaOf(image), std::ios::binary);
  out << header << body.dump(4);
  return bool(out);
}

ImageData ImageLoader::LoadMemory(const void* data, size_t size) {
  int width{}, height{}, channels{};
  stbi_uc* pixels =
      stbi_load_from_memory(static_cast<const stbi_uc*>(data), int(size),
                            &width, &height, &channels, 4);
  if (!pixels) {
    Logger::getInstance().Log(
        LogLevel::Error,
        "[ImageLoader] Failed to decode image: " + FailureReason());
    return {};
  }

  ImageData image = FromRGBA8(pixels, width, height);
  stbi_image_free(pixels);
  return image;
}

}  // namespace Content
