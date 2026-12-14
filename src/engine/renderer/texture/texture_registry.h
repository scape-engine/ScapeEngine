#ifndef TEXTURE_REGISTRY_H
#define TEXTURE_REGISTRY_H

#include <bgfx/bgfx.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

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

  // A texture made at runtime for compute shaders to write (see
  // Texture::CreateStorage), owned by whoever made it: Release it when done.
  // INVALID_TEXTURE if it can't be made
  TextureId CreateStorage(uint16_t width, uint16_t height, uint16_t layers,
                          bgfx::TextureFormat::Enum format,
                          uint64_t sampler_flags = BGFX_SAMPLER_NONE);
  // Destroys a texture; an acquired one is uploaded again on its next Acquire
  // (every holder of its id loses it)
  void Release(TextureId id);

  // The file changed (an editor saved it): every texture acquired from it
  // decoded and uploaded again in place, keeping its id, so materials using
  // it show the new one. Counts toward Reloads
  void Reload(const std::filesystem::path& file);
  // What was acquired from `file` shows `image` instead, until the next
  // Reload (an editor's unsaved edits). Not a reload: whoever reads the file
  // itself (terrain tiles) shows it once saved
  // TODO: terrain tiles too, read through the registry
  void Show(const std::filesystem::path& file, const Content::ImageData& image);
  // How many reloads so far: whoever reads image files itself (terrain
  // tiles) reads them again when it changes. Also counts up when background
  // compressions finish (see Update)
  uint64_t Reloads() const { return reloads_; }

  // Once a frame: textures uploaded uncompressed while their compression
  // was made in the background are made again from the cache once it's
  // done, and Reloads counts up so arrays (terrain tiles) are made again too
  void Update();

  // GPU handle, invalid for unknown ids
  bgfx::TextureHandle Get(TextureId id) const;
  // Width in texels, 0 for unknown ids
  uint16_t Width(TextureId id) const;

  // TODO: ref counting and unloading, per-texture sampler state
  void Clear();

private:
  TextureRegistry() = default;

  mutable std::mutex mutex_;
  std::unordered_map<TextureId, std::shared_ptr<Texture>> textures_;
  std::unordered_map<std::string, TextureId> ids_;  // "type:key" -> id
  // What each acquired texture was made from, to make it again
  struct Source {
    std::string key;
    TextureType type;
    uint64_t sampler_flags;
  };
  std::unordered_map<TextureId, Source> sources_;
  uint64_t reloads_ = 0;
  TextureId next_id_{1};
  // Uploaded uncompressed while compressed in the background
  std::unordered_set<TextureId> compressing_;
  uint64_t compressions_seen_ = 0;  // CompressionsDone at the last Update
};

#endif  // TEXTURE_REGISTRY_H
