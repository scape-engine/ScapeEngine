// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <iostream>

#include "engine/ecs/components/activation_component.h"
#include "engine/ecs/components/fade_component.h"
#include "engine/ecs/components/hlod_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/ecs/components/transform_component.h"
#include "engine/fade/fade_system.h"
#include "engine/paging/hlod.h"

namespace Tests {

// An HLOD's stand-in shows while its entity is inactive, at its extent,
// fades out once active and loaded, and is remade when its model changes
void TestHlod() {
  ECS ecs;
  const Entity planet = std::get<0>(ecs.CreateEntity("Planet"));
  auto& activation = ecs.Add<ActivationComponent>(planet);
  activation.extent = 50.0f;
  // An unknown primitive: an entity without a mesh (no renderer in tests)
  ecs.Add<HlodComponent>(planet).source_ = "primitive:none";
  const auto proxy = [&] { return ecs.Get<HlodComponent>(planet).proxy_; };

  activation.active_ = true;
  Hlod::Update(ecs, {});
  assert(proxy() == entt::null);

  activation.active_ = false;
  Hlod::Update(ecs, {});
  const Entity first = proxy();
  assert(ecs.Reg().valid(first) && ecs.Has<ProceduralInstanceComponent>(first));
  assert(ecs.Get<TransformComponent>(first).parent_ == planet);
  assert(ecs.Get<TransformComponent>(first).scale_ == glm::vec3(50.0f));
  assert(ecs.Get<FadeComponent>(first).visibility_ == 0.0f);

  // Another model: the old one fades out and goes, a new one comes
  ecs.Get<HlodComponent>(planet).source_ = "primitive:other";
  Hlod::Update(ecs, {});
  assert(proxy() != first && ecs.Reg().valid(proxy()));
  assert(ecs.Get<FadeComponent>(first).destroy_when_hidden_);
  FadeSystem::Update(ecs, 10.0f);
  assert(!ecs.Reg().valid(first));

  // Active but still loading: it stays until loaded
  const Entity second = proxy();
  activation.active_ = true;
  ecs.Get<HlodComponent>(planet).loading_ = true;
  Hlod::Update(ecs, {});
  assert(proxy() == second);

  // Active and loaded: no stand-in
  ecs.Get<HlodComponent>(planet).loading_ = false;
  Hlod::Update(ecs, {});
  assert(proxy() == entt::null && ecs.Get<FadeComponent>(second).target_ == 0);

  // The component removed: its stand-in goes too
  activation.active_ = false;
  Hlod::Update(ecs, {});
  const Entity third = proxy();
  ecs.Remove<HlodComponent>(planet);
  Hlod::Update(ecs, {});
  assert(ecs.Get<FadeComponent>(third).destroy_when_hidden_);
  std::cout << "HLOD tests passed\n";
}

}  // namespace Tests
