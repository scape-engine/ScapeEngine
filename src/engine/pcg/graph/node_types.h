#ifndef NODE_TYPES_H
#define NODE_TYPES_H

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "graph_compiler.h"
#include "graph_runtime.h"

namespace PCG {
//
// NODE TYPE DEFINITIONS
//
enum class Category {
  INPUT,
  OUTPUT,
  MATH,
  CONVERT,  // godot_voxel's: clamping, remapping, snapping
  NOISE,
  FILTER,
  EROSION,
  TEXTURE,  // colours, patterns and images: a texture graph's (TextureGraph)
  SHAPE,    // shapes as distance fields, any graph's
  UTILITY,
  COUNT  // ! check if this should be here
};

struct NodeType {
  // What a port carries: one float, or a colour as four (r, g, b, a). The
  // runtime keeps a colour as four float lanes, side by side. A float into
  // a colour gives grey (alpha 1), a colour into a float its luminance
  enum class PortType { Float, Colour };
  struct Port {
    std::string name;
    float default_value = 0.0f;
    PortType type = PortType::Float;
    glm::vec4 default_colour{0.0f, 0.0f, 0.0f, 1.0f};

    // An unlinked input that reads the sample's position instead of its
    // value (godot_voxel's auto-connect, Blender's implicit UV): a pattern
    // left unlinked spans the texture or the terrain
    enum class Position { None, X, Y };
    Position position = Position::None;
    Port(std::string p_name, float p_default = 0.0f)
        : name(std::move(p_name)), default_value(p_default) {}
    Port(std::string p_name, glm::vec4 p_colour)
        : name(std::move(p_name)),
          type(PortType::Colour),
          default_colour(p_colour) {}

    uint32_t Lanes() const { return type == PortType::Colour ? 4 : 1; }
  };

  struct Param {
    // Text: free text; File: a path, project-relative in the asset (made
    // absolute before a texture graph compiles, TextureGraph)
    enum class Type { Float, Int, Enum, Bool, Curve, Colour, Gradient, Text,
                      File };
    std::string name;
    Type type;
    ParamValue default_value;
    float min_value = 0.0f;
    float max_value = 1.0f;
    bool has_range = false;
    std::optional<uint32_t> index;  // uint32_t index = -1;
    std::vector<std::string> enum_items;
    // File: the extensions it takes (".png", ...), for an editor's picker
    std::vector<std::string> extensions;
  };

  std::string name;
  Category category;
  // Made by the compiler (ExpandGraph), never offered to add (ForEachType
  // skips it)
  bool internal = false;
  std::vector<Port> inputs;
  std::vector<Port> outputs;
  std::vector<Param> params;

  // Lookup maps - populated by NodeTypeDB after registration
  // The float lanes of all its inputs and outputs (a colour's four)
  uint32_t input_lanes = 0;
  uint32_t output_lanes = 0;
  std::unordered_map<std::string, uint32_t> param_name_to_index;
  std::unordered_map<std::string, uint32_t> input_name_to_index;

  // Processing - assigned separately from registration
  CompileFunc compile_func = nullptr;
  GraphRuntime::ProcessBufferFunc process_buffer_func = nullptr;
  GraphRuntime::RangeAnalysisFunc range_analysis_func = nullptr;
};

//
// NODE TYPE IDS - terrain generation nodes
//

// TODO: revise the list
enum class NodeTypeID : uint32_t {
  // Inputs
  InputX = 0,
  InputY,
  InputZ,
  Constant,

  // Outputs
  OutputHeight,
  OutputSlope,
  OutputWeight,  // godot_voxel's OutputWeight: a material layer's weight

  // Math operations
  Add,
  Subtract,
  Multiply,
  Divide,
  Clamp,
  Mix,  // Lerp
  Abs,
  Power,
  Min,
  Max,
  Sin,
  Floor,
  Sqrt,
  Fract,
  Wrap,
  PowerInt,  // godot_voxel's Powi
  Stepify,
  ClampConstant,  // godot_voxel's ClampC: bounds as params
  Remap,
  Smoothstep,
  Curve,  // godot_voxel's Curve: x through a Math::Curve

  // Noise generators
  OpenSimplex2,        // OpenSimplex2S
  OpenSimplex2_Deriv,  // analytical derivatives
  UberFBM,             // custom fBm with erosion

  // Noise generators - FastNoise2
  FN2_Simplex2D,
  FN2_Simplex3D,
  FN2_Perlin2D,
  FN2_Perlin3D,
  FN2_Cellular2D,
  FN2_Value2D,

  // Domain operations
  DomainWarp,
  DomainWarpFractal,  // Progressive fractal warp

  // Filters - operators
  Ridge,    // Ridge::Blend
  Terrace,  // steps a set height apart
  Plateau,  // cut flat at a height

  // Erosion - erosion system
  SlopeErosion,
  RidgeErosion,
  AltitudeErosion,

  // Utility
  Preview,  // SDF preview node
  Comment,

  // Texture: a texture graph's (TextureGraph), X and Y its UV
  OutputColour,
  ValueInput,   // an exposed value, by name (TextureGraph's inputs)
  ColourInput,  // an exposed colour, by name
  RGB,
  SeparateColour,
  CombineColour,
  ColourRamp,
  MixColour,
  HSV,
  InvertColour,
  UVTransform,
  Checker,
  Brick,
  GradientTexture,
  Wave,
  ImageSample,
  LayeredTexture,  // worldgen's layered procedural texture
  ColourToValue,   // a colour's luminance (also where one links to a float)
  MaterialOutput,  // a shader graph's surface (ShaderGraph)
  SuperShape,      // a superformula's curve as a distance and a mask
  SuperShape3D,    // the supershape as a distance
  NormalFromHeight,  // a height's normal map
  NormalSamples,     // internal: NormalFromHeight with its height read
                     // beside each sample too (ExpandGraph)

  COUNT
};

//
// NODE TYPE DATABASE
//
class NodeTypeDB {
public:
  static NodeTypeDB& Instance();

  int GetTypeCount() const { return static_cast<int>(_types.size()); }
  bool IsValidTypeId(int type_id) const {
    return type_id >= 0 && type_id < static_cast<int>(_types.size());
  }

  const NodeType& Get(NodeTypeID id) const;
  const NodeType& Get(uint32_t id) const;

  // Lookup by name - serialization
  bool TryGetId(const std::string& name, NodeTypeID& out_id) const;
  bool TryGetParamIndex(uint32_t type_id, const std::string& name,
                        uint32_t& out_index) const;
  bool TryGetInputIndex(uint32_t type_id, const std::string& name,
                        uint32_t& out_index) const;
  bool TryGetOutputIndex(uint32_t type_id, const std::string& name,
                         uint32_t& out_index) const;

  void ForEachType(
      const std::function<void(uint32_t, const NodeType&)>& func) const;

  // A new node of `type_id` in `graph`, as its type has it: its ports, and
  // its inputs and params at their defaults
  ProgramGraph::Node& AddNode(ProgramGraph& graph, uint32_t type_id) const;

private:
  NodeTypeDB();
  void RegisterAllNodes();
  void BuildLookupIndices();

  std::array<NodeType, static_cast<size_t>(NodeTypeID::COUNT)> _types;
  std::unordered_map<std::string, NodeTypeID> _name_to_id;
};

// Input `i`'s colour while unlinked: the node's, else its type's
inline glm::vec4 InputColour(const ProgramGraph::Node& node,
                             const NodeType& type, size_t i) {
  return i < node.default_colours.size() ? node.default_colours[i]
                                         : type.inputs[i].default_colour;
}

}  // namespace PCG

#endif  // NODE_TYPES_H