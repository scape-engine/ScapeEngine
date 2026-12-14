#ifndef PCG_TEXTURE_GRAPH_H
#define PCG_TEXTURE_GRAPH_H

#include <filesystem>
#include <string>
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "engine/content/image_data.h"
#include "engine/pcg/graph/program_graph.h"

// Textures made from graphs, as Blender's and Substance's node textures: a
// graph's Output Colour at each pixel, its X and Y the pixel's UV (0 to 1
// across, top row first). A .texture asset is one such graph and its size;
// it loads wherever an image file does (Content::ImageLoader), so any
// material, terrain or model can use one. Its Value Input and Colour Input
// nodes are inputs: whatever bakes it may give them values by name (a
// planet its seed and colours), else they keep their own
namespace PCG::TextureGraph {

// How a graph's values (linear, as light mixes) are stored, as Blender's
// image colour space and Substance's output format. A colour texture is
// sRGB: 8-bit, encoded with sRGB's curve, so its bits go where the eye
// tells shades apart, and a colour slot (TextureType::ALBEDO) decodes it.
// A data texture (normals, masks, heights) is Linear: its values as they
// are. Half (16-bit float) keeps values outside 0 to 1 and fine steps;
// it is always linear, as slots read float images (any colour space)
struct Format {
  enum class ColourSpace { sRGB, Linear };
  enum class Precision { Byte, Half };
  ColourSpace colour_space = ColourSpace::Linear;
  Precision precision = Precision::Byte;
};

// A .texture file: {"version": 1, "width", "height", "colour_space":
// "sRGB" | "Linear", "precision": "8-bit" | "16-bit float", "tiling":
// bool, "graph": the graph (GraphSerializer's JSON)}
struct Asset {
  int width = 512;
  int height = 512;
  Format format{Format::ColourSpace::sRGB, Format::Precision::Byte};
  // Its UV square repeats (GraphRuntime::Domain period 1): its noise wraps
  // at the edges, so it tiles without seams (a terrain tile). Files from
  // before it was a setting read false
  bool tiling = true;
  // How it goes to the GPU (Content::ImageData::compression, use_mips)
  Content::Compression compression = Content::Compression::None;
  bool mips = true;
  nlohmann::json graph;
};
nlohmann::json Write(const Asset& asset);
// False when it isn't a texture's
bool Read(const nlohmann::json& in, Asset& asset);

// The project folder: a graph's File params, and the layers of a Layered
// Texture without a file, are under it
void SetRoot(const std::filesystem::path& root);
const std::filesystem::path& Root();

// Input values by name: a float (Value Input) or a vec4 (Colour Input)
using Inputs = std::unordered_map<std::string, ParamValue>;

// `graph` as a width x height image stored as `format` says (8-bit
// clamped to 0 to 1; RGBA8 or RGBA16F), seamless when `tiling` (Asset);
// false and `error` when it doesn't compile or has no Output Colour
bool Bake(const ProgramGraph& graph, int width, int height,
          const Inputs& inputs, Content::ImageData& out, std::string& error,
          Format format = {}, bool tiling = false);

// A .texture file baked with its own inputs; invalid (logged) when it
// can't be. Content::ImageLoader's maker for ".texture"
Content::ImageData LoadFile(const std::filesystem::path& file);
// The same at another size (a thumbnail); 0: its own
Content::ImageData LoadFileAt(const std::filesystem::path& file, int width,
                              int height);

}  // namespace PCG::TextureGraph

#endif  // PCG_TEXTURE_GRAPH_H
