#ifndef POINT_INSTANCER_H
#define POINT_INSTANCER_H

#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "engine/ecs/components/instance_source_component.h"
#include "engine/ecs/world.h"
#include "engine/paging/frame_budget.h"
#include "engine/pcg/procworld/region_mesher.h"
#include "engine/pcg/points/point_source.h"
#include "engine/pcg/procmodel/procmodel.h"

#include "api/procedural_texture.h"

namespace ProcWorld {

// Makes a model at each placement, as UE's PCG static mesh spawner. A
// source is "primitive:<shape>", "procmodel:<descriptor>", "voxel:<system
// content JSON>" or a model path, relative to the project root.
// What looks the same everywhere is drawn instanced: one
// InstancedMeshComponent (Options::name) for all of them, made once every
// placement is, a part per mesh, material, fade distances and draw range.
// That is a primitive, a model file without a skeleton, and a procmodel
// without textures of its own that isn't animated: its parts from its seed,
// or, when its draw settings have an imposter, the imposter's variants
// (picked by the seed) up to the imposter's distance and its card past it
// once baked. Instanced parts take their placement's fade distances.
// The rest is an entity per placement: an animated model, a procmodel with
// its point's own textures ("textures", worldgen's TextureInput as JSON) and
// a voxel model (a voxel asteroid of the content's rules from its point's
// "seed", "size" and "material", meshed as terrain; its entity keeps its
// mesh and the terrain material the build's voxel models share). All are
// children of `source`, tagged ProceduralInstanceComponent, with an
// InstanceSourceComponent naming what each placement was made from.
// In two steps, so only the last runs on the main thread and it can be
// spread over frames: Start (main thread) hands reading the procmodels not
// loaded yet, picking parts and compositing textures to a worker; Make
// uploads and makes them while the frame's budget allows
// TODO: a voxel model's terrain look from the spawner's settings, not the
// default
// TODO: coarser meshes at the kinds' LOD distances
class PointInstancer {
public:
  // A point's model (Start's): its source is the point's attribute value
  // itself when `by_value` (UE's mesh selector by attribute), else the
  // table's entry for it (as text), else the default
  struct Models {
    std::string model;      // the default; empty: points without an entry
                            // get nothing
    std::string attribute;  // whose value picks the model
    bool by_value = false;  // the value is the model source, not a table key
    nlohmann::json table = nlohmann::json::object();
    int texture_size = 512;  // composited textures at most this a side
    // Made models (.lsystem) in this many variants, each point's picked by
    // its "seed" (else its name): "<source>#<k>"; 1: the model itself
    int variants = 1;
  };

  // The point's model source; empty: none
  static std::string ModelOf(const PCG::Point& point, const Models& models);

private:
  // ModelOf before a variant is picked
  static std::string _Source(const PCG::Point& point, const Models& models);

public:

  // A model to make: its source, where it stands in the source entity's
  // space, its seed (a procmodel's parts) and its key for edits. Its
  // instances fade and switch to cards by its origin (the anchor)
  struct Placement {
    std::string id;  // empty: nothing
    glm::mat4 matrix{1.0f};
    uint64_t seed = 0;
    PCG::InstanceKey key;
    // Instanced parts dither out from fade_start to fade_end metres
    // (fade_end <= fade_start: no limit)
    float fade_start = 0.0f;
    float fade_end = 0.0f;
    // The Build's point it is made at (its name and attributes); none:
    // SIZE_MAX
    size_t point = SIZE_MAX;
    // The object it is a piece of (the Build's objects): it fades and
    // switches by that object's anchor and is edited as it; -1: an object of
    // its own
    int object = -1;
    // Always an entity of its own, never instanced (it moves)
    bool entity = false;
  };
  struct Options {
    // Their stage and cell (InstanceSourceComponent); an empty stage: no
    // edits apply to them
    std::string stage;
    uint64_t cell = 0;
    // The procmodels' procedural textures, unless their point has its own
    // (a planet's seed and palettes); null: their authored materials. It
    // outlives the build
    const Worldgen::TextureInput* textures = nullptr;
    std::string name = "Objects";  // the instanced set's entity
  };
  // Procmodel instances by source and seed, generated beforehand; nullopt:
  // the generation failed. Those not here are generated when made
  using ObjectModels =
      std::map<std::pair<std::string, uint64_t>,
               std::optional<ProcModel::InstanceData>>;

  struct Build;
  // A model at each point (Models), its matrix the point's position,
  // rotation and scale, its seed its "seed"
  static std::shared_ptr<Build> Start(std::vector<PCG::Point> points,
                                      const Models& models,
                                      const std::filesystem::path& root);
  // The placements, their procmodels' instances generated beforehand
  // (`models`), the objects they are pieces of (`objects`); no worker
  static std::shared_ptr<Build> Start(
      std::vector<Placement> placements, Options options, ObjectModels models,
      const std::filesystem::path& root,
      std::vector<InstanceSourceComponent::Source> objects = {});
  // Makes what `more` allows (the caller spends the frame's budget), adding
  // the entities to `made` (with `placed`, the placement each was made at;
  // SIZE_MAX: the instanced set) and sources that can't be made to
  // `missing`, once each. True once done
  static bool Make(ECS& ecs, Entity source, Build& build,
                   std::vector<Entity>& made, std::vector<std::string>& missing,
                   const std::function<bool()>& more = FrameBudget::More,
                   std::vector<size_t>* placed = nullptr);

  struct Plan {
    std::string descriptor;  // a procmodel's descriptor path
    std::string voxel;       // a voxel model's system content path
    bool animated = false;   // a model file with a skeleton
  };
  // A worker's part: the procmodels it read, by descriptor path (null if
  // one can't load), the instances it generated and each placement's
  // textures
  struct Work {
    std::unordered_map<std::string,
                       std::shared_ptr<ProcModel::ProcModelResource>>
        read;
    ObjectModels models;
    std::vector<std::optional<ProcModel::Subsystem::TextureSet>> textures;
    std::vector<std::optional<RegionMeshData>> voxels;  // made, meshed
  };
  // Instances gathered for the set: matrices in the source and their
  // objects' origins (InstancedMeshComponent::anchors_)
  struct PartInstances {
    std::vector<glm::mat4> matrices;
    std::vector<glm::vec3> anchors;
  };
  struct Build {
    std::vector<PCG::Point> points;
    std::vector<Placement> placements;
    std::vector<Plan> plans;  // per placement
    Options options;
    std::filesystem::path root;
    std::future<Work> working;
    Work work;
    size_t made = 0;  // placements past
    // The instanced ones, by mesh, material, fade distances and draw range
    // (InstancedMeshComponent::Part), what made them, and what keeps their
    // meshes alive (deformed ones, imposters)
    std::map<std::tuple<const Mesh*, MaterialHandle, float, float, float,
                        float, float>,
             PartInstances>
        instances;
    std::vector<InstanceSourceComponent::Source> sources;
    std::vector<std::shared_ptr<const void>> owned;
    // The objects placements are pieces of, and which are in `sources`
    std::vector<InstanceSourceComponent::Source> objects;
    std::vector<bool> tagged;
    // Looked up once a source: models' meshes (empty: can't load),
    // procmodels' imposters (null: none)
    std::map<std::string, std::vector<std::pair<const Mesh*, MaterialHandle>>>
        meshes;
    std::map<std::string,
             std::shared_ptr<const ProcModel::Subsystem::ModelImposter>>
        imposters;
    std::set<std::string> failed;  // sources that can't be made
    std::shared_ptr<const void> voxel_look;  // the voxel models' material
  };
};

}  // namespace ProcWorld

#endif  // POINT_INSTANCER_H
