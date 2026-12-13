// The plant L-system (Math::GrowLSystem): rewriting (stochastic rules too),
// the turtle's moves, turns, brackets, scales and marks; the tube mesh
// (Shapes::TubesData); and the .lsystem asset: its file, its meshes through
// the mesh loader's maker, and the L-System source's points

#undef NDEBUG
#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "engine/content/loaders/material_loader.h"
#include "engine/content/loaders/mesh_loader.h"
#include "engine/math/l_system.h"
#include "engine/pcg/points/l_system_source.h"
#include "engine/pcg/procworld/instancing/point_instancer.h"
#include "engine/renderer/material/material_library.h"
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

  // Parametric: values carried and computed, conditions pick the rule
  {
    LSystem p;
    p.axiom = "A(1)";
    p.iterations = 4;
    p.rules = {{'A', "F(x) A(x*2)", 1.0f, "x", "x < 4"},
               {'A', "B(x+c)", 1.0f, "x", "x >= 4"}};
    p.constants = {{"c", 0.5f}};
    std::string error;
    LSystemShape grown;
    assert(GrowLSystem(p, 1, grown, error));
    assert(grown.symbols == "F(1)F(2)B(4.5)");
    assert(grown.segments.size() == 2);
    assert(_Near(grown.segments[1].end, {0, 3, 0}));  // moved 1 + 2
    // Precedence, brackets, power, && ||, unary minus, spaces
    p.axiom = "A( 2 )";
    p.iterations = 1;
    p.rules = {{'A', "X(-x + 3 * 2 ^ 2, (x + 1) * 2, x % 3, "
                     "x > 1 && x < 3 || 0, x == 2 && !(x != 2) )",
                1.0f, "x", ""}};
    assert(!GrowLSystem(p, 1, grown, error));  // ! is no operator
    p.rules[0].successor =
        "X(-x + 3 * 2 ^ 2, (x + 1) * 2, x % 3, x > 1 && x < 3 || 0)";
    assert(GrowLSystem(p, 1, grown, error));
    assert(grown.symbols == "X(10,6,2,1)");
    // A rule with parameters skips modules with another count; one
    // without them takes any
    p.axiom = "A A(1) A(1,2)";
    p.rules = {{'A', "B", 1.0f, "x, y", ""}};
    assert(GrowLSystem(p, 1, grown, error));
    assert(grown.symbols == "AA(1)B");
    p.rules = {{'A', "B", 1.0f, "", ""}};
    assert(GrowLSystem(p, 1, grown, error));
    assert(grown.symbols == "BBB");
    // The turtle reads values: turns in degrees, radius and step set, size
    p.axiom = "!(0.5) +(90) F(2) '(3) F L(0.25)";
    p.iterations = 0;
    p.marks = "L";
    assert(GrowLSystem(p, 1, grown, error));
    assert(_Near(grown.segments[0].end, {-2, 0, 0}));
    assert(_Near(grown.segments[1].end, {-5, 0, 0}));
    assert(std::abs(grown.segments[0].radius - 0.5f) < 1e-6f);
    assert(grown.marks.size() == 1 && grown.marks[0].size == 0.25f);
    // Wrong names and brackets say where
    p.axiom = "A(y)";
    assert(!GrowLSystem(p, 1, grown, error));
    assert(error.find("axiom") != std::string::npos &&
           error.find("\"y\"") != std::string::npos);
    p.axiom = "A(1";
    assert(!GrowLSystem(p, 1, grown, error));
    p.axiom = "A(1)";
    p.iterations = 1;
    p.rules = {{'A', "B(z)", 1.0f, "x", ""}};
    assert(!GrowLSystem(p, 1, grown, error));
    assert(error.find("rule for A") != std::string::npos);
  }

  // Functions: degrees for angles, random from the seed
  {
    LSystem p;
    p.iterations = 0;
    p.axiom = "X(sin(30), max(1, 2), clamp(5, 0, 3), atan2(1, 1), "
              "floor(2.7), random(2, 2), pow(2, 3) + abs(-1))";
    LSystemShape grown;
    std::string error;
    assert(GrowLSystem(p, 1, grown, error));
    assert(grown.symbols == "X(0.5,2,3,45,2,2,9)");
    p.axiom = "X(random(), random(), random())";
    LSystemShape again;
    assert(GrowLSystem(p, 7, grown, error) && GrowLSystem(p, 7, again, error));
    assert(grown.symbols == again.symbols);
    assert(GrowLSystem(p, 8, again, error) && grown.symbols != again.symbols);
    p.axiom = "X(foo(1))";
    assert(!GrowLSystem(p, 1, grown, error) &&
           error.find("no function") != std::string::npos);
    p.axiom = "X(min(1))";
    assert(!GrowLSystem(p, 1, grown, error) &&
           error.find("min takes 2") != std::string::npos);
  }

  // Context: a signal moving along, side branches skipped, ignored symbols
  // passed over, context values bound, context rules first
  {
    LSystem p;
    p.iterations = 2;
    p.axiom = "BAAA";
    p.rules = {{'A', "B", 1.0f, "", "", "B", ""}, {'B', "A"}};
    assert(_Grow(p).symbols == "AABA");
    p.iterations = 1;
    p.axiom = "A[X]C";
    p.rules = {{'C', "D", 1.0f, "", "", "A", ""},
               {'X', "Y", 1.0f, "", "", "A", ""}};
    assert(_Grow(p).symbols == "A[Y]D");
    p.rules = {{'A', "B", 1.0f, "", "", "", "C"},
               {'X', "Z", 1.0f, "", "", "", "C"}};
    assert(_Grow(p).symbols == "B[X]C");  // X's branch ends first
    p.axiom = "A+C";
    p.rules = {{'A', "B", 1.0f, "", "", "", "C"}};
    assert(_Grow(p).symbols == "A+C");
    p.ignore = "+";
    assert(_Grow(p).symbols == "B+C");
    p.ignore.clear();
    p.axiom = "A(1)B(5)";
    p.rules = {{'B', "B(x+y)", 1.0f, "y", "x < 2", "A(x)", ""}};
    assert(_Grow(p).symbols == "A(1)B(6)");
    p.axiom = "A(3)B(5)";
    assert(_Grow(p).symbols == "A(3)B(5)");  // condition fails
    p.axiom = "BAA";
    p.rules = {{'A', "X"}, {'A', "Y", 1.0f, "", "", "B", ""}};
    assert(_Grow(p).symbols == "BYX");
    p.rules = {{'A', "X", 1.0f, "", "", "[B", ""}};
    LSystemShape grown;
    std::string error;
    assert(!GrowLSystem(p, 1, grown, error) &&
           error.find("context") != std::string::npos);
  }

  // Taper: each F narrows by it and the next starts there
  turtle.axiom = "FF";
  turtle.taper = 0.5f;
  shape = _Grow(turtle);
  assert(std::abs(shape.segments[0].EndRadius() - 0.05f) < 1e-6f);
  assert(std::abs(shape.segments[1].radius - 0.05f) < 1e-6f);
  assert(std::abs(shape.segments[1].EndRadius() - 0.025f) < 1e-6f);
  turtle.taper = 1.0f;

  // Tropism: a level branch bends down toward gravity, an upright one
  // (already along it, or against it) doesn't
  turtle.axiom = "+FFFF";
  turtle.tropism = {0, -1, 0};
  turtle.tropism_strength = 0.3f;
  shape = _Grow(turtle);
  assert(shape.segments.back().end.y < shape.segments.front().end.y - 0.1f);
  turtle.axiom = "FF";
  shape = _Grow(turtle);
  assert(_Near(shape.segments[1].end, {0, 2, 0}));
  turtle.tropism_strength = 0.0f;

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

  // Tubes narrow to a segment's end radius
  {
    TurtleSegment cone{{0, 0, 0}, {0, 1, 0}, 0.4f, 0, 0.1f};
    const Geometry::MeshData mesh = Shapes::TubesData({cone}, 4);
    const glm::vec3 top = mesh.vertices[5].position;
    assert(std::abs(glm::length(glm::vec2(top.x, top.z)) - 0.1f) < 1e-5f);
  }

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
  {
    PCG::LSystemFile valued = file;
    valued.system.rules.push_back(
        {'A', "F(x)A(x+k)", 2.0f, "x", "x < 3", "B", "C(y)"});
    valued.system.ignore = "+-";
    valued.system.constants = {{"k", 0.5f}};
    PCG::LSystemFile back;
    assert(PCG::ReadLSystem(PCG::WriteLSystem(valued), back, error));
    assert(back.system.rules.back().parameters == "x" &&
           back.system.rules.back().condition == "x < 3" &&
           back.system.rules.back().left == "B" &&
           back.system.rules.back().right == "C(y)" &&
           back.system.ignore == "+-" &&
           back.system.constants.size() == 1 &&
           back.system.constants[0].value == 0.5f);
    assert(PCG::WriteLSystem(back) == PCG::WriteLSystem(valued));
  }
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

  // Variants: a number after the path, each its own seed; 0 the file's
  assert(Content::MeshLoader::SplitVariant("a/b.lsystem#12") ==
         std::make_pair(std::string("a/b.lsystem"), 12));
  assert(Content::MeshLoader::SplitVariant("a/b#1.lsystem").second == 0);
  assert(Content::MeshLoader::HasMaker(path.string() + "#3"));
  assert(PCG::LSystemSeed(4, 0) == 4 && PCG::LSystemSeed(4, 1) != 4);
  const auto variant = Content::MeshLoader::Load(path.string() + "#1");
  assert(variant.size() == 1);
  bool other_variant = false;
  for (int k = 1; k < 6 && !other_variant; ++k)
    other_variant = Content::MeshLoader::Load(path.string() + "#" +
                                              std::to_string(k))[0]
                        .vertices.size() != meshes[0].vertices.size();
  assert(other_variant);
  // A spawner picks one per point by its seed, for made models only
  {
    ProcWorld::PointInstancer::Models models;
    models.model = "bush.lsystem";
    models.variants = 4;
    PCG::Point point;
    point.attributes = {{"seed", 6}};
    assert(ProcWorld::PointInstancer::ModelOf(point, models) ==
           "bush.lsystem#2");
    point.attributes = {{"seed", 8}};
    assert(ProcWorld::PointInstancer::ModelOf(point, models) == "bush.lsystem");
    models.model = "rock.glb";
    assert(ProcWorld::PointInstancer::ModelOf(point, models) == "rock.glb");
  }

  // The branches' material: a .material, project-relative, found from the
  // file's folder up
  {
    std::filesystem::create_directories(root / "materials");
    std::filesystem::create_directories(root / "plants");
    std::ofstream(root / "materials" / "bark.material")
        << MaterialFile::Write(Content::MaterialData{}, root).dump();
    PCG::LSystemFile barked = file;
    barked.material = "materials/bark.material";
    assert(PCG::SaveLSystem(root / "plants" / "bark.lsystem", barked, error));
    Content::MeshLoader::SetMaker(".lsystem", PCG::LSystemMeshes,
                                  PCG::LSystemMaterials);
    assert(Content::MaterialLoader::LoadFromScene(
               (root / "plants" / "bark.lsystem").string() + "#2")
               .size() == 1);
    assert(PCG::LSystemMaterials(path).empty());  // none set
  }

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
  // A variant names its model so, and grows its own marks
  source.variant = 3;
  std::vector<PCG::Point> varied;
  assert(source.Build(root, varied, error));
  assert(varied[0].attributes["model"] == "bush.lsystem#3");
  std::filesystem::remove_all(root);

  std::cerr << "L-system: OK\n";
}

}  // namespace Tests
