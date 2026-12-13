// Part growth (Math::GrowParts): parts attach at their parents' locators by
// rule, counts and per-parent caps hold, At Least counts are met or the
// build fails, the same seed grows the same build; and the Part Grammar
// source: the .partgrammar file, locator names and the points a build gives

#undef NDEBUG
#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/math/part_grammar.h"
#include "engine/pcg/points/part_grammar_source.h"

namespace Tests {

namespace {

bool _Near(const glm::mat4& a, const glm::mat4& b) {
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r)
      if (std::abs(a[c][r] - b[c][r]) > 1e-4f)
        return false;
  return true;
}

// A tower: floors stack on floors (up 3 m), each floor takes windows on
// four sides, and a roof may top any floor
Math::PartGrammar _Tower() {
  using namespace Math;
  PartGrammar g;
  GrammarPart floor{"Floor"};
  floor.locators.push_back(
      {"up", glm::translate(glm::mat4(1.0f), glm::vec3(0, 3, 0))});
  for (int side = 0; side < 4; ++side)
    floor.locators.push_back(
        {"side", glm::rotate(glm::mat4(1.0f), side * glm::radians(90.0f),
                             glm::vec3(0, 1, 0)) *
                     glm::translate(glm::mat4(1.0f), glm::vec3(2, 1, 0))});
  floor.rules.push_back({"up", {{0, 3.0f}, {2, 1.0f}}});
  floor.rules.push_back({"side", {{1, 1.0f, 2}, {-1, 1.0f}}});
  g.parts = {floor, {"Window"}, {"Roof"}};
  g.base = 0;
  g.limits = {{0, PartLimitKind::NoMoreThan, 6}};
  return g;
}

}  // namespace

void TestPartGrammar() {
  using namespace Math;
  std::string error;

  // Growth: each part where its parent's locator puts it; floors at most
  // 6, at most 2 windows per floor, roofs only on top of floors
  const PartGrammar tower = _Tower();
  std::vector<PartPlacement> build, again, other;
  assert(GrowParts(tower, 3, build, error));
  assert(build[0].part == 0 && build[0].parent == -1);
  int floors = 0;
  std::vector<int> windows(build.size(), 0);
  for (size_t i = 0; i < build.size(); ++i) {
    const PartPlacement& p = build[i];
    floors += p.part == 0;
    if (p.parent < 0)
      continue;
    const PartPlacement& parent = build[p.parent];
    assert(parent.part == 0);  // only floors grow anything
    // On one of the parent's locators
    bool on_locator = false;
    for (const PartLocator& l : tower.parts[0].locators)
      on_locator |= _Near(p.transform, parent.transform * l.transform);
    assert(on_locator);
    if (p.part == 1)
      ++windows[p.parent];
    if (p.part == 0 || p.part == 2)
      assert(std::abs(p.transform[3].y - parent.transform[3].y - 3.0f) <
             1e-4f);
  }
  assert(floors >= 1 && floors <= 6);
  for (int w : windows)
    assert(w <= 2);
  // The same seed grows the same build
  assert(GrowParts(tower, 3, again, error));
  assert(again.size() == build.size());
  for (size_t i = 0; i < build.size(); ++i)
    assert(again[i].part == build[i].part &&
           again[i].parent == build[i].parent &&
           _Near(again[i].transform, build[i].transform));
  bool differs = false;
  for (uint64_t s = 4; s < 20 && !differs; ++s) {
    assert(GrowParts(tower, s, other, error));
    differs = other.size() != build.size();
  }
  assert(differs);

  // At Least: favoured until met, so a tower of 4 floors grows every time
  PartGrammar tall = tower;
  tall.limits.push_back({0, PartLimitKind::AtLeast, 4});
  for (uint64_t s = 1; s < 30; ++s) {
    assert(GrowParts(tall, s, build, error));
    int n = 0;
    for (const PartPlacement& p : build)
      n += p.part == 0;
    assert(n >= 4 && n <= 6);
  }
  // Unreachable: more floors than allowed; If Possible doesn't fail
  PartGrammar impossible = tower;
  impossible.limits.push_back({0, PartLimitKind::AtLeast, 9});
  assert(!GrowParts(impossible, 1, build, error, 3));
  assert(error.find("at least 9") != std::string::npos && build.empty());
  impossible.limits.back().kind = PartLimitKind::AtLeastIfPossible;
  assert(GrowParts(impossible, 1, build, error));

  // Max parts stops growth; no rule, no growth
  PartGrammar capped = tower;
  capped.limits.clear();
  capped.max_parts = 5;
  assert(GrowParts(capped, 1, build, error));
  assert(build.size() <= 5);
  PartGrammar lone;
  lone.parts = {{"Lone"}};
  lone.parts[0].locators.push_back({"x"});
  assert(GrowParts(lone, 1, build, error) && build.size() == 1);

  // Wrong inputs say why
  assert(!GrowParts({}, 1, build, error));
  PartGrammar broken = tower;
  broken.parts[0].rules[0].options.push_back({7});
  assert(!GrowParts(broken, 1, build, error));
  assert(error.find("isn't there") != std::string::npos);
  broken = tower;
  broken.base = 5;
  assert(!GrowParts(broken, 1, build, error));

  // Boxes: touching isn't overlapping; turned boxes by their real shape
  {
    const glm::vec3 lo(-1.0f), hi(1.0f);
    const glm::mat4 at = glm::mat4(1.0f);
    const auto moved = [](float x) {
      return glm::translate(glm::mat4(1.0f), glm::vec3(x, 0, 0));
    };
    assert(BoxesOverlap(lo, hi, at, lo, hi, moved(1.5f)));
    assert(!BoxesOverlap(lo, hi, at, lo, hi, moved(2.0f)));
    assert(!BoxesOverlap(lo, hi, at, lo, hi, moved(2.5f)));
    // A cube turned 45 degrees reaches sqrt(2) along x
    const glm::mat4 turned = glm::rotate(moved(2.3f), glm::radians(45.0f),
                                         glm::vec3(0, 1, 0));
    assert(BoxesOverlap(lo, hi, at, lo, hi, turned));
    const glm::mat4 farther = glm::rotate(moved(2.5f), glm::radians(45.0f),
                                          glm::vec3(0, 1, 0));
    assert(!BoxesOverlap(lo, hi, at, lo, hi, farther));
  }

  // Avoid Overlap: arms ring a hub at 90 degree steps, 2 m long; with
  // overlap checks the long arm (4 m across, which would cross its
  // neighbours) is passed over for the short one
  {
    PartGrammar ring;
    GrammarPart hub{"Hub"};
    for (int k = 0; k < 4; ++k)
      hub.locators.push_back(
          {"arm", glm::rotate(glm::mat4(1.0f), k * glm::radians(90.0f),
                              glm::vec3(0, 1, 0)) *
                      glm::translate(glm::mat4(1.0f), glm::vec3(1, 0, 0))});
    hub.rules.push_back({"arm", {{1, 100.0f}, {2, 1.0f}}});
    hub.bounds_min = glm::vec3(-1.0f);
    hub.bounds_max = glm::vec3(1.0f);
    GrammarPart wide{"Wide"};  // reaches 3 m sideways
    wide.bounds_min = {0, -0.5f, -3};
    wide.bounds_max = {4, 0.5f, 3};
    GrammarPart arm{"Arm"};
    arm.bounds_min = {0, -0.5f, -0.5f};
    arm.bounds_max = {2, 0.5f, 0.5f};
    ring.parts = {hub, wide, arm};
    ring.avoid_overlap = true;
    assert(GrowParts(ring, 1, build, error));
    int wides = 0;
    for (const PartPlacement& p : build)
      wides += p.part == 1;
    assert(build.size() == 5 && wides <= 2);
    for (size_t i = 1; i < build.size(); ++i)
      for (size_t j = i + 1; j < build.size(); ++j)
        assert(!BoxesOverlap(ring.parts[build[i].part].bounds_min,
                             ring.parts[build[i].part].bounds_max,
                             build[i].transform,
                             ring.parts[build[j].part].bounds_min,
                             ring.parts[build[j].part].bounds_max,
                             build[j].transform));
    ring.avoid_overlap = false;
    assert(GrowParts(ring, 1, build, error));
    wides = 0;
    for (const PartPlacement& p : build)
      wides += p.part == 1;
    assert(wides >= 3);  // weight 100 to 1, nothing stops it
  }

  // Attach By: a part's own locator goes on the parent's, and stays shut
  {
    PartGrammar door;
    GrammarPart wall{"Wall"};
    wall.locators.push_back(
        {"door", glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, 5))});
    wall.rules.push_back({"door", {{1}}});
    GrammarPart frame{"Frame"};
    frame.locators.push_back(
        {"hinge", glm::translate(glm::mat4(1.0f), glm::vec3(1, 0, 0))});
    frame.rules.push_back({"hinge", {{1}}});  // would grow forever if open
    frame.attach_locator = "hinge";
    door.parts = {wall, frame};
    assert(GrowParts(door, 1, build, error));
    assert(build.size() == 2);
    assert(_Near(build[1].transform,
                 glm::translate(glm::mat4(1.0f), glm::vec3(-1, 0, 5))));
    door.parts[1].attach_locator = "handle";
    assert(!GrowParts(door, 1, build, error));
    assert(error.find("handle") != std::string::npos);
  }

  // Locator names: prefix, then a copy's number (after . _ or -) dropped
  assert(PCG::LocatorType("LOC_door", "LOC_") == "door");
  assert(PCG::LocatorType("LOC_door.001", "LOC_") == "door");
  assert(PCG::LocatorType("LOC_door_2", "LOC_") == "door");
  assert(PCG::LocatorType("LOC_level2", "LOC_") == "level2");  // its own
  assert(PCG::LocatorType("Mesh_door", "LOC_") == "");
  assert(PCG::LocatorType("LOC_", "LOC_") == "");

  // The file: parts by name, written and read back the same
  PCG::PartGrammarFile file;
  file.grammar = tower;
  file.grammar.limits.push_back({2, PartLimitKind::AtLeastIfPossible, 1});
  file.models = {"primitive:cube", "models/window.glb", ""};
  file.grammar.avoid_overlap = true;
  file.grammar.parts[1].attach_locator = "side";
  file.grammar.parts[1].bounds_min = {-1, 0, 0};
  file.grammar.parts[1].bounds_max = {1, 2, 0.1f};
  PCG::PartGrammarFile read;
  assert(PCG::ReadPartGrammar(PCG::WritePartGrammar(file), read, error));
  // Locators compare by frame (a turn has more than one set of angles);
  // the rest as written
  const auto unplaced = [](nlohmann::json j) {
    for (nlohmann::json& part : j["parts"])
      part.erase("locators");
    return j;
  };
  assert(unplaced(PCG::WritePartGrammar(read)) ==
         unplaced(PCG::WritePartGrammar(file)));
  assert(read.grammar.parts[0].rules[1].options[0].max_per_parent == 2);
  assert(read.grammar.parts[0].rules[1].options[1].part == -1);
  assert(read.grammar.limits[1].kind == PartLimitKind::AtLeastIfPossible);
  assert(read.grammar.avoid_overlap);
  assert(read.grammar.parts[1].attach_locator == "side");
  assert(read.grammar.parts[1].HasBounds() &&
         read.grammar.parts[1].bounds_max.z == 0.1f);
  assert(!read.grammar.parts[0].HasBounds());
  // A primitive part takes the -1..1 box
  PCG::AddModelLocators(read, std::filesystem::temp_directory_path());
  assert(read.grammar.parts[0].bounds_max == glm::vec3(1.0f));
  file.grammar.avoid_overlap = false;
  file.grammar.parts[1].attach_locator.clear();
  for (size_t l = 0; l < tower.parts[0].locators.size(); ++l)
    assert(_Near(read.grammar.parts[0].locators[l].transform,
                 tower.parts[0].locators[l].transform));
  nlohmann::json bad = PCG::WritePartGrammar(file);
  bad["parts"][0]["rules"][0]["options"][0]["part"] = "Spire";
  assert(!PCG::ReadPartGrammar(bad, read, error));
  assert(error.find("Spire") != std::string::npos);

  // Points: one per part with a model (roofs have none), parents named
  assert(GrowParts(file.grammar, 3, build, error));
  std::vector<PCG::Point> points;
  PCG::PartPoints(file, build, points);
  size_t modelled = 0;
  for (const PartPlacement& p : build)
    modelled += p.part != 2;
  assert(points.size() == modelled);
  assert(points[0].attributes["part"] == "Floor");
  assert(points[0].attributes["parent"] == "");
  for (const PCG::Point& point : points) {
    assert(point.attributes["model"] != "");
    if (point.attributes["part"] == "Window") {
      assert(point.attributes["parent"].get<std::string>().find("Floor") !=
             std::string::npos);
      assert(std::abs(glm::length(glm::vec2(point.position.x,
                                            point.position.z)) - 2.0f) <
             1e-4f);
    }
  }

  // The source, from a .partgrammar under its root
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / "part_grammar_test";
  std::filesystem::create_directories(root);
  assert(PCG::SavePartGrammar(root / "tower.partgrammar", file, error));
  PCG::PartGrammarSource source;
  source.grammar = "tower.partgrammar";
  source.seed = 3;
  std::vector<PCG::Point> from_source;
  assert(source.Build(root, from_source, error));
  assert(from_source.size() == points.size());
  PCG::PartGrammarSource copy;
  copy.Read(source.Write());
  assert(copy.Write() == source.Write());
  source.grammar = "missing.partgrammar";
  assert(!source.Build(root, from_source, error));
  std::filesystem::remove_all(root);

  std::cerr << "Part grammar: OK\n";
}

}  // namespace Tests
