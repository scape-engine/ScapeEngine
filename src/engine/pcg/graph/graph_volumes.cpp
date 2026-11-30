#include "graph_volumes.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <unordered_set>

#include "engine/context/engine_context.h"
#include "engine/ecs/components/mesh_renderer_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/ecs/components/volume_component.h"
#include "engine/geometry/meshing/heightmap_mesher.h"
#include "engine/paging/jobs.h"
#include "engine/paging/viewers.h"
#include "engine/pcg/generator_resource.h"
#include "engine/pcg/pcg_engine.h"
#include "engine/core/logger.h"
#include "engine/renderer/material/material_library.h"
#include "engine/renderer/material/material_registry.h"

namespace PCG {
namespace {

// The volume's graph generator; null: it has another
const GeneratorGraph* _Graph(const VolumeComponent& volume) {
  auto resource =
      EngineContext::resourceManager().GetResourceAs<GeneratorResource>(
          volume.generator_id);
  if (!resource || !resource->Get() ||
      resource->GetGeneratorType() != GeneratorType::Graph)
    return nullptr;
  return static_cast<const GeneratorGraph*>(resource->Get());
}

bool _Overlap(const GraphVolumes::Area& a, const GraphVolumes::Area& b) {
  return a.first.x < b.second.x && b.first.x < a.second.x &&
         a.first.y < b.second.y && b.first.y < a.second.y;
}

// From the point to the nearest point of the area; 0 inside it
float _Distance(glm::vec2 point, const GraphVolumes::Area& area) {
  const glm::vec2 out =
      glm::max(glm::max(area.first - point, point - area.second), 0.0f);
  return glm::length(out);
}

// From the nearest of the points to the area
float _Distance(std::span<const glm::vec2> points,
                const GraphVolumes::Area& area) {
  float nearest = INFINITY;
  for (const glm::vec2 point : points)
    nearest = std::min(nearest, _Distance(point, area));
  return nearest;
}

int _Levels(const GeneratorGraph::Terrain& terrain) {
  return std::clamp(terrain.levels, 1, 16);
}

float _Size(const GeneratorGraph::Terrain& terrain, int level) {
  return std::max(terrain.block_size, 1.0f) * float(1 << level);
}

uint16_t _Samples(const GeneratorGraph::Terrain& terrain) {
  return static_cast<uint16_t>(std::clamp(terrain.block_samples, 2, 257));
}

}  // namespace

uint64_t GraphVolumes::BlockKey::Pack() const {
  return (uint64_t(uint8_t(level)) << 56) |
         (uint64_t(uint32_t(x) & 0x0FFFFFFF) << 28) |
         uint64_t(uint32_t(z) & 0x0FFFFFFF);
}

std::vector<GraphVolumes::BlockKey> GraphVolumes::Select(
    const GeneratorGraph::Terrain& terrain,
    std::span<const glm::vec2> viewers, const std::optional<Area>& bounds) {
  std::vector<BlockKey> leaves;
  const float distance = std::max(terrain.view_distance, 0.0f);
  const int top = _Levels(terrain) - 1;
  const std::function<void(BlockKey)> visit = [&](BlockKey key) {
    const float size = _Size(terrain, key.level);
    const Area area{glm::vec2(key.x, key.z) * size,
                    glm::vec2(key.x + 1, key.z + 1) * size};
    if (bounds && !_Overlap(area, *bounds))
      return;
    const float away = _Distance(viewers, area);
    if (away > distance)
      return;
    if (key.level == 0 || away >= size * kSplit) {
      leaves.push_back(key);
      return;
    }
    for (int dz = 0; dz < 2; ++dz)
      for (int dx = 0; dx < 2; ++dx)
        visit({key.level - 1, key.x * 2 + dx, key.z * 2 + dz});
  };
  // The roots each viewer's view distance reaches, within the bounds, each
  // visited once: one quadtree split by the nearest viewer, so the viewers'
  // blocks never overlap
  const float root = _Size(terrain, top);
  std::unordered_set<uint64_t> visited;
  for (const glm::vec2 viewer : viewers) {
    Area region{viewer - distance, viewer + distance};
    if (bounds) {
      region.first = glm::max(region.first, bounds->first);
      region.second = glm::min(region.second, bounds->second);
      if (region.first.x >= region.second.x ||
          region.first.y >= region.second.y)
        continue;
    }
    const glm::ivec2 first(glm::floor(region.first / root));
    const glm::ivec2 last(glm::floor(region.second / root));
    for (int z = first.y; z <= last.y; ++z)
      for (int x = first.x; x <= last.x; ++x)
        if (const BlockKey key{top, x, z}; visited.insert(key.Pack()).second)
          visit(key);
  }
  return leaves;
}

GraphVolumes::Area GraphVolumes::BlockArea(
    const GeneratorGraph::Terrain& terrain, BlockKey key,
    const std::optional<Area>& bounds) {
  const float size = _Size(terrain, key.level);
  Area area{glm::vec2(key.x, key.z) * size,
            glm::vec2(key.x + 1, key.z + 1) * size};
  if (bounds) {
    area.first = glm::max(area.first, bounds->first);
    area.second = glm::min(area.second, bounds->second);
  }
  return area;
}

static_assert(SplatMaterial::kLayers == Sample::kLayers,
              "a sample weighs the splat material's layers");

GraphVolumes::BlockData GraphVolumes::Block(const GeneratorGraph& graph,
                                            Area area, uint16_t samples,
                                            float skirt, float edge_step) {
  if (!graph.IsCompiled())
    return {};
  BlockData block;
  const uint32_t n = std::max<uint16_t>(samples, 2);
  const glm::vec2 size = area.second - area.first;
  const glm::vec2 spacing = size / float(n - 1);
  // A ring of samples past the edges too, so edge normals see the
  // neighbours' heights and match the next block's
  const uint32_t w = n + 2;
  std::vector<Sample> samples_wide;
  graph.GenerateGrid(area.first - spacing, size + 2.0f * spacing,
                     glm::ivec2(w), samples_wide);
  const auto at = [&](uint32_t x, uint32_t y) -> const Sample& {
    return samples_wide[size_t(y + 1) * w + (x + 1)];
  };
  Geometry::MesherParams params;
  params.size = static_cast<uint16_t>(n);
  params.origin = area.first;
  params.spacing = spacing;
  params.with_normals = false;
  Geometry::MeshData& mesh = block.mesh;
  mesh = Geometry::HeightmapMesher(
             [&](float x, float y) {
               return Geometry::HeightSample{
                   at(uint32_t(x), uint32_t(y)).height, 0.0f,
                   glm::vec3(1.0f)};
             },
             params)
             .Generate();

  // The grid's vertices are the samples, row by row: normals from the
  // slopes across each (central differences)
  for (uint32_t y = 0; y < n; ++y)
    for (uint32_t x = 0; x < n; ++x) {
      const Sample* row = &samples_wide[size_t(y + 1) * w + (x + 1)];
      const float dx = (row[1].height - row[-1].height) / (2.0f * spacing.x);
      const float dz = (row[w].height - row[-int(w)].height) /
                       (2.0f * spacing.y);
      mesh.vertices[y * n + x].normal = glm::normalize(glm::vec3(-dx, 1, -dz));
    }
  // Edge vertices: slopes `edge_step` wide, as every level's block sharing
  // the vertex takes them
  if (edge_step > 0.0f) {
    std::vector<uint32_t> edges;
    for (uint32_t y = 0; y < n; ++y)
      for (uint32_t x = 0; x < n; ++x)
        if (x == 0 || y == 0 || x == n - 1 || y == n - 1)
          edges.push_back(y * n + x);
    std::vector<glm::vec2> around;
    around.reserve(edges.size() * 4);
    for (const uint32_t i : edges) {
      const glm::vec2 at(mesh.vertices[i].position.x,
                         mesh.vertices[i].position.z);
      around.push_back(at + glm::vec2(edge_step, 0.0f));
      around.push_back(at - glm::vec2(edge_step, 0.0f));
      around.push_back(at + glm::vec2(0.0f, edge_step));
      around.push_back(at - glm::vec2(0.0f, edge_step));
    }
    std::vector<Sample> heights;
    graph.GenerateSeries(around, heights);
    for (size_t k = 0; k < edges.size(); ++k) {
      const Sample* h = &heights[k * 4];
      const float dx = (h[0].height - h[1].height) / (2.0f * edge_step);
      const float dz = (h[2].height - h[3].height) / (2.0f * edge_step);
      mesh.vertices[edges[k]].normal =
          glm::normalize(glm::vec3(-dx, 1, -dz));
    }
  }
  if (graph.WeightLayers() != 0)
    for (uint32_t y = 0; y < n; ++y)
      for (uint32_t x = 0; x < n; ++x)
        block.weights.push_back(at(x, y).weights);

  // A skirt down each edge, both sides facing out: the vertices along it
  // copied `skirt` lower (with their weights), a quad between each two
  const auto edge = [&](uint32_t start, uint32_t stride) {
    const uint32_t lowered = static_cast<uint32_t>(mesh.vertices.size());
    for (uint32_t k = 0; k < n; ++k) {
      Geometry::VertexData vertex = mesh.vertices[start + k * stride];
      vertex.position.y -= skirt;
      mesh.vertices.push_back(vertex);
      if (!block.weights.empty())
        block.weights.push_back(block.weights[start + k * stride]);
    }
    for (uint32_t k = 0; k + 1 < n; ++k) {
      const uint32_t a = start + k * stride, b = a + stride;
      const uint32_t c = lowered + k, d = c + 1;
      for (const uint32_t i : {a, b, c, b, d, c, a, c, b, b, c, d})
        mesh.indices.push_back(i);
    }
  };
  edge(0, 1);              // y = 0
  edge((n - 1) * n, 1);    // y = n - 1
  edge(0, n);              // x = 0
  edge(n - 1, n);          // x = n - 1
  return block;
}

void GraphVolumes::UpdateSplat(
    Terrain& terrain, const std::vector<GeneratorGraph::Layer>& layers) {
  MaterialLibrary& library = MaterialLibrary::Instance();
  if (terrain.splat != INVALID_MATERIAL && layers == terrain.splat_layers &&
      library.Version() == terrain.splat_version)
    return;
  terrain.splat_layers = layers;
  terrain.splat_version = library.Version();

  const std::filesystem::path& root =
      EngineContext::PCG().GetProcWorld().Root();
  std::vector<SplatMaterial::Layer> splat;
  for (const GeneratorGraph::Layer& layer : layers) {
    SplatMaterial::Layer& made = splat.emplace_back();
    made.tiling = layer.tiling;
    if (!layer.material.empty())
      MaterialLibrary::Read(root, layer.material, made.material);
  }
  std::string error;
  SplatMaterial::Textures textures =
      SplatMaterial::CreateTextures(splat, error);
  if (!error.empty())
    Logger::getInstance().Log(LogLevel::Warning, "[GraphVolumes] " + error);
  Material material = SplatMaterial::Build(textures);
  if (terrain.splat == INVALID_MATERIAL)
    terrain.splat = MaterialRegistry::Instance().Register(std::move(material));
  else
    MaterialRegistry::Instance().Replace(terrain.splat, std::move(material));
  // bgfx frees the old ones once the frames drawing them are done
  terrain.splat_textures.Destroy();
  terrain.splat_textures = textures;
}

void GraphVolumes::Update(ECS& ecs) {
  // Volumes gone, or no longer running a graph
  for (auto it = terrains_.begin(); it != terrains_.end();) {
    if (!ecs.Reg().valid(it->first) || !ecs.Has<VolumeComponent>(it->first) ||
        !_Graph(ecs.Get<VolumeComponent>(it->first))) {
      Release(ecs, it->second);
      it = terrains_.erase(it);
    } else {
      ++it;
    }
  }

  for (auto [entity, volume] : ecs.View<VolumeComponent>().each()) {
    const GeneratorGraph* graph = _Graph(volume);
    if (!graph)
      continue;
    Terrain& terrain = terrains_[entity];
    // Dirty: every block made again, from a copy (a clone compiles it)
    if (volume.dirty || !terrain.graph) {
      volume.dirty = false;
      terrain.graph.reset(static_cast<GeneratorGraph*>(graph->Clone().release()));
      ++terrain.generation;
    }
    // The blocks' sizes as they are made; how far and whether bounded as
    // set now, which needs nothing made again
    GeneratorGraph::Terrain settings = terrain.graph->terrain;
    settings.view_distance = graph->terrain.view_distance;
    settings.endless = graph->terrain.endless;
    std::optional<Area> bounds;
    if (!settings.endless)
      bounds = Area{{volume.bounds_min.x, volume.bounds_min.z},
                    {volume.bounds_max.x, volume.bounds_max.z}};
    // As set now: a material asset or a layer needs nothing made again
    const MaterialHandle material = MaterialLibrary::Instance().Get(
        EngineContext::PCG().GetProcWorld().Root(), graph->terrain.material);
    if (terrain.graph->WeightLayers() != 0)
      UpdateSplat(terrain, graph->terrain.layers);
    // Every viewer, volume space; the origin when there is none
    const glm::mat4 to_local =
        glm::inverse(ecs.Get<TransformComponent>(entity).model_);
    std::vector<glm::vec2> viewers;
    for (const glm::vec3& position : Viewers::Positions()) {
      const glm::vec4 local = to_local * glm::vec4(position, 1.0f);
      viewers.emplace_back(local.x, local.z);
    }
    if (viewers.empty()) {
      const glm::vec4 local = to_local * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
      viewers.emplace_back(local.x, local.z);
    }

    std::unordered_set<uint64_t> wanted;
    for (const BlockKey& key : Select(settings, viewers, bounds)) {
      wanted.insert(key.Pack());
      BlockState& block = terrain.blocks[key.Pack()];
      block.key = key;
      block.area = BlockArea(settings, key, bounds);
    }

    // Made: shown (or hidden below), in place of what the block showed
    for (auto& [packed, block] : terrain.blocks) {
      if (!block.making.valid() ||
          block.making.wait_for(std::chrono::seconds(0)) !=
              std::future_status::ready)
        continue;
      BlockData data;
      try {
        data = block.making.get();
      } catch (const std::future_error&) {
        continue;  // dropped at shutdown
      }
      block.generation = block.making_generation;
      if (data.mesh.vertices.empty()) {
        if (ecs.Reg().valid(block.entity))
          ecs.DestroyEntity(block.entity);
        block.entity = entt::null;
        block.mesh.reset();
        continue;
      }
      std::unique_ptr<Mesh> old = std::move(block.mesh);
      block.splat = !data.weights.empty();
      block.mesh = block.splat
                       ? SplatMaterial::MakeMesh(data.mesh, data.weights)
                       : std::make_unique<Mesh>(data.mesh);
      if (!ecs.Reg().valid(block.entity)) {
        const BlockKey& key = block.key;
        block.entity = std::get<0>(ecs.CreateEntity(
            "Block " + std::to_string(key.level) + "/" +
                std::to_string(key.x) + "/" + std::to_string(key.z),
            entity));
        ecs.Add<MeshRendererComponent>(block.entity);
        ecs.Add<ProceduralInstanceComponent>(block.entity, entity);
      }
      ecs.Get<MeshRendererComponent>(block.entity).mesh_ = block.mesh.get();
    }

    // The wanted blocks not made for this generation, nearest first, a few
    // at a time
    size_t in_flight = 0;
    std::vector<BlockState*> due;
    for (auto& [packed, block] : terrain.blocks) {
      if (block.making.valid())
        ++in_flight;
      else if (wanted.count(packed) && block.generation != terrain.generation)
        due.push_back(&block);
    }
    std::sort(due.begin(), due.end(), [&](BlockState* a, BlockState* b) {
      return _Distance(viewers, a->area) < _Distance(viewers, b->area);
    });
    for (BlockState* block : due) {
      if (in_flight >= kInFlight)
        break;
      ++in_flight;
      block->making_generation = terrain.generation;
      const float skirt = _Size(settings, block->key.level) * 0.25f;
      const float edge_step = _Size(settings, 0) / (_Samples(settings) - 1);
      block->making = Jobs::Submit([graph = terrain.graph, area = block->area,
                                    samples = _Samples(settings), skirt,
                                    edge_step] {
        if (Jobs::Stopping())
          return BlockData();
        return Block(*graph, area, samples, skirt, edge_step);
      });
    }

    // A block no longer wanted goes once every wanted one in its place is
    // made (its place never empty); until then those stay hidden (never
    // two over each other)
    const auto settled = [&](const BlockState& block) {
      return block.mesh || block.generation == terrain.generation;
    };
    std::vector<const BlockState*> kept;
    for (auto it = terrain.blocks.begin(); it != terrain.blocks.end();) {
      BlockState& block = it->second;
      if (wanted.count(it->first)) {
        ++it;
        continue;
      }
      bool covered = true;
      if (block.mesh)
        for (const uint64_t packed : wanted) {
          const BlockState& other = terrain.blocks[packed];
          if (_Overlap(block.area, other.area) && !settled(other)) {
            covered = false;
            break;
          }
        }
      if (covered) {
        Release(ecs, block);
        it = terrain.blocks.erase(it);
      } else {
        kept.push_back(&block);
        ++it;
      }
    }
    for (const uint64_t packed : wanted) {
      BlockState& block = terrain.blocks[packed];
      if (!ecs.Reg().valid(block.entity))
        continue;
      const bool covered =
          std::any_of(kept.begin(), kept.end(), [&](const BlockState* old) {
            return _Overlap(old->area, block.area);
          });
      auto& renderer = ecs.Get<MeshRendererComponent>(block.entity);
      renderer.enabled_ = !covered;
      renderer.material_ = block.splat ? terrain.splat : material;
    }
  }
}

void GraphVolumes::Shutdown() {
  for (auto& [entity, terrain] : terrains_)
    terrain.splat_textures.Destroy();
  terrains_.clear();
}

void GraphVolumes::Release(ECS& ecs, BlockState& block) {
  if (ecs.Reg().valid(block.entity))
    ecs.DestroyEntity(block.entity);
  block.entity = entt::null;
  block.mesh.reset();
}

void GraphVolumes::Release(ECS& ecs, Terrain& terrain) {
  for (auto& [packed, block] : terrain.blocks)
    Release(ecs, block);
  if (terrain.splat != INVALID_MATERIAL)
    MaterialRegistry::Instance().Unregister(terrain.splat);
  terrain.splat_textures.Destroy();
  terrain = Terrain();
}

}  // namespace PCG
