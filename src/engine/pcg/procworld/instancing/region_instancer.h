#ifndef REGION_INSTANCER_H
#define REGION_INSTANCER_H

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "engine/ecs/components/instance_source_component.h"
#include "engine/ecs/world.h"
#include "engine/geometry/ground/ground_mesh.h"
#include "engine/renderer/material/material_registry.h"
#include "engine/renderer/model/mesh.h"
#include "engine/pcg/procmodel/procmodel.h"
#include "engine/pcg/procworld/instancing/building_library.h"
#include "engine/pcg/procworld/instancing/point_instancer.h"
#include "engine/pcg/procworld/region_mesher.h"

#include "api/procedural_texture.h"
#include "api/region.h"

namespace ProcWorld {

// Makes a built region's entities: its terrain, its objects (placements a
// PointInstancer makes), creatures and buildings, as children of the source
// (the volume entity, which marks the region origin), tagged with
// ProceduralInstanceComponent.
// Object ids are sources: "primitive:<shape>", "procmodel:<descriptor>" or a
// model path, relative to the project root. A skirt depth hangs a strip
// from the terrain's border (see RegionMesher). A planet (its seed and
// palettes) colours the procmodels' procedural textures
class RegionInstancer {
public:
  // Loaded procmodels by object id ("procmodel:<descriptor>"), for
  // GenerateObjects
  using Archetypes =
      std::unordered_map<std::string,
                         std::shared_ptr<const ProcModel::ProcModelResource>>;
  // Procmodel instances generated off the main thread (PointInstancer's)
  using ObjectModels = PointInstancer::ObjectModels;

  // An object's seed and which point of its cell it is (for edits)
  struct ObjectTag {
    uint64_t seed = 0;
    PCG::InstanceKey key;
  };
  // Each object's, by its place in region.objects and in their matrices
  using ObjectTags = std::vector<std::vector<ObjectTag>>;
  // The seeds the region's objects take when none are given: from its
  // origin, each object the next; no keys
  static ObjectTags Tags(const Worldgen::Region& region);

  // The procmodel instances the region's objects and herds (with `herds`)
  // will need, from the archetypes given; the objects' seeds as tagged, else
  // Tags'. Any thread
  static ObjectModels GenerateObjects(const Worldgen::Region& region,
                                      const Worldgen::RegionContent& content,
                                      bool herds, const Archetypes& archetypes,
                                      const ProcModel::Subsystem& procmodel,
                                      const Worldgen::TextureInput* planet,
                                      const ObjectTags* tags = nullptr);

  struct InstanceResult {
    Entity terrain = entt::null;
    size_t objects = 0;
    std::unique_ptr<Mesh> terrain_mesh;  // owned by the caller while in use
  };

  // Its terrain and, with `objects`, its objects made at once. `pool`: the
  // terrain mesh goes in the renderer's shared buffers (many streamed
  // regions). `mesh`: its terrain already meshed (RegionMesher, on a
  // worker); null: meshed here
  static InstanceResult Instance(ECS& ecs, const Worldgen::Region& region,
                                 const Worldgen::RegionContent& content,
                                 Entity source, MaterialHandle terrain_material,
                                 const std::filesystem::path& root,
                                 float skirt_depth = 0.0f,
                                 const Worldgen::TextureInput* planet = nullptr,
                                 const ObjectModels* models = nullptr,
                                 bool objects = true,
                                 const MeshPool::Settings* pool = nullptr,
                                 const RegionMeshData* mesh = nullptr);

  // The region's objects as PointInstancer makes them: in the region, with
  // their kinds' fade distances (ObjectSpawn); seeds and keys as tagged, else
  // Tags'
  static std::vector<PointInstancer::Placement> ObjectPlacements(
      const Worldgen::Region& region, const Worldgen::RegionContent& content,
      const ObjectTags* tags = nullptr);

  // One entity per creature of the region's herds, as children of the source,
  // made at once from the content's herd ids (PointInstancer placements that
  // are always entities), then spread round their spawn's spot and set
  // roaming. With a `stage`, each
  // is keyed in the region's `cell` (its object its herd id, its matrix as
  // placed, before the spawn's creatures spread out) and takes the cell's
  // `edits` (null: none); `orphans` gets how many found no creature
  // InstanceHerds in two steps, so the making can be spread over frames:
  // StartHerds gives the source its ground and navmesh and plans the
  // creatures; MakeHerds makes and spreads what `more` allows, adding them
  // to `made`, true once done
  struct HerdBuild {
    std::shared_ptr<PointInstancer::Build> build;
    // Each placement's spawn, place in it and whether it was moved by hand
    struct Creature {
      int spawn;
      size_t place;
      bool moved;
    };
    std::vector<Creature> creatures;
    // Each spawn's spiral: a body apart (< 0: none made yet), the next slot
    struct Spread {
      float spacing = -1.0f;
      int slot = 0;
    };
    std::vector<Spread> spreads;
    std::shared_ptr<const GroundMesh> ground;
    size_t orphans = 0;  // edits that found no creature
    std::vector<std::string> missing;
  };
  static std::shared_ptr<HerdBuild> StartHerds(
      ECS& ecs, const Worldgen::Region& region,
      const Worldgen::RegionContent& content, Entity source,
      const std::filesystem::path& root,
      const Worldgen::TextureInput* planet = nullptr,
      const ObjectModels* models = nullptr, const std::string& stage = {},
      uint64_t cell = 0, const PCG::CellEdits* edits = nullptr);
  static bool MakeHerds(ECS& ecs, Entity source, HerdBuild& herds,
                        std::vector<Entity>& made,
                        const std::function<bool()>& more = FrameBudget::More);
  static std::vector<Entity> InstanceHerds(
      ECS& ecs, const Worldgen::Region& region,
      const Worldgen::RegionContent& content, Entity source,
      const std::filesystem::path& root,
      const Worldgen::TextureInput* planet = nullptr,
      const ObjectModels* models = nullptr, const std::string& stage = {},
      uint64_t cell = 0, const PCG::CellEdits* edits = nullptr,
      size_t* orphans = nullptr);

  // A region's building pieces as placements in the region, each a piece of
  // its building, so a building fades, switches LOD and is edited as a whole
  struct BuildingPieces {
    // Procmodel pieces' seeds pick their parts
    std::vector<PointInstancer::Placement> placements;
    size_t buildings = 0;
    // What made each building (the placements' objects), keyed for edits:
    // its cell is its seed as placed (unique to it, whatever the region's
    // level), its object its class's name, its matrix in the planet's space
    std::vector<InstanceSourceComponent::Source> sources;
    size_t orphan_edits = 0;  // edits whose building isn't there any more
  };

  // The region's buildings' pieces (sources as above), with the "buildings"
  // stage's `edits` on them (null: none). Any thread: it also reads their
  // models' data, so instancing them only uploads
  static BuildingPieces GatherBuildings(const Worldgen::Region& region,
                                        BuildingLibrary& library,
                                        const std::filesystem::path& root,
                                        const PCG::EditLayer* edits = nullptr);

  // The pieces as children of the source, made at once (PointInstancer:
  // model pieces drawn instanced, a set named "Building pieces"). Their
  // buildings' sources are in `stage` (empty: no edits apply to them)
  // InstanceBuildings' build, to make within the frame's budget
  // (PointInstancer::Make)
  static std::shared_ptr<PointInstancer::Build> StartBuildings(
      const BuildingPieces& pieces, const std::filesystem::path& root,
      const Worldgen::TextureInput* planet = nullptr,
      const std::string& stage = {});
  static std::vector<Entity> InstanceBuildings(
      ECS& ecs, const BuildingPieces& pieces, Entity source,
      const std::filesystem::path& root,
      const Worldgen::TextureInput* planet = nullptr,
      const std::string& stage = {});

  // One instance of a source (as above, the seed picks a procmodel's parts),
  // a child of the source entity; entt::null if it can't be made
  static Entity CreateObject(ECS& ecs, const std::string& id, Entity source,
                             uint64_t seed, const std::filesystem::path& root,
                             const Worldgen::TextureInput* planet = nullptr,
                             const ObjectModels* models = nullptr);
};

}  // namespace ProcWorld

#endif  // REGION_INSTANCER_H
