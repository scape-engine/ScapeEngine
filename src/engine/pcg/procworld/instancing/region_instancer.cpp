#include "region_instancer.h"

#include <cstring>
#include <set>
#include <glm/gtc/type_ptr.hpp>

#include "engine/context/engine_context.h"
#include "engine/content/cache/material_cache.h"
#include "engine/content/cache/mesh_cache.h"
#include "engine/diagnostics/frame_stats.h"
#include "engine/ecs/components/animator_component.h"
#include "engine/ecs/components/ground_component.h"
#include "engine/ecs/components/instanced_mesh_component.h"
#include "engine/ecs/components/mesh_owner_component.h"
#include "engine/ecs/components/mesh_renderer_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/pcg/pcg_engine.h"
#include "engine/pcg/procworld/herd_movement.h"
#include "engine/pcg/procworld/region_mesher.h"
#include "engine/scene/model_entity_factory.h"

#include "placement/nav_query.h"

namespace ProcWorld {

static constexpr const char* primitive_prefix = "primitive:";
static constexpr const char* procmodel_prefix = "procmodel:";

static bool _StartsWith(const std::string& text, const char* prefix) {
  return text.rfind(prefix, 0) == 0;
}

// The first object seed of a region: from its origin, so each region's
// objects differ (each object takes the next)
static uint64_t _ObjectSeed(const Worldgen::Region& region) {
  uint64_t seed = 0;
  for (const float o : region.origin) {
    uint32_t bits;
    std::memcpy(&bits, &o, sizeof(bits));
    seed = (seed ^ bits) * 0x100000001b3ull;
  }
  return seed;
}

// Every creature of a species on a planet is the same model: the species'
// seed, else one per model id and planet
static uint64_t _KindSeed(const Worldgen::RegionContent& content, size_t spawn,
                          const Worldgen::TextureInput* planet) {
  if (spawn < content.herd_seeds.size())
    return content.herd_seeds[spawn];
  uint64_t seed = planet ? planet->seed : 0;
  for (const char c : content.herd_ids[spawn])
    seed = (seed ^ static_cast<uint8_t>(c)) * 0x100000001b3ull;
  return seed;
}

RegionInstancer::ObjectTags RegionInstancer::Tags(
    const Worldgen::Region& region) {
  ObjectTags tags;
  uint64_t seed = _ObjectSeed(region);
  for (const Worldgen::ObjectInstances& instances : region.objects) {
    auto& kind = tags.emplace_back(instances.matrices.size());
    for (ObjectTag& tag : kind)
      tag.seed = ++seed;
  }
  return tags;
}

RegionInstancer::ObjectModels RegionInstancer::GenerateObjects(
    const Worldgen::Region& region, const Worldgen::RegionContent& content,
    bool herds, const Archetypes& archetypes,
    const ProcModel::Subsystem& procmodel,
    const Worldgen::TextureInput* planet, const ObjectTags* tags) {
  ObjectModels models;
  const auto generate = [&](const std::string& id, uint64_t seed) {
    const auto archetype = archetypes.find(id);
    if (archetype == archetypes.end() || !archetype->second)
      return;
    auto [it, added] = models.try_emplace({id, seed});
    if (added)
      it->second = procmodel.Generate(*archetype->second, seed);
  };
  uint64_t seed = _ObjectSeed(region);
  for (size_t kind = 0; kind < region.objects.size(); ++kind) {
    const Worldgen::ObjectInstances& instances = region.objects[kind];
    const std::string& id = content.objects[instances.object].id;
    for (size_t i = 0; i < instances.matrices.size(); ++i) {
      ++seed;
      generate(id, tags ? (*tags)[kind][i].seed : seed);
    }
  }
  if (herds)
    for (size_t spawn = 0;
         spawn < region.herds.size() && spawn < content.herd_ids.size();
         ++spawn)
      if (!content.herd_ids[spawn].empty())
        generate(content.herd_ids[spawn], _KindSeed(content, spawn, planet));
  return models;
}

Entity RegionInstancer::CreateObject(ECS& ecs, const std::string& id,
                                     Entity source, uint64_t seed,
                                     const std::filesystem::path& root,
                                     const Worldgen::TextureInput* planet,
                                     const ObjectModels* models) {
  if (_StartsWith(id, primitive_prefix)) {
    auto [entity, transform] = ecs.CreateEntity(id, source);
    ModelEntityFactory::AttachPrimitive(
        ecs, entity, id.substr(std::strlen(primitive_prefix)));
    return entity;
  }
  if (_StartsWith(id, procmodel_prefix)) {
    const auto path = root / id.substr(std::strlen(procmodel_prefix));
    if (models) {
      if (auto it = models->find({id, seed}); it != models->end())
        return it->second ? EngineContext::PCG()
                                .GetProcModel()
                                .SpawnInstance(path.string(), *it->second,
                                               source, planet)
                                .root
                          : entt::null;
    }
    return EngineContext::PCG()
        .GetProcModel()
        .SpawnInstance(path.string(), seed, source, planet)
        .root;
  }
  const Entity entity = ModelEntityFactory::InstanceModel(ecs, id, root);
  if (entity != entt::null)
    ecs.SetParent(entity, source);
  return entity;
}

RegionInstancer::InstanceResult RegionInstancer::Instance(
    ECS& ecs, const Worldgen::Region& region,
    const Worldgen::RegionContent& content, Entity source,
    MaterialHandle terrain_material, const std::filesystem::path& root,
    float skirt_depth, const Worldgen::TextureInput* planet,
    const ObjectModels* models, bool objects,
    const MeshPool::Settings* pool, const RegionMeshData* mesh) {
  Diagnostics::ScopedSection section("Terrain");
  InstanceResult result;

  if (!region.mesh.empty()) {
    const glm::vec3 origin(region.origin[0], region.origin[1],
                           region.origin[2]);
    RegionMeshData meshed;
    if (!mesh) {
      Diagnostics::ScopedSection meshing("Meshing");
      meshed = RegionMesher(region.mesh, origin, skirt_depth).Generate();
    }
    const RegionMeshData& data = mesh ? *mesh : meshed;
    {
      Diagnostics::ScopedSection upload("Mesh upload");
      result.terrain_mesh = std::make_unique<Mesh>(
          data.vertices.data(), static_cast<uint32_t>(data.vertices.size()),
          RegionMeshData::Layout(), data.indices, pool);
    }
    auto [terrain, transform] = ecs.CreateEntity("Terrain", source);
    auto& renderer = ecs.Add<MeshRendererComponent>(terrain);
    renderer.mesh_ = result.terrain_mesh.get();
    renderer.material_ = terrain_material;
    ecs.Add<ProceduralInstanceComponent>(terrain, source);
    result.terrain = terrain;
  }

  if (objects) {
    Diagnostics::ScopedSection section("Objects");
    PointInstancer::Options options;
    options.textures = planet;
    const auto build = PointInstancer::Start(
        ObjectPlacements(region, content), std::move(options),
        models ? *models : ObjectModels(), root);
    std::vector<Entity> made;
    std::vector<std::string> missing;
    PointInstancer::Make(ecs, source, *build, made, missing,
                         [] { return true; });
    result.objects = build->placements.size();
  }
  return result;
}

std::vector<PointInstancer::Placement> RegionInstancer::ObjectPlacements(
    const Worldgen::Region& region, const Worldgen::RegionContent& content,
    const ObjectTags* tags) {
  std::vector<PointInstancer::Placement> placements;
  uint64_t seed = _ObjectSeed(region);
  for (size_t kind = 0; kind < region.objects.size(); ++kind) {
    const Worldgen::ObjectInstances& instances = region.objects[kind];
    const Worldgen::RegionObject& object = content.objects[instances.object];
    for (size_t i = 0; i < instances.matrices.size(); ++i) {
      ++seed;
      const ObjectTag* tag = tags ? &(*tags)[kind][i] : nullptr;
      PointInstancer::Placement& placement = placements.emplace_back();
      placement.id = object.id;
      placement.seed = tag ? tag->seed : seed;
      if (tag)
        placement.key = tag->key;
      // rows read as glm columns; the decorator's w lanes are not a
      // projective row
      placement.matrix = glm::make_mat4(instances.matrices[i].data());
      placement.matrix[0][3] = placement.matrix[1][3] =
          placement.matrix[2][3] = 0.0f;
      placement.matrix[3][3] = 1.0f;
      placement.fade_start = object.spawn.fade_start;
      placement.fade_end = object.spawn.fade_end;
    }
  }
  return placements;
}

// The largest bounding radius of the meshes the entity and its children draw,
// in its space
static float _BodyRadius(ECS& ecs, Entity entity) {
  float radius = 0.0f;
  if (const auto* renderer = ecs.Reg().try_get<MeshRendererComponent>(entity);
      renderer && renderer->mesh_)
    radius = renderer->mesh_->BoundsRadius();
  for (const Entity child : ecs.Get<TransformComponent>(entity).children_)
    radius = std::max(radius, _BodyRadius(ecs, child));
  return radius;
}

std::shared_ptr<RegionInstancer::HerdBuild> RegionInstancer::StartHerds(
    ECS& ecs, const Worldgen::Region& region,
    const Worldgen::RegionContent& content, Entity source,
    const std::filesystem::path& root, const Worldgen::TextureInput* planet,
    const ObjectModels* models, const std::string& stage, uint64_t cell,
    const PCG::CellEdits* edits) {
  auto herds = std::make_shared<HerdBuild>();
  herds->spreads.resize(region.herds.size());
  // The region's terrain as ground for the creatures' feet, in the source's
  // space (region-local, as the herd matrices); up is away from the planet's
  // centre
  std::shared_ptr<const GroundMesh>& ground = herds->ground;
  if (!region.herds.empty() && !region.mesh.empty()) {
    std::vector<glm::vec3> triangles(region.mesh.size());
    glm::vec3 normal;
    for (size_t i = 0; i < region.mesh.size(); ++i)
      Worldgen::Polygonizer::DecodeVertex(region.mesh[i],
                                          glm::value_ptr(triangles[i]),
                                          glm::value_ptr(normal));
    const glm::vec3 up(region.origin[0], region.origin[1], region.origin[2]);
    ground = std::make_shared<GroundMesh>(
        std::move(triangles),
        glm::dot(up, up) > 0.0f ? up : glm::vec3(0, 1, 0));
    ecs.Reg().emplace_or_replace<GroundComponent>(source, ground);
  }
  // Its navmesh for them to roam on (HerdMovement), in the planet's space
  if (!region.herds.empty() && region.navmesh.polygons > 0) {
    auto& herd = ecs.Reg().get_or_emplace<HerdComponent>(source);
    herd.path_ = std::make_shared<Worldgen::NavMesh::PathfinderMesh>(
        region.navmesh.path);
    herd.origin_ =
        glm::vec3(region.origin[0], region.origin[1], region.origin[2]);
  }
  // The creatures as placed, each kind its spawn and place in it, then the
  // cell's edits on them
  std::vector<PCG::InstancePoint> points;
  for (size_t spawn = 0;
       spawn < region.herds.size() && spawn < content.herd_ids.size();
       ++spawn) {
    const std::string& id = content.herd_ids[spawn];
    const std::vector<float>& matrices = region.herds[spawn].matrices;
    const uint64_t kind_seed = _KindSeed(content, spawn, planet);
    for (size_t at = 0; !id.empty() && at + 12 <= matrices.size(); at += 12) {
      PCG::PointMatrix rows{};  // 12 floats: rows without w
      for (int row = 0; row < 4; ++row)
        for (int k = 0; k < 3; ++k)
          rows[row * 4 + k] = matrices[at + row * 3 + k];
      rows[15] = 1.0f;
      points.push_back({id, rows, kind_seed,
                        static_cast<int>((at / 12) << 16 | spawn)});
    }
  }
  herds->orphans =
      PCG::ApplyEdits(edits ? *edits : PCG::CellEdits(), points).size();
  // Each an entity of its own (PointInstancer), keyed as placed. The
  // matrices hold their scale. Skinned models animate (ModelInstantiator)
  std::vector<HerdBuild::Creature>& kinds = herds->creatures;
  std::vector<PointInstancer::Placement> placements;
  std::vector<InstanceSourceComponent::Source> sources;
  for (const PCG::InstancePoint& point : points) {
    // Another herd id or one placed by hand: its spawn by id, its place its
    // key's
    int spawn = point.kind >= 0 ? point.kind & 0xffff : -1;
    const size_t place = point.kind >= 0 ? point.kind >> 16 : point.key.index;
    for (size_t k = 0; spawn < 0 && k < content.herd_ids.size() &&
                       k < region.herds.size();
         ++k)
      if (content.herd_ids[k] == point.object)
        spawn = static_cast<int>(k);
    if (spawn < 0)
      continue;
    const glm::mat4 matrix = glm::make_mat4(point.matrix.data());
    // One moved by hand stands where it was put
    kinds.push_back({spawn, place,
                     point.key.addition >= 0 ||
                         glm::vec3(matrix[3]) != point.key.anchor});
    PointInstancer::Placement& placement = placements.emplace_back();
    placement.id = point.object;
    placement.matrix = matrix;
    placement.seed = point.seed;
    placement.key = point.key;
    placement.object = static_cast<int>(sources.size());
    placement.entity = true;
    sources.push_back(
        {point.key.anchor, point.object, point.seed, point.key, matrix, cell});
  }
  PointInstancer::Options options;
  options.stage = stage;
  options.cell = cell;
  options.textures = planet;
  herds->build = PointInstancer::Start(
      std::move(placements), std::move(options),
      models ? *models : ObjectModels(), root, std::move(sources));
  return herds;
}

bool RegionInstancer::MakeHerds(ECS& ecs, Entity source, HerdBuild& herds,
                                std::vector<Entity>& made,
                                const std::function<bool()>& more) {
  Diagnostics::ScopedSection section("Creatures");
  const auto& build = herds.build;
  const std::shared_ptr<const GroundMesh>& ground = herds.ground;
  std::vector<Entity> creatures;
  std::vector<size_t> placed;
  const bool done = PointInstancer::Make(ecs, source, *build, creatures,
                                         herds.missing, more, &placed);
  // The placement stands every creature of a spawn on one spot (the game's
  // runtime spreads them out): they go round it on a sunflower spiral a body
  // apart, on spots the navmesh reaches
  const auto* herd = ecs.Reg().try_get<HerdComponent>(source);
  for (size_t i = 0; i < creatures.size(); ++i) {
    const Entity entity = creatures[i];
    const HerdBuild::Creature& kind = herds.creatures[placed[i]];
    const PointInstancer::Placement& placement = build->placements[placed[i]];
    const uint64_t kind_seed = placement.seed;
    const size_t at = 12 * kind.place;
    const glm::vec3 anchor(placement.matrix[3]);
    glm::vec3 home = anchor;
    // The spawn's first stands on its spot
    HerdBuild::Spread& spread = herds.spreads[kind.spawn];
    float& spacing = spread.spacing;
    int& slot = spread.slot;
    if (spacing < 0.0f)
      spacing = 2.2f * _BodyRadius(ecs, entity) *
                glm::length(glm::vec3(placement.matrix[0]));
    if (kind.place > 0 && spacing > 0.0f && ground && !kind.moved) {
      const glm::vec3 up = ground->Up();
      const glm::vec3 side = glm::normalize(glm::cross(
          up,
          std::abs(up.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0)));
      const glm::vec3 ahead = glm::cross(up, side);
      glm::vec3 hit;
      const float height =
          ground->Under(anchor, hit) ? glm::dot(anchor - hit, up) : 0.0f;
      for (int tries = 0; tries < 8; ++tries) {
        ++slot;
        const float angle = 2.39996323f * static_cast<float>(slot);
        const glm::vec3 spot =
            anchor + (side * std::cos(angle) + ahead * std::sin(angle)) *
                         (spacing * std::sqrt(static_cast<float>(slot)));
        if (!ground->Under(spot, hit))
          continue;
        const glm::vec3 there = hit + up * height;
        if (herd && herd->path_) {
          const glm::vec3 world = there + herd->origin_;
          if (Worldgen::NavMesh::FindPolygon(*herd->path_,
                                             {world.x, world.y, world.z},
                                             herd->settings_.nav_reach) < 0)
            continue;
        }
        home = there;
        auto& transform = ecs.Get<TransformComponent>(entity);
        transform.position_ = home;
        transform.modified_ = true;
        break;
      }
    }
    if (auto* animator = ecs.Reg().try_get<AnimatorComponent>(entity);
        animator && ground)
      animator->ground_ = source;
    // Resting from a random share of the longest rest, so they set out
    // apart
    auto& roam = ecs.Add<RoamComponent>(entity);
    roam.home_ = home;
    roam.random_ = (static_cast<uint32_t>(kind_seed ^ (kind_seed >> 32)) ^
                    static_cast<uint32_t>(at * 2654435761u)) |
                   1u;
    if (herd)
      roam.rest_ = herd->settings_.rest_max *
                   ((roam.random_ >> 8) * (1.0f / 16777216.0f));
    glm::vec3 hit;
    if (ground && ground->Under(roam.home_, hit))
      roam.height_ = glm::dot(roam.home_ - hit, ground->Up());
    made.push_back(entity);
  }
  return done;
}

std::vector<Entity> RegionInstancer::InstanceHerds(
    ECS& ecs, const Worldgen::Region& region,
    const Worldgen::RegionContent& content, Entity source,
    const std::filesystem::path& root, const Worldgen::TextureInput* planet,
    const ObjectModels* models, const std::string& stage, uint64_t cell,
    const PCG::CellEdits* edits, size_t* orphans) {
  const auto herds = StartHerds(ecs, region, content, source, root, planet,
                                models, stage, cell, edits);
  std::vector<Entity> creatures;
  MakeHerds(ecs, source, *herds, creatures, [] { return true; });
  if (orphans)
    *orphans = herds->orphans;
  return creatures;
}

RegionInstancer::BuildingPieces RegionInstancer::GatherBuildings(
    const Worldgen::Region& region, BuildingLibrary& library,
    const std::filesystem::path& root, const PCG::EditLayer* edits) {
  BuildingPieces pieces;
  std::set<std::string> preloaded;
  const glm::vec3 origin(region.origin[0], region.origin[1], region.origin[2]);
  for (const Worldgen::RegionBuilding& building : region.buildings) {
    // Each building is a cell of its own, edited in the planet's space
    std::vector<PCG::InstancePoint> points{
        {library.Name(building.cls), building.matrix, building.seed,
         building.cls}};
    for (int k = 0; k < 3; ++k)
      points[0].matrix[12 + k] += origin[k];
    const PCG::PointMatrix placed = points[0].matrix;
    const PCG::CellEdits* edited =
        edits ? edits->Find("buildings", building.seed) : nullptr;
    pieces.orphan_edits +=
        PCG::ApplyEdits(edited ? *edited : PCG::CellEdits(), points).size();
    // TODO: buildings placed by hand (a cell's additions)
    if (points.size() != 1 || points[0].key.addition >= 0)
      continue;
    const PCG::InstancePoint& point = points[0];
    const int cls =
        point.kind >= 0 ? point.kind : library.ClassOf(point.object);
    const auto structure = library.Structure(cls, point.seed);
    if (structure->empty())
      continue;
    pieces.buildings++;
    // rows read as glm columns; one not moved keeps its matrix in the region
    // (exact, not through the planet's space)
    const glm::mat4 planet = glm::make_mat4(point.matrix.data());
    glm::mat4 place = glm::make_mat4(building.matrix.data());
    if (point.matrix != placed) {
      place = planet;
      place[3] -= glm::vec4(origin, 0.0f);
    }
    pieces.sources.push_back({glm::vec3(place[3]), point.object, point.seed,
                              point.key, planet, building.seed});
    uint64_t seed = point.seed;
    for (const Worldgen::BuildingPiece& piece : *structure) {
      ++seed;
      PointInstancer::Placement& placement =
          pieces.placements.emplace_back();
      placement.id = piece.model;
      placement.matrix = place * glm::make_mat4(piece.matrix.data());
      placement.seed = seed;
      placement.object = static_cast<int>(pieces.sources.size() - 1);
      // A model's data read here, so making it only uploads
      if (!_StartsWith(piece.model, procmodel_prefix) &&
          !_StartsWith(piece.model, primitive_prefix) &&
          preloaded.insert(piece.model).second) {
        const std::string key = ModelEntityFactory::ModelKey(piece.model, root);
        Content::MeshCache::Instance().Get(key);
        Content::MaterialCache::Instance().Get(key);
      }
    }
  }
  return pieces;
}

std::shared_ptr<PointInstancer::Build> RegionInstancer::StartBuildings(
    const BuildingPieces& pieces, const std::filesystem::path& root,
    const Worldgen::TextureInput* planet, const std::string& stage) {
  PointInstancer::Options options;
  options.stage = stage;
  options.textures = planet;
  options.name = "Building pieces";
  return PointInstancer::Start(pieces.placements, std::move(options), {},
                               root, pieces.sources);
}

std::vector<Entity> RegionInstancer::InstanceBuildings(
    ECS& ecs, const BuildingPieces& pieces, Entity source,
    const std::filesystem::path& root, const Worldgen::TextureInput* planet,
    const std::string& stage) {
  Diagnostics::ScopedSection section("Buildings");
  const auto build = StartBuildings(pieces, root, planet, stage);
  std::vector<Entity> entities;
  std::vector<std::string> missing;
  PointInstancer::Make(ecs, source, *build, entities, missing,
                       [] { return true; });
  return entities;
}

}  // namespace ProcWorld
