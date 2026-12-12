// The superformula: its maths (a circle and sphere by default, distances
// exact along rays from the centre), the supershape primitive's name and
// mesh, and the shape nodes on the CPU and in a shader graph's shader (left
// in the temp folder: shader_graph_test/fs_graph_shape.sc, for shaderc)

#undef NDEBUG
#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "engine/math/super_formula.h"
#include "engine/pcg/graph/node_types.h"
#include "engine/pcg/texture/shader_graph.h"
#include "engine/pcg/texture/texture_graph.h"
#include "engine/renderer/primitives/shapes.h"

namespace Tests {

void TestSuperFormula() {
  using Math::SuperFormula;
  const auto near = [](float a, float b, float e = 1e-4f) {
    return std::abs(a - b) <= e;
  };

  // Defaults: a circle of radius 1 and a sphere, whatever the angle
  const SuperFormula circle;
  for (float angle : {0.0f, 0.7f, 2.0f, -3.0f})
    assert(near(Math::SuperRadius(circle, angle), 1.0f));
  assert(near(Math::SuperDistance(circle, 2.0f, {0.5f, 0.0f}), -1.5f));
  assert(near(Math::SuperDistance(circle, circle, 1.0f, {0.0f, 3.0f, 0.0f}),
              2.0f));

  // m 4, n 2 with a = b: a circle again; m 4, n1 1, n2 = n3 = 1: a diamond
  // (|x| + |y| = 1) touching the axes at 1
  const SuperFormula diamond{4.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
  assert(near(Math::SuperRadius(diamond, 0.0f), 1.0f));
  assert(near(Math::SuperRadius(diamond, 0.785398f), 0.707107f));

  // Exact along rays: twice a surface point is its own length outside
  const SuperFormula star{5.0f, 0.3f, 0.3f, 0.3f, 1.0f, 1.0f};
  const SuperFormula rounded{3.0f, 1.0f, 2.0f, 2.0f, 1.0f, 1.0f};
  for (float lon : {-2.5f, -0.4f, 0.9f, 2.2f})
    for (float lat : {-1.2f, -0.3f, 0.0f, 0.8f}) {
      const glm::vec3 p = Math::SuperPoint(star, rounded, lon, lat);
      assert(near(Math::SuperDistance(star, rounded, 1.0f, p), 0.0f, 1e-3f));
      assert(near(Math::SuperDistance(star, rounded, 1.0f, p * 2.0f),
                  glm::length(p), 1e-3f));
    }

  // The primitive's name, both ways
  {
    SuperFormula lon, lat;
    assert(Shapes::ParseSuperShape(Shapes::SuperShapeName(star, rounded), lon,
                                   lat));
    assert(near(lon.m, star.m) && near(lon.n1, star.n1) &&
           near(lat.m, rounded.m) && near(lat.n2, rounded.n2));
    assert(!Shapes::ParseSuperShape("sphere", lon, lat));
    assert(!Shapes::ParseSuperShape("supershape:1,2", lon, lat));
    // Its mesh: every vertex on the surface, unit normals
    const Geometry::MeshData mesh = Shapes::SuperShapeData(star, rounded, 32);
    assert(mesh.vertices.size() == 33u * 17u);
    for (const auto& v : mesh.vertices) {
      assert(near(Math::SuperDistance(star, rounded, 1.0f, v.position), 0.0f,
                  2e-3f));
      assert(near(glm::length(v.normal), 1.0f, 1e-3f));
    }
  }

  // The nodes: a five-pointed star's mask baked (inside at the centre, out
  // at a corner), and the same graph as a shader with the 3D node
  using PCG::NodeTypeID;
  PCG::ProgramGraph g;
  const auto add = [&](NodeTypeID id) -> PCG::ProgramGraph::Node& {
    return PCG::NodeTypeDB::Instance().AddNode(g, static_cast<uint32_t>(id));
  };
  auto& x = add(NodeTypeID::InputX);
  auto& y = add(NodeTypeID::InputY);
  auto& shape = add(NodeTypeID::SuperShape);
  shape.params[0] = 5.0f;
  shape.params[1] = 0.5f;
  shape.params[6] = 0.25f;
  g.Connect({x.id, 0}, {shape.id, 0});
  g.Connect({y.id, 0}, {shape.id, 1});
  auto& colour = add(NodeTypeID::OutputColour);
  g.Connect({shape.id, 1}, {colour.id, 0});
  Content::ImageData image;
  std::string error;
  const bool baked = PCG::TextureGraph::Bake(g, 9, 9, {}, image, error);
  if (!baked)
    std::cerr << "Super Shape bake: " << error << std::endl;
  assert(baked);
  const auto pixel = [&](int px, int py) {
    return image.pixels[(size_t(py) * 9 + px) * 4];
  };
  assert(pixel(4, 4) > 200 && pixel(0, 0) < 50);

  g.RemoveNode(colour.id);
  auto& solid = add(NodeTypeID::SuperShape3D);
  solid.params[0] = 6.0f;
  g.Connect({x.id, 0}, {solid.id, 0});
  g.Connect({y.id, 0}, {solid.id, 1});
  auto& out = add(NodeTypeID::MaterialOutput);
  g.Connect({shape.id, 1}, {out.id, 5});
  g.Connect({solid.id, 0}, {out.id, 2});
  PCG::ShaderGraph::Code code;
  const bool made = PCG::ShaderGraph::Generate(g, code, error);
  if (!made)
    std::cerr << "Super Shape shader: " << error << std::endl;
  assert(made && code.fragment.find("graphSuperShape3D(") != std::string::npos);
  const auto folder =
      std::filesystem::temp_directory_path() / "shader_graph_test";
  std::filesystem::create_directories(folder);
  std::ofstream(folder / "fs_graph_shape.sc") << code.fragment;
  std::ofstream(folder / "fs_graph_shape.shadow.sc") << code.shadow;

  std::cout << "Super formula: OK" << std::endl;
}

}  // namespace Tests
