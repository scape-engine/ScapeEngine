#include "model_entity_factory.h"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <unordered_set>

#include "engine/animation/animation.h"
#include "engine/content/cache/material_cache.h"
#include "engine/content/cache/mesh_cache.h"
#include "engine/core/logger.h"
#include "engine/renderer/material/material_registry.h"
#include "engine/renderer/model/model.h"
#include "engine/renderer/model/lod_generation.h"
#include "engine/renderer/primitives/shapes.h"

static constexpr const char* primitive_prefix = "primitive:";

// TODO: models are only dropped when reloaded; drop unused ones when scenes
// get swapped often
static std::unordered_map<std::string, std::shared_ptr<Model>>& _Models() {
  static std::unordered_map<std::string, std::shared_ptr<Model>> cache;
  return cache;
}

// Model materials registered once and shared by their renderers, by address
static std::unordered_map<const void*, MaterialHandle>& _Registered() {
  static std::unordered_map<const void*, MaterialHandle> registered;
  return registered;
}

// Models dropped by ReloadModel that something may still draw, with their
// registered materials: unregistered once the model is gone
struct _Dropped {
  std::weak_ptr<Model> model;
  std::vector<MaterialHandle> materials;
};
static std::vector<_Dropped>& _DroppedModels() {
  static std::vector<_Dropped> dropped;
  return dropped;
}

static uint64_t reloads = 0;

// Whether `other` is `key`'s own LOD model ("<key>#lod<detail>")
static bool _IsLodOf(const std::string& other, const std::string& key) {
  return other.size() > key.size() && other.starts_with(key) &&
         other.compare(key.size(), 4, "#lod") == 0;
}

static const Model* _LoadModel(const std::string& source,
                               const std::filesystem::path& root);

// The model's meshes simplified to `detail`, made once per detail
static const Model* _GeneratedLod(const std::string& source,
                                  const std::filesystem::path& root,
                                  float detail) {
  const std::string key = ModelEntityFactory::ModelKey(source, root);
  auto& cache = _Models();
  const std::string lod_key = key + "#lod" + std::to_string(detail);
  if (auto it = cache.find(lod_key); it != cache.end())
    return it->second.get();
  std::vector<Geometry::MeshData> meshes;
  for (const Geometry::MeshData& mesh : Content::MeshCache::Instance().Get(key))
    meshes.push_back(LodGeneration::Simplify(mesh, detail));
  return cache
      .emplace(lod_key,
               Model::FromMeshData(meshes,
                                   Content::MaterialCache::Instance().Get(key)))
      .first->second.get();
}

// Reads the model's draw settings and loads or makes its LOD models
static void _ApplyDraw(Model& model, const std::string& source,
                       const std::filesystem::path& root) {
  const DrawSettings settings = DrawSettings::Read(root / source);
  std::vector<const Model*> lods;
  for (const DrawSettings::Lod& lod : settings.lods)
    lods.push_back(lod.source.empty()
                       ? _GeneratedLod(source, root, lod.detail)
                       : _LoadModel(lod.source, root));
  model.SetDraw(settings, lods);
}

static const Model* _LoadModel(const std::string& source,
                               const std::filesystem::path& root) {
  auto& cache = _Models();
  const std::string key = ModelEntityFactory::ModelKey(source, root);
  if (auto it = cache.find(key); it != cache.end())
    return it->second.get();

  // ! Synchronous loading
  // Failures are cached too (as null), so a missing model loads once. Cached
  // before its LODs load, so a model naming itself doesn't recurse
  Model* model = cache.emplace(key, Model::Load(key)).first->second.get();
  if (model)
    _ApplyDraw(*model, source, root);
  return model;
}

// Each shape's mesh is created once and shared by its entities.
// "sphere:N": a sphere of N segments round its equator; "supershape:..."
// a supershape (Shapes::SuperShapeName)
static const Mesh* _LoadPrimitive(const std::string& shape) {
  static std::unordered_map<std::string, const Mesh*> cache;
  if (auto it = cache.find(shape); it != cache.end())
    return it->second;

  const Mesh* mesh = nullptr;
  if (shape == "cube")          mesh = Shapes::CreateCube();
  else if (shape == "sphere")   mesh = Shapes::CreateSphere();
  else if (shape == "capsule")  mesh = Shapes::CreateCapsule();
  else if (shape == "cylinder") mesh = Shapes::CreateCylinder();
  else if (shape == "pyramid")  mesh = Shapes::CreatePyramid();
  else if (shape.rfind("sphere:", 0) == 0) {
    const int segments = std::atoi(shape.c_str() + 7);
    if (segments >= 4 && segments <= 1024)
      mesh = Shapes::CreateSphere(static_cast<uint32_t>(segments));
  }
  else if (shape == "plane")    mesh = Shapes::CreatePlane();
  else {
    // TODO: free a shape's mesh once nothing draws it (an edited
    // supershape leaves its old ones here)
    Math::SuperFormula longitude, latitude;
    if (Shapes::ParseSuperShape(shape, longitude, latitude))
      mesh = new Mesh(Shapes::SuperShapeData(longitude, latitude));
  }

  if (mesh)
    cache[shape] = mesh;
  return mesh;
}

static bool _Bind(MeshRendererComponent& renderer,
                  const std::filesystem::path& root) {
  if (renderer.source_.rfind(primitive_prefix, 0) == 0) {
    renderer.mesh_ =
        _LoadPrimitive(renderer.source_.substr(std::strlen(primitive_prefix)));
    return renderer.mesh_ != nullptr;
  }

  const Model* model = _LoadModel(renderer.source_, root);
  if (!model)
    return false;
  renderer.mesh_ = model->QueryMesh(renderer.mesh_index_);
  if (!renderer.mesh_)
    return false;

  // Registered once per model material and shared by its renderers (a
  // reloaded model's are forgotten before it can be freed, so an address
  // reused by another model starts afresh)
  auto& registered = _Registered();
  const auto& materials = model->GetMaterials();
  const uint32_t material_index = renderer.mesh_->MaterialIndex();
  renderer.material_ = INVALID_MATERIAL;
  if (material_index < materials.size()) {
    const auto& material = materials[material_index];
    auto it = registered.find(&material);
    if (it == registered.end())
      it = registered
               .emplace(&material, MaterialRegistry::Instance().Register(material))
               .first;
    renderer.material_ = it->second;
  }
  return true;
}

Entity ModelEntityFactory::InstanceModel(ECS& ecs, const std::string& source,
                                         const std::filesystem::path& root) {
  const Model* model = _LoadModel(source, root);
  if (!model || model->NLoadedMeshes() == 0) {
    // Once per source: a model can be placed many times
    static std::unordered_set<std::string> reported;
    if (reported.insert(source).second)
      Logger::getInstance().Log(LogLevel::Error,
                                "[ModelEntityFactory] No meshes in " + source);
    return entt::null;
  }

  const Entity entity = std::get<0>(
      ecs.CreateEntity(std::filesystem::path(source).filename().string()));
  // An animated model plays its clips on its root
  const bool animated =
      Animation::AddAnimator(ecs, entity, model->Skeletal()) != nullptr;

  for (uint32_t i = 0; i < model->NLoadedMeshes(); ++i) {
    // Single mesh: keep it on the root so selecting the model selects (and
    // outlines) the mesh. Multiple meshes: one child entity each, since an
    // entity can only hold one MeshRenderer
    Entity mesh_entity = entity;
    if (model->NLoadedMeshes() > 1)
      mesh_entity = std::get<0>(
          ecs.CreateEntity("Mesh " + std::to_string(i), entity));

    auto& renderer = ecs.Add<MeshRendererComponent>(mesh_entity);
    renderer.source_ = source;
    renderer.mesh_index_ = i;
    _Bind(renderer, root);
    if (animated)
      renderer.animator_ = entity;
  }
  return entity;
}

std::vector<std::pair<const Mesh*, MaterialHandle>> ModelEntityFactory::Meshes(
    const std::string& source, const std::filesystem::path& root) {
  std::vector<std::pair<const Mesh*, MaterialHandle>> meshes;
  MeshRendererComponent renderer;
  renderer.source_ = source;
  const Model* model = source.rfind(primitive_prefix, 0) == 0
                           ? nullptr
                           : _LoadModel(source, root);
  const uint32_t count = model ? model->NLoadedMeshes() : 1;
  for (uint32_t i = 0; i < count; ++i) {
    renderer.mesh_index_ = i;
    if (_Bind(renderer, root))
      meshes.emplace_back(renderer.mesh_, renderer.material_);
  }
  return meshes;
}

bool ModelEntityFactory::Animated(const std::string& source,
                                  const std::filesystem::path& root) {
  if (source.rfind(primitive_prefix, 0) == 0)
    return false;
  const Model* model = _LoadModel(source, root);
  return model && model->Skeletal();
}

std::string ModelEntityFactory::ModelKey(const std::string& source,
                                         const std::filesystem::path& root) {
  return (root / source).lexically_normal().string();
}

void ModelEntityFactory::ReloadDrawSettings(const std::string& source,
                                           const std::filesystem::path& root) {
  auto it = _Models().find(ModelKey(source, root));
  if (it != _Models().end() && it->second)
    _ApplyDraw(*it->second, source, root);
}

void ModelEntityFactory::ReloadModel(ECS& ecs, const std::string& source,
                                     const std::filesystem::path& root) {
  const std::string key = ModelKey(source, root);
  // It and its variants ("<key>#<k>")
  const auto matches = [&](const std::string& other) {
    return other == key ||
           (other.size() > key.size() + 1 && other.starts_with(key) &&
            other[key.size()] == '#');
  };
  // Dropped from the cache: freed once the last Owner() of it goes (the
  // instances made from it), at once when there's none
  auto& registered = _Registered();
  for (auto it = _Models().begin(); it != _Models().end();) {
    if (!matches(it->first)) {
      ++it;
      continue;
    }
    if (it->second) {
      _Dropped& dropped = _DroppedModels().emplace_back();
      dropped.model = it->second;
      for (const auto& material : it->second->GetMaterials())
        if (auto found = registered.find(&material); found != registered.end()) {
          dropped.materials.push_back(found->second);
          registered.erase(found);
        }
    }
    Content::MeshCache::Instance().Evict(it->first);
    Content::MaterialCache::Instance().Evict(it->first);
    it = _Models().erase(it);
  }
  Content::MeshCache::Instance().Evict(key);
  Content::MaterialCache::Instance().Evict(key);
  for (auto [entity, renderer] : ecs.View<MeshRendererComponent>().each())
    if (!renderer.source_.empty() &&
        renderer.source_.rfind(primitive_prefix, 0) != 0 &&
        matches(ModelKey(renderer.source_, root)))
      renderer.mesh_ = nullptr;
  BindMeshRenderers(ecs, root);
  ++reloads;
  ReleaseDropped();
}

void ModelEntityFactory::ReleaseDropped() {
  auto& dropped = _DroppedModels();
  std::erase_if(dropped, [](const _Dropped& model) {
    if (!model.model.expired())
      return false;
    for (const MaterialHandle material : model.materials)
      MaterialRegistry::Instance().Unregister(material);
    return true;
  });
}

uint64_t ModelEntityFactory::Reloads() { return reloads; }

std::shared_ptr<const void> ModelEntityFactory::Owner(
    const std::string& source, const std::filesystem::path& root) {
  if (source.rfind(primitive_prefix, 0) == 0)
    return nullptr;
  const std::string key = ModelKey(source, root);
  auto owned = std::make_shared<std::vector<std::shared_ptr<Model>>>();
  for (const auto& [other, model] : _Models())
    if (model && (other == key || _IsLodOf(other, key)))
      owned->push_back(model);
  if (owned->empty())
    return nullptr;
  return owned;
}

void ModelEntityFactory::AttachPrimitive(ECS& ecs, Entity entity,
                                         const std::string& shape) {
  auto& renderer = ecs.Add<MeshRendererComponent>(entity);
  renderer.source_ = primitive_prefix + shape;
  renderer.mesh_ = _LoadPrimitive(shape);
}

// TODO: saved scenes keep no animator, so their skinned models load in the
// bind pose; save AnimatorComponent with the scene and relink here
void ModelEntityFactory::BindMeshRenderers(ECS& ecs,
                                           const std::filesystem::path& root) {
  for (auto [entity, renderer] : ecs.View<MeshRendererComponent>().each()) {
    if (renderer.mesh_ || renderer.source_.empty())
      continue;
    // The source is kept, so saving again doesn't lose the reference
    if (!_Bind(renderer, root))
      Logger::getInstance().Log(
          LogLevel::Warning,
          "[ModelEntityFactory] Missing mesh source: " + renderer.source_);
  }
}
