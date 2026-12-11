// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <iostream>

#include "engine/ecs/components/cloud_weather_component.h"
#include "engine/ecs/components/event_schedule_component.h"
#include "engine/ecs/components/fog_weather_component.h"
#include "engine/ecs/components/fade_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/ecs/components/sky_weather_component.h"
#include "engine/ecs/components/weather_component.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_template.h"

namespace Tests {

// A scene survives a save/load round trip: names, hierarchy, transforms,
// components and mesh sources
void TestSceneSerializer() {
  ECS ecs;
  {
    auto [first, first_transform] = ecs.CreateEntity("First");
    first_transform.position_ = glm::vec3(1.0f, 2.0f, 3.0f);
    auto [child, child_transform] = ecs.CreateEntity("Child", first);
    ecs.Add<PointLightComponent>(child).range_ = 42.0f;
    ecs.Reg().emplace<FadeComponent>(child, 0.25f, 0.0f, 3.0f, true);
    auto& renderer = ecs.Add<MeshRendererComponent>(child);
    renderer.source_ = "models/tower.glb";
    renderer.mesh_index_ = 2;
    // A link to an entity written after it
    auto [second, second_transform] = ecs.CreateEntity("Second");
    ecs.Add<WeatherComponent>(second).kinds_ = {{.id_ = 5, .name_ = "Storm"}};
    // A link to its own entity's schedule
    ecs.Add<EventScheduleComponent>(second).seed_ = 7;
    ecs.Get<WeatherComponent>(second).schedule_ = LinkTo(ecs, second);
    ecs.Add<SkyWeatherComponent>(child).weather_ = LinkTo(ecs, second);
    ecs.Add<FogWeatherComponent>(child).weather_ = LinkTo(ecs, second);
    ecs.Add<CloudWeatherComponent>(child).weather_ = LinkTo(ecs, second);
  }

  const nlohmann::json scene = SceneSerializer::Serialize(ecs, "/project");

  // Roots are written oldest first
  assert(scene.at("entities").at(0).at("name") == "First");

  ECS loaded;
  assert(SceneSerializer::Deserialize(loaded, scene, "/project"));
  assert(SceneSerializer::Serialize(loaded, "/project") == scene);

  int count = 0;
  for (auto [entity, transform] : loaded.View<TransformComponent>().each()) {
    ++count;
    if (transform.name_ == "First") {
      assert(transform.position_ == glm::vec3(1.0f, 2.0f, 3.0f));
      assert(transform.children_.size() == 1);
    }
    if (transform.name_ == "Child") {
      assert(loaded.Get<TransformComponent>(transform.parent_).name_ ==
             "First");
      assert(loaded.Get<PointLightComponent>(entity).range_ == 42.0f);
      const auto& fade = loaded.Get<FadeComponent>(entity);
      assert(fade.visibility_ == 0.25f && fade.target_ == 0.0f &&
             fade.duration_ == 3.0f && fade.destroy_when_hidden_);
      const auto& renderer = loaded.Get<MeshRendererComponent>(entity);
      assert(renderer.source_ == "models/tower.glb");
      assert(renderer.mesh_index_ == 2 && renderer.mesh_ == nullptr);
      const Entity linked =
          Resolve(loaded, loaded.Get<SkyWeatherComponent>(entity).weather_);
      assert(Resolve(loaded,
                     loaded.Get<FogWeatherComponent>(entity).weather_) ==
                 linked &&
             Resolve(loaded,
                     loaded.Get<CloudWeatherComponent>(entity).weather_) ==
                 linked);
      assert(loaded.Get<TransformComponent>(linked).name_ == "Second" &&
             loaded.Get<WeatherComponent>(linked).kinds_ ==
                 (std::vector<WeatherKind>{{.id_ = 5, .name_ = "Storm"}}));
      assert(Resolve(loaded, loaded.Get<WeatherComponent>(linked).schedule_) ==
                 linked &&
             loaded.Get<EventScheduleComponent>(linked).seed_ == 7);
    }
  }
  assert(count == 3);

  // A link to an entity a generator made (never saved): found again by its
  // maker, stage and name once it is remade, and again after a remake
  {
    ECS world;
    auto [maker, maker_transform] = world.CreateEntity("Planet");
    const auto make = [&] {
      auto [made, made_transform] = world.CreateEntity("Weather", maker);
      world.Add<ProceduralInstanceComponent>(made, maker, "weather");
      world.Add<WeatherComponent>(made);
      return made;
    };
    const Entity made = make();
    auto [sky, sky_transform] = world.CreateEntity("Sky");
    world.Add<SkyWeatherComponent>(sky).weather_ = LinkTo(world, made);
    const nlohmann::json saved = SceneSerializer::Serialize(world, "/project");
    world.DestroyEntity(made);
    assert(Resolve(world, world.Get<SkyWeatherComponent>(sky).weather_) ==
           entt::null);
    const Entity remade = make();
    assert(Resolve(world, world.Get<SkyWeatherComponent>(sky).weather_) ==
           remade);

    ECS reopened;
    assert(SceneSerializer::Deserialize(reopened, saved, "/project"));
    Entity planet = entt::null, linker = entt::null;
    for (auto [entity, transform] : reopened.View<TransformComponent>().each()) {
      if (transform.name_ == "Planet")
        planet = entity;
      if (transform.name_ == "Sky")
        linker = entity;
    }
    EntityLink& link = reopened.Get<SkyWeatherComponent>(linker).weather_;
    assert(Resolve(reopened, link) == entt::null);  // not made yet
    auto [again, again_transform] = reopened.CreateEntity("Weather", planet);
    reopened.Add<ProceduralInstanceComponent>(again, planet, "weather");
    assert(Resolve(reopened, link) == again);
  }

  // The default scene made into a world of its own (a new scene asset)
  // leaves the main one alone and saves its sky light and sun
  {
    ECS fresh;
    SceneTemplate().Create(fresh);
    const nlohmann::json made = SceneSerializer::Serialize(fresh, "/project");
    assert(made.at("entities").size() == 2);
    assert(made.at("entities").at(0).at("name") == "SkyLight");
    assert(made.at("entities").at(1).at("name") == "Sun");
  }

  // The editor camera is optional: old scenes leave it untouched
  TransformComponent camera;
  camera.position_ = glm::vec3(4.0f, 5.0f, 6.0f);
  float speed = 16.0f;
  assert(!SceneSerializer::ReadEditorCamera(scene, camera, speed));
  assert(camera.position_ == glm::vec3(4.0f, 5.0f, 6.0f) && speed == 16.0f);

  nlohmann::json with_camera = scene;
  camera.rotation_ = glm::quat(0.5f, 0.5f, 0.5f, 0.5f);
  camera.euler_angles_ = glm::vec3(10.0f, 20.0f, 0.0f);
  SceneSerializer::WriteEditorCamera(with_camera, camera, 42.0f);
  assert(SceneSerializer::Deserialize(loaded, with_camera, "/project"));
  TransformComponent restored;
  assert(SceneSerializer::ReadEditorCamera(with_camera, restored, speed));
  assert(restored.position_ == camera.position_);
  assert(restored.rotation_ == camera.rotation_);
  assert(restored.euler_angles_ == camera.euler_angles_);
  assert(speed == 42.0f);

  // Unknown versions are rejected without touching the ECS
  assert(!SceneSerializer::Deserialize(loaded, {{"version", 99}}, "/project"));
  assert(loaded.View<TransformComponent>().size() == 3);

  std::cout << "Scene serializer tests passed" << std::endl;
}

}  // namespace Tests
