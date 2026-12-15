#include "water_subsystem.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "engine/ecs/components/compute_buffer_component.h"
#include "engine/ecs/components/compute_job_component.h"
#include "engine/ecs/components/draw_ranges_component.h"
#include "engine/ecs/components/height_grid_component.h"
#include "engine/ecs/components/render_texture_component.h"
#include "engine/ecs/components/shader_params_component.h"
#include "engine/ecs/components/water_surface_tag.h"
#include "engine/ecs/components/wave_field_component.h"
#include "engine/fade/fade_system.h"
#include "engine/paging/viewers.h"
#include "engine/time/time.h"

namespace Water {
namespace {

constexpr uint32_t kGroupSize = 8;  // cs_wave_gerstner's threads per axis

// A grid on the xz plane, `size` across, its vertices closer in the middle
// (offsets grow with the square of the distance from it), its quads in
// `tile_count` x `tile_count` tiles, each a run of the indices
Geometry::MeshData Grid(float size, int resolution, int tile_count,
                        std::vector<Subsystem::Tile>& tiles) {
  const int n = std::max(resolution, 2);
  Geometry::MeshData mesh;
  mesh.material_index = 0;
  mesh.vertices.reserve(size_t(n) * n);
  const auto offset = [&](int i) {
    const float u = 2.0f * float(i) / float(n - 1) - 1.0f;
    return 0.5f * size * u * std::abs(u);
  };
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i)
      mesh.vertices.emplace_back(
          glm::vec3(offset(i), 0.0f, offset(j)), glm::vec3(0.0f, 1.0f, 0.0f),
          glm::vec2(float(i), float(j)) / float(n - 1),
          glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
  mesh.indices.reserve(size_t(n - 1) * (n - 1) * 6);
  const int t = std::clamp(tile_count, 1, n - 1);
  const auto edge = [&](int k) { return k * (n - 1) / t; };
  tiles.clear();
  for (int tj = 0; tj < t; ++tj)
    for (int ti = 0; ti < t; ++ti) {
      Subsystem::Tile& tile = tiles.emplace_back();
      tile.low = {offset(edge(ti)), offset(edge(tj))};
      tile.high = {offset(edge(ti + 1)), offset(edge(tj + 1))};
      tile.first = static_cast<uint32_t>(mesh.indices.size());
      for (int j = edge(tj); j < edge(tj + 1); ++j)
        for (int i = edge(ti); i < edge(ti + 1); ++i) {
          const uint32_t a = j * n + i, b = a + n, c = a + 1, d = b + 1;
          // Facing up: cross(b - a, c - a) is +y
          mesh.indices.insert(mesh.indices.end(), {a, b, c, c, b, d});
        }
      tile.count = static_cast<uint32_t>(mesh.indices.size()) - tile.first;
    }
  return mesh;
}

// Cascade 0's texel width: its shortest waves span min_texels texels
float FirstTexel(const Worldgen::WaveCascadeSettings& s) {
  return s.base_scale * 4.0f / float(std::max(s.resolution, 1));
}

}  // namespace

void Subsystem::Make(ECS& ecs, Entity entity,
                     std::shared_ptr<const Worldgen::WaterWaveSettings> waves,
                     float radius, const SurfaceSettings& settings,
                     Entity ground) {
  Surface& surface = surfaces_[entity];
  Release(surface);
  surface.mesh = std::make_unique<Mesh>(Grid(settings.patch_size,
                                             settings.grid_resolution,
                                             settings.tiles, surface.tiles));
  surface.material =
      MaterialRegistry::Instance().Register(WaterMaterial::Build(settings.look));

  const Worldgen::WaveCascadeSettings& cascades = settings.cascades;
  const auto resolution =
      static_cast<uint16_t>(std::max(cascades.resolution, 1));
  const auto count = static_cast<uint16_t>(std::max(cascades.count, 1));

  ecs.Reg().emplace<WaterSurfaceTag>(entity);  // empty: Add returns nothing
  auto& field = ecs.Add<WaveFieldComponent>(entity);
  field.waves = std::move(waves);
  field.cascades = cascades;
  field.radius = radius;
  field.draw_altitude = settings.draw_altitude;
  field.ground = ground;
  field.cull_margin = settings.cull_margin;
  ecs.Add<DrawRangesComponent>(entity);

  auto& renderer = ecs.Add<MeshRendererComponent>(entity);
  renderer.mesh_ = surface.mesh.get();
  renderer.material_ = surface.material;

  // Must match cs_wave_gerstner.sc and water_waves.sh
  auto& textures = ecs.Add<RenderTextureComponent>(entity);
  textures.textures_.push_back({"s_waveDisplacement", resolution, resolution,
                                count, bgfx::TextureFormat::RGBA16F});
  auto& buffers = ecs.Add<ComputeBufferComponent>(entity);
  buffers.buffers_.push_back({"cascades"});
  buffers.buffers_.push_back({"waves"});
  auto& job = ecs.Add<ComputeJobComponent>(entity);
  const uint32_t groups = (resolution + kGroupSize - 1) / kGroupSize;
  job.dispatches_.push_back(
      {"cs_wave_gerstner.bin", {0, 1}, {0}, {groups, groups, count}});
  auto& params = ecs.Add<ShaderParamsComponent>(entity);
  params.uniforms_.push_back(
      {"u_waterWaves", {glm::vec4(0.0f), glm::vec4(0.0f)}});
}

void Subsystem::Update(ECS& ecs) {
  // Surfaces whose entity is gone
  for (auto it = surfaces_.begin(); it != surfaces_.end();) {
    if (!ecs.Reg().valid(it->first) ||
        !ecs.Has<WaveFieldComponent>(it->first)) {
      Release(it->second);
      it = surfaces_.erase(it);
    } else {
      ++it;
    }
  }

  const float dt = Time::Deltaf();
  const auto time_ms = static_cast<uint64_t>(Time::World() * 1000.0);
  for (auto [entity, transform, wave, buffers, params] :
       ecs.View<TransformComponent, WaveFieldComponent, ComputeBufferComponent,
                ShaderParamsComponent>()
           .each()) {
    // The point under the viewer, in the parent's space, and the surface's
    // axes there
    const glm::mat4 parent =
        ecs.Reg().valid(transform.parent_) &&
                ecs.Has<TransformComponent>(transform.parent_)
            ? ecs.Get<TransformComponent>(transform.parent_).model_
            : glm::mat4(1.0f);
    // TODO: a surface per viewer
    const glm::vec3 viewer =
        glm::inverse(parent) *
        glm::vec4(Viewers::Nearest(glm::vec3(parent[3])), 1.0f);
    const float altitude = wave.radius > 0.0f
                               ? glm::length(viewer) - wave.radius
                               : viewer.y;

    glm::vec3 up(0.0f, 1.0f, 0.0f), origin(viewer.x, 0.0f, viewer.z);
    if (wave.radius > 0.0f) {
      const float length = glm::length(viewer);
      if (length > 0.0f)
        up = viewer / length;
      origin = up * wave.radius;
    }
    const glm::vec3 ref = std::abs(up.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f)
                                                : glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 tangent_x = glm::normalize(ref - up * glm::dot(ref, up));
    const glm::vec3 tangent_z = glm::cross(tangent_x, up);

    // Hidden, too high, or no tile over water: nothing to draw or move, on
    // the CPU or the GPU
    bool shown =
        FadeSystem::Visibility(ecs, entity) > 0.0f &&
        (wave.draw_altitude <= 0.0f || altitude <= wave.draw_altitude);
    if (shown)
      if (auto* ranges = ecs.Reg().try_get<DrawRangesComponent>(entity)) {
        const auto found = surfaces_.find(entity);
        const Math::CubeHeightGrid* grid = nullptr;
        if (wave.radius > 0.0f && ecs.Reg().valid(wave.ground))
          if (auto* heights =
                  ecs.Reg().try_get<HeightGridComponent>(wave.ground))
            grid = heights->grid.get();
        if (found != surfaces_.end())
          CullTiles(found->second.tiles, grid, wave.radius, wave.cull_margin,
                    glm::mat3(tangent_x, up, tangent_z), ranges->ranges);
        shown = !ranges->ranges.empty();
      }
    if (auto* job = ecs.Reg().try_get<ComputeJobComponent>(entity))
      job->enabled_ = shown;
    if (auto* renderer = ecs.Reg().try_get<MeshRendererComponent>(entity))
      renderer->enabled_ = shown;
    if (!wave.waves || buffers.buffers_.size() < 2 ||
        params.uniforms_.empty() || !shown)
      continue;
    Worldgen::UpdateWaves(*wave.waves, dt, wave.field);
    std::vector<Worldgen::Wave> sorted = wave.field.waves;
    Worldgen::SortWaves(sorted);

    Worldgen::WaveFrame frame;
    for (int i = 0; i < 3; ++i) {
      frame.tangent_x[i] = tangent_x[i];
      frame.tangent_z[i] = tangent_z[i];
      frame.up[i] = up[i];
    }
    frame.radius = wave.radius;
    frame.time_ms = time_ms;
    const Worldgen::WaveCascades cascades =
        Worldgen::BuildWaveCascades(sorted, wave.cascades, frame);

    // Per cascade and one past: first group, texel width, slope variance
    const float texel = FirstTexel(wave.cascades);
    auto& layers = buffers.buffers_[0].data;
    layers.resize(cascades.starts.size());
    for (size_t c = 0; c < layers.size(); ++c)
      layers[c] = glm::vec4(float(cascades.starts[c]),
                            texel * std::ldexp(1.0f, int(c)),
                            cascades.slope_variance[c], 0.0f);
    buffers.buffers_[0].dirty = true;
    // Seven vec4s per group of four waves, as GerstnerGroup lays them out
    static_assert(sizeof(Worldgen::GerstnerGroup) == 7 * sizeof(glm::vec4));
    auto& groups = buffers.buffers_[1].data;
    groups.assign(std::max<size_t>(cascades.groups.size() * 7, 1),
                  glm::vec4(0.0f));
    if (!cascades.groups.empty())
      std::memcpy(groups.data(), cascades.groups.data(),
                  cascades.groups.size() * sizeof(Worldgen::GerstnerGroup));
    buffers.buffers_[1].dirty = true;

    params.uniforms_[0].values = {
        glm::vec4(texel, float(std::max(wave.cascades.count, 1)), wave.radius,
                  float(std::max(wave.cascades.resolution, 1))),
        glm::vec4(wave.depth, 0.0f, 0.0f, 0.0f)};

    const glm::quat rotation =
        glm::quat_cast(glm::mat3(tangent_x, up, tangent_z));
    transform.position_ = origin;
    transform.rotation_ = rotation;
    transform.euler_angles_ = glm::degrees(glm::eulerAngles(rotation));
    transform.modified_ = true;
  }
}

void Subsystem::CullTiles(const std::vector<Tile>& tiles,
                          const Math::CubeHeightGrid* grid, float radius,
                          float margin, const glm::mat3& frame,
                          std::vector<DrawRangesComponent::Range>& ranges) {
  ranges.clear();
  for (const Tile& tile : tiles) {
    bool drawn = !grid;
    if (grid) {
      // Nine points over the tile: every point of it is within a third of
      // its width of one, plus the margin the waves move it by. On the
      // sphere a point lies its distance from the middle along the surface
      // (as vs_water_surface.sc bends the grid)
      const glm::vec2 size = tile.high - tile.low;
      const float reach =
          (0.354f * std::max(size.x, size.y) + margin) / radius;
      for (int k = 0; k < 9 && !drawn; ++k) {
        const glm::vec2 p =
            tile.low + size * glm::vec2(float(k % 3), float(k / 3)) * 0.5f;
        const float length = glm::length(p);
        const float angle = std::min(length / radius, 1.5707964f);
        const glm::vec2 along = length > 0.0f ? p / length : glm::vec2(0.0f);
        const glm::vec3 local(along.x * std::sin(angle), std::cos(angle),
                              along.y * std::sin(angle));
        drawn = grid->Lowest(frame * local, reach) < radius + margin;
      }
    }
    if (!drawn)
      continue;
    // Runs of tiles next to each other in the indices draw as one
    if (!ranges.empty() &&
        ranges.back().first + ranges.back().count == tile.first)
      ranges.back().count += tile.count;
    else
      ranges.push_back({tile.first, tile.count});
  }
}

void Subsystem::Shutdown() {
  for (auto& [entity, surface] : surfaces_)
    Release(surface);
  surfaces_.clear();
}

void Subsystem::Release(Surface& surface) {
  if (surface.material != INVALID_MATERIAL)
    MaterialRegistry::Instance().Unregister(surface.material);
  surface = Surface();
}

}  // namespace Water
