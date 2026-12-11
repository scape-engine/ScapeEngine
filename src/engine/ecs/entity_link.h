#ifndef ENTITY_LINK_H
#define ENTITY_LINK_H

#include <string>

#include <entt/entt.hpp>

class ECS;

// One component's link to another entity. An entity a generator made
// (ProceduralInstanceComponent) is remade with its source, so the link
// keeps what finds it again: its source, its stage and its name
struct EntityLink {
  entt::entity entity_ = entt::null;
  // Set for a made entity; null: a scene entity, linked as it is
  entt::entity source_ = entt::null;
  std::string stage_;
  std::string name_;

  bool operator==(const EntityLink&) const = default;
};

// A link to `target` (null: none)
EntityLink LinkTo(ECS& ecs, entt::entity target);

// The linked entity, found again when it was remade; null when it is gone
// (or not made yet)
entt::entity Resolve(ECS& ecs, EntityLink& link);

#endif  // ENTITY_LINK_H
