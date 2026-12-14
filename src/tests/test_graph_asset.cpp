// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <optional>

#include "editor/gui/graph/edit_history.h"
#include "engine/pcg/graph/generator_graph.h"
#include "engine/pcg/graph/graph_volumes.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/graph/node_types.h"
#include "engine/pcg/procworld/generator_settings.h"
#include "engine/renderer/material/material_library.h"

namespace Tests {

// A node as the PCG graph panel adds one: its ports and defaults
static PCG::ProgramGraph::Node& _Add(PCG::ProgramGraph& graph,
                                     PCG::NodeTypeID id) {
  const auto type_id = static_cast<uint32_t>(id);
  const PCG::NodeType& type = PCG::NodeTypeDB::Instance().Get(type_id);
  PCG::ProgramGraph::Node& node = *graph.CreateNode(type_id);
  node.inputs.resize(type.inputs.size());
  node.outputs.resize(type.outputs.size());
  node.default_inputs.resize(type.inputs.size());
  node.params.resize(type.params.size());
  for (size_t i = 0; i < type.inputs.size(); ++i)
    node.default_inputs[i] = type.inputs[i].default_value;
  for (size_t i = 0; i < type.params.size(); ++i)
    node.params[i] = type.params[i].default_value;
  return node;
}

// A graph asset keeps its nodes, places, values and links; a graph
// generator names it in its settings and reads it back
void TestGraphAsset() {
  PCG::ProgramGraph graph;
  PCG::ProgramGraph::Node& a = _Add(graph, PCG::NodeTypeID::OpenSimplex2_Deriv);
  PCG::ProgramGraph::Node& b = _Add(graph, PCG::NodeTypeID::OpenSimplex2_Deriv);
  a.gui_position = glm::vec2(10.0f, 20.0f);
  a.params[0] = 7;
  b.default_inputs[1] = 3.5f;
  assert(graph.CanConnect({a.id, 0}, {b.id, 0}));
  graph.Connect({a.id, 0}, {b.id, 0});

  const std::filesystem::path file =
      std::filesystem::temp_directory_path() / "test_graph_asset.pcggraph";
  assert(PCG::GraphSerializer::SaveToFile(graph, file.string()));

  PCG::GeneratorGraph generator;
  generator.graph_path = "graphs/test.pcggraph";
  assert(generator.Load(file.string()));
  const PCG::ProgramGraph& loaded = *generator.GetGraph();
  assert(loaded.GetNodesCount() == 2);
  const PCG::ProgramGraph::Node& la = loaded.GetNode(a.id);
  const PCG::ProgramGraph::Node& lb = loaded.GetNode(b.id);
  assert(la.gui_position == glm::vec2(10.0f, 20.0f));
  assert(std::get<int>(la.params[0]) == 7);
  assert(lb.default_inputs[1] == 3.5f);
  assert(loaded.IsConnected({a.id, 0}, {b.id, 0}));
  // New nodes don't take a loaded node's id
  PCG::ProgramGraph copy;
  copy.CopyFrom(loaded);
  assert(copy.GenerateNodeId() > std::max(a.id, b.id));

  // A clone owns its own copy of the graph
  {
    auto clone = generator.Clone();
    assert(clone->GetGraph()->GetNodesCount() == 2);
  }
  assert(generator.GetGraph()->GetNodesCount() == 2);

  generator.terrain.layers = {{"materials/grass.material", 2.5f}, {}};
  const nlohmann::json settings = ProcWorld::WriteSettings(generator);
  assert(settings["type"] == "Graph" &&
         settings["graph"] == "graphs/test.pcggraph");
  auto made = ProcWorld::CreateGenerator(settings);
  assert(made && made->GetType() == PCG::GeneratorType::Graph);
  assert(static_cast<PCG::GeneratorGraph&>(*made).graph_path ==
         "graphs/test.pcggraph");
  // Its terrain's material layers too
  assert(static_cast<PCG::GeneratorGraph&>(*made).terrain.layers ==
         generator.terrain.layers);

  assert(!generator.Load((file.string() + ".missing")));
  assert(generator.GetGraph()->GetNodesCount() == 0);
  std::filesystem::remove(file);

  std::cout << "Graph asset tests passed\n";
}

// The height a graph makes at `at`, or NaN if it doesn't compile
static float _Height(const PCG::ProgramGraph& graph, glm::vec2 at,
                     PCG::GraphRuntime::Domain domain = {}) {
  PCG::GraphRuntime runtime;
  if (!runtime.Compile(graph, false, domain).success)
    return std::nanf("");
  PCG::GraphRuntime::State state;
  runtime.PrepareState(state, 1);
  PCG::Sample sample;
  runtime.GenerateSingle(state, at, sample);
  return sample.height;
}

// In a domain with a period every noise repeats with it, still varying;
// Uber FBM, not yet periodic, says so. Normal From Height reads a height's
// slope, the graph above it copied with the position moved
void TestGraphTiling() {
  using ID = PCG::NodeTypeID;
  const PCG::GraphRuntime::Domain tiling{1.0f};
  for (const ID kind : {ID::OpenSimplex2, ID::OpenSimplex2_Deriv,
                        ID::FN2_Simplex2D, ID::FN2_Perlin2D, ID::FN2_Value2D,
                        ID::FN2_Cellular2D, ID::DomainWarp}) {
    PCG::ProgramGraph graph;
    auto& noise = _Add(graph, kind);
    noise.params[1] = 3.3f;
    auto& out = _Add(graph, ID::OutputHeight);
    if (kind == ID::DomainWarp) {
      // The warped position into a noise: periodic through both
      noise.params[2] = 0.05f;
      auto& after = _Add(graph, ID::OpenSimplex2);
      after.params[1] = 4.0f;
      graph.Connect({noise.id, 0}, {after.id, 0});
      graph.Connect({noise.id, 1}, {after.id, 1});
      graph.Connect({after.id, 0}, {out.id, 0});
    } else {
      graph.Connect({noise.id, 0}, {out.id, 0});
    }
    const float h = _Height(graph, {0.2f, 0.7f}, tiling);
    assert(std::isfinite(h));
    assert(std::abs(_Height(graph, {1.2f, 0.7f}, tiling) - h) < 1e-3f);
    assert(std::abs(_Height(graph, {0.2f, -0.3f}, tiling) - h) < 1e-3f);
    assert(std::abs(_Height(graph, {0.45f, 0.1f}, tiling) - h) > 1e-4f);
  }
  {
    PCG::ProgramGraph graph;
    auto& uber = _Add(graph, ID::UberFBM);
    auto& out = _Add(graph, ID::OutputHeight);
    graph.Connect({uber.id, 0}, {out.id, 0});
    PCG::GraphRuntime runtime;
    assert(runtime.Compile(graph).success);
    assert(!runtime.Compile(graph, false, tiling).success);
  }
  // Height 2x (then 2y): the normal leans against the slope, green up
  for (int axis = 0; axis < 2; ++axis) {
    PCG::ProgramGraph graph;
    auto& position = _Add(graph, axis == 0 ? ID::InputX : ID::InputY);
    auto& twice = _Add(graph, ID::Multiply);
    twice.default_inputs[1] = 2.0f;
    auto& normal = _Add(graph, ID::NormalFromHeight);
    normal.params[0] = 1.0f;
    auto& split = _Add(graph, ID::SeparateColour);
    auto& out = _Add(graph, ID::OutputHeight);
    graph.Connect({position.id, 0}, {twice.id, 0});
    graph.Connect({twice.id, 0}, {normal.id, 0});
    graph.Connect({normal.id, 0}, {split.id, 0});
    graph.Connect({split.id, static_cast<uint32_t>(axis)}, {out.id, 0});
    const float lean = 0.5f + 0.5f * 2.0f / std::sqrt(5.0f);
    const float want = axis == 0 ? 1.0f - lean : lean;
    assert(std::abs(_Height(graph, {0.3f, 0.6f}) - want) < 1e-3f);
    // Blue: still up
    graph.Disconnect({split.id, static_cast<uint32_t>(axis)}, {out.id, 0});
    graph.Connect({split.id, 2}, {out.id, 0});
    assert(std::abs(_Height(graph, {0.3f, 0.6f}) -
                    (0.5f + 0.5f / std::sqrt(5.0f))) < 1e-3f);
  }
  {
    // Over unlinked noise: a varying normal; unlinked height: flat
    PCG::ProgramGraph graph;
    auto& noise = _Add(graph, ID::FN2_Simplex2D);
    noise.params[1] = 8.0f;
    auto& normal = _Add(graph, ID::NormalFromHeight);
    auto& split = _Add(graph, ID::SeparateColour);
    auto& out = _Add(graph, ID::OutputHeight);
    graph.Connect({normal.id, 0}, {split.id, 0});
    graph.Connect({split.id, 0}, {out.id, 0});
    assert(_Height(graph, {0.3f, 0.6f}) == 0.5f);
    graph.Connect({noise.id, 0}, {normal.id, 0});
    const float a = _Height(graph, {0.3f, 0.6f}, tiling);
    const float b = _Height(graph, {0.7f, 0.2f}, tiling);
    assert(std::isfinite(a) && std::isfinite(b) && a != b);
    assert(std::abs(_Height(graph, {1.3f, 0.6f}, tiling) - a) < 1e-2f);
  }
}

// The input, output and math nodes compile and run, folded or not
void TestGraphNodes() {
  using ID = PCG::NodeTypeID;
  {
    // y * 2 + x, Y reached first: inputs bind by type, not by order
    PCG::ProgramGraph graph;
    auto& y = _Add(graph, ID::InputY);
    auto& x = _Add(graph, ID::InputX);
    auto& times = _Add(graph, ID::Multiply);
    auto& plus = _Add(graph, ID::Add);
    auto& out = _Add(graph, ID::OutputHeight);
    times.default_inputs[1] = 2.0f;
    graph.Connect({y.id, 0}, {times.id, 0});
    graph.Connect({times.id, 0}, {plus.id, 0});
    graph.Connect({x.id, 0}, {plus.id, 1});
    graph.Connect({plus.id, 0}, {out.id, 0});
    assert(_Height(graph, {3.0f, 4.0f}) == 11.0f);
  }
  {
    // Params read back whatever padding they took: (x - 1)^3 remapped
    PCG::ProgramGraph graph;
    auto& x = _Add(graph, ID::InputX);
    auto& minus = _Add(graph, ID::Subtract);
    auto& cube = _Add(graph, ID::PowerInt);
    auto& remap = _Add(graph, ID::Remap);
    auto& out = _Add(graph, ID::OutputHeight);
    minus.default_inputs[1] = 1.0f;
    cube.params[0] = 3;
    remap.params = {0.0f, 8.0f, 0.0f, 1.0f};
    graph.Connect({x.id, 0}, {minus.id, 0});
    graph.Connect({minus.id, 0}, {cube.id, 0});
    graph.Connect({cube.id, 0}, {remap.id, 0});
    graph.Connect({remap.id, 0}, {out.id, 0});
    assert(_Height(graph, {3.0f, 0.0f}) == 1.0f);
    // An unlinked chain folds to a constant at compile time
    graph.Disconnect({x.id, 0}, {minus.id, 0});
    minus.default_inputs[0] = 2.0f;
    assert(_Height(graph, {9.0f, 0.0f}) == 0.125f);
    // A param a node rejects is the compile error, on that node
    remap.params[1] = 0.0f;
    PCG::GraphRuntime runtime;
    const PCG::CompilationResult result = runtime.Compile(graph);
    assert(!result.success && result.node_id == static_cast<int>(remap.id));
  }
  {
    // An unlinked output is its default; noise's unlinked coordinates read
    // the position, as linked to Input X and Input Y
    PCG::ProgramGraph graph;
    auto& out = _Add(graph, ID::OutputHeight);
    out.default_inputs[0] = 7.0f;
    assert(_Height(graph, {}) == 7.0f);
    auto& noise = _Add(graph, ID::FN2_Simplex2D);
    noise.params[1] = 0.3f;
    graph.Connect({noise.id, 0}, {out.id, 0});
    const float unlinked = _Height(graph, {5.0f, 7.0f});
    assert(!std::isnan(unlinked) && unlinked != _Height(graph, {}));
    auto& x = _Add(graph, ID::InputX);
    auto& y = _Add(graph, ID::InputY);
    graph.Connect({x.id, 0}, {noise.id, 0});
    graph.Connect({y.id, 0}, {noise.id, 1});
    assert(_Height(graph, {5.0f, 7.0f}) == unlinked);
  }
  {
    // No NaN from a zero divisor
    PCG::ProgramGraph graph;
    auto& x = _Add(graph, ID::InputX);
    auto& divide = _Add(graph, ID::Divide);
    auto& out = _Add(graph, ID::OutputHeight);
    divide.default_inputs[0] = 1.0f;
    graph.Connect({x.id, 0}, {divide.id, 1});
    graph.Connect({divide.id, 0}, {out.id, 0});
    assert(_Height(graph, {0.0f, 0.0f}) == 0.0f);
    assert(_Height(graph, {4.0f, 0.0f}) == 0.25f);
  }
  {
    // The filters: x through each, then its params checked
    using Params = decltype(PCG::ProgramGraph::Node::params);
    const auto filtered = [](ID id, Params params, float x) {
      PCG::ProgramGraph graph;
      auto& in = _Add(graph, ID::InputX);
      auto& filter = _Add(graph, id);
      auto& out = _Add(graph, ID::OutputHeight);
      filter.params = std::move(params);
      graph.Connect({in.id, 0}, {filter.id, 0});
      graph.Connect({filter.id, 0}, {out.id, 0});
      return _Height(graph, {x, 0.0f});
    };
    assert(filtered(ID::Ridge, {-1.0f}, 0.25f) == 0.75f);
    assert(filtered(ID::Ridge, {1.0f}, -0.25f) == 0.25f);
    assert(filtered(ID::Terrace, {10.0f, 0.0f}, 27.0f) == 20.0f);
    assert(filtered(ID::Terrace, {10.0f, 1.0f}, 25.0f) == 25.0f);
    assert(std::isnan(filtered(ID::Terrace, {0.0f, 0.0f}, 1.0f)));
    assert(filtered(ID::Plateau, {50.0f, 0.0f}, 60.0f) == 50.0f);
    assert(filtered(ID::Plateau, {50.0f, 0.0f}, 40.0f) == 40.0f);
    assert(filtered(ID::Plateau, {50.0f, 5.0f}, 47.5f) == 47.890625f);
  }
  {
    // The erosions, their inputs as given (unlinked)
    const auto eroded = [](ID id, std::vector<float> inputs,
                           std::vector<float> params) {
      PCG::ProgramGraph graph;
      auto& erosion = _Add(graph, id);
      auto& out = _Add(graph, ID::OutputHeight);
      for (size_t i = 0; i < inputs.size(); ++i)
        erosion.default_inputs[i] = inputs[i];
      for (size_t i = 0; i < params.size(); ++i)
        erosion.params[i] = params[i];
      graph.Connect({erosion.id, 0}, {out.id, 0});
      return _Height(graph, {});
    };
    // A slope of 5 (3, 4)
    assert(eroded(ID::SlopeErosion, {2.0f, 3.0f, 4.0f}, {1.0f}) == 2.0f / 6);
    assert(eroded(ID::SlopeErosion, {2.0f, 3.0f, 4.0f}, {0.0f}) == 2.0f);
    assert(eroded(ID::RidgeErosion, {0.25f, 3.0f, 4.0f}, {0.1f}) == 0.5f);
    assert(eroded(ID::RidgeErosion, {0.25f, 3.0f, 4.0f}, {1.0f}) == 0.75f);
    // Full detail at max, half at min with strength 0.5
    assert(eroded(ID::AltitudeErosion, {100.0f, 10.0f}, {}) == 110.0f);
    assert(eroded(ID::AltitudeErosion, {0.0f, 10.0f}, {}) == 5.0f);
    assert(std::isnan(
        eroded(ID::AltitudeErosion, {0.0f, 10.0f}, {0.5f, 1.0f, 1.0f})));
  }
  {
    // Cellular's return kinds: two nodes in one graph keep their own (they
    // share a generator per thread), the second nearest point further off
    for (const float x : {0.3f, 17.0f, -42.5f}) {
      PCG::ProgramGraph graph;
      const auto cellular = [&](const char* kind) -> PCG::ProgramGraph::Node& {
        auto& node = _Add(graph, ID::FN2_Cellular2D);
        node.default_inputs[0] = x;
        node.default_inputs[1] = x * 0.7f;
        node.params[3] = std::string(kind);
        return node;
      };
      auto& second = cellular("Second");
      auto& nearest = cellular("Nearest");
      auto& minus = _Add(graph, ID::Subtract);
      auto& out = _Add(graph, ID::OutputHeight);
      graph.Connect({second.id, 0}, {minus.id, 0});
      graph.Connect({nearest.id, 0}, {minus.id, 1});
      graph.Connect({minus.id, 0}, {out.id, 0});
      assert(_Height(graph, {}) > 0.0f);
    }
  }
  {
    // Each 2D noise runs, changes with position and repeats itself; the
    // FastNoise2 kinds differ from each other
    std::vector<float> values;
    for (const ID id : {ID::FN2_Simplex2D, ID::FN2_Perlin2D, ID::FN2_Value2D,
                        ID::FN2_Cellular2D, ID::OpenSimplex2}) {
      PCG::ProgramGraph graph;
      auto& x = _Add(graph, ID::InputX);
      auto& y = _Add(graph, ID::InputY);
      auto& noise = _Add(graph, id);
      auto& out = _Add(graph, ID::OutputHeight);
      graph.Connect({x.id, 0}, {noise.id, 0});
      graph.Connect({y.id, 0}, {noise.id, 1});
      graph.Connect({noise.id, 0}, {out.id, 0});
      const float a = _Height(graph, {13.0f, 7.0f});
      assert(!std::isnan(a) && a == _Height(graph, {13.0f, 7.0f}));
      assert(a != _Height(graph, {113.0f, 57.0f}));
      values.push_back(a);
    }
    for (size_t i = 0; i < 4; ++i)
      for (size_t j = i + 1; j < 4; ++j)
        assert(values[i] != values[j]);
  }
  {
    // Domain warp: moved by up to its amplitude, not at all with none
    PCG::ProgramGraph graph;
    auto& x = _Add(graph, ID::InputX);
    auto& y = _Add(graph, ID::InputY);
    auto& warp = _Add(graph, ID::DomainWarp);
    auto& out = _Add(graph, ID::OutputHeight);
    graph.Connect({x.id, 0}, {warp.id, 0});
    graph.Connect({y.id, 0}, {warp.id, 1});
    graph.Connect({warp.id, 0}, {out.id, 0});
    const float moved = _Height(graph, {13.0f, 7.0f});
    assert(moved != 13.0f && std::abs(moved - 13.0f) <= 10.0f);
    warp.params[2] = 0.0f;
    assert(_Height(graph, {13.0f, 7.0f}) == 13.0f);
  }
  {
    // A curve: through its points, level past its ends, and never above
    // or below two points between them
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-5f; };
    const Math::CurveSampler line(Math::Curve{{{0.0f, 0.0f}, {1.0f, 1.0f}}});
    assert(near(line.Sample(0.25f), 0.25f) && line.Sample(-5.0f) == 0.0f &&
           line.Sample(9.0f) == 1.0f);
    // Given out of order, sorted
    const Math::CurveSampler bend(
        Math::Curve{{{2.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 1.0f}}});
    assert(bend.Sample(1.0f) == 1.0f && bend.Sample(1.5f) == 1.0f);
    for (float x = 0.0f; x <= 1.0f; x += 0.01f)
      // (within float rounding of the cubic's terms)
      assert(bend.Sample(x) >= 0.0f && bend.Sample(x) <= 1.0f + 1e-6f);
    assert(Math::CurveSampler(Math::Curve{}).Sample(3.0f) == 0.0f);

    // As a node: x through it, then folded with x unlinked
    PCG::ProgramGraph graph;
    auto& x = _Add(graph, ID::InputX);
    auto& curve = _Add(graph, ID::Curve);
    auto& out = _Add(graph, ID::OutputHeight);
    curve.params[0] = Math::Curve{{{0.0f, 0.0f}, {10.0f, 100.0f}}};
    graph.Connect({x.id, 0}, {curve.id, 0});
    graph.Connect({curve.id, 0}, {out.id, 0});
    assert(near(_Height(graph, {5.0f, 0.0f}), 50.0f));
    assert(_Height(graph, {20.0f, 0.0f}) == 100.0f);
    // Saved and read back with its points
    PCG::ProgramGraph restored;
    assert(PCG::GraphSerializer::FromJson(
        PCG::GraphSerializer::ToJson(graph), restored));
    assert(std::get<Math::Curve>(restored.GetNode(curve.id).params[0]) ==
           std::get<Math::Curve>(curve.params[0]));
    graph.Disconnect({x.id, 0}, {curve.id, 0});
    curve.default_inputs[0] = 2.5f;
    assert(near(_Height(graph, {}), 25.0f));
    // No points: a compile error on the node
    curve.params[0] = Math::Curve{};
    PCG::GraphRuntime runtime;
    const PCG::CompilationResult result = runtime.Compile(graph);
    assert(!result.success && result.node_id == static_cast<int>(curve.id));
  }
  {
    // Each output fills its own Sample field, whatever their order: a
    // weight output first doesn't become the height
    PCG::ProgramGraph graph;
    auto& weight = _Add(graph, ID::OutputWeight);
    auto& height = _Add(graph, ID::OutputHeight);
    weight.default_inputs[0] = 0.25f;
    weight.params[0] = 2;
    height.default_inputs[0] = 7.0f;
    PCG::GraphRuntime runtime;
    assert(runtime.Compile(graph).success);
    assert(runtime.WeightLayers() == 1u << 2);
    PCG::GraphRuntime::State state;
    runtime.PrepareState(state, 1);
    PCG::Sample sample;
    runtime.GenerateSingle(state, {}, sample);
    assert(sample.height == 7.0f && sample.weights[2] == 0.25f);
    assert(sample.weights[0] == 0.0f);
  }
  {
    // A graph volume's terrain: the height x + 2y over its bounds, up y
    PCG::GeneratorGraph generator;
    PCG::ProgramGraph& graph = *generator.GetGraph();
    auto& x = _Add(graph, ID::InputX);
    auto& y = _Add(graph, ID::InputY);
    auto& twice = _Add(graph, ID::Multiply);
    auto& plus = _Add(graph, ID::Add);
    auto& out = _Add(graph, ID::OutputHeight);
    twice.default_inputs[1] = 2.0f;
    graph.Connect({y.id, 0}, {twice.id, 0});
    graph.Connect({x.id, 0}, {plus.id, 0});
    graph.Connect({twice.id, 0}, {plus.id, 1});
    graph.Connect({plus.id, 0}, {out.id, 0});
    assert(generator.Compile().success);
    // A block: 5 x 5 samples, then a skirt 3 deep of 5 down each edge
    const Geometry::MeshData mesh = PCG::GraphVolumes::Block(
        generator, {{0.0f, 10.0f}, {4.0f, 14.0f}}, 5, 3.0f).mesh;
    assert(mesh.vertices.size() == 25 + 4 * 5);
    assert(mesh.indices.size() == 16 * 6 + 4 * 4 * 12);
    assert(mesh.vertices[6].position == glm::vec3(1.0f, 23.0f, 11.0f));
    assert(mesh.vertices[24].position == glm::vec3(4.0f, 32.0f, 14.0f));
    assert(mesh.vertices[25].position == glm::vec3(0.0f, 17.0f, 10.0f));
    for (size_t i = 0; i < 25; ++i)
      assert(mesh.vertices[i].normal.y > 0.0f);
    assert(PCG::GraphVolumes::Block(generator, {{0.0f, 10.0f}, {4.0f, 14.0f}},
                                    5, 3.0f)
               .weights.empty());
    {
      // Output Weight x on layer 3: a weight per vertex, its skirt's its
      // edge vertex's
      auto& weight = _Add(graph, ID::OutputWeight);
      weight.params[0] = 3;
      graph.Connect({x.id, 0}, {weight.id, 0});
      assert(generator.Compile().success && generator.WeightLayers() == 8u);
      const PCG::GraphVolumes::BlockData block = PCG::GraphVolumes::Block(
          generator, {{0.0f, 10.0f}, {4.0f, 14.0f}}, 5, 3.0f);
      assert(block.weights.size() == block.mesh.vertices.size());
      assert(block.weights[6][3] == 1.0f && block.weights[24][3] == 4.0f);
      assert(block.weights[30][3] == block.weights[20][3]);
      assert(block.mesh.vertices[6].position.y == 23.0f);
      graph.RemoveNode(weight.id);
      assert(generator.Compile().success && generator.WeightLayers() == 0);
    }
    {
      // Height x * x: a curve, so an edge normal from one block's samples
      // alone would differ; neighbours' shared edge normals match
      PCG::GeneratorGraph curve;
      PCG::ProgramGraph& nodes = *curve.GetGraph();
      auto& at = _Add(nodes, ID::InputX);
      auto& square = _Add(nodes, ID::Multiply);
      auto& height = _Add(nodes, ID::OutputHeight);
      nodes.Connect({at.id, 0}, {square.id, 0});
      nodes.Connect({at.id, 0}, {square.id, 1});
      nodes.Connect({square.id, 0}, {height.id, 0});
      assert(curve.Compile().success);
      const Geometry::MeshData left = PCG::GraphVolumes::Block(
          curve, {{0.0f, 0.0f}, {4.0f, 4.0f}}, 5, 1.0f).mesh;
      const Geometry::MeshData right = PCG::GraphVolumes::Block(
          curve, {{4.0f, 0.0f}, {8.0f, 4.0f}}, 5, 1.0f).mesh;
      for (uint32_t row = 0; row < 5; ++row)
        assert(left.vertices[row * 5 + 4].normal ==
               right.vertices[row * 5].normal);
      // Slope 2x at x = 4: (-8, 1, 0) normalised
      assert(glm::length(left.vertices[4].normal -
                         glm::normalize(glm::vec3(-8.0f, 1.0f, 0.0f))) <
             1e-6f);
    }
    {
      // Height x^3, where a slope 2 wide and one 1 wide differ: a coarse
      // block (spacing 2) beside a fine one (spacing 1) agrees at the
      // vertices they share once both edges take the finest step
      PCG::GeneratorGraph cubic;
      PCG::ProgramGraph& nodes = *cubic.GetGraph();
      auto& at = _Add(nodes, ID::InputX);
      auto& cube = _Add(nodes, ID::PowerInt);
      auto& height = _Add(nodes, ID::OutputHeight);
      cube.params[0] = 3;
      nodes.Connect({at.id, 0}, {cube.id, 0});
      nodes.Connect({cube.id, 0}, {height.id, 0});
      assert(cubic.Compile().success);
      const auto block = [&](PCG::GraphVolumes::Area area, float step) {
        return PCG::GraphVolumes::Block(cubic, area, 5, 1.0f, step).mesh;
      };
      const PCG::GraphVolumes::Area coarse{{0.0f, 0.0f}, {8.0f, 8.0f}};
      const PCG::GraphVolumes::Area fine{{8.0f, 0.0f}, {12.0f, 4.0f}};
      // Coarse rows 0-2 (z 0, 2, 4) at x = 8 are fine rows 0, 2, 4 at x = 8
      const auto agree = [](const Geometry::MeshData& a,
                            const Geometry::MeshData& b) {
        for (uint32_t row = 0; row < 3; ++row)
          if (a.vertices[row * 5 + 4].normal != b.vertices[row * 10].normal)
            return false;
        return true;
      };
      assert(!agree(block(coarse, 0.0f), block(fine, 0.0f)));
      assert(agree(block(coarse, 1.0f), block(fine, 1.0f)));
      // Inside, a block keeps its own spacing's slopes
      assert(block(coarse, 1.0f).vertices[6].normal ==
             block(coarse, 0.0f).vertices[6].normal);
    }
    // Nothing from a graph that doesn't compile
    PCG::GeneratorGraph empty;
    const PCG::GraphVolumes::Area unit{{0.0f, 0.0f}, {1.0f, 1.0f}};
    assert(
        PCG::GraphVolumes::Block(empty, unit, 4, 1.0f).mesh.vertices.empty());
    // Nor from one an edit broke, though it compiled before
    graph.RemoveNode(out.id);
    assert(!generator.Compile().success && !generator.IsCompiled());
    assert(PCG::GraphVolumes::Block(generator, unit, 4, 1.0f)
               .mesh.vertices.empty());
  }
  {
    // The blocks around a viewer: finest where it stands, never two over
    // each other, and inside bounds they tile them whole
    using Volumes = PCG::GraphVolumes;
    PCG::GeneratorGraph::Terrain terrain;
    terrain.block_size = 64.0f;
    terrain.levels = 4;  // roots 512 m
    terrain.view_distance = 1000.0f;
    const auto overlap = [](const Volumes::Area& a, const Volumes::Area& b) {
      return a.first.x < b.second.x && b.first.x < a.second.x &&
             a.first.y < b.second.y && b.first.y < a.second.y;
    };
    const auto check = [&](glm::vec2 viewer,
                           const std::optional<Volumes::Area>& bounds) {
      const auto keys =
          Volumes::Select(terrain, std::span(&viewer, 1), bounds);
      assert(!keys.empty());
      const Volumes::BlockKey here{0, int(std::floor(viewer.x / 64.0f)),
                                   int(std::floor(viewer.y / 64.0f))};
      assert(std::find(keys.begin(), keys.end(), here) != keys.end());
      float covered = 0.0f;
      for (size_t i = 0; i < keys.size(); ++i) {
        const Volumes::Area a = Volumes::BlockArea(terrain, keys[i], bounds);
        covered += (a.second.x - a.first.x) * (a.second.y - a.first.y);
        for (size_t j = i + 1; j < keys.size(); ++j)
          assert(!overlap(a, Volumes::BlockArea(terrain, keys[j], bounds)));
      }
      return covered;
    };
    check({5000.0f, -3000.0f}, std::nullopt);
    assert(check({10.0f, 10.0f}, Volumes::Area{{0.0f, 0.0f},
                                               {512.0f, 512.0f}}) ==
           512.0f * 512.0f);
    // Out of reach of the bounds: nothing
    const glm::vec2 far(5000.0f, 5000.0f);
    assert(Volumes::Select(terrain, std::span(&far, 1),
                           Volumes::Area{{0.0f, 0.0f}, {512.0f, 512.0f}})
               .empty());
    // Two viewers: finest where each stands, still never two over each
    // other, and as many blocks as either alone when they stand together
    const glm::vec2 apart[] = {{10.0f, 10.0f}, {3000.0f, -2000.0f}};
    const auto both = Volumes::Select(terrain, apart, std::nullopt);
    for (const glm::vec2 viewer : apart)
      assert(std::find(both.begin(), both.end(),
                       Volumes::BlockKey{
                           0, int(std::floor(viewer.x / 64.0f)),
                           int(std::floor(viewer.y / 64.0f))}) != both.end());
    for (size_t i = 0; i < both.size(); ++i)
      for (size_t j = i + 1; j < both.size(); ++j)
        assert(!overlap(Volumes::BlockArea(terrain, both[i], std::nullopt),
                        Volumes::BlockArea(terrain, both[j], std::nullopt)));
    const glm::vec2 together[] = {apart[0], apart[0]};
    assert(Volumes::Select(terrain, together, std::nullopt).size() ==
           Volumes::Select(terrain, std::span(apart, 1), std::nullopt).size());
  }
  {
    // Batches give what single samples give, across a batch's end
    PCG::GeneratorGraph generator;
    PCG::ProgramGraph& graph = *generator.GetGraph();
    auto& x = _Add(graph, ID::InputX);
    auto& y = _Add(graph, ID::InputY);
    auto& noise = _Add(graph, ID::UberFBM);
    auto& times = _Add(graph, ID::Multiply);
    auto& plus = _Add(graph, ID::Add);
    auto& out = _Add(graph, ID::OutputHeight);
    times.default_inputs[1] = 40.0f;
    graph.Connect({x.id, 0}, {noise.id, 0});
    graph.Connect({y.id, 0}, {noise.id, 1});
    graph.Connect({noise.id, 0}, {times.id, 0});
    graph.Connect({times.id, 0}, {plus.id, 0});
    graph.Connect({x.id, 0}, {plus.id, 1});
    graph.Connect({plus.id, 0}, {out.id, 0});
    assert(generator.Compile().success);
    std::vector<glm::vec2> positions;
    for (int i = 0; i < 600; ++i)
      positions.push_back({i * 3.7f - 900.0f, i * -1.3f + 50.0f});
    std::vector<PCG::Sample> samples;
    generator.GenerateSeries(positions, samples);
    assert(samples.size() == positions.size());
    for (size_t i = 0; i < positions.size(); ++i)
      assert(samples[i].height ==
             generator.GenerateSingle(positions[i]).height);
  }
  {
    // A debug compile runs every node, without an output, and finds each
    // one's values: an input's, an unlinked node's, and a merged twin's
    PCG::ProgramGraph graph;
    auto& x = _Add(graph, ID::InputX);
    auto& twice = _Add(graph, ID::Multiply);
    auto& twin = _Add(graph, ID::Multiply);
    auto& lone = _Add(graph, ID::Add);
    twice.default_inputs[1] = twin.default_inputs[1] = 2.0f;
    lone.default_inputs = {1.0f, 2.0f};
    graph.Connect({x.id, 0}, {twice.id, 0});
    graph.Connect({x.id, 0}, {twin.id, 0});
    PCG::GraphRuntime runtime;
    assert(!runtime.Compile(graph).success);
    assert(runtime.Compile(graph, true).success);
    PCG::GraphRuntime::State state;
    runtime.PrepareState(state, 2);
    const glm::vec2 at[] = {{3.0f, 0.0f}, {5.0f, 0.0f}};
    PCG::Sample samples[2];
    runtime.GenerateSet(state, at, samples);
    const auto value = [&](uint32_t node, int sample) {
      return state.GetBuffer(runtime.OutputAddress(node, 0)).data[sample];
    };
    assert(value(x.id, 1) == 5.0f);
    assert(value(twice.id, 0) == 6.0f && value(twin.id, 1) == 10.0f);
    assert(value(lone.id, 0) == 3.0f);
    assert(runtime.OutputAddress(lone.id, 1) == -1);
  }
  {
    // Undo and redo step through a graph's states as its JSON; an edit
    // after an undo drops what redo had, and a state goes back as it was
    PCG::ProgramGraph graph;
    EditHistory<nlohmann::json> history;
    const nlohmann::json none = PCG::GraphSerializer::ToJson(graph);
    history.Reset(none);
    auto& x = _Add(graph, ID::InputX);
    const nlohmann::json one = PCG::GraphSerializer::ToJson(graph);
    history.Record(one);
    history.Record(one);  // nothing changed: no step
    auto& out = _Add(graph, ID::OutputHeight);
    graph.Connect({x.id, 0}, {out.id, 0});
    const nlohmann::json two = PCG::GraphSerializer::ToJson(graph);
    history.Record(two);
    assert(history.CanUndo() && !history.CanRedo());
    assert(history.Undo() == one);
    assert(history.Undo() == none);
    assert(!history.CanUndo() && history.CanRedo());
    assert(history.Redo() == one);
    assert(history.Redo() == two);
    assert(!history.CanRedo());
    assert(history.Undo() == one);
    history.Record(none);
    assert(!history.CanRedo() && history.Undo() == one);
    PCG::ProgramGraph restored;
    assert(PCG::GraphSerializer::FromJson(two, restored));
    assert(PCG::GraphSerializer::ToJson(restored) == two);
  }

  // A material asset: textures stored project-relative, read back absolute
  {
    const std::filesystem::path root = "C:/project";
    Content::MaterialData data;
    data.base_color = {0.2f, 0.4f, 0.6f, 0.5f};
    data.roughness = 0.25f;
    data.albedo_map = (root / "textures/rock.png").string();
    data.blend = Content::MaterialBlend::Mask;
    data.double_sided = true;
    const nlohmann::json file = MaterialFile::Write(data, root);
    assert(file["albedo_map"] == "textures/rock.png");
    assert(file["blend"] == "Mask" && file["normal_map"] == "");
    Content::MaterialData read;
    assert(MaterialFile::Read(file, root, read));
    assert(read.is_pbr && read.base_color == data.base_color);
    assert(read.roughness == 0.25f && read.double_sided);
    assert(read.blend == Content::MaterialBlend::Mask);
    assert(std::filesystem::path(read.albedo_map) ==
           std::filesystem::path(data.albedo_map));
    assert(read.normal_map.empty());
    assert(MaterialFile::Write(read, root) == file);
    assert(!MaterialFile::Read(nlohmann::json::array(), root, read));
  }

  std::cout << "Graph node tests passed\n";
}

}  // namespace Tests
