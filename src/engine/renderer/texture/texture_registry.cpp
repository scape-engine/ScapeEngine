#include "texture_registry.h"

#include <utility>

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

  auto texture = Texture::Create(Content::ImageCache::Instance().Get(key), type,
                                 sampler_flags);
  if (!texture) {
    // Remembered as missing, to avoid repeated upload attempts
    ids_[id_key] = INVALID_TEXTURE;
    return INVALID_TEXTURE;
  }

  const TextureId id = next_id_++;
  textures_[id] = std::move(texture);
  ids_[id_key] = id;
  sources_[id] = {key, type, sampler_flags};

  Logger::getInstance().Log(
      LogLevel::Debug,
      "[TextureRegistry] Uploaded '" + key + "' with id " + std::to_string(id));
  return id;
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
  sources_.erase(id);
  // Its keys forgotten too, so acquiring one again uploads it again
  std::erase_if(ids_, [id](const auto& entry) { return entry.second == id; });
}

void TextureRegistry::Reload(const std::filesystem::path& file) {
  std::scoped_lock lock(mutex_);
  ++reloads_;
  const std::filesystem::path wanted = file.lexically_normal();
  bool evicted = false;
  for (auto& [id, source] : sources_) {
    if (std::filesystem::path(source.key).lexically_normal() != wanted)
      continue;
    if (!std::exchange(evicted, true))
      Content::ImageCache::Instance().Evict(source.key);
    if (auto texture =
            Texture::Create(Content::ImageCache::Instance().Get(source.key),
                            source.type, source.sampler_flags))
      textures_[id] = std::move(texture);
  }
}

void TextureRegistry::Show(const std::filesystem::path& file,
                           const Content::ImageData& image) {
  std::scoped_lock lock(mutex_);
  const std::filesystem::path wanted = file.lexically_normal();
  for (auto& [id, source] : sources_) {
    if (std::filesystem::path(source.key).lexically_normal() != wanted)
      continue;
    if (auto texture =
            Texture::Create(image, source.type, source.sampler_flags))
      textures_[id] = std::move(texture);
  }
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

uint16_t TextureRegistry::Width(TextureId id) const {
  std::scoped_lock lock(mutex_);
  auto it = textures_.find(id);
  return it == textures_.end() ? 0 : it->second->Width();
}

void TextureRegistry::Clear() {
  std::scoped_lock lock(mutex_);

  textures_.clear();  // shared pointers destroy the GPU handles
  ids_.clear();
  sources_.clear();
  next_id_ = 1;
}
