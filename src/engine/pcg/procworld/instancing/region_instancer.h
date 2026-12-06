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
#include "engine/renderer/material/material_registry.h"
#include "engine/renderer/model/mesh.h"
#include "engine/pcg/procmodel/procmodel.h"
#include "engine/pcg/procworld/instancing/building_library.h"
#include "engine/pcg/procworld/region_mesher.h"

#include "api/procedural_texture.h"
#include "api/region.h"

namespace ProcWorld {

// Makes a built region's entities: its terrain and one entity per object
// instance, as children of the source (the volume entity, which marks the
// region origin), tagged with ProceduralInstanceComponent.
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
  // Procmodel instances generated off the main thread, by object id and seed;
  // nullopt: generation failed. Objects not here are generated when made
  using ObjectModels =
      std::map<std::pair<std::string, uint64_t>,
               std::optional<ProcModel::InstanceData>>;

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

  // `pool`: the terrain mesh goes in the renderer's shared buffers (many
  // streamed regions). `mesh`: its terrain already meshed (RegionMesher, on a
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

  // How far InstanceObjects got through a region's objects
  struct ObjectProgress {
    // The stage and cell the objects' edits are keyed by
    // (InstanceSourceComponent); an empty stage: none
    std::string stage;
    uint64_t cell = 0;
    size_t kind = 0;  // into region.objects
    size_t at = 0;    // into its matrices
    uint64_t seed = 0;
    bool started = false;
    size_t made = 0;  // objects, instanced or not
    // The instanced ones' matrices in the region and their objects' origins
    // (InstancedMeshComponent::anchors_), by mesh, material, their kind's
    // fade distances and their draw range (InstancedMeshComponent::Part)
    struct PartInstances {
      std::vector<glm::mat4> matrices;
      std::vector<glm::vec3> anchors;
    };
    std::map<std::tuple<const Mesh*, MaterialHandle, float, float, float,
                        float, float>,
             PartInstances>
        instances;
    // What made each instanced object (InstanceSourceComponent)
    std::vector<InstanceSourceComponent::Source> sources;
    // What keeps the instanced ones' meshes alive (deformed ones,
    // imposters), for the set
    std::vector<std::shared_ptr<const void>> owned;
    // The current kind's imposter, once looked up (null: none)
    std::shared_ptr<const ProcModel::Subsystem::ModelImposter> imposter;
    size_t imposter_kind = SIZE_MAX;
  };
  // The region's objects (as Instance makes them) from where `progress`
  // stands, one at a time while `more` allows, so a frame can stop partway;
  // true once every one is made. Static models are drawn as instances, one
  // InstancedMeshComponent for the region made once all are gathered;
  // animated ones and primitives get an entity each. `made` collects the
  // entities, the instanced set's among them.
  // Instanced parts take their kind's fade distances (ObjectSpawn). A
  // procmodel with an imposter places only the imposter's variants (picked by
  // the object's seed), so its card shows the same model; once baked, the
  // card draws past the imposter's distance. Tags as GenerateObjects'.
  // TODO: Coarser meshes at the kind's LOD distances
  // TODO: Other engine runtime systems. The game's own streaming, LOD
  // selection and render batching can be decompiled like the PCG code was;
  // a larger project of its own
  static bool InstanceObjects(ECS& ecs, const Worldgen::Region& region,
                              const Worldgen::RegionContent& content,
                              Entity source, const std::filesystem::path& root,
                              const Worldgen::TextureInput* planet,
                              const ObjectModels* models,
                              ObjectProgress& progress,
                              const std::function<bool()>& more,
                              std::vector<Entity>* made = nullptr,
                              const ObjectTags* tags = nullptr);

  // One entity per creature of the region's herds, as children of the source,
  // made from the content's herd ids (sources as above). With a `stage`, each
  // is keyed in the region's `cell` (its object its herd id, its matrix as
  // placed, before the spawn's creatures spread out) and takes the cell's
  // `edits` (null: none); `orphans` gets how many found no creature
  static std::vector<Entity> InstanceHerds(
      ECS& ecs, const Worldgen::Region& region,
      const Worldgen::RegionContent& content, Entity source,
      const std::filesystem::path& root,
      const Worldgen::TextureInput* planet = nullptr,
      const ObjectModels* models = nullptr, const std::string& stage = {},
      uint64_t cell = 0, const PCG::CellEdits* edits = nullptr,
      size_t* orphans = nullptr);

  // A region's building pieces by source, as matrices in the region with
  // their buildings' origins as anchors, so a building fades and switches LOD
  // as a whole
  struct BuildingPieces {
    // By model, primitives too
    std::map<std::string, ObjectProgress::PartInstances> models;
    struct Object {
      std::string id;
      uint64_t seed;
      glm::mat4 matrix;
    };
    std::vector<Object> objects;  // procmodels: their seeds pick their parts
    size_t buildings = 0;
    // What made each building, keyed for edits: its cell is its seed as
    // placed (unique to it, whatever the region's level), its object its
    // class's name, its matrix in the planet's space; the objects' building
    // by index
    std::vector<InstanceSourceComponent::Source> sources;
    std::vector<size_t> object_sources;
    size_t orphan_edits = 0;  // edits whose building isn't there any more
  };

  // The region's buildings' pieces (sources as above), with the "buildings"
  // stage's `edits` on them (null: none). Any thread: it also reads their
  // models' data, so instancing them only uploads
  static BuildingPieces GatherBuildings(const Worldgen::Region& region,
                                        BuildingLibrary& library,
                                        const std::filesystem::path& root,
                                        const PCG::EditLayer* edits = nullptr);

  // The pieces as children of the source: one entity whose
  // InstancedMeshComponent draws every model piece, a part per model mesh; one
  // entity per procmodel piece. Their buildings' sources are in `stage`
  // (empty: no edits apply to them)
  // TODO: instance procmodel pieces too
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
