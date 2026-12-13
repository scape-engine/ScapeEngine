#include "spawner_system.h"

#include <chrono>
#include <memory>

#include "engine/context/engine_context.h"
#include "engine/ecs/components/activation_component.h"
#include "engine/ecs/components/hlod_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/paging/frame_budget.h"
#include "engine/pcg/generator_profile.h"
#include "engine/pcg/generator_resource.h"
#include "engine/pcg/pcg_engine.h"
#include "engine/pcg/points/spawner_generator.h"
#include "engine/pcg/procworld/generator_settings.h"
#include "engine/pcg/procworld/instancing/point_instancer.h"
#include "engine/scene/scene_serializer.h"

namespace PCG {

void SpawnerSystem::Update() {
  auto& ecs = ECS::Main();
  auto& resources = EngineContext::resourceManager();
  const auto spawner_of = [&](Entity volume) -> SpawnerGenerator* {
    if (!ecs.Reg().valid(volume) || !ecs.Has<VolumeComponent>(volume))
      return nullptr;
    auto resource = resources.GetResourceAs<GeneratorResource>(
        ecs.Get<VolumeComponent>(volume).generator_id);
    return resource && resource->Get() &&
                   resource->Get()->GetType() == GeneratorType::Spawner
               ? static_cast<SpawnerGenerator*>(resource->Get())
               : nullptr;
  };

  // Volumes destroyed or given another generator since
  std::erase_if(volumes_, [&](auto& entry) {
    if (spawner_of(entry.first))
      return false;
    Clear(entry.second);
    return true;
  });

  for (auto [entity, volume] : ecs.View<VolumeComponent>().each()) {
    SpawnerGenerator* spawner = spawner_of(entity);
    if (!spawner)
      continue;
    State& state = volumes_[entity];
    // A dirty one is made again from its settings now; a build under way
    // finishes unread
    // TODO: replacing a build under way waits for it here (a std::async
    // future blocks as it goes); hand it to the job system instead
    if (volume.dirty) {
      volume.dirty = false;
      Clear(state);
      spawner->error.clear();
      spawner->points.clear();
      spawner->spawned = 0;
      const std::filesystem::path root =
          EngineContext::PCG().GetProcWorld().Root();
      state.building = std::async(
          std::launch::async,
          [source = std::shared_ptr<PointSource>(spawner->source->Clone()),
           profile = spawner->template_profile,
           components = !spawner->components.empty(),
           instances = spawner->output == SpawnOutput::Instances, root] {
            const auto start = std::chrono::steady_clock::now();
            Build build;
            // Components alone, or instances, need no profile
            if (source->Build(root, build.points, build.error) &&
                !(profile.empty() && components) && !instances) {
              build.profile = LoadProfile(root / profile);
              if (profile.empty())
                build.error = "Choose a template profile or components";
              else if (build.profile.is_null())
                build.error = "Can't read the template profile " + profile;
            }
            build.ms = std::chrono::duration<float, std::milli>(
                           std::chrono::steady_clock::now() - start)
                           .count();
            return build;
          });
    }
    if (state.building.valid() &&
        state.building.wait_for(std::chrono::seconds(0)) ==
            std::future_status::ready) {
      const Build build = state.building.get();
      spawner->points = build.points;
      spawner->error = build.error;
      spawner->build_ms = build.ms;
      if (build.error.empty())
        Spawn(entity, *spawner, build, state);
    }
    if (state.instancing) {
      std::vector<Entity> made;
      bool done = false;
      if (FrameBudget::More()) {
        const FrameBudget::Spend spend;
        done = ProcWorld::PointInstancer::Make(ecs, entity, *state.instancing,
                                               made, state.missing);
      }
      for (const Entity instance : made)
        state.spawned.push_back({instance, 0});
      spawner->spawned = state.instancing->made;
      if (!state.missing.empty())
        spawner->error =
            "Can't make " + state.missing.front() +
            (state.missing.size() > 1
                 ? " and " + std::to_string(state.missing.size() - 1) + " more"
                 : "");
      if (done)
        state.instancing.reset();
    }
    // Its activation settings change without a respawn
    for (const Spawned& spawned : state.spawned)
      if (ecs.Reg().valid(spawned.entity) &&
          ecs.Has<ActivationComponent>(spawned.entity)) {
        auto& activation = ecs.Get<ActivationComponent>(spawned.entity);
        activation.distance = spawner->activation_distance;
        activation.max_active = spawner->max_active;
        if (!spawner->hlod)
          ecs.Reg().remove<HlodComponent>(spawned.entity);
        else
          ecs.Reg().get_or_emplace<HlodComponent>(spawned.entity).source_ =
              spawner->hlod_source;
      }
  }
}

void SpawnerSystem::Spawn(Entity volume, SpawnerGenerator& spawner,
                          const Build& build, State& state) {
  auto& ecs = ECS::Main();
  const std::filesystem::path root =
      EngineContext::PCG().GetProcWorld().Root();
  if (spawner.output == SpawnOutput::Instances) {
    state.instancing = ProcWorld::PointInstancer::Start(
        build.points,
        {spawner.model, spawner.model_attribute, spawner.attribute_is_model,
         spawner.models, spawner.texture_size, spawner.model_variants},
        root);
    return;
  }
  const std::string folder =
      spawner.edits_folder.empty()
          ? "edits/" + ecs.Get<TransformComponent>(volume).name_
          : spawner.edits_folder;
  for (const Point& point : build.points) {
    auto [entity, transform] = ecs.CreateEntity(point.name, volume);
    transform.position_ = point.position;
    transform.rotation_ = point.rotation;
    transform.euler_angles_ = glm::degrees(glm::eulerAngles(point.rotation));
    transform.scale_ = point.scale;
    ecs.Add<ProceduralInstanceComponent>(entity, volume);
    ecs.Add<ActivationComponent>(entity);  // set each update
    state.spawned.push_back({entity, 0});
    try {
      SceneSerializer::ReadComponents(
          ecs, entity,
          SpawnComponents(spawner.components, point, spawner.bindings), root);
    } catch (const nlohmann::json::exception& e) {
      spawner.error = "A component doesn't read: " + std::string(e.what());
      return;
    }
    if (build.profile.is_null())
      continue;

    // Its hand edits, when it has any yet: its own settings' overrides go
    // over its template's and point's
    const std::string edits = folder + "/" + point.name + ".edits";
    std::shared_ptr<EditLayer> layer;
    if (std::filesystem::exists(root / edits)) {
      layer = std::make_shared<EditLayer>();
      LoadEditLayer(root / edits, *layer);
    }
    nlohmann::json settings =
        SpawnSettings(build.profile, point, spawner.bindings);
    if (layer)
      if (const auto it = layer->settings_.find(EditLayer::generator_settings);
          it != layer->settings_.end())
        settings.merge_patch(it->second);
    auto generator = ProcWorld::CreateGenerator(settings);
    if (!generator) {
      spawner.error = "The template profile " + spawner.template_profile +
                      " isn't a generator's";
      return;
    }
    auto [id, resource] =
        EngineContext::resourceManager().Create<GeneratorResource>(
            GetGeneratorTypeName(generator->GetType()));
    resource->SetGenerator(std::move(generator));
    resource->profile_ = spawner.template_profile;
    resource->edits_ = edits;
    resource->edit_layer_ = std::move(layer);

    auto& spawned = ecs.Add<VolumeComponent>(entity);
    spawned.generator_id = id;
    spawned.dirty = true;
    state.spawned.back().generator = id;
  }
  spawner.spawned = state.spawned.size();
}

void SpawnerSystem::Clear(State& state) {
  auto& ecs = ECS::Main();
  for (const Spawned& spawned : state.spawned) {
    if (ecs.Reg().valid(spawned.entity))
      ecs.DestroyEntity(spawned.entity);
    if (spawned.generator != 0)
      EngineContext::resourceManager().Release(spawned.generator);
  }
  state.spawned.clear();
  // A worker still running finishes unread
  state.instancing.reset();
  state.missing.clear();
}

void SpawnerSystem::Shutdown() {
  for (auto& [volume, state] : volumes_)
    Clear(state);
  volumes_.clear();
}

}  // namespace PCG
