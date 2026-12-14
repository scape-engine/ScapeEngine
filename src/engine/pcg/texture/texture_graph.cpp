#include "texture_graph.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <bx/bx.h>
#include <bx/math.h>

#include "engine/content/io/json.h"
#include "engine/math/colour_space.h"
#include "engine/core/logger.h"
#include "engine/pcg/graph/graph_runtime.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/graph/node_types.h"

namespace PCG::TextureGraph {

namespace {

std::filesystem::path root_;

// Textures a graph reads (Image Texture) may be textures themselves: this
// deep at most, so one reading itself ends
constexpr int kMaxDepth = 8;
thread_local int depth_ = 0;

}  // namespace

nlohmann::json Write(const Asset& asset) {
  return {{"version", 1},
          {"width", asset.width},
          {"height", asset.height},
          {"colour_space", asset.format.colour_space ==
                                   Format::ColourSpace::sRGB
                               ? "sRGB"
                               : "Linear"},
          {"precision", asset.format.precision == Format::Precision::Half
                            ? "16-bit float"
                            : "8-bit"},
          {"tiling", asset.tiling},
          {"compression",
           Content::kCompressionNames[static_cast<int>(asset.compression)]},
          {"mips", asset.mips},
          {"graph", asset.graph}};
}

bool Read(const nlohmann::json& in, Asset& asset) {
  if (!in.is_object() || !in.contains("graph"))
    return false;
  asset.width = std::clamp(in.value("width", 512), 1, 8192);
  asset.height = std::clamp(in.value("height", 512), 1, 8192);
  asset.format.colour_space = in.value("colour_space", "sRGB") == "Linear"
                                  ? Format::ColourSpace::Linear
                                  : Format::ColourSpace::sRGB;
  asset.format.precision = in.value("precision", "8-bit") == "16-bit float"
                               ? Format::Precision::Half
                               : Format::Precision::Byte;
  asset.tiling = in.value("tiling", false);
  asset.compression =
      Content::CompressionNamed(in.value("compression", std::string("None")));
  asset.mips = in.value("mips", true);
  asset.graph = in["graph"];
  return true;
}

void SetRoot(const std::filesystem::path& root) {
  root_ = root;
}

const std::filesystem::path& Root() {
  return root_;
}

bool Bake(const ProgramGraph& graph, int width, int height,
          const Inputs& inputs, Content::ImageData& out, std::string& error,
          Format format, bool tiling) {
  out = {};
  if (width <= 0 || height <= 0 || width > 8192 || height > 8192) {
    error = "Its size is out of range";
    return false;
  }
  if (depth_ >= kMaxDepth) {
    error = "Textures read each other too deep (one reads itself?)";
    return false;
  }
  struct Deeper {
    Deeper() { ++depth_; }
    ~Deeper() { --depth_; }
  } deeper;

  // Files under the project, and the inputs given
  const NodeTypeDB& types = NodeTypeDB::Instance();
  ProgramGraph ready;
  ready.CopyFrom(graph);
  bool outputs = false;
  ready.ForEachNode([&](ProgramGraph::Node& node) {
    const NodeType& type = types.Get(node.type_id);
    for (size_t i = 0; i < type.params.size() && i < node.params.size(); ++i)
      if (type.params[i].type == NodeType::Param::Type::File)
        if (auto* path = std::get_if<std::string>(&node.params[i]);
            path && !path->empty() &&
            std::filesystem::path(*path).is_relative())
          *path = (root_ / *path).string();
    const auto id = static_cast<NodeTypeID>(node.type_id);
    if (id == NodeTypeID::OutputColour || id == NodeTypeID::MaterialOutput)
      outputs = true;
    if ((id == NodeTypeID::ValueInput || id == NodeTypeID::ColourInput) &&
        node.params.size() > 1)
      if (const auto it = inputs.find(std::get<std::string>(node.params[0]));
          it != inputs.end() && it->second.index() == node.params[1].index())
        node.params[1] = it->second;
  });
  if (!outputs) {
    error = "The graph has no Output Colour or Material Output";
    return false;
  }

  GraphRuntime runtime;
  const CompilationResult compiled =
      runtime.Compile(ready, false, {tiling ? 1.0f : 0.0f});
  if (!compiled.success) {
    error = compiled.message;
    return false;
  }
  // Output Colour, else a Material Output's base colour
  const auto output_of = [&](NodeTypeID id) {
    unsigned int o = 0;
    while (o < runtime.OutputCount() &&
           runtime.OutputType(o) != static_cast<uint32_t>(id))
      ++o;
    return o;
  };
  unsigned int output = output_of(NodeTypeID::OutputColour);
  if (output == runtime.OutputCount())
    output = output_of(NodeTypeID::MaterialOutput);

  std::vector<glm::vec2> uv(static_cast<size_t>(width) * height);
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x)
      uv[static_cast<size_t>(y) * width + x] = {(x + 0.5f) / width,
                                                (y + 0.5f) / height};
  out.width = static_cast<uint16_t>(width);
  out.height = static_cast<uint16_t>(height);
  const bool half = format.precision == Format::Precision::Half;
  const bool srgb = format.colour_space == Format::ColourSpace::sRGB;
  out.format =
      half ? Content::ImageFormat::RGBA16F : Content::ImageFormat::RGBA8;
  out.pixels.resize(uv.size() * 4 * (half ? sizeof(uint16_t) : 1));
  uint16_t* halves = reinterpret_cast<uint16_t*>(out.pixels.data());
  GraphRuntime::State state;
  runtime.PrepareState(state, 256);
  runtime.Run(state, uv, [&](size_t first, uint32_t count) {
    for (int lane = 0; lane < 4; ++lane) {
      const float* values = runtime.OutputLane(state, output, lane);
      for (uint32_t s = 0; s < count; ++s) {
        const size_t at = (first + s) * 4 + lane;
        float value = std::isfinite(values[s]) ? values[s] : 0.0f;
        if (half) {
          halves[at] = bx::halfFromFloat(value);
          continue;
        }
        value = std::clamp(value, 0.0f, 1.0f);
        if (srgb && lane < 3)
          value = Math::LinearToSRGB(value);
        out.pixels[at] = static_cast<uint8_t>(std::lround(value * 255.0f));
      }
    }
  });
  return true;
}

Content::ImageData LoadFile(const std::filesystem::path& file) {
  return LoadFileAt(file, 0, 0);
}

Content::ImageData LoadFileAt(const std::filesystem::path& file, int width,
                              int height) {
  Content::ImageData image;
  const auto json = Content::ReadJsonFile(file.string());
  Asset asset;
  ProgramGraph graph;
  std::string error = "not a texture";
  if (json && Read(*json, asset) &&
      GraphSerializer::FromJson(asset.graph, graph))
    Bake(graph, width > 0 ? width : asset.width,
         height > 0 ? height : asset.height, {}, image, error, asset.format,
         asset.tiling);
  image.compression = asset.compression;
  image.use_mips = asset.mips;
  if (!image.Valid())
    Logger::getInstance().Log(
        LogLevel::Error,
        "[TextureGraph] " + file.string() + ": " + error);
  return image;
}

}  // namespace PCG::TextureGraph
