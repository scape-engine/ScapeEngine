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

// A .texture file: {"version": 1, "width", "height", "graph": the graph
// (GraphSerializer's JSON)}
struct Asset {
  int width = 512;
  int height = 512;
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

// `graph` as a width x height RGBA8 image, its values 0 to 1 stored as they
// are (clamped); false and `error` when it doesn't compile or has no
// Output Colour
bool Bake(const ProgramGraph& graph, int width, int height,
          const Inputs& inputs, Content::ImageData& out, std::string& error);

// A .texture file baked with its own inputs; invalid (logged) when it
// can't be. Content::ImageLoader's maker for ".texture"
Content::ImageData LoadFile(const std::filesystem::path& file);
// The same at another size (a thumbnail); 0: its own
Content::ImageData LoadFileAt(const std::filesystem::path& file, int width,
                              int height);

}  // namespace PCG::TextureGraph

#endif  // PCG_TEXTURE_GRAPH_H
