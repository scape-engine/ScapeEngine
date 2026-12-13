#include "pcg_engine.h"

#include "engine/content/loaders/image_loader.h"
#include "engine/pcg/points/l_system_source.h"
#include "engine/pcg/texture/texture_graph.h"

#include "engine/content/loaders/mesh_loader.h"
#include "engine/context/engine_context.h"
#include "engine/ecs/components/mesh_renderer_component.h"
#include "engine/ecs/components/volume_component.h"
#include "engine/ecs/world.h"
#include "engine/paging/activation.h"
#include "engine/paging/hlod.h"

#include "generator_resource.h"

void PCGEngine::Create() {

  // Initialize ProcGen systems
  procmodel_.Init();
  procworld_.Init();
  // .texture assets load wherever images do
  Content::ImageLoader::SetMaker(".texture", PCG::TextureGraph::LoadFile);
  // .lsystem assets load wherever models do
  Content::MeshLoader::SetMaker(".lsystem", PCG::LSystemMeshes,
                                PCG::LSystemMaterials);

  // TODO:
  // procterrain_.Init();
  // proctextures_.Init();
}

void PCGEngine::ProcessQueued() {
  auto& ecs = ECS::Main();  // should not be called directly (tight coupling)
  auto& resource_mgr = EngineContext::resourceManager();

  // Which volumes do their full work this frame
  Activation::Update(ecs);
  // Spawners' volumes, then the region volumes, some spawned by them
  spawner_.Update();
  procworld_.Update();
  // Graph generators' terrain
  graph_volumes_.Update(ecs);
  // Water surfaces, some made by the planets above
  water_.Update(ecs);
  // Stand-ins of the inactive ones, coloured by their systems above
  Hlod::Update(ecs, procworld_.Root());

  // Process all dirty volumes
  ecs.View<VolumeComponent, MeshRendererComponent>().each(
      [&](Entity entity, VolumeComponent& volume,
          MeshRendererComponent& mesh_renderer) {
        if (!volume.dirty)
          return;

        // Check if cancelled
        if (cancelled_.count(static_cast<uint32_t>(entity))) {
          cancelled_.erase(static_cast<uint32_t>(entity));
          return;
        }

        // Get generator resource
        auto gen_ref = resource_mgr.GetResourceAs<PCG::GeneratorResource>(
            volume.generator_id);
        if (!gen_ref || !gen_ref->Get())
          return;

        auto* generator = gen_ref->Get();

        // TODO: Generate mesh using generator->Eval()
        // ! narrow from Generator* to FieldGenerator*

        volume.dirty = false;
      });

  // Clear processed requests
  while (!pending_requests_.empty()) {
    pending_requests_.pop();
  }
}

PCGEngine::~PCGEngine() {
  spawner_.Shutdown();
  graph_volumes_.Shutdown();
  procworld_.Shutdown();
  water_.Shutdown();
  procmodel_.Shutdown();
}
