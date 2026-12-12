// Shader graphs: every node that runs per pixel written into one shader,
// inputs as uniforms, images as samplers, the rest refused; the shader
// left in the temp folder (shader_graph_test/fs_graph.sc) for shaderc

#undef NDEBUG
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "engine/pcg/graph/node_types.h"
#include "engine/pcg/texture/shader_graph.h"
#include "engine/pcg/texture/texture_graph.h"

namespace Tests {

using PCG::NodeTypeID;
using PCG::ProgramGraph;

static ProgramGraph::Node& _AddNode(ProgramGraph& graph, NodeTypeID id) {
  return PCG::NodeTypeDB::Instance().AddNode(graph, static_cast<uint32_t>(id));
}

void TestShaderGraph() {
  namespace SG = PCG::ShaderGraph;
  ProgramGraph g;
  const auto link = [&](const ProgramGraph::Node& a, uint32_t out,
                        const ProgramGraph::Node& b, uint32_t in) {
    g.Connect({a.id, out}, {b.id, in});
  };
  auto& x = _AddNode(g, NodeTypeID::InputX);
  auto& y = _AddNode(g, NodeTypeID::InputY);
  auto& out = _AddNode(g, NodeTypeID::MaterialOutput);

  // Base colour: patterns mixed, then hue and inverted
  auto& uvt = _AddNode(g, NodeTypeID::UVTransform);
  link(x, 0, uvt, 0), link(y, 0, uvt, 1);
  auto& checker = _AddNode(g, NodeTypeID::Checker);
  link(uvt, 0, checker, 0), link(uvt, 1, checker, 1);
  auto& brick = _AddNode(g, NodeTypeID::Brick);
  link(x, 0, brick, 0), link(y, 0, brick, 1);
  auto& wave = _AddNode(g, NodeTypeID::Wave);
  link(x, 0, wave, 0), link(y, 0, wave, 1);
  wave.params[0] = std::string("Rings");
  auto& ramp = _AddNode(g, NodeTypeID::ColourRamp);
  std::get<Math::Gradient>(ramp.params[0]).stops.push_back(
      {0.5f, {1.0f, 0.0f, 0.0f, 1.0f}});
  link(wave, 0, ramp, 0);
  auto& mix = _AddNode(g, NodeTypeID::MixColour);
  mix.params[0] = std::string("Overlay");
  mix.params[1] = true;
  link(brick, 0, mix, 0), link(checker, 0, mix, 1), link(ramp, 0, mix, 2);
  auto& hsv = _AddNode(g, NodeTypeID::HSV);
  link(mix, 0, hsv, 0), link(brick, 1, hsv, 1);
  auto& invert = _AddNode(g, NodeTypeID::InvertColour);
  link(hsv, 0, invert, 1);
  link(invert, 0, out, 0);

  // Roughness: every maths node in a chain, one value input among them
  auto& gradient = _AddNode(g, NodeTypeID::GradientTexture);
  gradient.params[0] = std::string("Radial");
  link(x, 0, gradient, 0), link(y, 0, gradient, 1);
  auto& value = _AddNode(g, NodeTypeID::ValueInput);
  value.params[0] = std::string("Scale");
  value.params[1] = 2.0f;
  auto& same = _AddNode(g, NodeTypeID::ValueInput);  // the same input
  same.params[0] = std::string("Scale");
  same.params[1] = 2.0f;
  auto& constant = _AddNode(g, NodeTypeID::Constant);
  const ProgramGraph::Node* last = &gradient;
  for (NodeTypeID id :
       {NodeTypeID::Add, NodeTypeID::Subtract, NodeTypeID::Multiply,
        NodeTypeID::Divide, NodeTypeID::Sin, NodeTypeID::Abs, NodeTypeID::Sqrt,
        NodeTypeID::Fract, NodeTypeID::Wrap, NodeTypeID::Min, NodeTypeID::Max,
        NodeTypeID::Power, NodeTypeID::PowerInt, NodeTypeID::Stepify,
        NodeTypeID::Clamp, NodeTypeID::ClampConstant, NodeTypeID::Mix,
        NodeTypeID::Remap, NodeTypeID::Smoothstep, NodeTypeID::Floor}) {
    auto& n = _AddNode(g, id);
    link(*last, 0, n, 0);
    if (id == NodeTypeID::Divide)
      link(value, 0, n, 1);
    if (id == NodeTypeID::Multiply)
      link(same, 0, n, 1);
    if (id == NodeTypeID::Add)
      link(constant, 0, n, 1);
    last = &n;
  }
  link(*last, 0, out, 2);

  // Normal and alpha from an image; metallic from a colour input; emission
  // a colour; occlusion over an unlinked zero
  auto& image = _AddNode(g, NodeTypeID::ImageSample);
  image.params[0] = std::string("textures/normal.png");
  image.params[3] = std::string("Non-Color");
  link(x, 0, image, 0), link(y, 0, image, 1);
  auto& separate = _AddNode(g, NodeTypeID::SeparateColour);
  link(image, 0, separate, 0);
  auto& combine = _AddNode(g, NodeTypeID::CombineColour);
  link(separate, 0, combine, 0), link(separate, 1, combine, 1),
      link(separate, 2, combine, 2);
  link(combine, 0, out, 3);
  link(image, 1, out, 5);
  auto& tint = _AddNode(g, NodeTypeID::ColourInput);
  auto& lum = _AddNode(g, NodeTypeID::ColourToValue);
  link(tint, 0, lum, 0);
  link(lum, 0, out, 1);
  auto& emission = _AddNode(g, NodeTypeID::RGB);
  link(emission, 0, out, 4);
  auto& zero = _AddNode(g, NodeTypeID::Divide);
  zero.default_inputs[1] = 0.0f;
  link(x, 0, zero, 0);
  link(zero, 0, out, 6);
  // A second sampler: the same image read as colour
  auto& colour_image = _AddNode(g, NodeTypeID::ImageSample);
  colour_image.params[0] = std::string("textures/normal.png");
  link(colour_image, 1, invert, 0);

  SG::Code code;
  std::string error;
  const bool made = SG::Generate(g, code, error);
  if (!made)
    std::cerr << "ShaderGraph: " << error << "\n";
  assert(made);
  assert(code.inputs.size() == 2);
  // In the order they're read: metallic's colour, then roughness's value
  assert(code.inputs[0].colour);
  assert(code.inputs[1].name == "Scale" && !code.inputs[1].colour &&
         code.inputs[1].value.x == 2.0f);
  // The colour image is read first (by Invert Colour's fac)
  assert(code.samplers.size() == 2 && code.samplers[0].srgb &&
         !code.samplers[1].srgb);
  assert(code.fragment.find("uniform vec4 u_graphInput1;") !=
         std::string::npos);
  assert(code.fragment.find("graphNormal(") != std::string::npos);
  const auto folder =
      std::filesystem::temp_directory_path() / "shader_graph_test";
  std::filesystem::create_directories(folder);
  std::ofstream(folder / "fs_graph.sc") << code.fragment;
  // Masked depth passes: the alpha alone, cut out
  assert(code.pre_pass.find("discard") != std::string::npos);
  assert(code.shadow.find("discard") != std::string::npos);
  std::ofstream(folder / "fs_graph.pre_pass.sc") << code.pre_pass;
  std::ofstream(folder / "fs_graph.shadow.sc") << code.shadow;

  // The asset keeps its shaders' bytes
  {
    SG::Asset asset;
    asset.graph = nlohmann::json::object();
    for (size_t n = 0; n < 6; ++n) {
      std::vector<uint8_t> bytes;
      for (size_t i = 0; i < n; ++i)
        bytes.push_back(static_cast<uint8_t>(250 + i * 37));
      asset.shaders["b" + std::to_string(n)] = bytes;
    }
    SG::Asset again;
    assert(SG::Read(nlohmann::json::parse(SG::Write(asset).dump()), again));
    assert(again.shaders == asset.shaders);
    assert(!SG::Read(nlohmann::json::array(), again));
  }

  // As a texture, its base colour
  Content::ImageData baked;
  assert(PCG::TextureGraph::Bake(g, 4, 4, {}, baked, error) ||
         error.find("image") != std::string::npos);

  // A Material Output bakes as its base colour
  {
    ProgramGraph flat;
    auto& rgb = _AddNode(flat, NodeTypeID::RGB);
    rgb.params[0] = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
    auto& to = _AddNode(flat, NodeTypeID::MaterialOutput);
    flat.Connect({rgb.id, 0}, {to.id, 0});
    Content::ImageData red;
    assert(PCG::TextureGraph::Bake(flat, 2, 2, {}, red, error));
    assert(red.pixels[0] == 255 && red.pixels[1] == 0 && red.pixels[3] == 255);
  }

  // Noise, filters, erosion and Curve: two OpenSimplex2 seeds, two tables
  {
    ProgramGraph n;
    auto& nx = _AddNode(n, NodeTypeID::InputX);
    auto& ny = _AddNode(n, NodeTypeID::InputY);
    auto& to = _AddNode(n, NodeTypeID::MaterialOutput);
    const auto link = [&](const ProgramGraph::Node& a, uint32_t o,
                          const ProgramGraph::Node& b, uint32_t i) {
      n.Connect({a.id, o}, {b.id, i});
    };
    auto& warp = _AddNode(n, NodeTypeID::DomainWarp);
    link(nx, 0, warp, 0), link(ny, 0, warp, 1);
    auto& uber = _AddNode(n, NodeTypeID::UberFBM);
    uber.params[0] = 7;
    link(warp, 0, uber, 0), link(warp, 1, uber, 1);
    const ProgramGraph::Node* sum = &uber;
    for (NodeTypeID id :
         {NodeTypeID::FN2_Simplex2D, NodeTypeID::FN2_Perlin2D,
          NodeTypeID::FN2_Value2D, NodeTypeID::FN2_Cellular2D,
          NodeTypeID::OpenSimplex2}) {
      auto& noise = _AddNode(n, id);
      if (id == NodeTypeID::FN2_Cellular2D)
        noise.params[3] = std::string("Ratio");
      link(nx, 0, noise, 0), link(ny, 0, noise, 1);
      auto& add = _AddNode(n, NodeTypeID::Add);
      link(*sum, 0, add, 0), link(noise, 0, add, 1);
      sum = &add;
    }
    auto& deriv = _AddNode(n, NodeTypeID::OpenSimplex2_Deriv);
    link(nx, 0, deriv, 0), link(ny, 0, deriv, 1);
    auto& slope = _AddNode(n, NodeTypeID::SlopeErosion);
    link(*sum, 0, slope, 0), link(deriv, 1, slope, 1), link(deriv, 2, slope, 2);
    auto& ridged = _AddNode(n, NodeTypeID::RidgeErosion);
    link(slope, 0, ridged, 0), link(uber, 1, ridged, 1), link(uber, 2, ridged, 2);
    auto& altitude = _AddNode(n, NodeTypeID::AltitudeErosion);
    link(ridged, 0, altitude, 0), link(deriv, 0, altitude, 1);
    const ProgramGraph::Node* last = &altitude;
    for (NodeTypeID id : {NodeTypeID::Ridge, NodeTypeID::Terrace,
                          NodeTypeID::Plateau, NodeTypeID::Curve}) {
      auto& f = _AddNode(n, id);
      if (id == NodeTypeID::Curve)
        f.params[0] = Math::Curve{{{0.0f, 0.0f}, {0.5f, 0.8f}, {1.0f, 1.0f}}};
      link(*last, 0, f, 0);
      last = &f;
    }
    link(*last, 0, to, 2);
    const bool noise_made = SG::Generate(n, code, error);
    if (!noise_made)
      std::cerr << "ShaderGraph noise: " << error << std::endl;
    assert(noise_made);
    assert(code.samplers.size() == 2 && code.samplers[0].table &&
           code.samplers[0].seed == 12345 && code.samplers[1].seed == 7);
    assert(code.fragment.find("graphUber1(") != std::string::npos);
    assert(code.fragment.find("graphCurve") != std::string::npos);
    std::ofstream(folder / "fs_graph_noise.sc") << code.fragment;
  }

  // Refused: a node with no shader copy, a second output, none
  {
    ProgramGraph n;
    auto& z = _AddNode(n, NodeTypeID::LayeredTexture);
    auto& to = _AddNode(n, NodeTypeID::MaterialOutput);
    n.Connect({z.id, 0}, {to.id, 2});
    assert(!SG::Generate(n, code, error));
    assert(error.find("bake it") != std::string::npos);
    n.RemoveNode(z.id);
    assert(SG::Generate(n, code, error) && code.samplers.empty());
    _AddNode(n, NodeTypeID::MaterialOutput);
    assert(!SG::Generate(n, code, error));
    ProgramGraph none;
    assert(!SG::Generate(none, code, error));
  }

  std::cout << "Shader graph: OK" << std::endl;
}

}  // namespace Tests
