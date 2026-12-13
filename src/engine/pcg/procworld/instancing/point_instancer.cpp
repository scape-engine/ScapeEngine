#include "point_instancer.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>

#include <glm/gtc/matrix_transform.hpp>

#include "content_json.h"
#include "engine/content/loaders/mesh_loader.h"
#include "engine/context/engine_context.h"
#include "engine/ecs/components/instance_source_component.h"
#include "engine/ecs/components/instanced_mesh_component.h"
#include "engine/ecs/components/mesh_owner_component.h"
#include "engine/ecs/components/mesh_renderer_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/paging/jobs.h"
#include "engine/pcg/pcg_engine.h"
#include "engine/pcg/procworld/instancing/region_instancer.h"
#include "engine/pcg/procworld/terrain_look.h"
#include "engine/renderer/material/material_registry.h"
#include "engine/renderer/material/terrain_material.h"
#include "engine/scene/model_entity_factory.h"

#include "api/star_system.h"

namespace ProcWorld {

namespace {
constexpr const char* kProcmodel = "procmodel:";
constexpr const char* kVoxel = "voxel:";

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

int64_t _Int(const PCG::Point& point, const char* name) {
  const auto it = point.attributes.find(name);
  return it != point.attributes.end() && it->is_number() ? it->get<int64_t>()
                                                         : 0;
}

// The point's voxel asteroid, meshed: from its "seed", "size" and "material"
// with the content's rules; none when it has no vertices
std::optional<RegionMeshData> _Voxel(const PCG::Point& point,
                                     const Worldgen::SystemContent& content) {
  const Worldgen::VoxelRegionPick pick{static_cast<int>(_Int(point, "size")),
                                       static_cast<int>(_Int(point, "material")),
                                       _Seed(point)};
  std::vector<Worldgen::TerrainVertex> vertices;
  if (pick.size <= 0 ||
      !Worldgen::MakeAsteroidMesh(pick, content.asteroid_voxels,
                                  content.asteroid_mesh, vertices) ||
      vertices.empty())
    return std::nullopt;
  // About its centre: the terrain shader's up is away from it
  return RegionMesher(vertices, glm::vec3(0.0f)).Generate();
}

// The voxel models' terrain material (the default look), released with its
// last model
struct VoxelLook {
  MaterialHandle material = INVALID_MATERIAL;
  bgfx::TextureHandle constants = BGFX_INVALID_HANDLE;
  ~VoxelLook() {
    if (material != INVALID_MATERIAL)
      MaterialRegistry::Instance().Unregister(material);
    if (bgfx::isValid(constants))
      bgfx::destroy(constants);
  }
};

std::shared_ptr<const VoxelLook> _VoxelLook() {
  const TerrainMaterialData data = DefaultTerrainLook();
  const TerrainTileImages images;
  auto look = std::make_shared<VoxelLook>();
  look->constants = TerrainMaterial::CreateTileConstants(data, images);
  look->material = MaterialRegistry::Instance().Register(
      TerrainMaterial::Build(data, look->constants, images.texture));
  return look;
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

// Each placement's plan: what kind of source it is
std::vector<PointInstancer::Plan> _Plans(
    const std::vector<PointInstancer::Placement>& placements,
    const std::filesystem::path& root) {
  std::vector<PointInstancer::Plan> plans(placements.size());
  std::map<std::string, bool> animated;
  for (size_t at = 0; at < placements.size(); at++) {
    const std::string& id = placements[at].id;
    PointInstancer::Plan& plan = plans[at];
    if (id.rfind(kProcmodel, 0) == 0) {
      plan.descriptor = (root / id.substr(std::strlen(kProcmodel))).string();
    } else if (id.rfind(kVoxel, 0) == 0) {
      plan.voxel = (root / id.substr(std::strlen(kVoxel))).string();
    } else if (!id.empty()) {
      auto [it, added] = animated.try_emplace(id);
      if (added)
        it->second = ModelEntityFactory::Animated(id, root);
      plan.animated = it->second;
    }
  }
  return plans;
}

// Rows of x, y, z axes and the translation as local TRS
void _SetTransform(TransformComponent& transform, const glm::mat4& m) {
  const glm::vec3 scale(glm::length(glm::vec3(m[0])),
                        glm::length(glm::vec3(m[1])),
                        glm::length(glm::vec3(m[2])));
  const glm::mat3 rotation(glm::vec3(m[0]) / scale.x,
                           glm::vec3(m[1]) / scale.y,
                           glm::vec3(m[2]) / scale.z);
  transform.position_ = glm::vec3(m[3]);
  transform.rotation_ = glm::quat_cast(rotation);
  transform.euler_angles_ = glm::degrees(glm::eulerAngles(transform.rotation_));
  transform.scale_ = scale;
  transform.modified_ = true;
}
}  // namespace

std::string PointInstancer::ModelOf(const PCG::Point& point,
                                    const Models& models) {
  std::string source = _Source(point, models);
  if (models.variants > 1 && Content::MeshLoader::HasMaker(source)) {
    const uint64_t seed = point.attributes.contains("seed")
                              ? _Seed(point)
                              : std::hash<std::string>{}(point.name);
    const uint64_t k = seed % static_cast<uint64_t>(models.variants);
    if (k > 0)
      source += "#" + std::to_string(k);
  }
  return source;
}

std::string PointInstancer::_Source(const PCG::Point& point,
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
    std::vector<Placement> placements, Options options, ObjectModels models,
    const std::filesystem::path& root,
    std::vector<InstanceSourceComponent::Source> objects) {
  auto build = std::make_shared<Build>();
  build->tagged.resize(objects.size());
  build->objects = std::move(objects);
  build->plans = _Plans(placements, root);
  build->placements = std::move(placements);
  build->options = std::move(options);
  build->work.models = std::move(models);
  build->root = root;
  return build;
}

std::shared_ptr<PointInstancer::Build> PointInstancer::Start(
    std::vector<PCG::Point> points, const Models& models,
    const std::filesystem::path& root) {
  std::vector<Placement> placements(points.size());
  for (size_t at = 0; at < points.size(); at++)
    placements[at] = {ModelOf(points[at], models), _Matrix(points[at]),
                      _Seed(points[at]), {}, 0.0f, 0.0f, at};
  auto build = Start(std::move(placements), {}, {}, root);
  build->points = std::move(points);
  auto& procmodel = EngineContext::PCG().GetProcModel();
  // Those loaded already (looked up here: the main thread adds them)
  std::vector<std::shared_ptr<const ProcModel::ProcModelResource>> archetypes(
      build->plans.size());
  for (size_t at = 0; at < build->plans.size(); at++)
    if (!build->plans[at].descriptor.empty())
      archetypes[at] = procmodel.LoadedArchetype(build->plans[at].descriptor);
  build->working = Jobs::Submit(
      [plans = build->plans, placements = build->placements,
       points = build->points, archetypes = std::move(archetypes),
       size = models.texture_size, &procmodel]() mutable {
        Work work;
        // The voxel models: each content read once, the models made on the
        // idle workers too
        std::map<std::string, std::optional<Worldgen::SystemContent>> contents;
        for (const Plan& plan : plans) {
          if (plan.voxel.empty() || contents.count(plan.voxel))
            continue;
          std::ifstream file(plan.voxel);
          std::stringstream text;
          text << file.rdbuf();
          Worldgen::SystemContent content;
          contents[plan.voxel] =
              file && Worldgen::Json::LoadSystemContent(text.str(), content)
                  ? std::optional(std::move(content))
                  : std::nullopt;
        }
        work.voxels.resize(plans.size());
        Jobs::ForEach(plans.size(), [&](size_t at) {
          const auto content = contents.find(plans[at].voxel);
          if (!Jobs::Stopping() && content != contents.end() &&
              content->second)
            work.voxels[at] = _Voxel(points[at], *content->second);
        });
        // The procmodels not loaded yet read, each placement's instance
        // generated
        for (size_t at = 0; at < plans.size(); at++) {
          const Plan& plan = plans[at];
          if (Jobs::Stopping())
            return Work();
          if (plan.descriptor.empty())
            continue;
          if (!archetypes[at]) {
            auto it = work.read.find(plan.descriptor);
            if (it == work.read.end())
              it = work.read
                       .emplace(plan.descriptor,
                                procmodel.ReadArchetype(plan.descriptor))
                       .first;
            archetypes[at] = it->second;
          }
          auto [it, added] = work.models.try_emplace(
              {placements[at].id, placements[at].seed});
          if (added && archetypes[at])
            it->second =
                procmodel.Generate(*archetypes[at], placements[at].seed);
        }
        // The textures on the idle workers too; an image several sets share
        // is left to the set that claims it first
        ProcModel::Subsystem::TextureClaims claims;
        work.textures.resize(plans.size());
        Jobs::ForEach(plans.size(), [&](size_t at) {
          if (Jobs::Stopping() || !archetypes[at])
            return;
          if (const auto input = _Textures(points[at]))
            work.textures[at] = procmodel.PrepareTextures(
                plans[at].descriptor, archetypes[at]->GetDescriptor(), *input,
                size, &claims);
        });
        return work;
      });
  return build;
}

bool PointInstancer::Make(ECS& ecs, Entity source, Build& build,
                          std::vector<Entity>& made,
                          std::vector<std::string>& missing,
                          const std::function<bool()>& more,
                          std::vector<size_t>* placed) {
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
    build.failed.insert(id);
    if (std::find(missing.begin(), missing.end(), id) == missing.end())
      missing.push_back(id);
  };
  const Worldgen::TextureInput* textures = build.options.textures;

  if (!more())
    return false;
  // The procmodels read, their meshes uploaded within the budget
  while (!build.work.read.empty() && more()) {
    const auto read = build.work.read.begin();
    if (read->second) {
      read->second->GetGraph().UploadMeshes(FrameBudget::Left());
      if (!read->second->GetGraph().Uploaded())
        return false;
    }
    procmodel.AddArchetype(read->first, std::move(read->second));
    build.work.read.erase(read);
  }
  if (!build.work.read.empty())
    return false;

  while (build.made < build.placements.size() && more()) {
    const size_t at = build.made++;
    const Placement& placement = build.placements[at];
    const Plan& plan = build.plans[at];
    const std::string& id = placement.id;
    if (id.empty() || build.failed.count(id))
      continue;
    const PCG::Point* point =
        placement.point < build.points.size() ? &build.points[placement.point]
                                              : nullptr;
    const bool piece = placement.object >= 0 &&
                       placement.object < static_cast<int>(build.objects.size());
    const InstanceSourceComponent::Source tag =
        piece ? build.objects[placement.object]
              : InstanceSourceComponent::Source{glm::vec3(placement.matrix[3]),
                                                id,
                                                placement.seed,
                                                placement.key,
                                                placement.matrix,
                                                build.options.cell};
    const glm::vec3 origin = tag.anchor;
    // An instanced one's source, once per object
    const auto tag_instanced = [&] {
      if (!piece)
        build.sources.push_back(tag);
      else if (!build.tagged[placement.object]) {
        build.tagged[placement.object] = true;
        build.sources.push_back(tag);
      }
    };

    // Instanced: its parts gathered for the set
    const auto place = [&](const Mesh* mesh, MaterialHandle material,
                           const glm::mat4& local, float from, float until,
                           float blend) {
      auto& placed = build.instances[{mesh, material, placement.fade_start,
                                      placement.fade_end, from, until, blend}];
      placed.matrices.push_back(placement.matrix * local);
      placed.anchors.push_back(origin);
    };
    const bool own_textures =
        placement.entity ||
        (at < build.work.textures.size() && build.work.textures[at]);
    if (!plan.descriptor.empty() && !own_textures) {
      auto [it, added] = build.imposters.try_emplace(plan.descriptor);
      if (added) {
        it->second = procmodel.Imposter(plan.descriptor, textures);
        if (it->second)
          build.owned.push_back(it->second);
      }
      // Its meshes, up to the imposter's distance once its card is baked
      if (const auto* imposter = it->second.get()) {
        const bool card = imposter->imposter->Baked();
        const float distance = card ? imposter->distance : 0.0f;
        const float blend = card ? imposter->blend : 0.0f;
        const auto& variants = imposter->imposter->Variants();
        const size_t variant = placement.seed % variants.size();
        for (const Imposter::Part& part : variants[variant])
          place(part.mesh, part.material, part.matrix, 0.0f, distance, blend);
        if (card)
          place(imposter->imposter->Card(),
                imposter->imposter->Material(variant), glm::mat4(1.0f),
                distance, 0.0f, blend);
        tag_instanced();
        continue;
      }
    }
    const auto generated = build.work.models.find({id, placement.seed});
    if (!plan.descriptor.empty() && generated != build.work.models.end() &&
        !generated->second) {
      miss(id);
      continue;
    }
    if (!plan.descriptor.empty() && !own_textures &&
        generated != build.work.models.end()) {
      std::shared_ptr<const ProcModel::Subsystem::DeformedMeshes> deformed;
      if (const auto parts = procmodel.InstanceParts(
              plan.descriptor, *generated->second, textures, &deformed)) {
        for (const ProcModel::ModelInstantiator::Part& part : *parts)
          place(part.mesh, part.material, part.matrix, 0.0f, 0.0f, 0.0f);
        if (deformed)
          build.owned.push_back(std::move(deformed));
        tag_instanced();
        continue;
      }
    }
    if (plan.descriptor.empty() && plan.voxel.empty() && !plan.animated &&
        !placement.entity) {
      auto [it, added] = build.meshes.try_emplace(id);
      if (added) {
        it->second = ModelEntityFactory::Meshes(id, build.root);
        // Its model kept while these instances draw it, past a reload
        if (auto owner = ModelEntityFactory::Owner(id, build.root))
          build.owned.push_back(std::move(owner));
      }
      if (it->second.empty()) {
        miss(id);
        continue;
      }
      for (const auto& [mesh, material] : it->second)
        place(mesh, material, glm::mat4(1.0f), 0.0f, 0.0f, 0.0f);
      tag_instanced();
      continue;
    }

    // An entity of its own
    Entity entity = entt::null;
    if (!plan.voxel.empty()) {
      if (at < build.work.voxels.size() && build.work.voxels[at]) {
        const RegionMeshData& data = *build.work.voxels[at];
        auto mesh = std::make_shared<Mesh>(
            data.vertices.data(), static_cast<uint32_t>(data.vertices.size()),
            RegionMeshData::Layout(), data.indices);
        if (!build.voxel_look)
          build.voxel_look = _VoxelLook();
        entity = std::get<0>(ecs.CreateEntity(id, source));
        auto& renderer = ecs.Add<MeshRendererComponent>(entity);
        renderer.mesh_ = mesh.get();
        renderer.material_ =
            std::static_pointer_cast<const VoxelLook>(build.voxel_look)
                ->material;
        ecs.Add<MeshOwnerComponent>(entity).meshes_ = {mesh,
                                                       build.voxel_look};
        build.work.voxels[at].reset();
      }
    } else if (plan.descriptor.empty()) {
      entity = RegionInstancer::CreateObject(ecs, id, source, placement.seed,
                                             build.root);
    } else if (generated == build.work.models.end()) {
      entity = procmodel
                   .SpawnInstance(plan.descriptor, placement.seed, source,
                                  textures)
                   .root;
    } else if (at < build.work.textures.size() && build.work.textures[at]) {
      const auto archetype = procmodel.LoadedArchetype(plan.descriptor);
      const std::vector<MaterialHandle>* materials =
          archetype ? procmodel.ApplyTextures(plan.descriptor, *archetype,
                                              std::move(*build.work.textures[at]))
                    : nullptr;
      if (archetype)
        entity =
            procmodel
                .Instantiate(*generated->second, *archetype, source, materials)
                .root;
    } else {
      entity = procmodel
                   .SpawnInstance(plan.descriptor, *generated->second, source,
                                  textures)
                   .root;
    }
    if (entity == entt::null) {
      miss(id);
      continue;
    }
    auto& transform = ecs.Get<TransformComponent>(entity);
    if (point) {
      transform.name_ = point->name;
      transform.position_ = point->position;
      transform.rotation_ = point->rotation;
      transform.euler_angles_ = glm::degrees(glm::eulerAngles(point->rotation));
      transform.scale_ = point->scale;
      transform.modified_ = true;
    } else {
      _SetTransform(transform, placement.matrix);
    }
    ecs.Add<ProceduralInstanceComponent>(entity, source);
    auto& sources = ecs.Add<InstanceSourceComponent>(entity);
    sources.sources_.push_back(tag);
    sources.stage_ = build.options.stage;
    made.push_back(entity);
    if (placed)
      placed->push_back(at);
  }
  if (build.made < build.placements.size())
    return false;

  // The instanced ones' set, once all are gathered
  if (!build.instances.empty()) {
    auto [entity, transform] = ecs.CreateEntity(build.options.name, source);
    auto& set = ecs.Add<InstancedMeshComponent>(entity);
    for (auto& [key, placed] : build.instances) {
      InstancedMeshComponent::Part part;
      std::tie(part.mesh, part.material, part.fade_start, part.fade_end,
               part.from, part.until, part.blend) = key;
      part.first = static_cast<uint32_t>(set.locals_.size());
      part.count = static_cast<uint32_t>(placed.matrices.size());
      set.parts_.push_back(part);
      set.locals_.insert(set.locals_.end(), placed.matrices.begin(),
                         placed.matrices.end());
      set.anchors_.insert(set.anchors_.end(), placed.anchors.begin(),
                          placed.anchors.end());
    }
    if (!build.owned.empty())
      ecs.Add<MeshOwnerComponent>(entity).meshes_ = std::move(build.owned);
    auto& sources = ecs.Add<InstanceSourceComponent>(entity);
    sources.sources_ = std::move(build.sources);
    sources.stage_ = build.options.stage;
    ecs.Add<ProceduralInstanceComponent>(entity, source);
    build.instances.clear();
    build.owned.clear();
    build.sources.clear();
    made.push_back(entity);
    if (placed)
      placed->push_back(SIZE_MAX);
  }
  return true;
}

}  // namespace ProcWorld
