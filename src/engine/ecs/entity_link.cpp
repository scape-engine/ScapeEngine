#include "entity_link.h"

#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/ecs/world.h"

EntityLink LinkTo(ECS& ecs, entt::entity target) {
  EntityLink link{.entity_ = target};
  if (!ecs.Reg().valid(target))
    return {};
  if (const auto* made = ecs.Reg().try_get<ProceduralInstanceComponent>(target);
      made && made->source_ != entt::null) {
    link.source_ = made->source_;
    link.stage_ = made->stage_;
    link.name_ = ecs.Get<TransformComponent>(target).name_;
  }
  return link;
}

entt::entity Resolve(ECS& ecs, EntityLink& link) {
  if (ecs.Reg().valid(link.entity_))
    return link.entity_;
  link.entity_ = entt::null;
  if (!ecs.Reg().valid(link.source_))
    return entt::null;
  // Made entities are their source's children
  for (Entity child : ecs.Get<TransformComponent>(link.source_).children_) {
    const auto* made = ecs.Reg().try_get<ProceduralInstanceComponent>(child);
    if (made && made->source_ == link.source_ && made->stage_ == link.stage_ &&
        ecs.Get<TransformComponent>(child).name_ == link.name_)
      return link.entity_ = child;
  }
  return entt::null;
}
