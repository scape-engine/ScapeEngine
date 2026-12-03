#ifndef HLOD_COMPONENT_H
#define HLOD_COMPONENT_H

#include <string>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include "engine/renderer/material/material_registry.h"

// What stands in for an entity while its ActivationComponent is inactive,
// as UE's HLOD: one model drawn in place of its full content (a planet's
// streamed terrain), e.g. a sphere for a planet seen from far, or any model
// of the project's. Hlod (engine/paging/hlod.h) makes it a child of the
// entity and fades it in and out as the entity deactivates and activates,
// keeping it while the entity's content is still loading. Without an
// ActivationComponent the entity is always active: none shows
struct HlodComponent {
  // A project-relative model path, or "primitive:<shape>"; empty: a sphere
  std::string source_;
  // Its scale; 0: the activation extent (a model of radius 1 then covers a
  // planet)
  float scale_ = 0.0f;
  // Drawn in one plain material of this colour (linear); alpha 0: in the
  // model's own materials
  glm::vec4 colour_{0.0f};
  // Set by the entity's system when it draws the entity from far itself (a
  // planet with its Far Terrain stage on): no stand-in then
  bool covered_ = false;
  // The entity's system sets the colour (a planet: its terrain's mean)
  bool system_colour_ = true;
  // Set by the entity's system while its content loads (a planet: until
  // its first regions are all in), so the stand-in stays till it can go
  // without a gap
  bool loading_ = false;

  // ─────────── State ───────────
  entt::entity proxy_ = entt::null;
  std::string made_source_;  // what proxy_ was made from
  glm::vec4 made_colour_{0.0f};
  MaterialHandle material_ = INVALID_MATERIAL;
};

// Marks an HLOD's stand-in, so one whose owner went is found and removed
struct HlodProxyTag {
  entt::entity owner = entt::null;
};

#endif  // HLOD_COMPONENT_H
