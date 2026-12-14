// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <filesystem>
#include <iostream>

#include <bgfx/bgfx.h>

#include "engine/content/io/json.h"
#include "engine/content/loaders/image_loader.h"
#include "engine/content/loaders/texture_array_loader.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/graph/node_types.h"
#include "engine/pcg/texture/texture_graph.h"
#include "engine/renderer/material/terrain_material.h"

namespace Tests {

namespace {

Content::ImageData _Flat(int width, int height, glm::u8vec4 colour) {
  Content::ImageData image;
  image.width = static_cast<uint16_t>(width);
  image.height = static_cast<uint16_t>(height);
  for (int i = 0; i < width * height; ++i)
    image.pixels.insert(image.pixels.end(), &colour.x, &colour.x + 4);
  return image;
}

glm::u8vec4 _Pixel(const Content::ImageData& image, int x, int y) {
  const uint8_t* p = &image.pixels[(size_t(y) * image.width + x) * 4];
  return {p[0], p[1], p[2], p[3]};
}

}  // namespace

// A texture array's file round trip; its layers loaded at its size (an
// image file resized, a .texture graph made, an empty layer none); terrain
// tiles read from an array as from the same images given one by one.
// After TestTextureGraph: the .texture maker
void TestTextureArray() {
  const std::filesystem::path root = std::filesystem::temp_directory_path();
  const std::filesystem::path folder = root / "test_texture_array";
  std::filesystem::create_directories(folder);
  assert(Content::SavePng(_Flat(4, 4, {0, 255, 0, 128}), folder / "a.png"));
  assert(Content::SavePng(_Flat(8, 8, {0, 0, 255, 255}), folder / "b.png"));
  assert(Content::SavePng(_Flat(4, 4, {200, 100, 50, 255}),
                          folder / "c.png"));

  // A graph reading c.png (under the graph root)
  {
    PCG::ProgramGraph graph;
    auto& sample = PCG::NodeTypeDB::Instance().AddNode(
        graph, static_cast<uint32_t>(PCG::NodeTypeID::ImageSample));
    sample.params[0] = std::string("c.png");
    const uint32_t from = sample.id;
    auto& out = PCG::NodeTypeDB::Instance().AddNode(
        graph, static_cast<uint32_t>(PCG::NodeTypeID::OutputColour));
    graph.Connect({from, 0}, {out.id, 0});
    PCG::TextureGraph::SetRoot(folder);
    PCG::TextureGraph::Asset asset;
    asset.width = asset.height = 2;
    asset.graph = PCG::GraphSerializer::ToJson(graph);
    assert(Content::WriteJsonFile((folder / "copy.texture").string(),
                                  PCG::TextureGraph::Write(asset)));
  }

  Content::TextureArray array;
  array.width = array.height = 4;
  array.layers = {"test_texture_array/a.png", "", "test_texture_array/b.png",
                  "test_texture_array/copy.texture",
                  "test_texture_array/missing.png"};
  Content::TextureArray read;
  assert(Content::ReadTextureArray(Content::WriteTextureArray(array), read) &&
         read == array);
  assert(!Content::ReadTextureArray({{"graph", {}}}, read));
  std::string error;
  assert(Content::SaveTextureArray(folder / "tiles.texarray", array, error));
  assert(Content::LoadTextureArray(folder / "tiles.texarray", read, error) &&
         read == array);

  const Content::ImageData a = Content::LoadArrayLayer(array, 0, root, error);
  assert(a.width == 4 && _Pixel(a, 2, 2) == glm::u8vec4(0, 255, 0, 128));
  assert(!Content::LoadArrayLayer(array, 1, root, error).Valid() &&
         error.empty());
  // Resized to the array's size
  const Content::ImageData b = Content::LoadArrayLayer(array, 2, root, error);
  assert(b.width == 4 && b.height == 4 &&
         _Pixel(b, 3, 1) == glm::u8vec4(0, 0, 255, 255));
  // Made at 2 x 2, resized
  const Content::ImageData copy =
      Content::LoadArrayLayer(array, 3, root, error);
  assert(copy.width == 4 && _Pixel(copy, 0, 3) == glm::u8vec4(200, 100, 50, 255));
  assert(error.empty());
  assert(!Content::LoadArrayLayer(array, 4, root, error).Valid() &&
         !error.empty());
  // Extracted, the same
  assert(Content::SavePng(b, folder / "extracted.png"));
  const Content::ImageData extracted =
      Content::ImageLoader::LoadFile(folder / "extracted.png");
  assert(extracted.pixels == b.pixels);

  // Terrain tiles: tiles 0 and 2 from an array, then from loose files
  error.clear();
  bgfx::Init init;
  init.type = bgfx::RendererType::Noop;
  assert(bgfx::init(init));
  {
    Content::TextureArray tiles;
    tiles.width = tiles.height = 4;
    tiles.layers = {"test_texture_array/a.png", "",
                    "test_texture_array/c.png"};
    assert(Content::SaveTextureArray(folder / "terrain.texarray", tiles,
                                     error));
    TerrainMaterialData from_array, loose;
    from_array.tile_array = "test_texture_array/terrain.texarray";
    loose.tile_images[0] = "test_texture_array/a.png";
    loose.tile_images[2] = "test_texture_array/c.png";
    TerrainTileImages x = TerrainMaterial::LoadTileImages(from_array, root,
                                                          error);
    TerrainTileImages y = TerrainMaterial::LoadTileImages(loose, root, error);
    assert(error.empty());
    assert(x.loaded == y.loaded && x.loaded[0] && !x.loaded[1] &&
           x.loaded[2] && x.average == y.average);
    bgfx::destroy(x.texture);
    bgfx::destroy(y.texture);
  }
  bgfx::shutdown();
  std::filesystem::remove_all(folder);
  std::cout << "Texture arrays: OK" << std::endl;
}

}  // namespace Tests
