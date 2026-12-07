#include "point_instancer.h"

#include <algorithm>
#include <map>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/ecs/components/instance_source_component.h"
#include "engine/ecs/components/instanced_mesh_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/pcg/procworld/instancing/region_instancer.h"
#include "engine/scene/model_entity_factory.h"

namespace ProcWorld {

namespace {
constexpr const char* kProcmodel = "procmodel:";

uint64_t _Seed(const PCG::Point& point) {
  const auto it = point.attributes.find("seed");
  return it != point.attributes.end() && it->is_number_unsigned()
             ? it->get<uint64_t>()
         : it != point.attributes.end() && it->is_number_integer()
             ? static_cast<uint64_t>(it->get<int64_t>())
             : 0;
}

glm::mat4 _Matrix(const PCG::Point& point) {
  return glm::translate(glm::mat4(1.0f), point.position) *
         glm::mat4_cast(point.rotation) *
         glm::scale(glm::mat4(1.0f), point.scale);
}
}  // namespace

std::string PointInstancer::ModelOf(const PCG::Point& point,
                                    const Models& models) {
  if (!models.attribute.empty() && models.table.is_object()) {
    const auto value = point.attributes.find(models.attribute);
    if (value != point.attributes.end()) {
      const std::string key =
          value->is_string() ? value->get<std::string>() : value->dump();
      const auto entry = models.table.find(key);
      if (entry != models.table.end() && entry->is_string())
        return entry->get<std::string>();
    }
  }
  return models.model;
}

std::vector<Entity> PointInstancer::Instance(
    ECS& ecs, Entity source, const std::vector<PCG::Point>& points,
    const Models& models, const std::filesystem::path& root,
    std::vector<std::string>& missing) {
  std::vector<Entity> made;
  const auto miss = [&](const std::string& id) {
    if (std::find(missing.begin(), missing.end(), id) == missing.end())
      missing.push_back(id);
  };
  // The points of each model drawn instanced, in order
  std::map<std::string, std::vector<const PCG::Point*>> instanced;
  for (const PCG::Point& point : points) {
    const std::string id = ModelOf(point, models);
    if (id.empty())
      continue;
    if (id.rfind(kProcmodel, 0) != 0 &&
        !ModelEntityFactory::Animated(id, root)) {
      instanced[id].push_back(&point);
      continue;
    }
    const uint64_t seed = _Seed(point);
    const Entity entity =
        RegionInstancer::CreateObject(ecs, id, source, seed, root);
    if (entity == entt::null) {
      miss(id);
      continue;
    }
    auto& transform = ecs.Get<TransformComponent>(entity);
    transform.name_ = point.name;
    transform.position_ = point.position;
    transform.rotation_ = point.rotation;
    transform.euler_angles_ = glm::degrees(glm::eulerAngles(point.rotation));
    transform.scale_ = point.scale;
    transform.modified_ = true;
    ecs.Add<ProceduralInstanceComponent>(entity, source);
    ecs.Add<InstanceSourceComponent>(entity).sources_.push_back(
        {point.position, id, seed, {}, _Matrix(point)});
    made.push_back(entity);
  }

  for (const auto& [id, at] : instanced) {
    const auto meshes = ModelEntityFactory::Meshes(id, root);
    if (meshes.empty()) {
      miss(id);
      continue;
    }
    auto [entity, transform] =
        ecs.CreateEntity(std::filesystem::path(id).filename().string(), source);
    auto& set = ecs.Add<InstancedMeshComponent>(entity);
    auto& sources = ecs.Add<InstanceSourceComponent>(entity);
    for (const auto& [mesh, material] : meshes) {
      InstancedMeshComponent::Part part;
      part.mesh = mesh;
      part.material = material;
      part.first = static_cast<uint32_t>(set.locals_.size());
      part.count = static_cast<uint32_t>(at.size());
      set.parts_.push_back(part);
      for (const PCG::Point* point : at) {
        set.locals_.push_back(_Matrix(*point));
        set.anchors_.push_back(point->position);
      }
    }
    for (const PCG::Point* point : at)
      sources.sources_.push_back(
          {point->position, id, _Seed(*point), {}, _Matrix(*point)});
    ecs.Add<ProceduralInstanceComponent>(entity, source);
    made.push_back(entity);
  }
  return made;
}

}  // namespace ProcWorld
