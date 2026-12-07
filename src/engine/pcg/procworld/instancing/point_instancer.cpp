#include "point_instancer.h"

#include <algorithm>
#include <cstring>

#include <glm/gtc/matrix_transform.hpp>

#include "content_json.h"
#include "engine/context/engine_context.h"
#include "engine/ecs/components/instance_source_component.h"
#include "engine/ecs/components/instanced_mesh_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/paging/frame_budget.h"
#include "engine/paging/jobs.h"
#include "engine/pcg/pcg_engine.h"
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

// The point's texture input; none without a "textures" attribute that reads
std::optional<Worldgen::TextureInput> _Textures(const PCG::Point& point) {
  const auto it = point.attributes.find("textures");
  Worldgen::TextureInput input;
  if (it == point.attributes.end() ||
      !Worldgen::Json::LoadTextureInput(it->dump(), input))
    return std::nullopt;
  return input;
}
}  // namespace

std::string PointInstancer::ModelOf(const PCG::Point& point,
                                    const Models& models) {
  if (!models.attribute.empty()) {
    const auto value = point.attributes.find(models.attribute);
    if (value != point.attributes.end()) {
      const std::string key =
          value->is_string() ? value->get<std::string>() : value->dump();
      if (models.by_value)
        return key;
      const auto entry = models.table.is_object() ? models.table.find(key)
                                                  : models.table.end();
      if (entry != models.table.end() && entry->is_string())
        return entry->get<std::string>();
    }
  }
  return models.model;
}

std::shared_ptr<PointInstancer::Build> PointInstancer::Start(
    std::vector<PCG::Point> points, const Models& models,
    const std::filesystem::path& root) {
  auto build = std::make_shared<Build>();
  build->points = std::move(points);
  build->root = root;
  auto& procmodel = EngineContext::PCG().GetProcModel();
  for (size_t at = 0; at < build->points.size(); at++) {
    Plan plan;
    plan.id = ModelOf(build->points[at], models);
    if (plan.id.rfind(kProcmodel, 0) == 0) {
      plan.descriptor =
          (root / plan.id.substr(std::strlen(kProcmodel))).string();
      plan.archetype = procmodel.LoadedArchetype(plan.descriptor);
    } else if (!plan.id.empty() && !ModelEntityFactory::Animated(plan.id, root)) {
      plan.instanced = true;
      build->batches[plan.id].push_back(at);
    }
    build->plans.push_back(std::move(plan));
  }
  build->working = Jobs::Submit(
      [plans = build->plans, points = build->points,
       size = models.texture_size, &procmodel]() mutable {
        Work work;
        work.instances.resize(plans.size());
        for (size_t at = 0; at < plans.size(); at++) {
          Plan& plan = plans[at];
          if (Jobs::Stopping())
            return Work();
          if (plan.descriptor.empty())
            continue;
          if (!plan.archetype) {
            auto it = work.read.find(plan.descriptor);
            if (it == work.read.end())
              it = work.read
                       .emplace(plan.descriptor,
                                procmodel.ReadArchetype(plan.descriptor))
                       .first;
            plan.archetype = it->second;
          }
          if (plan.archetype)
            work.instances[at] =
                procmodel.Generate(*plan.archetype, _Seed(points[at]));
        }
        // The textures on the idle workers too; an image several sets share
        // is left to the set that claims it first
        ProcModel::Subsystem::TextureClaims claims;
        work.textures.resize(plans.size());
        Jobs::ForEach(plans.size(), [&](size_t at) {
          if (Jobs::Stopping() || !plans[at].archetype)
            return;
          if (const auto input = _Textures(points[at]))
            work.textures[at] = procmodel.PrepareTextures(
                plans[at].descriptor, plans[at].archetype->GetDescriptor(),
                *input, size, &claims);
        });
        return work;
      });
  return build;
}

bool PointInstancer::Make(ECS& ecs, Entity source, Build& build,
                          std::vector<Entity>& made,
                          std::vector<std::string>& missing) {
  auto& procmodel = EngineContext::PCG().GetProcModel();
  if (build.working.valid()) {
    if (build.working.wait_for(std::chrono::seconds(0)) !=
        std::future_status::ready)
      return false;
    build.work = build.working.get();
    // Every set's images before any set takes them: a shared one is in the
    // set that claimed it
    for (auto& textures : build.work.textures)
      if (textures)
        procmodel.StoreTextureImages(*textures);
  }
  const auto miss = [&](const std::string& id) {
    if (std::find(missing.begin(), missing.end(), id) == missing.end())
      missing.push_back(id);
  };
  const auto tag = [&](Entity entity, const std::string& id,
                       const std::vector<size_t>& at) {
    auto& sources = ecs.Add<InstanceSourceComponent>(entity);
    for (const size_t i : at) {
      const PCG::Point& point = build.points[i];
      sources.sources_.push_back(
          {point.position, id, _Seed(point), {}, _Matrix(point)});
    }
    ecs.Add<ProceduralInstanceComponent>(entity, source);
    made.push_back(entity);
  };

  if (!FrameBudget::More())
    return false;
  const FrameBudget::Spend spend;
  // The procmodels read, their meshes uploaded within the budget
  while (!build.work.read.empty() && FrameBudget::More()) {
    const auto read = build.work.read.begin();
    if (read->second) {
      read->second->GetGraph().UploadMeshes(FrameBudget::Left());
      if (!read->second->GetGraph().Uploaded())
        return false;
    }
    const auto archetype =
        procmodel.AddArchetype(read->first, std::move(read->second));
    for (Plan& plan : build.plans)
      if (plan.descriptor == read->first)
        plan.archetype = archetype;
    build.work.read.erase(read);
  }
  // A batch per model
  while (!build.batches.empty() && FrameBudget::More()) {
    const auto batch = build.batches.begin();
    const std::string& id = batch->first;
    const auto meshes = ModelEntityFactory::Meshes(id, build.root);
    if (meshes.empty()) {
      miss(id);
    } else {
      auto [entity, transform] = ecs.CreateEntity(
          std::filesystem::path(id).filename().string(), source);
      auto& set = ecs.Add<InstancedMeshComponent>(entity);
      for (const auto& [mesh, material] : meshes) {
        InstancedMeshComponent::Part part;
        part.mesh = mesh;
        part.material = material;
        part.first = static_cast<uint32_t>(set.locals_.size());
        part.count = static_cast<uint32_t>(batch->second.size());
        set.parts_.push_back(part);
        for (const size_t at : batch->second) {
          set.locals_.push_back(_Matrix(build.points[at]));
          set.anchors_.push_back(build.points[at].position);
        }
      }
      tag(entity, id, batch->second);
    }
    build.batches.erase(batch);
  }
  // An entity per point for the rest
  while (build.made < build.points.size() && FrameBudget::More()) {
    const size_t at = build.made++;
    Plan& plan = build.plans[at];
    if (plan.id.empty() || plan.instanced)
      continue;
    const PCG::Point& point = build.points[at];
    Entity entity = entt::null;
    if (plan.descriptor.empty()) {
      entity = RegionInstancer::CreateObject(ecs, plan.id, source, _Seed(point),
                                             build.root);
    } else if (plan.archetype && build.work.instances[at]) {
      auto& textures = build.work.textures[at];
      const std::vector<MaterialHandle>* materials =
          textures ? procmodel.ApplyTextures(plan.descriptor, *plan.archetype,
                                             std::move(*textures))
                   : nullptr;
      entity = procmodel
                   .Instantiate(*build.work.instances[at], *plan.archetype,
                                source, materials)
                   .root;
    }
    if (entity == entt::null) {
      miss(plan.id);
      continue;
    }
    auto& transform = ecs.Get<TransformComponent>(entity);
    transform.name_ = point.name;
    transform.position_ = point.position;
    transform.rotation_ = point.rotation;
    transform.euler_angles_ = glm::degrees(glm::eulerAngles(point.rotation));
    transform.scale_ = point.scale;
    transform.modified_ = true;
    tag(entity, plan.id, {at});
  }
  return build.work.read.empty() && build.batches.empty() &&
         build.made == build.points.size();
}

}  // namespace ProcWorld
