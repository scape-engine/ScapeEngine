#include "terrain_material.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <vector>

#include "engine/content/loaders/image_loader.h"
#include "engine/content/loaders/texture_array_loader.h"
#include "engine/context/engine_context.h"
#include "engine/renderer/graphics_renderer.h"
#include "engine/renderer/texture/image_array.h"

// As terrain_tiles.sh's TerrainRgbToHsv
static glm::vec3 _RgbToHsv(const glm::vec3& rgb) {
  const float hi = std::max(rgb.r, std::max(rgb.g, rgb.b));
  const float lo = std::min(rgb.r, std::min(rgb.g, rgb.b));
  const float delta = hi - lo;
  if (hi == 0.0f || delta == 0.0f)
    return {0.0f, hi == 0.0f ? 0.0f : delta / hi, hi};
  float h = rgb.r == hi   ? (rgb.g - rgb.b) / delta
            : rgb.g == hi ? (rgb.b - rgb.r) / delta + 2.0f
                          : (rgb.r - rgb.g) / delta + 4.0f;
  if (h < 0.0f)
    h += 6.0f;
  return {h / 6.0f, delta / hi, hi};
}

TerrainTileImages TerrainMaterial::LoadTileImages(
    const TerrainMaterialData& data, const std::filesystem::path& root,
    std::string& error) {
  constexpr int count = TerrainMaterialData::tile_count;
  TerrainTileImages images;
  std::array<Content::ImageData, count> layers;
  int width = 0, height = 0;
  Content::TextureArray array;
  const bool from_array =
      !data.tile_array.empty() &&
      Content::LoadTextureArray(root / data.tile_array, array, error);
  for (int i = 0; i < count; ++i) {
    Content::ImageData image;
    std::string path;
    if (from_array) {
      if (size_t(i) >= array.layers.size() || array.layers[i].empty())
        continue;
      path = (root / array.layers[i]).string();
      image = Content::LoadArrayLayer(array, i, root, error);
      if (!image.Valid())
        continue;
    } else {
      if (data.tile_images[i].empty())
        continue;
      path = (root / data.tile_images[i]).string();
      image = Content::ImageLoader::LoadFile(path);
      if (!image.Valid() || image.format != Content::ImageFormat::RGBA8) {
        error += "Can't load " + path + "\n";
        continue;
      }
    }
    if (width == 0) {
      width = image.width;
      height = image.height;
    } else if (image.width != width || image.height != height) {
      error += path + " is not " + std::to_string(width) + " x " +
               std::to_string(height) + "\n";
      continue;
    }
    // The mean colour, as HSV
    glm::dvec3 sum(0.0);
    for (size_t t = 0; t < image.pixels.size(); t += 4)
      sum += glm::dvec3(_RgbToHsv(glm::vec3(image.pixels[t], image.pixels[t + 1],
                                            image.pixels[t + 2]) /
                                  255.0f));
    images.average[i] = glm::vec3(sum / double(image.pixels.size() / 4));
    images.loaded[i] = true;
    layers[i] = std::move(image);
  }
  if (width == 0)
    width = height = 4;

  // Tiles without an image are white at mid height (the shader shows their
  // flat colour); colours are read as stored: the shader recolours them in
  // sRGB values
  images.texture = CreateImageArray(
      std::vector<Content::ImageData>(std::make_move_iterator(layers.begin()),
                                      std::make_move_iterator(layers.end())),
      width, height, glm::u8vec4(255, 255, 255, 128),
      from_array ? array.compression : Content::Compression::None,
      from_array ? array.mips : true);
  return images;
}

bgfx::TextureHandle TerrainMaterial::CreateTileConstants(
    const TerrainMaterialData& data, const TerrainTileImages& images) {
  constexpr int count = TerrainMaterialData::tile_count;
  glm::vec4 texels[3][count];
  for (int i = 0; i < count; ++i) {
    texels[0][i] = glm::vec4(
        _RgbToHsv(glm::clamp(data.tile_colours[i], 0.0f, 1.0f)),
        data.height_offset[i]);
    texels[1][i] = glm::vec4(images.average[i], data.height_scale[i]);
    texels[2][i] = glm::vec4(images.loaded[i] ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
  }
  return bgfx::createTexture2D(
      count, 3, false, 1, bgfx::TextureFormat::RGBA32F,
      BGFX_SAMPLER_POINT | BGFX_SAMPLER_UVW_CLAMP,
      bgfx::copy(texels, sizeof(texels)));
}

Material TerrainMaterial::Build(const TerrainMaterialData& data,
                                bgfx::TextureHandle tile_constants,
                                bgfx::TextureHandle tile_images) {
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());

  Material material;
  material.name = data.name;
  material.program = EngineContext::Shader().LoadProgram(
      "terrain_tiles", "vs_terrain_tiles.bin", "fs_terrain_tiles.bin");
  // Drawn in batches by DrawList (streamed regions sharing a MeshPool page)
  material.instanced_program = EngineContext::Shader().LoadProgram(
      "terrain_tiles_instanced", "vs_terrain_tiles_instanced.bin",
      "fs_terrain_tiles.bin");

  // Must match fs_terrain_tiles.sc
  material.params = {
      MaterialParam{
          graphics.CreateUniform("u_terrainParams", bgfx::UniformType::Vec4),
          glm::vec4(data.roughness, 0.0f, 0.0f, 0.0f)},
      MaterialParam{
          graphics.CreateUniform("u_tileNoise", bgfx::UniformType::Vec4),
          data.tile_noise},
  };
  // Not registry textures: the fallbacks are the ones always bound
  material.textures = {
      MaterialTexture{
          graphics.CreateUniform("s_tileConstants", bgfx::UniformType::Sampler),
          0, INVALID_TEXTURE, tile_constants},
      MaterialTexture{
          graphics.CreateUniform("s_tileImages", bgfx::UniformType::Sampler),
          1, INVALID_TEXTURE, tile_images},
  };
  return material;
}
