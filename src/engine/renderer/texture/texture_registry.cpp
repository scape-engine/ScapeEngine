#include "texture_registry.h"

#include "engine/content/cache/image_cache.h"
#include "engine/core/logger.h"

TextureRegistry& TextureRegistry::Instance() {
  static TextureRegistry instance;
  return instance;
}

TextureId TextureRegistry::Acquire(const std::string& key, TextureType type,
                                   uint64_t sampler_flags) {
  if (key.empty())
    return INVALID_TEXTURE;

  std::scoped_lock lock(mutex_);

  const std::string id_key = std::to_string(static_cast<int>(type)) + ":" + key;
  if (auto it = ids_.find(id_key); it != ids_.end())
    return it->second;

  const Content::ImageData& image = Content::ImageCache::Instance().Get(key);
  auto texture = Texture::CreateArray({image}, type, sampler_flags);
  if (!texture) {
    // Remembered as missing, to avoid repeated upload attempts
    ids_[id_key] = INVALID_TEXTURE;
    return INVALID_TEXTURE;
  }

  const TextureId id = next_id_++;
  textures_[id] = std::move(texture);
  ids_[id_key] = id;

  Logger::getInstance().Log(
      LogLevel::Debug,
      "[TextureRegistry] Uploaded '" + key + "' with id " + std::to_string(id));
  return id;
}

TextureId TextureRegistry::AcquireArray(const std::vector<std::string>& keys,
                                        TextureType type,
                                        uint64_t sampler_flags) {
  if (keys.empty())
    return INVALID_TEXTURE;

  std::scoped_lock lock(mutex_);

  std::string id_key = std::to_string(static_cast<int>(type)) + ":udim:";
  for (const std::string& key : keys) {
    id_key += std::to_string(key.size());
    id_key += ':';
    id_key += key;
    id_key += ';';
  }
  if (auto it = ids_.find(id_key); it != ids_.end())
    return it->second;

  auto& cache = Content::ImageCache::Instance();
  std::vector<const Content::ImageData*> tile_images(keys.size(), nullptr);
  const Content::ImageData* first = nullptr;
  for (size_t i = 0; i < keys.size(); ++i) {
    if (keys[i].empty())
      continue;
    const Content::ImageData& image = cache.Get(keys[i]);
    if (!image.Valid())
      continue;
    tile_images[i] = &image;
    if (!first)
      first = &image;
  }

  if (!first) {
    ids_[id_key] = INVALID_TEXTURE;
    return INVALID_TEXTURE;
  }

  Content::ImageData missing;
  missing.width = first->width;
  missing.height = first->height;
  missing.format = first->format;
  missing.pixels.resize(first->pixels.size());

  std::vector<Content::ImageData> layers;
  layers.reserve(keys.size());
  for (const Content::ImageData* image : tile_images) {
    if (!image) {
      layers.push_back(missing);
      continue;
    }
    if (image->width != first->width || image->height != first->height ||
        image->format != first->format) {
      Logger::getInstance().Log(
          LogLevel::Error,
          "[TextureRegistry] UDIM tiles must have matching dimensions and "
          "format");
      ids_[id_key] = INVALID_TEXTURE;
      return INVALID_TEXTURE;
    }
    layers.push_back(*image);
  }

  auto texture = Texture::CreateArray(layers, type, sampler_flags);
  if (!texture) {
    ids_[id_key] = INVALID_TEXTURE;
    return INVALID_TEXTURE;
  }

  const TextureId id = next_id_++;
  textures_[id] = std::move(texture);
  ids_[id_key] = id;
  return id;
}

bgfx::TextureHandle TextureRegistry::FallbackArray(TextureType type) {
  std::scoped_lock lock(mutex_);
  const int type_key = static_cast<int>(type);
  if (auto it = fallback_ids_.find(type_key); it != fallback_ids_.end()) {
    auto texture_it = textures_.find(it->second);
    if (texture_it != textures_.end())
      return texture_it->second->Handle();
  }

  Content::ImageData image;
  image.width = 1;
  image.height = 1;
  image.format = Content::ImageFormat::RGBA8;
  image.pixels = {255, 255, 255, 255};
  if (type == TextureType::NORMAL)
    image.pixels = {128, 128, 255, 255};
  auto texture = Texture::CreateArray({image}, type);
  if (!texture)
    return BGFX_INVALID_HANDLE;

  const TextureId id = next_id_++;
  bgfx::TextureHandle handle = texture->Handle();
  textures_[id] = std::move(texture);
  fallback_ids_[type_key] = id;
  return handle;
}

TextureId TextureRegistry::CreateStorage(uint16_t width, uint16_t height,
                                         uint16_t layers,
                                         bgfx::TextureFormat::Enum format,
                                         uint64_t sampler_flags) {
  auto texture =
      Texture::CreateStorage(width, height, layers, format, sampler_flags);
  if (!texture)
    return INVALID_TEXTURE;

  std::scoped_lock lock(mutex_);
  const TextureId id = next_id_++;
  textures_[id] = std::move(texture);
  return id;
}

void TextureRegistry::Release(TextureId id) {
  std::scoped_lock lock(mutex_);
  textures_.erase(id);  // the shared pointer destroys the GPU handle
}

bgfx::TextureHandle TextureRegistry::Get(TextureId id) const {
  std::scoped_lock lock(mutex_);

  auto it = textures_.find(id);
  if (it == textures_.end()) {
    bgfx::TextureHandle invalid = BGFX_INVALID_HANDLE;
    return invalid;
  }
  return it->second->Handle();
}

void TextureRegistry::Clear() {
  std::scoped_lock lock(mutex_);

  textures_.clear();  // shared pointers destroy the GPU handles
  ids_.clear();
  fallback_ids_.clear();
  next_id_ = 1;
}
