// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <span>
#include <sstream>
#include <vector>

#include "api/planet_grid.h"
#include "api/region.h"
#include "content_json.h"
#include "engine/math/shape_stamp.h"
#include "engine/pcg/procworld/region_stamps.h"
#include "terrain/polygonizer.h"
#include "terrain/voxel_generator.h"

namespace Tests {

namespace {

Worldgen::Region _Region(const Worldgen::RegionContent& content,
                         const Worldgen::PlanetCell& cell) {
  int centre[3];
  Worldgen::PlanetGrid::CellCentre(cell, content.radius, centre);
  return Worldgen::BuildRegion(content, centre[0], centre[1], centre[2],
                               cell.level);
}

// `stamps` applied to the region of `cell`
bool _Stamp(std::span<const Math::ShapeStamp> stamps,
            const Worldgen::RegionContent& content, Worldgen::Region& region,
            const Worldgen::PlanetCell& cell) {
  int centre[3];
  Worldgen::PlanetGrid::CellCentre(cell, content.radius, centre);
  return ProcWorld::StampRegion(stamps, content, region, centre, cell.level);
}

// The planet positions of the region's object instances (kept from its
// origin, as its vertices are)
std::vector<glm::vec3> _Objects(const Worldgen::Region& region) {
  std::vector<glm::vec3> out;
  for (const auto& kind : region.objects)
    for (const auto& m : kind.matrices)
      out.push_back(glm::vec3(m[12], m[13], m[14]) +
                    glm::vec3(region.origin[0], region.origin[1],
                              region.origin[2]));
  return out;
}

std::vector<glm::vec3> _Vertices(const Worldgen::Region& region) {
  std::vector<glm::vec3> out;
  for (const auto& vertex : region.mesh) {
    float p[3], n[3];
    Worldgen::Polygonizer::DecodeVertex(vertex, p, n);
    out.push_back(glm::vec3(p[0], p[1], p[2]) +
                  glm::vec3(region.origin[0], region.origin[1],
                            region.origin[2]));
  }
  return out;
}

// The share of `a`'s vertices within `reach` of `point` that `b` has too
// (within 5 cm)
float _Shared(const std::vector<glm::vec3>& a, const std::vector<glm::vec3>& b,
              const glm::vec3& point, float reach, int& count) {
  int near = 0, shared = 0;
  for (const glm::vec3& v : a) {
    if (glm::length(v - point) > reach)
      continue;
    ++near;
    for (const glm::vec3& w : b)
      if (glm::length(v - w) < 0.05f) {
        ++shared;
        break;
      }
  }
  count = near;
  return near ? float(shared) / float(near) : 1.0f;
}

}  // namespace

// Stamps' distances and densities; a planet region stamped grows where the
// stamp stands, and two neighbouring regions stamped across their border
// still meet there
void TestShapeStamps() {
  {
    Math::ShapeStamp sphere;
    sphere.position = glm::vec3(1.0f, 2.0f, 3.0f);
    sphere.size = glm::vec3(2.0f);
    assert(std::abs(Math::StampDistance(sphere, {1, 2, 3}) + 2.0f) < 1e-5f);
    assert(std::abs(Math::StampDistance(sphere, {1, 7, 3}) - 3.0f) < 1e-5f);
    Math::ShapeStamp box = sphere;
    box.shape = Math::ShapeStamp::Shape::Box;
    box.rotation = glm::angleAxis(0.7f, glm::vec3(0, 1, 0));
    assert(std::abs(Math::StampDistance(box, {1, 5, 3}) - 1.0f) < 1e-5f);
    assert(Math::StampReach(box) > 3.4f);
    // Add: solid inside, the field kept far off; carve: air inside
    assert(Math::StampDensity(sphere, -1.0f, -2.0f, 1.0f) == 2.0f);
    assert(Math::StampDensity(sphere, 1.5f, 3.0f, 1.0f) == 1.5f);
    Math::ShapeStamp carve = sphere;
    carve.operation = Math::ShapeStamp::Operation::Carve;
    assert(Math::StampDensity(carve, 2.0f, -2.0f, 1.0f) == -2.0f);
    assert(Math::StampDensity(carve, 2.0f, 3.0f, 1.0f) == 2.0f);
  }
  {
    ProcWorld::StampScatter scatter;
    scatter.shape = Math::ShapeStamp::Shape::Box;
    scatter.size = {2.0f, 5.0f};
    scatter.longitude.n2 = {0.5f, 0.75f};
    ProcWorld::StampScatter read;
    ProcWorld::ReadStampScatter(ProcWorld::WriteStampScatter(scatter), read);
    assert(read == scatter);
  }

  std::ifstream file("projects/example-project/worldgen/region.json");
  std::stringstream text;
  text << file.rdbuf();
  Worldgen::RegionContent content;
  assert(Worldgen::Json::LoadRegionContent(text.str(), content));
  // The project's rocks, placed by finest regions (as its Objects stage adds
  // them)
  {
    std::ifstream rock("projects/example-project/objects/rock.object");
    std::stringstream rock_text;
    rock_text << rock.rdbuf();
    Worldgen::RegionObject object;
    assert(Worldgen::Json::LoadRegionObject(rock_text.str(), object));
    content.objects.push_back(object);
  }

  // Scattered stamps sit at the ground, the same from any cell's asking
  ProcWorld::StampScatter scatter;
  scatter.per_cell = 3.0f;
  scatter.sink = 0.5f;
  const Worldgen::PlanetCell cell{0, 5, 6, scatter.cell_level};
  const auto stamps = ProcWorld::CellStamps(scatter, content, cell);
  assert(stamps.size() == 3);
  assert(ProcWorld::CellStamps(scatter, content, cell)[1].position ==
         stamps[1].position);
  for (const Math::ShapeStamp& stamp : stamps) {
    // The terrain under it, from the finest region there
    const glm::vec3 up = glm::normalize(stamp.position);
    const Worldgen::PlanetCell under = Worldgen::PlanetGrid::CellAt(
        &stamp.position.x, content.radius, 0);
    const std::vector<glm::vec3> ground = _Vertices(_Region(content, under));
    float best = 1e9f, radius = 0.0f;
    for (const glm::vec3& v : ground) {
      const float off = glm::length(glm::cross(glm::normalize(v), up)) *
                        content.radius;
      if (off < best) {
        best = off;
        radius = glm::length(v);
      }
    }
    // Sunk half its height: its centre on the ground
    assert(best < 1.0f &&
           std::abs(glm::length(stamp.position) - radius) < 0.5f);
  }

  // A sphere on the ground of two neighbouring finest regions, across their
  // shared side
  Worldgen::Region a = _Region(content, {0, 40, 50, 0});
  Worldgen::Region b = _Region(content, {0, 41, 50, 0});
  const std::vector<glm::vec3> a_before = _Vertices(a), b_before = _Vertices(b);
  // The ground both have: the middle one of the vertices they share
  std::vector<glm::vec3> both;
  for (const glm::vec3& v : a_before)
    for (const glm::vec3& w : b_before)
      if (glm::length(v - w) < 0.05f) {
        both.push_back(v);
        break;
      }
  assert(both.size() > 10);
  const glm::vec3 spot = both[both.size() / 2];
  int count = 0;
  const float shared_before = _Shared(a_before, b_before, spot, 12.0f, count);
  Math::ShapeStamp boulder;
  boulder.position = spot;
  boulder.size = glm::vec3(6.0f);
  boulder.blend = 1.0f;
  const int navmesh_before = a.navmesh.polygons;
  const std::vector<glm::vec3> objects_before = _Objects(a);
  assert(_Stamp(std::span(&boulder, 1), content, a, {0, 40, 50, 0}));
  assert(_Stamp(std::span(&boulder, 1), content, b, {0, 41, 50, 0}));
  // Its navmesh and objects made again from the stamped ground: none left
  // inside the boulder
  int inside_before = 0, inside_after = 0;
  for (const glm::vec3& o : objects_before)
    inside_before += Math::StampDistance(boulder, o) < -1.0f;
  for (const glm::vec3& o : _Objects(a))
    inside_after += Math::StampDistance(boulder, o) < -1.0f;
  assert(a.herds.size() == content.herds.size());
  std::cout << "  navmesh " << navmesh_before << " -> " << a.navmesh.polygons
            << " polygons; objects " << objects_before.size() << " -> "
            << _Objects(a).size() << ", inside " << inside_before << " -> "
            << inside_after << std::endl;
  assert(a.navmesh.polygons != navmesh_before && inside_after == 0);
  assert(inside_before > 0 && !_Objects(a).empty());
  const std::vector<glm::vec3> a_after = _Vertices(a), b_after = _Vertices(b);
  float highest = 0.0f;
  for (const glm::vec3& v : a_after)
    if (glm::length(v - spot) < 8.0f)
      highest = std::max(highest, glm::length(v) - glm::length(spot));
  const float shared_after = _Shared(a_after, b_after, spot, 12.0f, count);
  assert(highest > 4.0f);
  assert(shared_after >= shared_before * 0.95f && count > 10);
  // Carved, a hole
  Worldgen::Region c = _Region(content, {0, 40, 50, 0});
  Math::ShapeStamp hole = boulder;
  hole.operation = Math::ShapeStamp::Operation::Carve;
  assert(_Stamp(std::span(&hole, 1), content, c, {0, 40, 50, 0}));
  float lowest = 0.0f;
  for (const glm::vec3& v : _Vertices(c))
    if (glm::length(v - spot) < 8.0f)
      lowest = std::min(lowest, glm::length(v) - glm::length(spot));
  assert(lowest < -4.0f);
  // Gathered for the region from the scatter
  ProcWorld::StampScatter many;
  many.per_cell = 6.0f;
  many.cell_level = 2;
  assert(!ProcWorld::RegionStamps(many, content, a).empty());
  // A coarse region leaves out stamps smaller than its voxels
  {
    Worldgen::Region coarse = _Region(content, {0, 5, 6, 3});
    ProcWorld::StampScatter small = many;
    small.cell_level = 3;
    small.size = {1.0f, 2.0f};
    assert(ProcWorld::RegionStamps(small, content, coarse).empty());
    small.min_voxels = 0.0f;
    assert(!ProcWorld::RegionStamps(small, content, coarse).empty());
  }
  // What stamping costs a finest region (worker time)
  // against building it, per streamed level
  for (int level = 0; level <= 5; ++level) {
    const Worldgen::PlanetCell at = Worldgen::PlanetGrid::CellAt(
        &spot.x, content.radius, level);
    const auto built = std::chrono::steady_clock::now();
    Worldgen::Region timed = _Region(content, at);
    const auto start = std::chrono::steady_clock::now();
    ProcWorld::StampScatter scatter_at = many;
    scatter_at.cell_level = 3;
    const auto near = ProcWorld::RegionStamps(scatter_at, content, timed);
    _Stamp(near, content, timed, at);
    const auto end = std::chrono::steady_clock::now();
    const auto ms = [](auto a, auto b) {
      return std::chrono::duration<double, std::milli>(b - a).count();
    };
    std::cout << "  level " << level << ": built in " << ms(built, start)
              << " ms, " << near.size() << " stamps in " << ms(start, end)
              << " ms" << std::endl;
  }
  std::cout << "Shape stamps: OK" << std::endl;
}

}  // namespace Tests
