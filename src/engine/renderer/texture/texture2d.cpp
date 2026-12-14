#include "texture2d.h"

#include "engine/renderer/texture/image_array.h"
#include "engine/renderer/texture/texture_encoding.h"

#include <algorithm>
#include <vector>


#include "engine/core/logger.h"

#include "engine/content/loaders/image_loader.h"

// TODO: texture2d should be using EngineContext

// Color textures are authored in sRGB and must be linearized when sampled
// (glTF 2.0 spec, Materials: base color and emissive textures are sRGB)
static bool IsSRGB(TextureType type) {
  return type == TextureType::ALBEDO || type == TextureType::EMISSIVE;
}

// Private constructors used to create textures with existing GPU handles
Texture::Texture(bgfx::TextureHandle handle_param, uint16_t width_param,
                 uint16_t height_param, TextureType type_param)
    : handle_(handle_param),
      width_(width_param),
      height_(height_param),
      type_(type_param) {}

// Destructor
Texture::~Texture() {
  if (bgfx::isValid(handle_))
    bgfx::destroy(handle_);
}

// Move constructor transfers ownership of GPU resources
Texture::Texture(Texture&& other) noexcept {
  *this = std::move(other);
}

// Move assignment transfers ownership, release existing resources
Texture& Texture::operator=(Texture&& other) noexcept {
  if (this != &other) {
    if (bgfx::isValid(handle_))
      bgfx::destroy(handle_);
    handle_ = other.handle_;
    width_ = other.width_;
    height_ = other.height_;
    type_ = other.type_;
    other.handle_ = {bgfx::kInvalidHandle};
  }
  return *this;
}

// Uploads a decoded image to the GPU
std::shared_ptr<Texture> Texture::Create(const Content::ImageData& image,
                                         TextureType type,
                                         uint64_t sampler_flags,
                                         bool* compressing) {
  if (!image.Valid())
    return {};

  const bool hdr = image.format == Content::ImageFormat::RGBA16F;
  const bool r8 = image.format == Content::ImageFormat::R8;
  const bgfx::TextureFormat::Enum format =
      hdr  ? bgfx::TextureFormat::RGBA16F
      : r8 ? bgfx::TextureFormat::R8
           : bgfx::TextureFormat::RGBA8;
  const uint64_t flags =
      sampler_flags |
      (IsSRGB(type) && !hdr && !r8 ? BGFX_TEXTURE_SRGB : 0ULL);

  // Each face (one, or a cube's six) followed by its mips, so a texture
  // seen small averages rather than skips texels: the file's own when it
  // has them; none when its asset says so
  const int faces = image.faces == 6 ? 6 : 1;
  bgfx::TextureHandle handle = BGFX_INVALID_HANDLE;
  if (faces == 6 && image.width != image.height) {
    Logger::getInstance().Log(LogLevel::Error,
                              "Texture2D: a cube map's faces must be square");
    return {};
  }
  const uint32_t channels = r8 ? 1 : 4;
  const size_t face_size = image.pixels.size() / faces;
  int levels = 1;
  while (image.use_mips &&
         (std::max(image.width, image.height) >> levels) > 0)
    ++levels;
  std::vector<uint8_t> chain;
  for (int f = 0; f < faces; ++f) {
    std::vector<uint8_t> face(image.pixels.begin() + f * face_size,
                              image.pixels.begin() + (f + 1) * face_size);
    if (!image.use_mips) {
      chain.insert(chain.end(), face.begin(), face.end());
    } else if (faces == 1 && !image.mips.empty()) {
      chain = std::move(face);
      chain.insert(chain.end(), image.mips.begin(), image.mips.end());
    } else {
      const std::vector<uint8_t> mipped =
          MipChain(std::move(face), image.width, image.height, channels, hdr);
      chain.insert(chain.end(), mipped.begin(), mipped.end());
    }
  }
  // Block compressed when its asset asks, it fits its texels and the
  // renderer can
  bgfx::TextureFormat::Enum upload = format;
  if (!r8 && Content::CompressionForHalf(image.compression) == hdr &&
      CompressChain(chain, image.width, image.height, levels, faces,
                    image.compression, compressing))
    upload = CompressedFormat(image.compression);
  const bgfx::Memory* memory =
      bgfx::copy(chain.data(), uint32_t(chain.size()));
  handle = faces == 6 ? bgfx::createTextureCube(image.width, image.use_mips,
                                                1, upload, flags, memory)
                      : bgfx::createTexture2D(image.width, image.height,
                                              image.use_mips, 1, upload,
                                              flags, memory);

  if (!bgfx::isValid(handle)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "Texture2D: texture creation failed");
    return {};
  }

  return std::shared_ptr<Texture>(
      new Texture(handle, image.width, image.height, type));
}

std::shared_ptr<Texture> Texture::CreateStorage(
    uint16_t width, uint16_t height, uint16_t layers,
    bgfx::TextureFormat::Enum format, uint64_t sampler_flags) {
  bgfx::TextureHandle handle = bgfx::createTexture2D(
      width, height, false, layers, format,
      BGFX_TEXTURE_COMPUTE_WRITE | sampler_flags);
  if (!bgfx::isValid(handle)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "Texture2D: storage texture creation failed");
    return {};
  }
  return std::shared_ptr<Texture>(
      new Texture(handle, width, height, TextureType::HDR));
}

// Method to load 2D texture from disk, uploads it to GPU
std::shared_ptr<Texture> Texture::Load2D(
    const std::filesystem::path& file, TextureType type,
    uint64_t sampler_flags /* = BGFX_SAMPLER_NONE */) {
  const Content::ImageData image =
      Content::ImageLoader::LoadFile(file, type == TextureType::HDR);

  auto texture = Create(image, type, sampler_flags);
  if (texture) {
    Logger::getInstance().Log(LogLevel::Debug, "Texture2D: uploaded '" +
                                                   file.filename().string() +
                                                   '\'');
  }
  return texture;
}

// TODO: this cache belongs to the content layer: migrate its callers (icons,
// texture assets) to Content::ImageCache + TextureRegistry

// Return singleton instance of TextureCache
TextureCache& TextureCache::Instance() {
  static TextureCache cache;
  return cache;
}

// Get texture from cache or load it if not found
std::shared_ptr<Texture> TextureCache::Get(const std::filesystem::path& file,
                                           TextureType type) {
  const std::string key = file.string();

  {
    std::scoped_lock lock(mtx_);
    if (auto it = map_.find(key); it != map_.end())
      return it->second;
  }

  // If not found in cache, load texture from disk
  auto texture = Texture::Load2D(file, type);
  if (texture) {
    std::scoped_lock lock(mtx_);
    map_.emplace(key, texture);
  }
  return texture;
}

// Clear the texture cache
void TextureCache::Clear() {
  std::scoped_lock lock(mtx_);
  map_.clear();  // shared pointer, handle destruction of GPU resources
                 // TODO: attach to resource manager
}