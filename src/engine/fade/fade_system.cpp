#include "fade_system.h"

#include <algorithm>

#include "engine/ecs/components/fade_component.h"
#include "engine/ecs/components/hidden_tag.h"

namespace FadeSystem {

void Update(ECS& ecs, float delta) {
  std::vector<Entity> hidden;
  for (auto [entity, fade] : ecs.View<FadeComponent>().each()) {
    const float step =
        fade.duration_ > 0.0f ? delta / fade.duration_ : 1.0f;
    if (fade.visibility_ < fade.target_)
      fade.visibility_ = std::min(fade.visibility_ + step, fade.target_);
    else
      fade.visibility_ = std::max(fade.visibility_ - step, fade.target_);
    fade.visibility_ = std::clamp(fade.visibility_, 0.0f, 1.0f);
    if (fade.destroy_when_hidden_ && fade.visibility_ <= 0.0f &&
        fade.target_ <= 0.0f)
      hidden.push_back(entity);
  }
  // A destroyed parent takes its children with it: skip those
  for (const Entity entity : hidden)
    if (ecs.Reg().valid(entity))
      ecs.DestroyEntity(entity);
}

float Visibility(ECS& ecs, Entity entity) {
  // Most frames no entity fades or is hidden: no walk up the hierarchy then
  if (ecs.Reg().storage<FadeComponent>().empty() &&
      ecs.Reg().storage<HiddenTag>().empty())
    return 1.0f;
  float visibility = 1.0f;
  while (entity != entt::null && ecs.Reg().valid(entity)) {
    if (ecs.Reg().all_of<HiddenTag>(entity))
      return 0.0f;
    if (const auto* fade = ecs.Reg().try_get<FadeComponent>(entity))
      visibility *= fade->visibility_;
    const auto* transform = ecs.Reg().try_get<TransformComponent>(entity);
    entity = transform ? transform->parent_ : entt::null;
  }
  return visibility;
}

Visibilities AllVisibilities(ECS& ecs) {
  Visibilities all;
  auto& reg = ecs.Reg();
  // Down a subtree from an entity whose parents' visibility is `above`
  const auto spread = [&](const auto& self, Entity entity, float above) -> void {
    if (!reg.valid(entity))
      return;
    float visibility = above;
    if (reg.all_of<HiddenTag>(entity))
      visibility = 0.0f;
    else if (const auto* fade = reg.try_get<FadeComponent>(entity))
      visibility *= fade->visibility_;
    const auto index = static_cast<size_t>(entt::to_entity(entity));
    if (index >= all.by_index.size())
      all.by_index.resize(index + 1, -1.0f);
    all.by_index[index] = visibility;
    if (const auto* transform = reg.try_get<TransformComponent>(entity))
      for (const Entity child : transform->children_)
        self(self, child, visibility);
  };
  // From each hidden or part-visible entity (one faded in all the way changes
  // nothing), unless one above it already went through it
  const auto from = [&](Entity entity) {
    const auto index = static_cast<size_t>(entt::to_entity(entity));
    if (index < all.by_index.size() && all.by_index[index] >= 0.0f)
      return;
    const auto* transform = reg.try_get<TransformComponent>(entity);
    const Entity parent = transform ? transform->parent_ : entt::null;
    spread(spread, entity,
           parent != entt::null ? Visibility(ecs, parent) : 1.0f);
  };
  for (const Entity entity : reg.view<HiddenTag>())
    from(entity);
  for (auto [entity, fade] : reg.view<FadeComponent>().each())
    if (fade.visibility_ < 1.0f)
      from(entity);
  return all;
}

float Visibility(const Visibilities& all, Entity entity) {
  const auto index = static_cast<size_t>(entt::to_entity(entity));
  return index < all.by_index.size() && all.by_index[index] >= 0.0f
             ? all.by_index[index]
             : 1.0f;
}

}  // namespace FadeSystem
