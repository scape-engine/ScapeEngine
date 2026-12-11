#ifndef INSPECTABLE_COMPONENTS_H
#define INSPECTABLE_COMPONENTS_H

#include "editor/registry/component_registry.h"
#include "engine/ecs/ecs_collection.h"

namespace PCG {
struct Stage;
}

namespace InspectableComponents {

// Inspectable ECS components
void DrawTransform(Entity entity, TransformComponent& transform);
void DrawMeshRenderer(Entity entity, MeshRendererComponent& renderer);
void DrawCamera(Entity entity, CameraComponent& camera);
void DrawDirectionalLightComponent(
    Entity entity, DirectionalLightComponent& directional_light);
void DrawPointLightComponent(Entity entity, PointLightComponent& point_light);
void DrawSpotlightComponent(Entity entity, SpotlightComponent& spotlight);
void DrawSkylightComponent(Entity entity, SkyLightComponent& skylight);
void DrawSkyAtmosphereComponent(Entity entity,
                                SkyAtmosphereComponent& atmosphere);
void DrawVolumetricCloudComponent(Entity entity,
                                  VolumetricCloudComponent& clouds);
void DrawHeightFogComponent(Entity entity, HeightFogComponent& fog);
void DrawPCGWorldComponent(Entity entity, PCGWorldComponent& world);
void DrawVolumeComponent(Entity entity, VolumeComponent& volume);
void DrawAnimatorComponent(Entity entity, AnimatorComponent& animator);
void DrawFadeComponent(Entity entity, FadeComponent& fade);
void DrawSpinComponent(Entity entity, SpinComponent& spin);
void DrawOrbitComponent(Entity entity, OrbitComponent& orbit);
void DrawSpreadComponent(Entity entity, SpreadComponent& spread);
void DrawSkyDiskComponent(Entity entity, SkyDiskComponent& disk);
void DrawSpaceSkyComponent(Entity entity, SpaceSkyComponent& space);
void DrawSunDarkeningComponent(Entity entity, SunDarkeningComponent& darkening);
void DrawEventScheduleComponent(Entity entity,
                                EventScheduleComponent& schedule);
void DrawWeatherComponent(Entity entity, WeatherComponent& weather);
void DrawSkyWeatherComponent(Entity entity, SkyWeatherComponent& sky);
void DrawFogWeatherComponent(Entity entity, FogWeatherComponent& fog);
void DrawCloudWeatherComponent(Entity entity, CloudWeatherComponent& clouds);
void DrawLookAtComponent(Entity entity, LookAtComponent& look);
void DrawViewerComponent(Entity entity, ViewerComponent& viewer);
void DrawActivationComponent(Entity entity, ActivationComponent& activation);
void DrawHlodComponent(Entity entity, HlodComponent& hlod);
void DrawProceduralInstanceComponent(Entity entity,
                                     ProceduralInstanceComponent& instance);

// Makes a directional light the sky's sun (Atmosphere::SetSun), marking
// the scene changed; spawners making lights flag theirs to match, so a
// respawn keeps it
void MakeSkySun(Entity light);

// Where a generated entity comes from: the volume whose generator made it
// and the stage (its name in the generator's settings; empty: none named).
// A null volume: not generated, or its generator is gone
struct GeneratedOrigin {
  Entity volume = entt::null;
  std::string stage;
};
GeneratedOrigin FindOrigin(Entity entity);

// One of the entity's InstancedMeshComponent instances (-1: the entity, an
// object made as an entity of its own): its object's name (its source's),
// and its details (source, seed, position); `fields`, when given, are drawn
// after its source in place of the rest
std::string InstanceName(Entity entity, int instance);
void DrawInstance(Entity entity, int instance,
                  const std::function<void()>& fields = {});

// Off: the components drawn next have no remove button (a generated
// entity's belong to its generator)
void AllowRemoving(bool allow);
// The stage that made it; null: none found
PCG::Stage* FindStage(const GeneratedOrigin& origin);

// The inspector's section look (a component's header bar and body), for
// asset inspectors too: draw the body and call EndSection when it returns true
bool BeginSection(const std::string& title, bool always_opened = false);
void EndSection();
// A bold label over a group of fields
void Headline(const std::string& label);

// Sampling and foot planting settings, also drawn for a planet's creatures
void DrawAnimatorSettings(AnimatorSettings& settings);
// A sky's settings, as their components show them; `placement`: with where
// the planet is (off where the planet's generator places it)
void DrawSkyAtmosphereSettings(SkyAtmosphereComponent& atmosphere,
                               bool placement);
void DrawVolumetricCloudSettings(VolumetricCloudComponent& clouds,
                                 bool placement);
void DrawHeightFogSettings(HeightFogComponent& fog, bool placement);
// TODO: velocity component, box collider, sphere collider, rigidbody, audio
// listener, audio source

// TODO: Inspectable post-processing components

}  // namespace InspectableComponents

#endif  // INSPECTABLE_COMPONENTS_H