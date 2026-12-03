#include "hlod.h"

#include <functional>
#include <string>
#include <vector>

#include "engine/ecs/components/activation_component.h"
#include "engine/ecs/components/fade_component.h"
#include "engine/ecs/components/hlod_component.h"
#include "engine/ecs/components/mesh_renderer_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/ecs/components/transform_component.h"
#include "engine/scene/model_entity_factory.h"

namespace Hlod {

static constexpr const char* primitive_prefix = "primitive:";

static std::string _Source(const HlodComponent& hlod) {
  return hlod.source_.empty() ? std::string(primitive_prefix) + "sphere"
                              : hlod.source_;
}

// Fades it out, then it goes
static void _Release(ECS& ecs, Entity proxy) {
  if (!ecs.Reg().valid(proxy))
    return;
  auto& fade = ecs.Reg().get_or_emplace<FadeComponent>(proxy);
  fade.target_ = 0.0f;
  fade.destroy_when_hidden_ = true;
  ecs.Remove<HlodProxyTag>(proxy);
}

// Every mesh renderer under it in `material`
static void _Paint(ECS& ecs, Entity entity, MaterialHandle material) {
  if (auto* renderer = ecs.Reg().try_get<MeshRendererComponent>(entity))
    renderer->material_ = material;
  for (const Entity child : ecs.Get<TransformComponent>(entity).children_)
    _Paint(ecs, child, material);
}

static Entity _Make(ECS& ecs, Entity owner, const std::string& source,
                    const std::filesystem::path& root) {
  Entity proxy = entt::null;
  if (source.rfind(primitive_prefix, 0) == 0) {
    proxy = std::get<0>(ecs.CreateEntity("HLOD", owner));
    ModelEntityFactory::AttachPrimitive(
        ecs, proxy, source.substr(std::string(primitive_prefix).size()));
  } else {
    proxy = ModelEntityFactory::InstanceModel(ecs, source, root);
    if (proxy == entt::null)
      return proxy;
    ecs.SetParent(proxy, owner);
  }
  // Made by the engine, never saved; no PCG source owns it
  ecs.Add<ProceduralInstanceComponent>(proxy, entt::null, "hlod");
  ecs.Add<HlodProxyTag>(proxy, owner);
  auto& fade = ecs.Add<FadeComponent>(proxy);
  fade.visibility_ = 0.0f;
  return proxy;
}

void Update(ECS& ecs, const std::filesystem::path& root) {
  // Stand-ins whose owner went or no longer wants them
  std::vector<Entity> orphans;
  for (auto [proxy, tag] : ecs.View<HlodProxyTag>().each()) {
    const auto* hlod = ecs.Reg().valid(tag.owner)
                           ? ecs.Reg().try_get<HlodComponent>(tag.owner)
                           : nullptr;
    if (!hlod || hlod->proxy_ != proxy)
      orphans.push_back(proxy);
  }
  for (const Entity proxy : orphans)
    _Release(ecs, proxy);

  for (auto [entity, hlod] : ecs.View<HlodComponent>().each()) {
    if (!ecs.Reg().valid(hlod.proxy_))
      hlod.proxy_ = entt::null;
    const auto* activation = ecs.Reg().try_get<ActivationComponent>(entity);
    const std::string source = _Source(hlod);
    // Shown while inactive, and while the active entity's content loads
    const bool shown = activation && !hlod.covered_ &&
                       (!activation->active_ || hlod.loading_);
    // Not shown, made from another model, or back to the model's own
    // materials: the old one fades out
    if (hlod.proxy_ != entt::null &&
        (!shown || hlod.made_source_ != source ||
         (hlod.colour_.a <= 0.0f && hlod.made_colour_.a > 0.0f))) {
      _Release(ecs, hlod.proxy_);
      hlod.proxy_ = entt::null;
    }
    if (!shown)
      continue;

    if (hlod.proxy_ == entt::null) {
      hlod.proxy_ = _Make(ecs, entity, source, root);
      hlod.made_source_ = source;
      hlod.made_colour_ = glm::vec4(-1.0f);  // painted below
      if (hlod.proxy_ == entt::null)
        continue;
    }
    auto& transform = ecs.Get<TransformComponent>(hlod.proxy_);
    const float scale = hlod.scale_ > 0.0f            ? hlod.scale_
                        : activation->extent > 0.0f ? activation->extent
                                                    : 1.0f;
    if (transform.scale_ != glm::vec3(scale)) {
      transform.scale_ = glm::vec3(scale);
      transform.modified_ = true;
    }
    if (hlod.colour_ != hlod.made_colour_ && hlod.colour_.a > 0.0f) {
      Content::MaterialData material;
      material.is_pbr = true;
      material.roughness = 0.9f;
      material.base_color = glm::vec4(glm::vec3(hlod.colour_), 1.0f);
      auto& registry = MaterialRegistry::Instance();
      registry.Unregister(hlod.material_);
      hlod.material_ = registry.Register(material);
      _Paint(ecs, hlod.proxy_, hlod.material_);
      hlod.made_colour_ = hlod.colour_;
    }
  }
}

}  // namespace Hlod
