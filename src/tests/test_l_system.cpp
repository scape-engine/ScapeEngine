// The plant L-system (Math::GrowLSystem): rewriting (stochastic rules too),
// the turtle's moves, turns, brackets, scales and marks; the tube mesh
// (Shapes::TubesData); and the .lsystem asset: its file, its meshes through
// the mesh loader's maker, and the L-System source's points

#undef NDEBUG
#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>

#include "engine/content/loaders/material_loader.h"
#include "engine/content/loaders/mesh_loader.h"
#include "engine/math/l_system.h"
#include "engine/pcg/points/l_system_source.h"
#include "engine/renderer/primitives/shapes.h"

namespace Tests {

namespace {

bool _Near(const glm::vec3& a, const glm::vec3& b) {
  return glm::length(a - b) < 1e-4f;
}

Math::LSystemShape _Grow(const Math::LSystem& system, uint64_t seed = 1) {
  Math::LSystemShape shape;
  std::string error;
  assert(Math::GrowLSystem(system, seed, shape, error));
  return shape;
}

}  // namespace

void TestLSystem() {
  using namespace Math;
  std::string error;

  // Rewriting: Lindenmayer's algae, A -> AB, B -> A
  LSystem algae;
  algae.axiom = "A";
  algae.rules = {{'A', "AB"}, {'B', "A"}};
  algae.iterations = 5;
  assert(_Grow(algae).symbols == "ABAABABAABAAB");
  assert(_Grow(algae).segments.empty());

  // The turtle: up +y, + turns toward -x, & pitches toward -z
  LSystem turtle;
  turtle.rules.clear();
  turtle.iterations = 0;
  turtle.angle = 90.0f;
  turtle.axiom = "F+F";
  LSystemShape shape = _Grow(turtle);
  assert(shape.segments.size() == 2);
  assert(_Near(shape.segments[0].end, {0, 1, 0}));
  assert(_Near(shape.segments[1].end, {-1, 1, 0}));
  turtle.axiom = "&F";
  assert(_Near(_Grow(turtle).segments[0].end, {0, 0, -1}));
  turtle.axiom = "^F";
  assert(_Near(_Grow(turtle).segments[0].end, {0, 0, 1}));
  turtle.axiom = "|F";
  assert(_Near(_Grow(turtle).segments[0].end, {0, -1, 0}));
  // A roll leaves the heading, then + turns about the rolled up
  turtle.axiom = "\\+F";
  assert(_Near(_Grow(turtle).segments[0].end, {0, 0, 1}));

  // Brackets: a side branch, then on from where it was
  turtle.axiom = "F[+F]fF";
  shape = _Grow(turtle);
  assert(shape.segments.size() == 3);
  assert(shape.segments[1].depth == 1 && shape.segments[2].depth == 0);
  assert(_Near(shape.segments[2].start, {0, 2, 0}));
  assert(_Near(shape.segments[2].end, {0, 3, 0}));

  // Scales: ! the radius, ' the step
  turtle.axiom = "F!'F";
  turtle.radius = 0.1f;
  shape = _Grow(turtle);
  assert(std::abs(shape.segments[1].radius - 0.07f) < 1e-6f);
  assert(std::abs(glm::length(shape.segments[1].end - shape.segments[1].start) -
                  0.9f) < 1e-5f);

  // Marks: where the turtle is, its frame y along the heading
  turtle.axiom = "F[+L]L";
  turtle.marks = "L";
  shape = _Grow(turtle);
  assert(shape.marks.size() == 2 && shape.marks[0].symbol == 'L');
  assert(_Near(glm::vec3(shape.marks[0].transform[3]), {0, 1, 0}));
  assert(_Near(glm::vec3(shape.marks[0].transform[1]), {-1, 0, 0}));
  assert(_Near(glm::vec3(shape.marks[1].transform[1]), {0, 1, 0}));

  // Stochastic rules: the same seed, the same plant; others differ
  LSystem bush;
  bush.axiom = "F";
  bush.rules = {{'F', "F[+F]F"}, {'F', "F[-F]F"}, {'F', "FF", 0.5f}};
  bush.iterations = 4;
  bush.angle_jitter = 5.0f;
  assert(_Grow(bush, 9).symbols == _Grow(bush, 9).symbols);
  bool differs = false;
  for (uint64_t s = 10; s < 20 && !differs; ++s)
    differs = _Grow(bush, s).symbols != _Grow(bush, 9).symbols;
  assert(differs);

  // Limits and wrong strings say why
  LSystem big = bush;
  big.max_symbols = 50;
  assert(!GrowLSystem(big, 1, shape, error));
  assert(error.find("passes 50") != std::string::npos);
  turtle.axiom = "F]";
  assert(!GrowLSystem(turtle, 1, shape, error));

  // Tubes: a ring at each end, every vertex `radius` from its axis, faces
  // winding outward (glTF's front)
  const std::vector<TurtleSegment> segments = {
      {{0, 0, 0}, {0, 2, 0}, 0.25f}, {{0, 2, 0}, {1, 3, 0}, 0.1f},
      {{0, 0, 0}, {0, 0, 0}, 0.1f}};  // no length: left out
  const Geometry::MeshData tubes = Shapes::TubesData(segments, 6);
  assert(tubes.vertices.size() == 2 * 2 * 7);
  assert(tubes.indices.size() == 2 * 6 * 6);
  for (size_t t = 0; t < tubes.indices.size(); t += 3) {
    const auto& a = tubes.vertices[tubes.indices[t]];
    const auto& b = tubes.vertices[tubes.indices[t + 1]];
    const auto& c = tubes.vertices[tubes.indices[t + 2]];
    const glm::vec3 face =
        glm::cross(b.position - a.position, c.position - a.position);
    assert(glm::dot(face, a.normal + b.normal + c.normal) > 0.0f);
  }
  for (size_t v = 0; v < 14; ++v) {
    const glm::vec3 p = tubes.vertices[v].position;
    assert(std::abs(glm::length(glm::vec2(p.x, p.z)) - 0.25f) < 1e-5f);
  }

  // The file, written and read back the same
  PCG::LSystemFile file;
  file.system = bush;
  file.system.marks = "L";
  file.system.rules.push_back({'X', "F[+L]"});
  file.system.axiom = "FX";
  file.seed = 4;
  file.sides = 5;
  file.mark_models = {{'L', "primitive:sphere"}};
  PCG::LSystemFile read;
  assert(PCG::ReadLSystem(PCG::WriteLSystem(file), read, error));
  assert(PCG::WriteLSystem(read) == PCG::WriteLSystem(file));
  assert(read.system.rules[3].symbol == 'X' && read.mark_models[0].first == 'L');
  assert(!PCG::ReadLSystem(nlohmann::json::object(), read, error));

  // As a model: the mesh loader's maker makes its tubes, one node, no
  // materials
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / "l_system_test";
  std::filesystem::create_directories(root);
  const std::filesystem::path path = root / "bush.lsystem";
  assert(PCG::SaveLSystem(path, file, error));
  Content::MeshLoader::SetMaker(".lsystem", PCG::LSystemMeshes);
  assert(Content::MeshLoader::IsSupported(path.string()));
  const auto meshes = Content::MeshLoader::Load(path.string());
  Math::LSystemShape grown;
  assert(Math::GrowLSystem(file.system, file.seed, grown, error));
  size_t drawn = 0;
  for (const TurtleSegment& seg : grown.segments)
    drawn += glm::length(seg.end - seg.start) > 1e-6f && seg.radius > 0.0f;
  assert(meshes.size() == 1 && meshes[0].vertices.size() == drawn * 2 * 6);
  const Content::SceneData scene = Content::MeshLoader::LoadScene(path.string());
  assert(scene.mesh_data.size() == 1 && scene.root.mesh_indices.size() == 1);
  assert(Content::MaterialLoader::LoadFromScene(path.string()).empty());

  // The source: the branches, then a point per mark with a model
  PCG::LSystemSource source;
  source.system = "bush.lsystem";
  std::vector<PCG::Point> points;
  assert(source.Build(root, points, error));
  assert(points.size() == 1 + grown.marks.size());
  assert(points[0].attributes["model"] == "bush.lsystem");
  assert(points[1].attributes["model"] == "primitive:sphere");
  assert(points[1].attributes["symbol"] == "L");
  assert(_Near(points[1].position, glm::vec3(grown.marks[0].transform[3])));
  PCG::LSystemSource copy;
  copy.Read(source.Write());
  assert(copy.Write() == source.Write());
  std::filesystem::remove_all(root);

  std::cerr << "L-system: OK\n";
}

}  // namespace Tests
