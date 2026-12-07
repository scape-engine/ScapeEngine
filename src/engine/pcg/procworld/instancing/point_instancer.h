#ifndef POINT_INSTANCER_H
#define POINT_INSTANCER_H

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "engine/ecs/world.h"
#include "engine/pcg/points/point_source.h"

namespace ProcWorld {

// Makes a model at each point, as UE's PCG static mesh spawner: its source
// (as RegionInstancer takes them) is the table's entry for the point's
// attribute (as text), else the default. A model the same at every seed (a
// primitive, a model file without a skeleton) is drawn instanced: one
// InstancedMeshComponent per model, its meshes at every point. A procmodel
// (its parts from the point's "seed") or an animated model is an entity per
// point. All are children of `source`, tagged ProceduralInstanceComponent,
// with an InstanceSourceComponent naming what each point was made from
// TODO: draw distances and imposters, as RegionInstancer's objects have
class PointInstancer {
public:
  struct Models {
    std::string model;      // the default; empty: points without an entry
                            // get nothing
    std::string attribute;  // whose value picks the table's entry
    nlohmann::json table = nlohmann::json::object();
  };

  // The point's model source; empty: none
  static std::string ModelOf(const PCG::Point& point, const Models& models);

  // The entities made; sources that can't be made go in `missing`, once each
  static std::vector<Entity> Instance(ECS& ecs, Entity source,
                                      const std::vector<PCG::Point>& points,
                                      const Models& models,
                                      const std::filesystem::path& root,
                                      std::vector<std::string>& missing);
};

}  // namespace ProcWorld

#endif  // POINT_INSTANCER_H
