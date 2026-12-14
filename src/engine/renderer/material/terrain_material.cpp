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

// An RGBA8 image's mean colour, as HSV
static glm::vec3 _MeanHsv(const Content::ImageData& image) {
  glm::dvec3 sum(0.0);
  for (size_t t = 0; t < image.pixels.size(); t += 4)
    sum += glm::dvec3(_RgbToHsv(glm::vec3(image.pixels[t], image.pixels[t + 1],
                                          image.pixels[t + 2]) /
                                255.0f));
  return glm::vec3(sum / double(image.pixels.size() / 4));
}

// A texture array asset's layers at its size, one per tile; false (with
// `error`) when it can't load
static bool _ArrayLayers(
    const std::string& file, const std::filesystem::path& root,
    Content::TextureArray& array,
    std::array<Content::ImageData, TerrainMaterialData::tile_count>& layers,
    std::string& error) {
  if (!Content::LoadTextureArray(root / file, array, error))
    return false;
  for (size_t i = 0; i < layers.size() && i < array.layers.size(); ++i)
    if (!array.layers[i].empty())
      layers[i] = Content::LoadArrayLayer(array, i, root, error);
  return true;
}

static bgfx::TextureHandle _CreateArray(
    std::array<Content::ImageData, TerrainMaterialData::tile_count>& layers,
    const Content::TextureArray& array, glm::u8vec4 fill) {
  return CreateImageArray(
      std::vector<Content::ImageData>(std::make_move_iterator(layers.begin()),
                                      std::make_move_iterator(layers.end())),
      array.width, array.height, fill, array.compression, array.mips);
}

void TerrainTileImages::Destroy() {
  for (bgfx::TextureHandle* handle : {&texture, &normals, &far, &far_normals})
    if (bgfx::isValid(*handle)) {
      bgfx::destroy(*handle);
      *handle = BGFX_INVALID_HANDLE;
    }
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
    images.average[i] = _MeanHsv(image);
    images.loaded[i] = true;
    layers[i] = std::move(image);
  }
  if (width == 0)
    width = height = 4;

  images.far_average = images.average;

  // Far colours: a missing layer is the near one at the far array's size
  if (!data.tile_far_array.empty()) {
    Content::TextureArray far;
    std::array<Content::ImageData, count> far_layers;
    if (_ArrayLayers(data.tile_far_array, root, far, far_layers, error)) {
      for (int i = 0; i < count; ++i) {
        if (!far_layers[i].Valid() && layers[i].Valid())
          far_layers[i] = Content::ResizeImage(layers[i], far.width, far.height);
        if (far_layers[i].Valid())
          images.far_average[i] = _MeanHsv(far_layers[i]);
      }
      images.far = _CreateArray(far_layers, far, glm::u8vec4(255, 255, 255, 128));
    }
  }
  // Normals: a missing layer is flat
  const auto normals = [&](const std::string& file) {
    Content::TextureArray array;
    std::array<Content::ImageData, count> normal_layers;
    if (file.empty() ||
        !_ArrayLayers(file, root, array, normal_layers, error))
      return bgfx::TextureHandle{bgfx::kInvalidHandle};
    return _CreateArray(normal_layers, array, glm::u8vec4(128, 128, 255, 255));
  };
  images.normals = normals(data.tile_normal_array);
  images.far_normals = normals(data.tile_far_normal_array);
  // Far normals only: flat near ones
  if (!bgfx::isValid(images.normals) && bgfx::isValid(images.far_normals))
    images.normals = CreateImageArray(std::vector<Content::ImageData>(count),
                                      4, 4, glm::u8vec4(128, 128, 255, 255));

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
  glm::vec4 texels[4][count];
  for (int i = 0; i < count; ++i) {
    texels[0][i] = glm::vec4(
        _RgbToHsv(glm::clamp(data.tile_colours[i], 0.0f, 1.0f)),
        data.height_offset[i]);
    texels[1][i] = glm::vec4(images.average[i], data.height_scale[i]);
    texels[2][i] = glm::vec4(images.loaded[i] ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
    texels[3][i] = glm::vec4(images.far_average[i], data.height_scale[i]);
  }
  return bgfx::createTexture2D(
      count, 4, false, 1, bgfx::TextureFormat::RGBA32F,
      BGFX_SAMPLER_POINT | BGFX_SAMPLER_UVW_CLAMP,
      bgfx::copy(texels, sizeof(texels)));
}

Material TerrainMaterial::Build(const TerrainMaterialData& data,
                                bgfx::TextureHandle tile_constants,
                                const TerrainTileImages& images) {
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
      MaterialParam{
          graphics.CreateUniform("u_tileRepeat", bgfx::UniformType::Vec4),
          glm::vec4(std::max(data.tile_repeat, 0.01f),
                    std::max(data.far_repeat, 0.01f),
                    data.far_tiles ? data.far_start : 0.0f,
                    data.far_tiles ? data.far_end : 0.0f)},
      // No normal images: none read
      MaterialParam{
          graphics.CreateUniform("u_tileNormals", bgfx::UniformType::Vec4),
          glm::vec4(bgfx::isValid(images.normals) ? data.normal_strength : 0.0f,
                    data.green_down ? -1.0f : 1.0f, 0.0f, 0.0f)},
  };
  // The far ones default to the near ones; normals to flat
  const bgfx::TextureHandle far =
      bgfx::isValid(images.far) ? images.far : images.texture;
  const bgfx::TextureHandle far_normals = bgfx::isValid(images.far_normals)
                                              ? images.far_normals
                                              : images.normals;
  // Not registry textures: the fallbacks are the ones always bound
  material.textures = {
      MaterialTexture{
          graphics.CreateUniform("s_tileConstants", bgfx::UniformType::Sampler),
          0, INVALID_TEXTURE, tile_constants},
      MaterialTexture{
          graphics.CreateUniform("s_tileImages", bgfx::UniformType::Sampler),
          1, INVALID_TEXTURE, images.texture},
      MaterialTexture{
          graphics.CreateUniform("s_tileNormals", bgfx::UniformType::Sampler),
          2, INVALID_TEXTURE, images.normals},
      MaterialTexture{
          graphics.CreateUniform("s_tileFarImages", bgfx::UniformType::Sampler),
          3, INVALID_TEXTURE, far},
      MaterialTexture{
          graphics.CreateUniform("s_tileFarNormals", bgfx::UniformType::Sampler),
          4, INVALID_TEXTURE, far_normals},
  };
  return material;
}
