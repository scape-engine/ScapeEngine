#include "texture2d.h"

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

// The image followed by its mips down to 1 x 1, each a box filter of the one
// before (odd edges repeat their last texel), as bgfx takes a mip chain;
// averaged as stored, sRGB too
static std::vector<uint8_t> WithMips(const Content::ImageData& image,
                                     uint32_t texel) {
  std::vector<uint8_t> chain(image.pixels);
  uint32_t width = image.width, height = image.height;
  size_t from = 0;
  while (width > 1 || height > 1) {
    const uint32_t w = std::max(width / 2, 1u), h = std::max(height / 2, 1u);
    const size_t to = chain.size();
    chain.resize(to + size_t(w) * h * texel);
    for (uint32_t y = 0; y < h; ++y)
      for (uint32_t x = 0; x < w; ++x)
        for (uint32_t c = 0; c < texel; ++c) {
          uint32_t sum = 0;
          for (uint32_t dy = 0; dy < 2; ++dy)
            for (uint32_t dx = 0; dx < 2; ++dx) {
              const uint32_t sx = std::min(x * 2 + dx, width - 1);
              const uint32_t sy = std::min(y * 2 + dy, height - 1);
              sum += chain[from + (size_t(sy) * width + sx) * texel + c];
            }
          chain[to + (size_t(y) * w + x) * texel + c] = uint8_t((sum + 2) / 4);
        }
    from = to;
    width = w;
    height = h;
  }
  return chain;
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
                                         uint64_t sampler_flags) {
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

  // TODO: mips of HDR images and cube maps
  bgfx::TextureHandle handle = BGFX_INVALID_HANDLE;
  const auto memory = [&] {
    return bgfx::copy(image.pixels.data(), uint32_t(image.pixels.size()));
  };
  if (image.faces == 6) {
    if (image.width == image.height)
      handle = bgfx::createTextureCube(image.width, false, 1, format, flags,
                                       memory());
  } else if (hdr) {
    // BC6H when its asset asks and the renderer can
    std::vector<uint8_t> blocks = image.pixels;
    if (Content::CompressionForHalf(image.compression) &&
        CompressChain(blocks, image.width, image.height, 1, 1,
                      image.compression))
      handle = bgfx::createTexture2D(
          image.width, image.height, false, 1,
          CompressedFormat(image.compression), flags,
          bgfx::copy(blocks.data(), uint32_t(blocks.size())));
    else
      handle = bgfx::createTexture2D(image.width, image.height, false, 1,
                                     format, flags, memory());
  } else {
    // Mips, so a texture seen small averages rather than skips texels: the
    // file's own when it has them; none when its asset says so
    std::vector<uint8_t> chain;
    int levels = 1;
    if (!image.use_mips) {
      chain = image.pixels;
    } else {
      while ((std::max(image.width, image.height) >> levels) > 0)
        ++levels;
      if (image.mips.empty()) {
        chain = WithMips(image, r8 ? 1 : 4);
      } else {
        chain = image.pixels;
        chain.insert(chain.end(), image.mips.begin(), image.mips.end());
      }
    }
    // Block compressed when its asset asks and the renderer can
    bgfx::TextureFormat::Enum upload = format;
    if (!r8 && !Content::CompressionForHalf(image.compression) &&
        CompressChain(chain, image.width, image.height, levels, 1,
                      image.compression))
      upload = CompressedFormat(image.compression);
    handle = bgfx::createTexture2D(
        image.width, image.height, image.use_mips, 1, upload, flags,
        bgfx::copy(chain.data(), uint32_t(chain.size())));
  }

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