// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <iostream>

#include "engine/ecs/components/fade_component.h"
#include "engine/ecs/components/hidden_tag.h"
#include "engine/fade/fade_system.h"

namespace Tests {

static bool Near(float a, float b) { return std::abs(a - b) < 1e-5f; }

// Fading in and out over the duration, at once without one, a child taking
// its parent's visibility, and removal once faded out
void TestFade() {
  ECS ecs;
  auto [parent, parent_transform] = ecs.CreateEntity("Parent");
  auto [child, child_transform] = ecs.CreateEntity("Child", parent);
  assert(Near(FadeSystem::Visibility(ecs, child), 1.0f));

  // A hidden parent hides its child, until shown again
  ecs.Reg().emplace<HiddenTag>(parent);
  assert(Near(FadeSystem::Visibility(ecs, child), 0.0f));
  ecs.Reg().remove<HiddenTag>(parent);
  assert(Near(FadeSystem::Visibility(ecs, child), 1.0f));

  auto& fade = ecs.Reg().emplace<FadeComponent>(parent);
  fade.visibility_ = 0.0f;
  fade.target_ = 1.0f;
  fade.duration_ = 2.0f;
  FadeSystem::Update(ecs, 0.5f);
  assert(Near(fade.visibility_, 0.25f));
  assert(Near(FadeSystem::Visibility(ecs, child), 0.25f));
  FadeSystem::Update(ecs, 10.0f);
  assert(Near(fade.visibility_, 1.0f));

  // Both fading multiply
  auto& own = ecs.Reg().emplace<FadeComponent>(child);
  own.visibility_ = own.target_ = 0.5f;
  fade.target_ = 0.5f;
  fade.duration_ = 0.0f;
  FadeSystem::Update(ecs, 0.01f);
  assert(Near(fade.visibility_, 0.5f));
  assert(Near(FadeSystem::Visibility(ecs, child), 0.25f));

  // All at once agrees with the walk up, whichever of two fading entities
  // it starts from, and under a hidden grandparent
  auto [grandchild, grandchild_transform] = ecs.CreateEntity("Grandchild", child);
  auto [other, other_transform] = ecs.CreateEntity("Other");
  for (int hidden = 0; hidden < 2; ++hidden) {
    if (hidden)
      ecs.Reg().emplace<HiddenTag>(parent);
    const FadeSystem::Visibilities all = FadeSystem::AllVisibilities(ecs);
    for (const Entity entity : {parent, child, grandchild, other})
      assert(Near(FadeSystem::Visibility(all, entity),
                  FadeSystem::Visibility(ecs, entity)));
  }
  ecs.Reg().remove<HiddenTag>(parent);

  // Faded out and removed, with its child
  fade.target_ = 0.0f;
  fade.duration_ = 1.0f;
  fade.destroy_when_hidden_ = true;
  FadeSystem::Update(ecs, 0.25f);
  assert(ecs.Reg().valid(parent) && Near(fade.visibility_, 0.25f));
  FadeSystem::Update(ecs, 0.25f);
  assert(!ecs.Reg().valid(parent) && !ecs.Reg().valid(child));

  std::cout << "Fade: OK" << std::endl;
}

}  // namespace Tests
