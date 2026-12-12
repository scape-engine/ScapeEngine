// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <cmath>
#include <filesystem>
#include <iostream>

#include "content_json.h"
#include "engine/content/io/json.h"
#include "engine/content/loaders/image_loader.h"
#include <bx/math.h>

#include "engine/math/colour_space.h"
#include "engine/math/gradient.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/graph/node_types.h"
#include "engine/pcg/texture/texture_graph.h"

namespace Tests {

using PCG::NodeTypeID;
using PCG::ProgramGraph;

// A node as an editor adds one: its ports and defaults
static ProgramGraph::Node& _Node(ProgramGraph& graph, NodeTypeID id) {
  return PCG::NodeTypeDB::Instance().AddNode(graph, static_cast<uint32_t>(id));
}

static glm::ivec4 _Pixel(const Content::ImageData& image, int x, int y) {
  const uint8_t* p = &image.pixels[(static_cast<size_t>(y) * image.width + x) * 4];
  return {p[0], p[1], p[2], p[3]};
}

static Content::ImageData _Bake(const ProgramGraph& graph, int width,
                                int height,
                                const PCG::TextureGraph::Inputs& inputs = {}) {
  Content::ImageData image;
  std::string error;
  const bool baked =
      PCG::TextureGraph::Bake(graph, width, height, inputs, image, error);
  if (!baked)
    std::cerr << "Bake: " << error << "\n";
  assert(baked && image.width == width && image.height == height);
  return image;
}

// Texture graphs: colour pins as four lanes, floats and colours linked
// either way, constants folded into colours, exposed inputs, the .texture
// asset loading as an image, and worldgen's layered texture as a node
void TestTextureGraph() {
  // A gradient between its stops, held past its ends
  Math::Gradient ramp;
  assert(Math::Evaluate(ramp, 0.5f) == glm::vec4(0.5f, 0.5f, 0.5f, 1.0f));
  assert(Math::Evaluate(ramp, -1.0f) == ramp.stops[0].colour);
  ramp.interpolation = Math::Gradient::Interpolation::Constant;
  assert(Math::Evaluate(ramp, 0.9f) == ramp.stops[0].colour);

  // X through a ramp: black to white across the image
  {
    ProgramGraph graph;
    auto& x = _Node(graph, NodeTypeID::InputX);
    auto& ramp_node = _Node(graph, NodeTypeID::ColourRamp);
    auto& out = _Node(graph, NodeTypeID::OutputColour);
    graph.Connect({x.id, 0}, {ramp_node.id, 0});
    graph.Connect({ramp_node.id, 0}, {out.id, 0});
    const Content::ImageData image = _Bake(graph, 4, 2);
    for (int px = 0; px < 4; ++px) {
      const int v = static_cast<int>(std::lround((px + 0.5f) / 4 * 255));
      assert(_Pixel(image, px, 1) == glm::ivec4(v, v, v, 255));
    }

    // Without an Output Colour: no texture
    graph.RemoveNode(out.id);
    Content::ImageData none;
    std::string error;
    assert(!PCG::TextureGraph::Bake(graph, 4, 2, {}, none, error) &&
           !error.empty());
  }

  // A float into a colour: grey, opaque. A colour into a float: its
  // luminance
  {
    ProgramGraph graph;
    auto& y = _Node(graph, NodeTypeID::InputY);
    auto& out = _Node(graph, NodeTypeID::OutputColour);
    graph.Connect({y.id, 0}, {out.id, 0});
    assert(_Pixel(_Bake(graph, 1, 2), 0, 0) == glm::ivec4(64, 64, 64, 255));

    ProgramGraph lum;
    auto& red = _Node(lum, NodeTypeID::RGB);
    red.params[0] = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
    auto& combine = _Node(lum, NodeTypeID::CombineColour);
    auto& to = _Node(lum, NodeTypeID::OutputColour);
    lum.Connect({red.id, 0}, {combine.id, 0});
    lum.Connect({combine.id, 0}, {to.id, 0});
    assert(_Pixel(_Bake(lum, 1, 1), 0, 0) == glm::ivec4(54, 0, 0, 255));
  }

  // A folded constant into a colour; colours left unlinked; a blend
  {
    ProgramGraph graph;
    auto& add = _Node(graph, NodeTypeID::Add);
    add.default_inputs = {0.25f, 0.25f};
    auto& out = _Node(graph, NodeTypeID::OutputColour);
    graph.Connect({add.id, 0}, {out.id, 0});
    assert(_Pixel(_Bake(graph, 1, 1), 0, 0) == glm::ivec4(128, 128, 128, 255));

    ProgramGraph mix;
    auto& blend = _Node(mix, NodeTypeID::MixColour);
    blend.params[0] = std::string("Multiply");
    blend.default_inputs[0] = 1.0f;
    blend.default_colours[1] = glm::vec4(0.5f, 1.0f, 0.2f, 1.0f);
    blend.default_colours[2] = glm::vec4(0.5f, 0.5f, 1.0f, 1.0f);
    auto& to = _Node(mix, NodeTypeID::OutputColour);
    mix.Connect({blend.id, 0}, {to.id, 0});
    assert(_Pixel(_Bake(mix, 1, 1), 0, 0) == glm::ivec4(64, 128, 51, 255));

    // Saved and read back: the same colours, params and gradients
    ramp.stops.push_back({0.3f, {0.1f, 0.2f, 0.3f, 0.4f}});
    auto& ramp_node = _Node(mix, NodeTypeID::ColourRamp);
    ramp_node.params[0] = ramp;
    ProgramGraph read;
    assert(PCG::GraphSerializer::FromJson(
        PCG::GraphSerializer::ToJson(mix), read));
    const auto& read_blend = read.GetNode(blend.id);
    assert(read_blend.default_colours == blend.default_colours &&
           read_blend.params == blend.params);
    assert(std::get<Math::Gradient>(read.GetNode(ramp_node.id).params[0]) ==
           ramp);
  }

  // An exposed colour: its own value, else the one given by name
  ProgramGraph tinted;
  {
    auto& tint = _Node(tinted, NodeTypeID::ColourInput);
    tint.params[0] = std::string("Tint");
    tint.params[1] = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
    auto& out = _Node(tinted, NodeTypeID::OutputColour);
    tinted.Connect({tint.id, 0}, {out.id, 0});
    assert(_Pixel(_Bake(tinted, 2, 2), 1, 1) == glm::ivec4(255, 0, 0, 255));
    assert(_Pixel(_Bake(tinted, 2, 2,
                        {{"Tint", glm::vec4(0.0f, 1.0f, 0.0f, 1.0f)}}),
                  0, 0) == glm::ivec4(0, 255, 0, 255));
  }

  // A .texture file loads as an image; one reading itself fails, no more
  Content::ImageLoader::SetMaker(".texture", PCG::TextureGraph::LoadFile);
  const std::filesystem::path folder =
      std::filesystem::temp_directory_path() / "test_texture_graph";
  std::filesystem::create_directories(folder);
  PCG::TextureGraph::SetRoot(folder);
  PCG::TextureGraph::Asset red;
  red.width = red.height = 4;
  red.graph = PCG::GraphSerializer::ToJson(tinted);
  assert(Content::WriteJsonFile((folder / "red.texture").string(),
                                PCG::TextureGraph::Write(red)));
  const Content::ImageData loaded =
      Content::ImageLoader::LoadFile(folder / "red.texture");
  assert(loaded.width == 4 && _Pixel(loaded, 3, 3) == glm::ivec4(255, 0, 0, 255));
  // At another size (a thumbnail)
  const Content::ImageData small =
      PCG::TextureGraph::LoadFileAt(folder / "red.texture", 2, 1);
  assert(small.width == 2 && small.height == 1 &&
         _Pixel(small, 1, 0) == glm::ivec4(255, 0, 0, 255));
  {
    ProgramGraph graph;
    auto& image = _Node(graph, NodeTypeID::ImageSample);
    image.params[0] = std::string("self.texture");  // under the root
    auto& out = _Node(graph, NodeTypeID::OutputColour);
    graph.Connect({image.id, 0}, {out.id, 0});
    PCG::TextureGraph::Asset self;
    self.width = self.height = 2;
    self.graph = PCG::GraphSerializer::ToJson(graph);
    assert(Content::WriteJsonFile((folder / "self.texture").string(),
                                  PCG::TextureGraph::Write(self)));
    assert(!Content::ImageLoader::LoadFile(folder / "self.texture").Valid());

    // Reading the red one
    image.params[0] = std::string("red.texture");
    assert(_Pixel(_Bake(graph, 2, 2), 0, 1) == glm::ivec4(255, 0, 0, 255));
  }

  // Worldgen's layered texture: one layer of one option, the red texture,
  // not recoloured; the same seed, the same image
  {
    Worldgen::TextureContent content;
    Worldgen::TextureLayer layer;
    Worldgen::TextureOption option;
    option.name = "Red";
    option.file = "red.texture";
    option.probability = 1.0f;
    layer.textures = {option};
    layer.probability = 1.0f;
    content.list.layers = {layer};
    ProgramGraph graph;
    auto& seed = _Node(graph, NodeTypeID::ValueInput);
    seed.params[0] = std::string("Seed");
    auto& layered = _Node(graph, NodeTypeID::LayeredTexture);
    layered.params[1] = Worldgen::Json::SaveTextureContent(content);
    auto& x = _Node(graph, NodeTypeID::InputX);
    auto& y = _Node(graph, NodeTypeID::InputY);
    auto& out = _Node(graph, NodeTypeID::OutputColour);
    graph.Connect({x.id, 0}, {layered.id, 0});
    graph.Connect({y.id, 0}, {layered.id, 1});
    graph.Connect({seed.id, 0}, {layered.id, 2});
    graph.Connect({layered.id, 0}, {out.id, 0});
    const Content::ImageData image = _Bake(graph, 2, 2, {{"Seed", 7.0f}});
    assert(_Pixel(image, 1, 0) == glm::ivec4(255, 0, 0, 255));
    assert(_Bake(graph, 2, 2, {{"Seed", 7.0f}}).pixels == image.pixels);
  }

  // Colour space: linear values encoded with sRGB's curve at 8 bits, every
  // byte decoded and encoded again the same (so images read as sRGB and
  // written as sRGB, the layered texture's too, come out unchanged)
  using Format = PCG::TextureGraph::Format;
  for (int byte = 0; byte < 256; ++byte)
    assert(std::lround(Math::LinearToSRGB(Math::SRGBByteToLinear(
                           static_cast<uint8_t>(byte))) *
                       255.0f) == byte);
  {
    ProgramGraph graph;
    auto& grey = _Node(graph, NodeTypeID::ColourInput);
    grey.params[1] = glm::vec4(0.5f, 0.2f, 0.0f, 0.5f);
    auto& out = _Node(graph, NodeTypeID::OutputColour);
    graph.Connect({grey.id, 0}, {out.id, 0});
    Content::ImageData srgb;
    std::string error;
    assert(PCG::TextureGraph::Bake(graph, 1, 1, {}, srgb, error,
                                   {Format::ColourSpace::sRGB}));
    // alpha stays linear
    assert(_Pixel(srgb, 0, 0) == glm::ivec4(188, 124, 0, 128));

    // 16-bit float: as it is, past 1 too
    grey.params[1] = glm::vec4(2.0f, -0.5f, 0.25f, 1.0f);
    Content::ImageData half;
    assert(PCG::TextureGraph::Bake(
        graph, 1, 1, {}, half, error,
        {Format::ColourSpace::sRGB, Format::Precision::Half}));
    const auto* halves = reinterpret_cast<const uint16_t*>(half.pixels.data());
    assert(half.format == Content::ImageFormat::RGBA16F &&
           bx::halfToFloat(halves[0]) == 2.0f &&
           bx::halfToFloat(halves[1]) == -0.5f &&
           bx::halfToFloat(halves[2]) == 0.25f);

    // Saved with the asset, read back
    PCG::TextureGraph::Asset asset;
    asset.format = {Format::ColourSpace::Linear, Format::Precision::Half};
    asset.graph = PCG::GraphSerializer::ToJson(graph);
    PCG::TextureGraph::Asset read;
    assert(PCG::TextureGraph::Read(PCG::TextureGraph::Write(asset), read) &&
           read.format.colour_space == Format::ColourSpace::Linear &&
           read.format.precision == Format::Precision::Half);

    // An sRGB texture read by Image Texture (sRGB) and stored as sRGB:
    // the same bytes
    grey.params[1] = glm::vec4(0.2f, 0.5f, 0.9f, 1.0f);
    asset.format = {};
    asset.format.colour_space = Format::ColourSpace::sRGB;
    asset.width = asset.height = 2;
    asset.graph = PCG::GraphSerializer::ToJson(graph);
    assert(Content::WriteJsonFile((folder / "grey.texture").string(),
                                  PCG::TextureGraph::Write(asset)));
    const Content::ImageData stored =
        Content::ImageLoader::LoadFile(folder / "grey.texture");
    ProgramGraph reader;
    auto& image = _Node(reader, NodeTypeID::ImageSample);
    image.params[0] = std::string("grey.texture");
    auto& to = _Node(reader, NodeTypeID::OutputColour);
    reader.Connect({image.id, 0}, {to.id, 0});
    Content::ImageData again;
    assert(PCG::TextureGraph::Bake(reader, 2, 2, {}, again, error,
                                   {Format::ColourSpace::sRGB}));
    assert(again.pixels == stored.pixels);
    // Non-Color: the stored bytes as values
    image.params[3] = std::string("Non-Color");
    assert(_Pixel(_Bake(reader, 2, 2), 0, 0) == _Pixel(stored, 0, 0));
  }
  std::filesystem::remove_all(folder);

  std::cout << "Texture graph: OK" << std::endl;
}

}  // namespace Tests
