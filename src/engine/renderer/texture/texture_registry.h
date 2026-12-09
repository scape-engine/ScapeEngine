#ifndef TEXTURE_REGISTRY_H
#define TEXTURE_REGISTRY_H

#include <bgfx/bgfx.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/renderer/texture/texture2d.h"

using TextureId = uint32_t;
constexpr TextureId INVALID_TEXTURE = 0;

// GPU textures by handle. Images come from Content::ImageCache (decoded
// once); each image is uploaded once per texture type, since the type decides
// the color space (e.g. the same file as sRGB albedo or linear mask)
class TextureRegistry {
public:
  static TextureRegistry& Instance();

  // Texture of an image cache key (file path or embedded key), uploaded on
  // first use. INVALID_TEXTURE if the key is empty or the image can't load
  TextureId Acquire(const std::string& key, TextureType type,
                    uint64_t sampler_flags = BGFX_SAMPLER_NONE);

  // Acquires a 2D array, with layer zero representing UDIM 1001. Empty keys
  // represent missing layers and use the channel's neutral value.
  TextureId AcquireArray(const std::vector<std::string>& tile_keys,
                         TextureType type,
                         uint64_t sampler_flags = BGFX_SAMPLER_NONE);

  // A one-layer array fallback compatible with standard-material samplers.
  bgfx::TextureHandle FallbackArray(TextureType type);

  // A texture made at runtime for compute shaders to write (see
  // Texture::CreateStorage), owned by whoever made it: Release it when done.
  // INVALID_TEXTURE if it can't be made
  TextureId CreateStorage(uint16_t width, uint16_t height, uint16_t layers,
                          bgfx::TextureFormat::Enum format,
                          uint64_t sampler_flags = BGFX_SAMPLER_NONE);
  void Release(TextureId id);

  // GPU handle, invalid for unknown ids
  bgfx::TextureHandle Get(TextureId id) const;

  // TODO: ref counting and unloading, per-texture sampler state
  void Clear();

private:
  TextureRegistry() = default;

  mutable std::mutex mutex_;
  std::unordered_map<TextureId, std::shared_ptr<Texture>> textures_;
  std::unordered_map<std::string, TextureId> ids_;  // "type:key" -> id
  std::unordered_map<int, TextureId> fallback_ids_;
  TextureId next_id_{1};
};

#endif  // TEXTURE_REGISTRY_H
