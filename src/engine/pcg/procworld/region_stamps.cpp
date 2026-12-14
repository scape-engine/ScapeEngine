#include "region_stamps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <set>
#include <tuple>

#include <glm/gtc/quaternion.hpp>

#include "terrain/polygonizer.h"
#include "terrain/voxel_generator.h"
#include "terrain/voxel_region.h"

namespace ProcWorld {

namespace {

// SplitMix64: small, and the same everywhere
struct Random {
  uint64_t state;
  uint64_t Next() {
    uint64_t z = (state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
  }
  float Uniform() { return static_cast<float>(Next() >> 40) * 0x1.0p-24f; }
  float In(const StampRange& range) {
    return range.min + (range.max - range.min) * Uniform();
  }
};

// A voxel's density as worldgen stores it (int16 of (v / 5 + 0.5) * 65535,
// clamped to +-2.5; solid above 0.5) and back
float _Density(uint32_t voxel) {
  return (static_cast<float>(voxel >> 16) / 65535.0f - 0.5f) * 5.0f;
}
uint32_t _WithDensity(uint32_t voxel, float v) {
  const float clamped = std::clamp(v, -2.49999237f, 2.49999237f);
  const auto q = static_cast<int16_t>(
      static_cast<int>((clamped / 5.0f + 0.5f) * 65535.0f));
  uint16_t bits;
  std::memcpy(&bits, &q, 2);
  return (voxel & 0xffffu) | (static_cast<uint32_t>(bits) << 16);
}
// Air (0) and water (7) are no ground
bool _Ground(int material) { return material != 0 && material != 7; }

glm::vec3 _Surface(const Worldgen::Region& region,
                   const Worldgen::RegionContent& content,
                   const glm::vec3& local) {
  const float in[4] = {local.x, local.y, local.z, 1.0f};
  float out[4];
  Worldgen::VoxelGenerator::LocalToSurface(region.input, content.terrain,
                                           region.detail.data(),
                                           region.input.columns, in, out);
  return {out[0], out[1], out[2]};
}

// Where a planet-space point lies in the region's local space: Newton's
// method on the polygoniser's mapping
glm::vec3 _Local(const Worldgen::Region& region,
                 const Worldgen::RegionContent& content,
                 const glm::vec3& target, glm::vec3 local) {
  for (int step = 0; step < 6; ++step) {
    const glm::vec3 at = _Surface(region, content, local);
    glm::mat3 jacobian;
    for (int a = 0; a < 3; ++a) {
      glm::vec3 moved = local;
      moved[a] += 1.0f;
      jacobian[a] = _Surface(region, content, moved) - at;
    }
    const glm::vec3 delta = glm::inverse(jacobian) * (target - at);
    local += delta;
    if (glm::length(delta) < 1e-3f)
      break;
  }
  return local;
}

// What Worldgen::BuildRegion makes from a region's voxels, made again from
// them as it makes it (worldgen's api/region.cpp): the mesh, the navmesh,
// the herds and the objects of the region's size
void _Remake(const Worldgen::RegionContent& c, Worldgen::Region& r,
             const int centre[3], int level) {
  const int n = r.input.columns;
  const Worldgen::BuildingGridSettings* buildings =
      c.buildings.Enabled() ? &c.buildings : nullptr;
  Worldgen::VoxelRegionOutput out = r.Voxels();
  r.mesh.clear();
  if (!Worldgen::Polygonizer::Polygonize(r.input, out, c.terrain, r.mesh))
    r.mesh.clear();

  Worldgen::NavMesh::Inputs nav;
  nav.region = &r.input;
  nav.data = &c.terrain;
  nav.output = &out;
  nav.sea = c.terrain.sea_level;
  nav.radius = c.radius;
  nav.buildings = buildings;
  r.navmesh = {};
  Worldgen::NavMesh::Build(nav, r.navmesh);

  r.herds.clear();
  if (!c.herds.empty() && r.navmesh.polygons > 0) {
    std::vector<std::vector<uint8_t>> cells;
    std::vector<Worldgen::HerdPlacement::NavLayer> layers;
    const Worldgen::HerdPlacement::NavMeshView view =
        Worldgen::HerdView(r.navmesh, r.input, cells, layers);
    Worldgen::HerdPlacement::World world;
    world.region = &r.input;
    world.data = &c.terrain;
    world.detail = r.detail.data();
    world.stride = n;
    for (int k = 0; k < 3; ++k)
      world.region_centre[k] = static_cast<float>(centre[k]);
    world.young_share = c.young_share;
    world.young_scale = c.young_scale;
    Worldgen::HerdPlacement::HerdStream stream = Worldgen::HerdPlacement::Seed(
        centre[0], centre[1], centre[2], static_cast<int>(c.herds.size()));
    Worldgen::HerdPlacement::RegionSeed(stream);
    Worldgen::HerdPlacement::Place(stream, world, view, c.herds, c.herd_sizes,
                                   r.herds);
  }

  r.objects.clear();
  std::vector<Worldgen::PlanetObject> list;
  std::vector<int> index;
  for (size_t i = 0; i < c.objects.size(); ++i)
    if (level >= 0 && c.objects[i].placement_size == 32 << level) {
      Worldgen::PlanetObject o;
      o.spawn = &c.objects[i].spawn;
      o.tile_type = c.objects[i].tile_type;
      o.allow_limiting = c.objects[i].allow_limiting;
      list.push_back(o);
      index.push_back(static_cast<int>(i));
    }
  if (list.empty() || r.mesh.empty())
    return;
  float density_sum = 0.0f;
  const std::vector<Worldgen::FoliageNode> nodes =
      Worldgen::ObjectPlacement::InitNodes(list, true, level, c.densities,
                                           &density_sum);
  Worldgen::ObjectPlacement::RegionInputs in;
  in.region = &r.input;
  in.data = &c.terrain;
  in.detail = r.detail.data();
  in.vertices = r.mesh.data();
  in.vertex_count = static_cast<int>(r.mesh.size());
  in.list = &list;
  in.nodes = &nodes;
  in.density_sum = density_sum;
  in.tier = level;
  in.offset[3] = 1.0f;
  in.centre[3] = 1.0f;
  in.radius = c.radius;
  in.sea_level = c.terrain.sea_level;
  in.buildings = buildings;
  in.building_globals = &c.clearance;
  in.thin_capacity = c.object_capacity;
  std::vector<std::vector<std::array<float, 16>>> instances;
  Worldgen::ObjectPlacement::DecorateRegion(in, instances);
  for (size_t k = 0; k < nodes.size(); ++k)
    if (!instances[k].empty())
      r.objects.push_back({index[nodes[k].entry], std::move(instances[k])});
}

}  // namespace

nlohmann::json WriteStampScatter(const StampScatter& s) {
  const auto range = [](const StampRange& r) {
    return nlohmann::json::array({r.min, r.max});
  };
  const auto curve = [&](const StampScatter::CurveRange& c) {
    return nlohmann::json{{"m", range(c.m)},
                          {"n1", range(c.n1)},
                          {"n2", range(c.n2)},
                          {"n3", range(c.n3)}};
  };
  static const char* const kShapes[] = {"sphere", "box", "supershape"};
  return {{"shape", kShapes[static_cast<int>(s.shape)]},
          {"operation", s.operation == Math::ShapeStamp::Operation::Add
                            ? "add"
                            : "carve"},
          {"seed", s.seed},
          {"cell_level", s.cell_level},
          {"per_cell", s.per_cell},
          {"size", range(s.size)},
          {"height", range(s.height)},
          {"sink", s.sink},
          {"tilt", s.tilt},
          {"blend", s.blend},
          {"material", s.material},
          {"min_voxels", s.min_voxels},
          {"longitude", curve(s.longitude)},
          {"latitude", curve(s.latitude)}};
}

void ReadStampScatter(const nlohmann::json& in, StampScatter& s) {
  if (!in.is_object())
    return;
  const auto range = [](const nlohmann::json& j, const char* key,
                        StampRange& r) {
    if (const auto it = j.find(key);
        it != j.end() && it->is_array() && it->size() == 2) {
      r.min = (*it)[0].get<float>();
      r.max = (*it)[1].get<float>();
    }
  };
  const auto curve = [&](const char* key, StampScatter::CurveRange& c) {
    if (const auto it = in.find(key); it != in.end() && it->is_object()) {
      range(*it, "m", c.m);
      range(*it, "n1", c.n1);
      range(*it, "n2", c.n2);
      range(*it, "n3", c.n3);
    }
  };
  const std::string shape = in.value("shape", std::string());
  if (shape == "sphere")
    s.shape = Math::ShapeStamp::Shape::Sphere;
  else if (shape == "box")
    s.shape = Math::ShapeStamp::Shape::Box;
  else if (shape == "supershape")
    s.shape = Math::ShapeStamp::Shape::SuperShape;
  const std::string operation = in.value("operation", std::string());
  if (operation == "add")
    s.operation = Math::ShapeStamp::Operation::Add;
  else if (operation == "carve")
    s.operation = Math::ShapeStamp::Operation::Carve;
  s.seed = in.value("seed", s.seed);
  s.cell_level = std::clamp(in.value("cell_level", s.cell_level), 0, 12);
  s.per_cell = std::max(0.0f, in.value("per_cell", s.per_cell));
  range(in, "size", s.size);
  range(in, "height", s.height);
  s.sink = in.value("sink", s.sink);
  s.tilt = in.value("tilt", s.tilt);
  s.blend = std::max(0.0f, in.value("blend", s.blend));
  s.material = std::clamp(in.value("material", s.material), -1, 15);
  s.min_voxels = std::max(0.0f, in.value("min_voxels", s.min_voxels));
  curve("longitude", s.longitude);
  curve("latitude", s.latitude);
}

std::vector<Math::ShapeStamp> CellStamps(const StampScatter& scatter,
                                         const Worldgen::RegionContent& content,
                                         const Worldgen::PlanetCell& cell) {
  Random random{scatter.seed ^
                (static_cast<uint64_t>(cell.face) * 0x9e3779b97f4a7c15ull) ^
                (static_cast<uint64_t>(static_cast<uint32_t>(cell.i)) << 20) ^
                (static_cast<uint64_t>(static_cast<uint32_t>(cell.j)) << 40) ^
                (static_cast<uint64_t>(cell.level) << 60)};
  random.Next();
  const float whole = std::floor(scatter.per_cell);
  const int count = static_cast<int>(whole) +
                    (random.Uniform() < scatter.per_cell - whole ? 1 : 0);
  int centre_cell[3];
  Worldgen::PlanetGrid::CellCentre(cell, content.radius, centre_cell);
  const glm::vec3 centre(centre_cell[0], centre_cell[1], centre_cell[2]);
  const float width = static_cast<float>(32 << cell.level);
  const int axis = cell.face / 2;
  glm::vec3 first(0.0f), second(0.0f);
  first[(axis + 1) % 3] = 1.0f;
  second[(axis + 2) % 3] = 1.0f;

  std::vector<Math::ShapeStamp> stamps;
  for (int n = 0; n < count; ++n) {
    Math::ShapeStamp stamp;
    stamp.shape = scatter.shape;
    stamp.operation = scatter.operation;
    stamp.blend = scatter.blend;
    stamp.material = scatter.material;
    const glm::vec3 up = glm::normalize(
        centre + first * (random.Uniform() - 0.5f) * width +
        second * (random.Uniform() - 0.5f) * width);
    const glm::vec3 on_sphere = up * content.radius;
    const float ground =
        content.radius + Worldgen::VoxelGenerator::TerrainHeight(
                             &on_sphere.x, content.terrain);
    const float size = random.In(scatter.size);
    stamp.size = glm::vec3(size, size * random.In(scatter.height), size);
    if (stamp.shape == Math::ShapeStamp::Shape::SuperShape) {
      const auto curve = [&](const StampScatter::CurveRange& range) {
        Math::SuperFormula formula;
        formula.m = std::round(random.In(range.m));
        formula.n1 = std::max(0.05f, random.In(range.n1));
        formula.n2 = std::max(0.05f, random.In(range.n2));
        formula.n3 = std::max(0.05f, random.In(range.n3));
        return formula;
      };
      stamp.longitude = curve(scatter.longitude);
      stamp.latitude = curve(scatter.latitude);
      // Its farthest point at its size
      Math::ShapeStamp unit = stamp;
      unit.size = glm::vec3(1.0f);
      unit.blend = 0.0f;
      stamp.size /= std::max(Math::StampReach(unit), 1e-3f);
    }
    // Its y up the planet's, turned about it, then leaning
    const glm::quat upright =
        glm::quat(glm::vec3(0.0f, 1.0f, 0.0f), up);
    const glm::quat turn = glm::angleAxis(
        random.Uniform() * 6.2831853f, glm::vec3(0.0f, 1.0f, 0.0f));
    const float lean_around = random.Uniform() * 6.2831853f;
    const glm::quat lean = glm::angleAxis(
        glm::radians(scatter.tilt) * random.Uniform(),
        glm::vec3(std::cos(lean_around), 0.0f, std::sin(lean_around)));
    stamp.rotation = upright * lean * turn;
    stamp.position =
        up * (ground + stamp.size.y * (1.0f - 2.0f * scatter.sink));
    stamps.push_back(stamp);
  }
  return stamps;
}

std::vector<Math::ShapeStamp> RegionStamps(
    const StampScatter& scatter, const Worldgen::RegionContent& content,
    const Worldgen::Region& region) {
  const Worldgen::VoxelRegionInput& in = region.input;
  const float lod = static_cast<float>(in.lod_scale);
  // Too small for its voxels: left out
  const float voxel = lod * float(in.width) / float(in.columns - in.border);
  if (scatter.per_cell <= 0.0f ||
      2.0f * scatter.size.max *
              std::max({1.0f, scatter.height.max, scatter.height.min}) <
          scatter.min_voxels * voxel)
    return {};
  // How far a stamp of the scatter may reach, in metres: its box's corner
  const float reach =
      scatter.size.max *
          std::max({1.0f, scatter.height.max, scatter.height.min}) *
          std::sqrt(3.0f) +
      scatter.blend + scatter.size.max * std::abs(1.0f - 2.0f * scatter.sink);
  // The scatter cells under the region and that far round it
  const float cell_width = static_cast<float>(32 << scatter.cell_level);
  const float margin = (reach + cell_width) / lod;
  const float step = std::max(cell_width / lod * 0.5f, 1.0f);
  std::set<std::tuple<int, int, int>> cells;
  for (float x = -margin; x <= in.width + margin; x += step)
    for (float z = -margin; z <= in.width + margin; z += step) {
      const float local[4] = {x, in.height * 0.5f, z, 1.0f};
      float point[4];
      Worldgen::VoxelGenerator::LocalToPlanet(in, local, point);
      const Worldgen::PlanetCell cell = Worldgen::PlanetGrid::CellAt(
          point, content.radius, scatter.cell_level);
      cells.insert({cell.face, cell.i, cell.j});
    }
  // Kept when they reach the region's box (a sphere round it)
  const glm::vec3 middle = _Surface(
      region, content, glm::vec3(in.width * 0.5f, in.height * 0.5f,
                                 in.width * 0.5f));
  const float half =
      0.5f * lod *
      std::sqrt(2.0f * float(in.width) * in.width + float(in.height) * in.height);
  std::vector<Math::ShapeStamp> near;
  for (const auto& [face, i, j] : cells)
    for (const Math::ShapeStamp& stamp :
         CellStamps(scatter, content, {face, i, j, scatter.cell_level}))
      if (2.0f * std::max({stamp.size.x, stamp.size.y, stamp.size.z}) >=
              scatter.min_voxels * voxel &&
          glm::length(stamp.position - middle) <=
              Math::StampReach(stamp) + half)
        near.push_back(stamp);
  return near;
}

bool StampRegion(std::span<const Math::ShapeStamp> stamps,
                 const Worldgen::RegionContent& content,
                 Worldgen::Region& region, const int centre[3], int level) {
  if (stamps.empty() || region.voxels.empty())
    return false;
  const Worldgen::VoxelRegionInput& in = region.input;
  const int n = in.columns;
  const int layers = in.layers;
  const float sx = float(in.width) / float(n - in.border);
  const float sy = float(in.height) / float(layers - (in.border >> 1));
  const float lod = static_cast<float>(in.lod_scale);
  // Density per metre across a stamp's surface: 1 per voxel across
  const float slope = 1.0f / (sx * lod);

  // The ground's most common material, for stamps that keep the field's
  int counts[16] = {};
  for (const uint32_t voxel : region.voxels)
    if (_Density(voxel) > 0.5f && _Ground(voxel & 0xf))
      ++counts[voxel & 0xf];
  const int ground = static_cast<int>(
      std::max_element(std::begin(counts), std::end(counts)) -
      std::begin(counts));

  bool changed = false;
  const glm::vec3 middle(in.width * 0.5f, in.height * 0.5f, in.width * 0.5f);
  for (const Math::ShapeStamp& stamp : stamps) {
    const float reach = Math::StampReach(stamp);
    const glm::vec3 at = _Local(region, content, stamp.position, middle);
    // Voxels within its reach (a little over: the mapping curves)
    const float r = reach * 1.25f / lod + 1.0f;
    const int row0 = std::max(0, int(std::floor((at.x - r) / sx)) + 1);
    const int row1 = std::min(n - 1, int(std::ceil((at.x + r) / sx)) + 1);
    const int col0 = std::max(0, int(std::floor((at.z - r) / sx)) + 1);
    const int col1 = std::min(n - 1, int(std::ceil((at.z + r) / sx)) + 1);
    const int y0 = std::max(0, int(std::floor((at.y - r) / sy)));
    const int y1 = std::min(layers - 1, int(std::ceil((at.y + r) / sy)));
    const int material = stamp.material >= 0 ? stamp.material : ground;
    for (int y = y0; y <= y1; ++y)
      for (int row = row0; row <= row1; ++row)
        for (int col = col0; col <= col1; ++col) {
          const glm::vec3 point = _Surface(
              region, content,
              glm::vec3((row - 1) * sx, y * sy, (col - 1) * sx));
          const float distance = Math::StampDistance(stamp, point);
          if (distance > reach)
            continue;
          uint32_t& voxel = region.voxels[size_t(y) * n * n + row * n + col];
          const float before = _Density(voxel);
          const float after =
              Math::StampDensity(stamp, before, distance, slope);
          if (std::abs(after - before) < 1e-4f)
            continue;
          voxel = _WithDensity(voxel, after);
          // Ground where it adds solid over air or water
          if (after > 0.5f && !_Ground(voxel & 0xf)) {
            voxel = (voxel & 0xffff0000u) | uint32_t(material) |
                    uint32_t(material) << 4 | 0x7f00u;
            region.materials_used |= 1u << material;
            region.empty = false;
          }
          changed = true;
        }
  }
  if (!changed)
    return false;
  _Remake(content, region, centre, level);
  return true;
}

}  // namespace ProcWorld
