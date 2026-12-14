// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>

#include <bgfx/bgfx.h>
#include <bimg/bimg.h>
#include <bx/allocator.h>
#include <bx/math.h>

#include "engine/content/io/json.h"
#include "engine/content/loaders/image_loader.h"
#include "engine/content/loaders/texture_array_loader.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/graph/node_types.h"
#include "engine/pcg/texture/texture_graph.h"
#include "engine/renderer/material/terrain_material.h"
#include "engine/renderer/texture/image_array.h"
#include "engine/renderer/texture/texture_encoding.h"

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
  // Compressed level by level, two layers of 6 x 6 with their mips (6, 3,
  // 1): each level whole blocks, and decoded the colour it was
  {
    const int levels = 3;
    std::vector<uint8_t> chain;
    const glm::u8vec4 colours[2] = {{200, 40, 40, 255}, {40, 40, 200, 255}};
    for (const glm::u8vec4& colour : colours)
      for (int m = 0; m < levels; ++m) {
        const int side = m == 0 ? 6 : m == 1 ? 3 : 1;
        for (int t = 0; t < side * side; ++t)
          chain.insert(chain.end(), &colour.x, &colour.x + 4);
      }
    for (const auto compression :
         {Content::Compression::BC1, Content::Compression::BC3,
          Content::Compression::BC5}) {
      std::vector<uint8_t> packed = chain;
      assert(CompressChain(packed, 6, 6, levels, 2, compression));
      const auto format =
          bimg::TextureFormat::Enum(CompressedFormat(compression));
      const size_t block = bimg::imageGetSize(nullptr, 4, 4, 1, false, false,
                                              1, format);
      // 6 x 6: 4 blocks, 3 x 3 and 1 x 1: one each
      assert(packed.size() == 2 * 6 * block);
      static bx::DefaultAllocator allocator;
      std::vector<uint8_t> rgba(8 * 8 * 4);
      // The second layer's top level
      bimg::imageDecodeToRgba8(&allocator, rgba.data(),
                               packed.data() + 6 * block, 8, 8, 8 * 4, format);
      // BC5 keeps red and green
      const int channels = compression == Content::Compression::BC5 ? 2 : 3;
      for (int c = 0; c < channels; ++c)
        assert(std::abs(int(rgba[(5 * 8 + 5) * 4 + c]) - colours[1][c]) <= 8);
    }
    // Made once: the second time read from the cache, the same blocks
    const std::filesystem::path cache =
        std::filesystem::temp_directory_path() / "test_compression_cache";
    std::filesystem::remove_all(cache);
    SetCompressionCache(cache);
    std::vector<uint8_t> first = chain, second = chain;
    assert(CompressChain(first, 6, 6, levels, 2, Content::Compression::BC1));
    assert(std::distance(std::filesystem::directory_iterator(cache),
                         std::filesystem::directory_iterator()) == 1);
    // A cached file read back, not made again: one marked as such is kept
    const std::filesystem::path file =
        std::filesystem::directory_iterator(cache)->path();
    {
      std::vector<uint8_t> marked = first;
      marked[0] ^= 0xff;
      std::ofstream out(file, std::ios::binary);
      out.write(reinterpret_cast<const char*>(marked.data()),
                std::streamsize(marked.size()));
    }
    assert(CompressChain(second, 6, 6, levels, 2, Content::Compression::BC1));
    assert(second.size() == first.size() && second[0] == (first[0] ^ 0xff));
    // A cut-short file is made again
    std::filesystem::resize_file(file, 4);
    second = chain;
    assert(CompressChain(second, 6, 6, levels, 2, Content::Compression::BC1) &&
           second == first);

    // In the background: left as it is meanwhile, then read from the cache
    {
      std::vector<uint8_t> other = chain;
      other[0] = 7;
      const std::vector<uint8_t> before = other;
      const uint64_t done = CompressionsDone();
      bool queued = false;
      assert(!CompressChain(other, 6, 6, levels, 2,
                            Content::Compression::BC1, &queued) &&
             queued && other == before);
      WaitForCompressions();
      assert(CompressionsDone() == done + 1);
      queued = false;
      assert(CompressChain(other, 6, 6, levels, 2, Content::Compression::BC1,
                           &queued) &&
             !queued && other.size() == first.size());
    }
    // Pruned to a size: the longest unused go first
    {
      std::vector<std::filesystem::path> files;
      for (const auto& item : std::filesystem::directory_iterator(cache))
        files.push_back(item.path());
      assert(files.size() == 2);
      const auto now = std::filesystem::file_time_type::clock::now();
      std::filesystem::last_write_time(files[0], now - std::chrono::hours(1));
      std::filesystem::last_write_time(files[1], now);
      assert(PruneCompressionCache(0) == 0);  // no limit
      assert(PruneCompressionCache(std::filesystem::file_size(files[1])) ==
             1);
      assert(!std::filesystem::exists(files[0]) &&
             std::filesystem::exists(files[1]));
    }
    SetCompressionCache({});
    std::filesystem::remove_all(cache);

    // Mips of half floats and of each cube face: 2 x 2 of 1 and 3 is 2
    {
      std::vector<uint8_t> halves;
      for (const float v : {1.0f, 3.0f, 1.0f, 3.0f}) {
        const uint16_t h = bx::halfFromFloat(v);
        halves.insert(halves.end(), reinterpret_cast<const uint8_t*>(&h),
                      reinterpret_cast<const uint8_t*>(&h) + 2);
      }
      const std::vector<uint8_t> mipped = MipChain(halves, 2, 2, 1, true);
      assert(mipped.size() == 10);
      uint16_t top;
      std::memcpy(&top, &mipped[8], 2);
      assert(bx::halfToFloat(top) == 2.0f);
      // 3 x 1 bytes: odd edges repeat their last texel
      assert(MipChain({10, 20, 30}, 3, 1, 1, false) ==
             (std::vector<uint8_t>{10, 20, 30, 15}));
    }

    // BC6H from 16-bit floats past 1
    {
      std::vector<uint8_t> hdr;
      for (int t = 0; t < 8 * 8; ++t)
        for (const float v : {4.0f, 0.5f, 0.25f, 1.0f}) {
          const uint16_t h = bx::halfFromFloat(v);
          hdr.insert(hdr.end(), reinterpret_cast<const uint8_t*>(&h),
                     reinterpret_cast<const uint8_t*>(&h) + 2);
        }
      assert(CompressChain(hdr, 8, 8, 1, 1, Content::Compression::BC6H));
      assert(hdr.size() == 4 * 16);
      std::vector<float> back(8 * 8 * 4);
      static bx::DefaultAllocator allocator;
      bimg::imageDecodeToRgba32f(&allocator, back.data(), hdr.data(), 8, 8, 1,
                                 8 * 16, bimg::TextureFormat::BC6H);
      assert(std::abs(back[0] - 4.0f) < 0.1f &&
             std::abs(back[1] - 0.5f) < 0.05f);
      // Not for 8-bit texels, nor 8-bit compressions for halves
      std::vector<uint8_t> eight = chain;
      assert(!CompressChain(eight, 6, 6, levels, 2,
                            Content::Compression::BC6H));
    }

    std::vector<uint8_t> same = chain;
    assert(!CompressChain(same, 6, 6, levels, 2, Content::Compression::None) &&
           same == chain);
  }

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
  array.compression = Content::Compression::BC3;
  array.mips = false;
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

  // A texture asset's GPU settings round trip, and default for old files
  {
    PCG::TextureGraph::Asset asset, back;
    asset.graph = nlohmann::json::object();
    asset.compression = Content::Compression::BC5;
    asset.mips = false;
    assert(PCG::TextureGraph::Read(PCG::TextureGraph::Write(asset), back) &&
           back.compression == Content::Compression::BC5 && !back.mips);
    assert(PCG::TextureGraph::Read({{"graph", nlohmann::json::object()}},
                                   back) &&
           back.compression == Content::Compression::None && back.mips);
  }

  // An image file's settings in its .meta, the header kept; LoadFile reads
  // them
  {
    const std::filesystem::path image = folder / "a.png";
    {
      std::ofstream meta(folder / "a.png.meta", std::ios::binary);
      meta << "guid: 0123\n---\n{\"type\": \"Image\"}";
    }
    assert(Content::ReadImageSettings(image) == Content::ImageSettings{});
    const Content::ImageSettings settings{Content::Compression::BC3, false};
    assert(Content::WriteImageSettings(image, settings));
    assert(Content::ReadImageSettings(image) == settings);
    std::ifstream meta(folder / "a.png.meta", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(meta)),
                           std::istreambuf_iterator<char>());
    assert(text.rfind("guid: 0123\n---\n", 0) == 0 &&
           text.find("\"type\": \"Image\"") != std::string::npos);
    const Content::ImageData loaded = Content::ImageLoader::LoadFile(image);
    assert(loaded.compression == Content::Compression::BC3 &&
           !loaded.use_mips);
  }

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
    assert(!bgfx::isValid(x.normals) && !bgfx::isValid(x.far) &&
           x.far_average == x.average);
    x.Destroy();
    y.Destroy();

    // Normal and far arrays: a far layer missing is the near one
    Content::TextureArray far;
    far.width = far.height = 4;
    far.layers = {"test_texture_array/b.png"};
    assert(Content::SaveTextureArray(folder / "far.texarray", far, error));
    from_array.far_tiles = true;
    from_array.tile_far_array = "test_texture_array/far.texarray";
    from_array.tile_normal_array = "test_texture_array/far.texarray";
    TerrainTileImages z = TerrainMaterial::LoadTileImages(from_array, root,
                                                          error);
    assert(error.empty());
    assert(bgfx::isValid(z.far) && bgfx::isValid(z.normals) &&
           !bgfx::isValid(z.far_normals));
    // b.png is blue: hue 2/3
    assert(std::abs(z.far_average[0].x - 2.0f / 3.0f) < 1e-4f &&
           z.far_average[2] == z.average[2] && z.average == y.average);
    // Far normals only: flat near ones made
    from_array.tile_normal_array.clear();
    from_array.tile_far_normal_array = "test_texture_array/far.texarray";
    TerrainTileImages w = TerrainMaterial::LoadTileImages(from_array, root,
                                                          error);
    assert(bgfx::isValid(w.normals) && bgfx::isValid(w.far_normals));
    // Each tile's own files, of two sizes (the second resized to the first)
    TerrainMaterialData own = loose;
    own.far_tiles = true;
    own.tile_far_images[0] = "test_texture_array/b.png";
    own.tile_far_images[2] = "test_texture_array/a.png";
    own.tile_normal_images[1] = "test_texture_array/a.png";
    TerrainTileImages v = TerrainMaterial::LoadTileImages(own, root, error);
    assert(error.empty());
    assert(bgfx::isValid(v.far) && bgfx::isValid(v.normals) &&
           !bgfx::isValid(v.far_normals));
    assert(std::abs(v.far_average[0].x - 2.0f / 3.0f) < 1e-4f &&
           v.far_average[2] == v.average[0]);  // a.png, green
    // Far Tiles off: no far images loaded
    own.far_tiles = false;
    TerrainTileImages u = TerrainMaterial::LoadTileImages(own, root, error);
    assert(!bgfx::isValid(u.far) && u.far_average == u.average);
    z.Destroy();
    w.Destroy();
    v.Destroy();
    u.Destroy();
    assert(!bgfx::isValid(z.texture) && !bgfx::isValid(z.far));
  }
  bgfx::shutdown();
  std::filesystem::remove_all(folder);
  std::cout << "Texture arrays: OK" << std::endl;
}

}  // namespace Tests
