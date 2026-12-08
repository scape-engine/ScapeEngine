#ifndef POINT_INSTANCER_H
#define POINT_INSTANCER_H

#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "engine/ecs/world.h"
#include "engine/pcg/procworld/region_mesher.h"
#include "engine/pcg/points/point_source.h"
#include "engine/pcg/procmodel/procmodel.h"

namespace ProcWorld {

// Makes a model at each point, as UE's PCG static mesh spawner: its source
// (as RegionInstancer takes them) is the point's attribute value itself when
// `by_value` (UE's mesh selector by attribute), else the table's entry for
// it (as text), else the default. A model the same at every seed (a
// primitive, a model file without a skeleton) is drawn instanced: one
// InstancedMeshComponent per model, its meshes at every point. A procmodel
// (its parts from the point's "seed", its procedural textures from its
// "textures", worldgen's TextureInput as JSON) or an animated model is an
// entity per point. So is a voxel model ("voxel:<system content JSON>"): a
// voxel asteroid of the content's rules from the point's "seed", "size" and
// "material", meshed as terrain; its entity keeps its mesh and the terrain
// material the build's voxel models share. All are children of `source`,
// tagged
// ProceduralInstanceComponent, with an InstanceSourceComponent naming what
// each point was made from.
// In two steps, so only the last runs on the main thread and it can be
// spread over frames: Start (main thread) hands reading the procmodels not
// loaded yet, picking parts and compositing textures to a worker; Make
// uploads and makes them within the frame budget (FrameBudget)
// TODO: draw distances and imposters, as RegionInstancer's objects have
// TODO: a voxel model's terrain look from the spawner's settings, not the
// default
class PointInstancer {
public:
  struct Models {
    std::string model;      // the default; empty: points without an entry
                            // get nothing
    std::string attribute;  // whose value picks the model
    bool by_value = false;  // the value is the model source, not a table key
    nlohmann::json table = nlohmann::json::object();
    int texture_size = 512;  // composited textures at most this a side
  };

  // The point's model source; empty: none
  static std::string ModelOf(const PCG::Point& point, const Models& models);

  struct Build;
  static std::shared_ptr<Build> Start(std::vector<PCG::Point> points,
                                      const Models& models,
                                      const std::filesystem::path& root);
  // Makes what the frame's budget allows, adding the entities to `made` and
  // sources that can't be made to `missing`, once each. True once done
  static bool Make(ECS& ecs, Entity source, Build& build,
                   std::vector<Entity>& made, std::vector<std::string>& missing);

  struct Plan {
    std::string id;          // the model source; empty: none
    std::string descriptor;  // a procmodel's descriptor path
    std::string voxel;       // a voxel model's system content path
    std::shared_ptr<const ProcModel::ProcModelResource> archetype;
    bool instanced = false;  // drawn in its model's batch
  };
  // A worker's part: the procmodels it read, by descriptor path (null if
  // one can't load), and each point's parts and textures
  struct Work {
    std::unordered_map<std::string,
                       std::shared_ptr<ProcModel::ProcModelResource>>
        read;
    std::vector<std::optional<ProcModel::InstanceData>> instances;
    std::vector<std::optional<ProcModel::Subsystem::TextureSet>> textures;
    std::vector<std::optional<RegionMeshData>> voxels;  // made, meshed
  };
  struct Build {
    std::vector<PCG::Point> points;
    std::vector<Plan> plans;  // per point
    std::filesystem::path root;
    std::future<Work> working;
    Work work;
    std::map<std::string, std::vector<size_t>> batches;  // points, by model
    std::shared_ptr<const void> voxel_look;  // the voxel models' material
    size_t made = 0;  // points past
  };
};

}  // namespace ProcWorld

#endif  // POINT_INSTANCER_H
