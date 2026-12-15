#include "procworld.h"

#include <algorithm>
#include <optional>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <limits>
#include <sstream>

#include <glm/gtc/type_ptr.hpp>

#include "engine/diagnostics/frame_stats.h"
#include "engine/context/engine_context.h"
#include "engine/pcg/pcg_engine.h"
#include "engine/core/logger.h"
#include "engine/content/cache/image_cache.h"
#include "engine/ecs/components/activation_component.h"
#include "engine/ecs/components/fade_component.h"
#include "engine/ecs/components/height_grid_component.h"
#include "engine/ecs/components/hidden_tag.h"
#include "engine/ecs/components/weather_map_component.h"
#include "engine/ecs/components/hlod_component.h"
#include "engine/ecs/components/mesh_renderer_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/ecs/components/height_fog_component.h"
#include "engine/ecs/components/sky_atmosphere_component.h"
#include "engine/ecs/components/volume_component.h"
#include "engine/ecs/components/volumetric_cloud_component.h"
#include "engine/ecs/components/wave_field_component.h"
#include "engine/paging/cell_jobs.h"
#include "engine/paging/frame_budget.h"
#include "engine/paging/jobs.h"
#include "engine/paging/viewers.h"
#include "engine/renderer/clouds/volumetric_cloud_pass.h"
#include "engine/renderer/material/material_registry.h"
#include "engine/renderer/skybox/atmosphere.h"
#include "engine/renderer/texture/texture_registry.h"
#include "engine/scene/model_entity_factory.h"
#include "engine/scene/sky_json.h"
#include "engine/scene/weather_json.h"
#include "engine/pcg/generator_resource.h"
#include "engine/time/event_schedule.h"
#include "engine/time/time.h"

#include "api/planet_grid.h"
#include "content_json.h"
#include "instancing/region_instancer.h"
#include "planet_generator.h"
#include "region_generator.h"
#include "height_cube.h"

namespace ProcWorld {

// The region (of cell centre x, y, z at `level`) with the stamps of
// `scatter` that reach it, when there is one
static void _Stamp(const std::optional<StampScatter>& scatter,
                   const Worldgen::RegionContent& content,
                   Worldgen::Region& region, int x, int y, int z, int level) {
  if (!scatter)
    return;
  const int centre[3] = {x, y, z};
  StampRegion(RegionStamps(*scatter, content, region), content, region,
              centre, level);
}

using Clock = std::chrono::steady_clock;

// A planet region's skirt: deep enough to cover the height differences
// between levels
static float _SkirtDepth(int level) {
  return static_cast<float>(32 << level) * 0.25f;
}

static float _Milliseconds(Clock::time_point start) {
  return std::chrono::duration<float, std::milli>(Clock::now() - start)
      .count();
}

static bool _Parse(const std::string& text, Worldgen::RegionContent& content,
                   std::string* error) {
  return Worldgen::Json::LoadRegionContent(text, content, error);
}

static bool _Parse(const std::string& text, Worldgen::PlanetContent& content,
                   std::string* error) {
  return Worldgen::Json::LoadPlanetContent(text, content, error);
}

static bool _Parse(const std::string& text, Worldgen::RegionObject& object,
                   std::string* error) {
  return Worldgen::Json::LoadRegionObject(text, object, error);
}

// Reads region, planet or object content from a JSON file; false with `error` set on
// failure
template <class Content>
static bool _LoadContent(const std::filesystem::path& root,
                         const std::string& relative, Content& content,
                         std::string& error) {
  const std::filesystem::path path = root / relative;
  std::ifstream file(path);
  if (relative.empty() || !file) {
    error = "Can't open " + path.string();
    Logger::getInstance().Log(LogLevel::Error, "[ProcWorld] " + error);
    return false;
  }
  std::stringstream text;
  text << file.rdbuf();
  if (!_Parse(text.str(), content, &error)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "[ProcWorld] " + path.string() + ": " + error);
    return false;
  }
  return true;
}

// The planet's sky entity's components: its stage's settings, the
// content's cloud cover (< 0: none, the stage's), then the hand overrides
// (null: none) on the "atmosphere" and "clouds" fields, on the planet of
// `radius` at the entity
// TODO: the planet's sky colour tables (SkyColourIndices) for the scattering
// colours; the three cloud layers (coverage2, coverage3, offsets) as layers;
// rate_of_change as cover changing over time
float CloudScale(const VolumetricCloudComponent& clouds, float radius,
                 float reference, float min_gap) {
  if (reference <= 0.0f || radius <= 0.0f)
    return 1.0f;
  float scale = radius / reference;
  if (clouds.layer_bottom_altitude_ > 0.0f)
    scale = std::max(scale, min_gap / clouds.layer_bottom_altitude_);
  return scale;
}

VolumetricCloudComponent ScaledClouds(const VolumetricCloudComponent& clouds,
                                      float radius, float reference,
                                      float min_gap) {
  const float scale = CloudScale(clouds, radius, reference, min_gap);
  VolumetricCloudComponent scaled = clouds;
  scaled.layer_bottom_altitude_ *= scale;
  scaled.layer_height_ *= scale;
  scaled.fade_altitude_ *= scale;
  scaled.fade_length_ *= scale;
  scaled.shape_scale_ *= scale;
  scaled.detail_scale_ *= scale;
  scaled.wind_ *= scale;
  scaled.tracing_max_distance_ *= scale;
  scaled.density_ /= scale;
  return scaled;
}

HeightFogComponent ScaledFog(const HeightFogComponent& fog, float scale) {
  HeightFogComponent scaled = fog;
  scaled.height_band_ *= scale;
  scaled.height_cap_start_ *= scale;
  scaled.height_cap_length_ *= scale;
  scaled.density_ /= scale;
  scaled.far_density_ /= scale;
  scaled.height_density_ /= scale;
  scaled.height_fade_out_ /= scale;
  // Layers' densities per planet radius scale with the radius already
  for (FogLayer& layer : scaled.layers_) {
    if (!layer.per_radius_) {
      layer.density_ /= scale;
      layer.far_density_ /= scale;
    }
    for (float* length :
         {&layer.min_height_, &layer.fade_start_, &layer.fade_length_,
          &layer.far_start_, &layer.far_length_, &layer.colour_start_,
          &layer.colour_length_, &layer.near_distance_,
          &layer.nearest_distance_})
      *length *= scale;
  }
  return scaled;
}

glm::vec2 ShellBand(float altitude, float length, float scale) {
  if (length <= 0.0f)
    return {std::numeric_limits<float>::max(), 1.0f};
  return {altitude * scale, length * scale};
}

int ContentKindIndex(uint32_t option, size_t count) {
  return option >= 1 && option <= count ? static_cast<int>(option) - 1 : -1;
}

// The planet's Weather and its event schedule from its stage (the
// content's schedule and kinds, or the stage's own) and the planet's edits;
// one kind per option, its id the option's. The event under way is the
// schedule's (Weather::Update)
static void _SetWeather(ECS& ecs, Entity entity, const WeatherStage& stage,
                        const Worldgen::WeatherEventSchedule& content,
                        const Worldgen::WeatherEventRules::KindList& kinds,
                        uint64_t seed, const nlohmann::json* overrides) {
  EventScheduleComponent schedule = stage.schedule;
  if (stage.content_schedule) {
    schedule.enabled_ = !content.never;
    schedule.min_length_ = content.min_length;
    schedule.max_length_ = content.max_length;
    schedule.interval_ = content.interval;
    schedule.jitter_ = content.jitter;
    schedule.warning_ = content.warning;
    schedule.transition_ = content.transition;
    // The content's kinds take ids 1 to n, in its order (ContentKindIndex)
    schedule.options_.clear();
    for (const Worldgen::WeatherEventKind& kind : kinds.kinds)
      schedule.options_.push_back(
          {.id_ = static_cast<uint32_t>(schedule.options_.size() + 1),
           .weight_ = kind.weight,
           .intensity_min_ = kind.intensity_min,
           .intensity_max_ = kind.intensity_max});
    schedule.usable_ = kinds.usable;
  }
  schedule.seed_ = seed;
  std::vector<WeatherKind> names;
  if (overrides) {
    nlohmann::json settings = {{"schedule", schedule},
                               {"weather", {{"kinds_", names}}}};
    settings.merge_patch(*overrides);
    schedule = settings["schedule"].get<EventScheduleComponent>();
    names = settings["weather"]["kinds_"].get<std::vector<WeatherKind>>();
  }
  schedule.enabled_ = schedule.enabled_ && stage.enabled;

  // One kind per option, its id the option's, named by the planet's edits,
  // else the stage (by id), else Kind n
  WeatherComponent& weather = ecs.Get<WeatherComponent>(entity);
  weather.enabled_ = stage.enabled;
  weather.kinds_.clear();
  for (size_t i = 0; i < schedule.options_.size(); ++i) {
    const uint32_t id = schedule.options_[i].id_;
    WeatherKind kind{.id_ = id, .name_ = "Kind " + std::to_string(i + 1),
                     .option_ = id};
    const std::vector<WeatherKind>* named_by[] = {&stage.kinds, &names};
    for (const std::vector<WeatherKind>* named : named_by)
      for (const WeatherKind& name : *named)
        if (name.id_ == id && id != 0)
          kind.name_ = name.name_;
    weather.kinds_.push_back(std::move(kind));
  }

  auto& own = ecs.Get<EventScheduleComponent>(entity);
  if (!(own == schedule))
    own = std::move(schedule);
}

static void _SetSky(ECS& ecs, Entity sky, Entity weather,
                    const SkyStage& stage, float radius, float sea_level, float cover,
                    const Worldgen::CloudLayerHeights* layer,
                    const Worldgen::FogLayerHeights* space_fog,
                    const nlohmann::json* overrides) {
  auto& atmosphere = ecs.Get<SkyAtmosphereComponent>(sky);
  auto& clouds = ecs.Get<VolumetricCloudComponent>(sky);
  auto& fog = ecs.Get<HeightFogComponent>(sky);
  SkyWeatherComponent sky_weather = stage.sky_weather_settings;
  atmosphere = stage.atmosphere;
  clouds = stage.clouds;
  if (stage.layer_follows_transition) {
    clouds.fade_altitude_ = stage.transition_altitude;
    clouds.fade_length_ = stage.transition_length;
  }
  fog = stage.fog_settings;
  if (stage.content_cover && cover >= 0.0f)
    clouds.coverage_ = cover;
  if (stage.content_cloud_layer && layer) {
    clouds.layer_bottom_altitude_ = layer->bottom;
    clouds.layer_height_ = layer->top - layer->bottom;
  }
  // The space fog: the layers following the replacing one
  if (stage.content_space_fog_heights && space_fog)
    for (FogLayer& fog_layer : fog.layers_)
      if (fog_layer.follow_replace_) {
        fog_layer.min_height_ = space_fog->min_height;
        fog_layer.colour_start_ = space_fog->colour_start;
        fog_layer.colour_length_ = space_fog->colour_length;
      }
  if (overrides) {
    nlohmann::json settings = {{"atmosphere", atmosphere},
                               {"clouds", clouds},
                               {"fog", fog},
                               {"sky_weather", sky_weather}};
    settings.merge_patch(*overrides);
    atmosphere = settings["atmosphere"].get<SkyAtmosphereComponent>();
    clouds = settings["clouds"].get<VolumetricCloudComponent>();
    fog = settings["fog"].get<HeightFogComponent>();
    sky_weather = settings["sky_weather"].get<SkyWeatherComponent>();
  }
  if (stage.sky_weather) {
    sky_weather.weather_ = LinkTo(ecs, weather);
    ecs.Reg().emplace_or_replace<SkyWeatherComponent>(sky,
                                                      std::move(sky_weather));
  } else {
    ecs.Reg().remove<SkyWeatherComponent>(sky);
  }
  fog.enabled_ = fog.enabled_ && stage.fog;
  fog.sea_level_ = sea_level;
  const float scale = CloudScale(clouds, radius, stage.cloud_reference_radius,
                                 stage.cloud_min_gap);
  fog = ScaledFog(fog, scale);
  clouds = ScaledClouds(clouds, radius, stage.cloud_reference_radius,
                        stage.cloud_min_gap);
  atmosphere.transform_mode_ =
      AtmosphereTransformMode::PlanetCenterAtComponentTransform;
  atmosphere.ground_radius_ = radius;
  clouds.planet_radius_ = radius;
}

// A planet's sky entity lit and fogged from its blended colours (`sky`:
// AtmosphereShellFor's), as SkyStage's colour settings say; the content's
// fogs scaled by `fog_scale` (CloudScale); `cover`: the planet's cloud cover
// (negative: none); `atmosphere` off: the fogs' no-atmosphere values;
// `haze`: the size class's hand-over to the haze from space, scaled too
static void _SkyFromColours(ECS& ecs, Entity entity, const SkyStage& stage,
                            const Worldgen::SkyColours& colours,
                            const Worldgen::AtmosphereShell& sky,
                            const std::optional<Worldgen::FogSets>& sets,
                            const std::optional<Worldgen::HazeHandOver>& haze,
                            bool extreme, float storm, float fog_scale,
                            float cover, bool atmosphere) {
  if (stage.cloud_colours) {
    auto& clouds = ecs.Get<VolumetricCloudComponent>(entity);
    const Worldgen::Colour ambient = Worldgen::CloudAmbient(
        colours,
        stage.cloud_ambient_from_cover && cover >= 0.0f
            ? cover
            : stage.cloud_ambient_factor,
        stage.cloud_ambient);
    clouds.fixed_ambient_ = true;
    clouds.ambient_colour_ =
        glm::vec3(ambient.r, ambient.g, ambient.b) * stage.cloud_ambient_scale;
  }
  if (stage.light_colour) {
    float light[4];
    Worldgen::Linear(colours.light, 1.0f, light);
    ecs.Get<SkyAtmosphereComponent>(entity).sun_tint_ = glm::make_vec3(light);
  }
  // The sky fades to space where the haze hands over, scaled as the fogs
  if (stage.content_space_fade && haze) {
    auto& air = ecs.Get<SkyAtmosphereComponent>(entity);
    air.space_fade_start_ = haze->haze.fade_start * fog_scale;
    air.space_fade_length_ = haze->haze.fade_length * fog_scale;
  }
  if (stage.fog && stage.fog_colours) {
    auto& fog = ecs.Get<HeightFogComponent>(entity);
    // TODO: toward the flight fog while flying
    const Worldgen::FogParams params = Worldgen::FogParamsFor(
        colours,
        sets ? Worldgen::FogAt(*sets, extreme, 0.0f, storm, atmosphere)
             : Worldgen::FogSettings{});
    fog.colour_ = glm::make_vec3(params.colour);
    fog.far_colour_ = glm::make_vec3(sky.horizon);
    // The height fog lit by the light colour, as the game's fog shader
    float light[4];
    Worldgen::Linear(colours.light, 1.0f, light);
    fog.height_colour_ =
        glm::make_vec3(params.height_colour) * glm::make_vec3(light);
    if (sets) {
      fog.density_ = params.params[0];
      fog.max_opacity_ = params.params[1];
      fog.far_density_ = params.params[2];
      fog.far_max_ = params.params[3];
      fog.height_fade_out_ = params.height_colour[3];
      fog.height_density_ = params.height_params[0];
      fog.height_offset_ = params.height_params[1];
      fog.height_band_ = params.height_params[2];
      fog.height_max_ = params.height_params[3];
    }
    // The size class's haze as the replacing layer (in place of the first,
    // else first) and its height cap
    HeightFogComponent fresh = fog;
    fresh.layers_.clear();
    if (haze) {
      fresh.height_cap_start_ = haze->height_cap_start;
      fresh.height_cap_length_ = haze->height_cap_length;
      fresh.layers_.push_back(ToFogLayer(haze->haze));
    }
    // Scaled as _SetSky scaled the rest
    const HeightFogComponent scaled = ScaledFog(fresh, fog_scale);
    if (sets) {
      fog.density_ = scaled.density_;
      fog.far_density_ = scaled.far_density_;
      fog.height_fade_out_ = scaled.height_fade_out_;
      fog.height_density_ = scaled.height_density_;
      fog.height_band_ = scaled.height_band_;
    }
    auto replacing =
        std::find_if(fog.layers_.begin(), fog.layers_.end(),
                     [](const FogLayer& layer) {
                       return layer.blend_ == FogBlend::Replace;
                     });
    if (haze) {
      fog.height_cap_start_ = scaled.height_cap_start_;
      fog.height_cap_length_ = scaled.height_cap_length_;
      fog.height_cap_power_ = haze->height_cap_power;
      if (replacing != fog.layers_.end())
        *replacing = scaled.layers_.front();
      else
        replacing = fog.layers_.insert(fog.layers_.begin(),
                                       scaled.layers_.front());
    }
    // The haze in the horizon colour (the game's gaPlanetColoursVec4)
    if (replacing != fog.layers_.end()) {
      float horizon[4];
      Worldgen::Linear(colours.horizon, 1.0f, horizon);
      const glm::vec3 colour = glm::make_vec3(horizon);
      for (DirectionalGradient* gradient :
           {&replacing->gradient_, &replacing->low_gradient_})
        gradient->base_ = gradient->toward_ = gradient->away_ = colour;
    }
  }
}

FogLayer ToFogLayer(const Worldgen::FogLayer& from) {
  const auto gradient = [](const Worldgen::DirectionalGradient& g) {
    return DirectionalGradient{glm::make_vec3(g.base), glm::make_vec3(g.toward),
                               glm::make_vec3(g.away), g.power};
  };
  FogLayer layer;
  layer.blend_ = from.blend == Worldgen::FogBlend::Replace ? FogBlend::Replace
                                                            : FogBlend::Over;
  layer.density_ = from.density;
  layer.per_radius_ = from.per_radius;
  layer.max_opacity_ = from.max;
  layer.ground_max_opacity_ = from.ground_max;
  layer.min_height_ = from.min_height;
  layer.fade_start_ = from.fade_start;
  layer.fade_length_ = from.fade_length;
  layer.far_density_ = from.far_density;
  layer.far_start_ = from.far_start;
  layer.far_length_ = from.far_length;
  layer.gradient_ = gradient(from.gradient);
  layer.low_gradient_ = gradient(from.low_gradient);
  layer.colour_start_ = from.colour_start;
  layer.colour_length_ = from.colour_length;
  layer.near_colour_ = glm::make_vec3(from.near_colour);
  layer.near_distance_ = from.near_distance;
  layer.nearest_colour_ = glm::make_vec3(from.nearest_colour);
  layer.nearest_distance_ = from.nearest_distance;
  layer.sunlight_ = {from.sunlight.enabled, from.sunlight.thickness,
                     from.sunlight.extinction, from.sunlight.multiplier,
                     from.sunlight.strength};
  layer.follow_replace_ = from.follow_replace;
  return layer;
}

static uint64_t _CellKey(const Worldgen::PlanetCell& cell) {
  return static_cast<uint64_t>(cell.face) << 60 |
         static_cast<uint64_t>(cell.level) << 52 |
         static_cast<uint64_t>(cell.i) << 26 | static_cast<uint64_t>(cell.j);
}

// A cell's edits on the objects its rules placed (PCG::ApplyEdits), with
// their seeds and keys. Objects are known by their content id; an edited one
// becomes the kind of `content` its edit names, by `edit_objects` (an
// .object asset) else by id, and is dropped when there is none. Returns how
// many edits found no object
// (Buildings and herds take theirs as they're gathered and made.)
// TODO: edits on a region generator's objects
static size_t _EditObjects(
    const PCG::CellEdits& edits, const Worldgen::RegionContent& content,
    const std::unordered_map<std::string, int>& edit_objects,
    Worldgen::Region& region, RegionInstancer::ObjectTags& tags) {
  tags = RegionInstancer::Tags(region);
  std::vector<PCG::InstancePoint> points;
  for (size_t kind = 0; kind < region.objects.size(); ++kind) {
    const Worldgen::ObjectInstances& instances = region.objects[kind];
    for (size_t i = 0; i < instances.matrices.size(); ++i)
      points.push_back({content.objects[instances.object].id,
                        instances.matrices[i], tags[kind][i].seed,
                        instances.object});
  }
  const size_t orphans = PCG::ApplyEdits(edits, points).size();

  region.objects.clear();
  tags.clear();
  std::unordered_map<int, size_t> slots;  // by kind
  for (const PCG::InstancePoint& point : points) {
    int kind = point.kind;
    if (kind < 0) {
      if (const auto found = edit_objects.find(point.object);
          found != edit_objects.end())
        kind = found->second;
      else
        for (size_t k = 0; k < content.objects.size() && kind < 0; ++k)
          if (content.objects[k].id == point.object)
            kind = static_cast<int>(k);
      if (kind < 0)
        continue;
    }
    auto [slot, added] = slots.try_emplace(kind, region.objects.size());
    if (added) {
      region.objects.push_back({kind, {}});
      tags.emplace_back();
    }
    region.objects[slot->second].matrices.push_back(point.matrix);
    tags[slot->second].push_back({point.seed, point.key});
  }
  return orphans;
}

// Whether a cell built with `built` edits has the layer's
static bool _SameEdits(const std::optional<PCG::CellEdits>& built,
                       const PCG::EditLayer* layer, uint64_t key) {
  const PCG::CellEdits* now = layer ? layer->Find("objects", key) : nullptr;
  if (!built || built->edits.empty() && built->additions.empty())
    return !now;
  return now && *now == *built;
}

std::optional<Subsystem::CellPoint> Subsystem::Placement(
    Entity volume, const std::string& object, const glm::vec3& point) const {
  const auto planet = planets_.find(volume);
  if (planet == planets_.end() || !planet->second.content)
    return std::nullopt;
  const Worldgen::RegionContent& content = *planet->second.content;
  Worldgen::RegionObject kind;
  std::string error;
  if (!_LoadContent(root_, object, kind, error))
    return std::nullopt;
  int level = 0;
  while (level <= 9 && kind.placement_size != 32 << level)
    ++level;
  if (level > 9)
    return std::nullopt;

  const glm::vec3 at =
      glm::inverse(ECS::Main().Get<TransformComponent>(volume).model_) *
      glm::vec4(point, 1.0f);
  if (glm::dot(at, at) == 0.0f)
    return std::nullopt;
  const float p[3] = {at.x, at.y, at.z};
  const Worldgen::PlanetCell cell =
      Worldgen::PlanetGrid::CellAt(p, content.radius, level);
  // The cell's region origin, as BuildRegion finds it, from the terrain's
  // noise rather than the detail map it builds
  int centre[3];
  Worldgen::PlanetGrid::CellCentre(cell, content.radius, centre);
  const int k = std::clamp(level, 0, 5);
  const Worldgen::VoxelRegionInput region =
      Worldgen::VoxelGenerator::RegionInit(centre[0], centre[1], centre[2],
                                           level, content.radius,
                                           content.columns[k],
                                           content.layers[k]);
  const float zero[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  float origin[4] = {};
  Worldgen::VoxelGenerator::LocalToSurface(region, content.terrain, nullptr, 0,
                                           zero, origin);

  // Up from the planet's centre, facing along any line across it
  const glm::vec3 up = glm::normalize(at);
  const glm::vec3 across = std::abs(up.y) < 0.99f
                               ? glm::vec3(0.0f, 1.0f, 0.0f)
                               : glm::vec3(1.0f, 0.0f, 0.0f);
  const glm::vec3 x = glm::normalize(glm::cross(up, across));
  const glm::vec3 z = glm::cross(x, up);
  const glm::vec3 t = at - glm::vec3(origin[0], origin[1], origin[2]);
  return CellPoint{"objects", _CellKey(cell),
                   {x.x, x.y, x.z, 0.0f, up.x, up.y, up.z, 0.0f, z.x, z.y, z.z,
                    0.0f, t.x, t.y, t.z, 1.0f}};
}

void Subsystem::Init() {}

// After Jobs::Shutdown: no job still reads what this frees
void Subsystem::Shutdown() {
  meshes_.clear();
  for (auto& [volume, state] : planets_) {
    ReleaseFar(state);
    ReleaseFarSky(state);
  }
  planets_.clear();
  for (auto& [volume, look] : looks_)
    Release(look);
  looks_.clear();
}

void Subsystem::Release(TerrainLook& look) {
  if (look.material != INVALID_MATERIAL)
    MaterialRegistry::Instance().Unregister(look.material);
  if (bgfx::isValid(look.tile_constants))
    bgfx::destroy(look.tile_constants);
  look.images.Destroy();
  look = TerrainLook();
}

MaterialHandle Subsystem::Look(Entity volume, const TerrainMaterialData& data) {
  TerrainLook& look = looks_[volume];
  const uint64_t reloads = TextureRegistry::Instance().Reloads();
  if (look.material != INVALID_MATERIAL && look.data == data &&
      look.reloads == reloads)
    return look.material;

  TerrainLook previous = look;
  look.data = data;
  look.reloads = reloads;
  const bool reload = previous.material == INVALID_MATERIAL ||
                      previous.data.tile_images != data.tile_images ||
                      previous.data.tile_array != data.tile_array ||
                      previous.data.tile_normal_array !=
                          data.tile_normal_array ||
                      previous.data.tile_far_array != data.tile_far_array ||
                      previous.data.far_tiles != data.far_tiles ||
                      previous.data.tile_far_normal_array !=
                          data.tile_far_normal_array ||
                      previous.data.tile_normal_images !=
                          data.tile_normal_images ||
                      previous.data.tile_far_images != data.tile_far_images ||
                      previous.data.tile_far_normal_images !=
                          data.tile_far_normal_images ||
                      previous.reloads != reloads;
  // TODO: after a reload, only the looks whose tiles are that file
  if (reload) {
    std::string error;
    look.images = TerrainMaterial::LoadTileImages(data, root_, error);
    if (!error.empty())
      Logger::getInstance().Log(LogLevel::Error, "[ProcWorld] " + error);
  }
  look.tile_constants = TerrainMaterial::CreateTileConstants(data, look.images);
  look.material = MaterialRegistry::Instance().Register(TerrainMaterial::Build(
      data, look.tile_constants, look.images));
  if (previous.material == INVALID_MATERIAL)
    return look.material;
  if (!reload)
    previous.images = TerrainTileImages();  // still in use

  // Switch the volume's terrain over, then drop the old material
  auto& ecs = ECS::Main();
  std::function<void(Entity)> visit = [&](Entity entity) {
    if (ecs.Has<MeshRendererComponent>(entity)) {
      auto& renderer = ecs.Get<MeshRendererComponent>(entity);
      if (renderer.material_ == previous.material)
        renderer.material_ = look.material;
    }
    for (Entity child : ecs.Get<TransformComponent>(entity).children_)
      visit(child);
  };
  visit(volume);
  Release(previous);
  return look.material;
}

void Subsystem::Update() {
  auto& ecs = ECS::Main();
  auto& resource_mgr = EngineContext::resourceManager();

  auto generator_of = [&](const VolumeComponent& volume) -> PCG::Generator* {
    auto resource =
        resource_mgr.GetResourceAs<PCG::GeneratorResource>(volume.generator_id);
    return resource ? resource->Get() : nullptr;
  };
  auto is_type = [](PCG::Generator* generator, PCG::GeneratorType type) {
    return generator && generator->GetType() == type;
  };

  // Volumes destroyed or given another generator since
  std::erase_if(meshes_, [&](const auto& entry) {
    return !ecs.Reg().valid(entry.first);
  });
  std::erase_if(looks_, [&](auto& entry) {
    const Entity volume = entry.first;
    if (ecs.Reg().valid(volume) && ecs.Has<VolumeComponent>(volume)) {
      PCG::Generator* generator =
          generator_of(ecs.Get<VolumeComponent>(volume));
      if (is_type(generator, PCG::GeneratorType::Region) ||
          is_type(generator, PCG::GeneratorType::Planet))
        return false;
    }
    Release(entry.second);
    return true;
  });
  std::erase_if(planets_, [&](auto& entry) {
    const Entity volume = entry.first;
    if (ecs.Reg().valid(volume) && ecs.Has<VolumeComponent>(volume) &&
        is_type(generator_of(ecs.Get<VolumeComponent>(volume)),
                PCG::GeneratorType::Planet))
      return false;
    if (ecs.Reg().valid(volume))
      Clear(volume);
    ReleaseFar(entry.second);
    ReleaseFarSky(entry.second);
    return true;
  });

  const double now = Time::World();
  for (auto [entity, volume] : ecs.View<VolumeComponent>().each()) {
    PCG::Generator* generator = generator_of(volume);
    if (is_type(generator, PCG::GeneratorType::Region)) {
      auto& region = static_cast<RegionGenerator&>(*generator);
      Look(entity, region.look);
      if (volume.dirty)
        Build(entity, region);
      volume.dirty = false;
    } else if (is_type(generator, PCG::GeneratorType::Planet)) {
      Diagnostics::ScopedSection section("Planets");
      auto& planet = static_cast<PlanetGenerator&>(*generator);
      PlanetState& state = planets_[entity];
      // Switching reloads it: streaming, or only its content and stand-in
      // TODO: an inactive planet loads its whole content (its object and
      // creature models too) for a radius and colours; read only those
      const bool active = !ecs.Has<ActivationComponent>(entity) ||
                          ecs.Get<ActivationComponent>(entity).active_;
      if (active != state.active) {
        state.active = active;
        state.loaded = false;
        if (state.content && !volume.dirty)
          SwitchActive(entity, planet, state);
        else
          volume.dirty = true;
      }
      // A reload's colours apply from the next frame on, the look then
      // switching the terrain over
      TerrainMaterialData look = planet.look;
      for (int i = 0; i < TerrainMaterialData::tile_count; ++i)
        if (state.tile_colours[i].a > 0.0f)
          look.tile_colours[i] = glm::vec3(state.tile_colours[i]);
      Look(entity, look);
      Stream(entity, planet, state, volume.dirty,
             resource_mgr
                 .GetResourceAs<PCG::GeneratorResource>(volume.generator_id)
                 ->edit_layer_);
      if (ecs.Has<ActivationComponent>(entity))
        ecs.Get<ActivationComponent>(entity).extent =
            state.content ? state.content->radius : 0.0f;
      if (active) {
        Weather(planet, state, now);
        Water(planet, state, now);
      }
      if (state.ground_job.valid() &&
          state.ground_job.wait_for(std::chrono::seconds(0)) ==
              std::future_status::ready)
        ecs.Reg().emplace_or_replace<HeightGridComponent>(
            entity, HeightGridComponent{state.ground_job.get()});
      if (active && state.content &&
          planet.queued_regions + planet.building_regions == 0)
        state.loaded = true;
      if (auto* hlod = ecs.Reg().try_get<HlodComponent>(entity))
        hlod->loading_ = active && !state.loaded;
      FarLook(entity, planet, state);
      FarSky(entity, planet, state);
      HlodColour(entity, state);
      volume.dirty = false;
    }
  }
}

// Read from its Weather's event schedule, advanced to `now` here too, as
// its settings may have changed this frame (Stream)
void Subsystem::Weather(PlanetGenerator& generator, PlanetState& state,
                        double now) {
  auto& ecs = ECS::Main();
  generator.weather_events = generator.weather_event =
      generator.weather_event_warning = false;
  generator.weather_event_kind = -1;
  generator.weather_event_option = 0;
  generator.weather_event_intensity = generator.weather_event_strength = 0.0f;
  generator.weather_event_change = -1.0;
  if (!ecs.Reg().valid(state.weather))
    return;
  const auto& schedule = ecs.Get<EventScheduleComponent>(state.weather);
  auto& event =
      ecs.Reg().get_or_emplace<EventScheduleStateComponent>(state.weather);
  EventSchedule::Advance(schedule, event, now);
  generator.weather_events = schedule.enabled_;
  generator.weather_event = event.under_way;
  generator.weather_event_warning = event.warning;
  generator.weather_event_kind = event.option;
  generator.weather_event_option = event.option_id;
  generator.weather_event_intensity = event.intensity;
  generator.weather_event_strength = event.strength;
  generator.weather_event_change = event.change;
}

// A new state blends in over the rules' blend time; a reload starts without
// a blend. The water reads a weather event from its start to its end
void Subsystem::Water(PlanetGenerator& generator, const PlanetState& state,
                      double now) {
  if (!state.water_states) {
    generator.water_state = generator.water_state_from = -1;
    generator.water_blend = 1.0f;
    return;
  }
  const Worldgen::WaterStateRules& rules = *state.water_states;
  const bool event =
      generator.force_weather_event ||
      (generator.weather_event && !generator.weather_event_warning);
  const int pick =
      Worldgen::PickWaterState(rules, static_cast<uint64_t>(now), event);
  if (generator.water_state < 0) {
    generator.water_state = generator.water_state_from = pick;
    generator.water_blend = 1.0f;
  } else if (pick != generator.water_state) {
    generator.water_state_from = generator.water_state;
    generator.water_state = pick;
    generator.water_blend = 0.0f;
  }
  generator.water_blend =
      rules.blend_time > 0.0f
          ? std::min(1.0f, generator.water_blend +
                               Time::Deltaf() / rules.blend_time)
          : 1.0f;

  auto& ecs = ECS::Main();
  if (!ecs.Reg().valid(state.sea) || !ecs.Has<WaveFieldComponent>(state.sea))
    return;
  Worldgen::WaveField& field = ecs.Get<WaveFieldComponent>(state.sea).field;
  // The first state shows at once
  if (field.state != generator.water_state)
    Worldgen::SetWaterState(field, generator.water_state,
                            field.state < 0 ? 0.0f : rules.blend_time);
}

// The mean of tile colours (sRGB; alpha 0: none), linear; grey without any
static glm::vec3 _MeanColour(const std::array<glm::vec4,
                                              TerrainMaterialData::tile_count>&
                                 tiles) {
  glm::vec3 sum(0.0f);
  int count = 0;
  for (const glm::vec4& colour : tiles)
    if (colour.a > 0.0f) {
      sum += glm::pow(glm::vec3(colour), glm::vec3(2.2f));
      ++count;
    }
  return count ? sum / static_cast<float>(count) : glm::vec3(0.5f);
}

void Subsystem::HlodColour(Entity volume, const PlanetState& state) {
  auto* hlod = ECS::Main().Reg().try_get<HlodComponent>(volume);
  if (!hlod || !hlod->system_colour_ || !state.content)
    return;
  hlod->colour_ = glm::vec4(_MeanColour(state.tile_colours), 1.0f);
}

void Subsystem::ReleaseFar(PlanetState& state) {
  state.height_cube_job = {};  // a job still running finishes unread
  if (state.far_material != INVALID_MATERIAL)
    MaterialRegistry::Instance().Unregister(state.far_material);
  for (TextureId* texture :
       {&state.height_cube, &state.far_normal_map, &state.far_noise_map}) {
    if (*texture != INVALID_TEXTURE)
      TextureRegistry::Instance().Release(*texture);
    *texture = INVALID_TEXTURE;
  }
  state.far_normal_map_path.clear();
  state.far_noise_map_path.clear();
  state.far_material = state.far_look = INVALID_MATERIAL;
}

void Subsystem::FarLook(Entity volume, const PlanetGenerator& generator,
                        PlanetState& state) {
  auto& ecs = ECS::Main();
  if (auto* hlod = ecs.Reg().try_get<HlodComponent>(volume))
    hlod->covered_ = generator.far_terrain.enabled;
  if (state.height_cube_job.valid() &&
      state.height_cube_job.wait_for(std::chrono::seconds(0)) ==
          std::future_status::ready) {
    // A new key each time: the registry keeps a texture per key
    static uint64_t made = 0;
    const std::string key = "procworld:height_cube/" + std::to_string(++made);
    Content::ImageCache::Instance().Put(key, state.height_cube_job.get());
    state.height_cube =
        TextureRegistry::Instance().Acquire(key, TextureType::HEIGHT);
    Content::ImageCache::Instance().Evict(key);  // uploaded
  }
  // Its sphere made again when its Segments change
  const std::string shape =
      "sphere:" + std::to_string(generator.far_terrain.segments);
  if (const auto* renderer =
          ecs.Reg().try_get<MeshRendererComponent>(state.far_terrain);
      renderer && renderer->source_ != "primitive:" + shape) {
    ecs.Reg().remove<MeshRendererComponent>(state.far_terrain);
    ModelEntityFactory::AttachPrimitive(ecs, state.far_terrain, shape);
    ecs.Get<MeshRendererComponent>(state.far_terrain).material_ =
        state.far_material;
  }
  // Its maps loaded again when their paths change
  bool maps_changed = false;
  auto map = [&](const std::string& path, std::string& held, TextureId& id) {
    if (path == held)
      return;
    if (id != INVALID_TEXTURE)
      TextureRegistry::Instance().Release(id);
    held = path;
    id = path.empty() ? INVALID_TEXTURE
                      : TextureRegistry::Instance().Acquire(
                            (root_ / path).string(), TextureType::NORMAL);
    maps_changed = true;
  };
  const FarTerrainStage& stage = generator.far_terrain;
  map(stage.normal_map, state.far_normal_map_path, state.far_normal_map);
  map(stage.noise_map, state.far_noise_map_path, state.far_noise_map);

  const TerrainLook& look = looks_[volume];
  FarTerrainMaterialData data = stage.look;
  data.radius = state.far_data.radius;
  data.liquid_level = state.far_data.liquid_level;
  data.height_scale = state.far_data.height_scale;
  data.liquid_colour = state.far_data.liquid_colour;
  data.roughness = look.data.roughness;
  if (state.height_cube == INVALID_TEXTURE ||
      (look.material == state.far_look && data == state.far_applied &&
       !maps_changed))
    return;
  // Made again with the look's tile textures, which go with the old look
  if (state.far_material != INVALID_MATERIAL)
    MaterialRegistry::Instance().Unregister(state.far_material);
  state.far_material = MaterialRegistry::Instance().Register(
      FarTerrainMaterial::Build(data, look.data, look.tile_constants,
                                look.images, state.height_cube,
                                state.far_normal_map, state.far_noise_map));
  state.far_look = look.material;
  state.far_applied = data;

  if (!ecs.Reg().valid(state.far_terrain)) {
    auto [sphere, transform] = ecs.CreateEntity("Far Terrain", volume);
    ecs.Add<ProceduralInstanceComponent>(sphere, volume, "far_terrain");
    ModelEntityFactory::AttachPrimitive(ecs, sphere, shape);
    // Under the terrain, which covers it near the viewer
    transform.scale_ = glm::vec3(std::max(data.radius - 1.0f, 1.0f));
    transform.modified_ = true;
    state.far_terrain = sphere;
  }
  ecs.Get<MeshRendererComponent>(state.far_terrain).material_ =
      state.far_material;
}

void Subsystem::ReleaseFarSky(PlanetState& state) {
  // (the layer's weather map is the cloud map released here)
  auto& ecs = ECS::Main();
  if (ecs.Reg().valid(state.sky))
    ecs.Reg().remove<WeatherMapComponent>(state.sky);
  for (MaterialHandle* material :
       {&state.cloud_material, &state.shade_material,
        &state.atmosphere_material}) {
    if (*material != INVALID_MATERIAL)
      MaterialRegistry::Instance().Unregister(*material);
    *material = INVALID_MATERIAL;
  }
  for (TextureId* texture : {&state.cloud_map, &state.cloud_normal_map}) {
    if (*texture != INVALID_TEXTURE)
      TextureRegistry::Instance().Release(*texture);
    *texture = INVALID_TEXTURE;
  }
  state.cloud_map_path.clear();
  state.cloud_normal_map_path.clear();
}

void Subsystem::FarSky(Entity volume, const PlanetGenerator& generator,
                       PlanetState& state) {
  const FarSkyStage& stage = generator.far_sky;
  const float planet_radius = state.far_data.radius;
  if (planet_radius <= 0.0f)
    return;
  // The shells' radius: the planet's, or its sea level's
  const float radius =
      planet_radius + (stage.shells_from_sea
                           ? std::max(state.far_data.liquid_level, 0.0f)
                           : 0.0f);
  auto& ecs = ECS::Main();

  // The cover on the world clock, a weather event's strength once it has
  // started; the game's gas giants (biome 15) take no events
  if (state.clouds) {
    const bool event =
        generator.weather_event && !generator.weather_event_warning;
    Worldgen::StepCloudCover(
        state.cloud_cover, *state.clouds, Time::World(),
        event ? generator.weather_event_strength : 0.0f,
        generator.biome != 15, stage.cover_rules, Time::Deltaf());
  }

  // Textures loaded again when their paths change
  bool textures_changed = false;
  auto texture = [&](const std::string& path, std::string& held,
                     TextureId& id, TextureType type) {
    if (path == held)
      return;
    if (id != INVALID_TEXTURE)
      TextureRegistry::Instance().Release(id);
    held = path;
    id = path.empty() ? INVALID_TEXTURE
                      : TextureRegistry::Instance().Acquire(
                            (root_ / path).string(), type);
    textures_changed = true;
  };
  texture(stage.cloud_map, state.cloud_map_path, state.cloud_map,
          TextureType::IMAGE);
  texture(stage.cloud_normal_map, state.cloud_normal_map_path,
          state.cloud_normal_map, TextureType::NORMAL);

  // The shells' spheres, made again when their segments change; scaled to
  // about their size, for culling (their shaders place them)
  const std::string shape = "sphere:" + std::to_string(stage.segments);
  auto shell = [&](Entity& entity, const char* name, const char* source,
                   float scale, MaterialHandle material) {
    if (!ecs.Reg().valid(entity)) {
      auto [sphere, transform] = ecs.CreateEntity(name, volume);
      ecs.Add<ProceduralInstanceComponent>(sphere, volume, source);
      ModelEntityFactory::AttachPrimitive(ecs, sphere, shape);
      transform.scale_ = glm::vec3(radius * scale);
      transform.modified_ = true;
      entity = sphere;
    } else if (ecs.Get<MeshRendererComponent>(entity).source_ !=
               "primitive:" + shape) {
      ecs.Reg().remove<MeshRendererComponent>(entity);
      ModelEntityFactory::AttachPrimitive(ecs, entity, shape);
    }
    ecs.Get<MeshRendererComponent>(entity).material_ = material;
  };

  // A planet without clouds in its content has no cloud shell
  if (state.clouds) {
    CloudShellMaterialData cloud = stage.cloud;
    cloud.radius = radius;
    // Faded in over the sky's transition band (or its own), scaled as the
    // volumetric layer is; its height too, a share of the reference radius
    // scaled (so it clears the ground the layer clears)
    const SkyStage& sky = generator.sky;
    const float scale = CloudScale(sky.clouds, planet_radius,
                                   sky.cloud_reference_radius,
                                   sky.cloud_min_gap);
    const glm::vec2 band =
        stage.cloud_follows_transition
            ? ShellBand(sky.transition_altitude, sky.transition_length, scale)
            : ShellBand(cloud.fade_altitude, cloud.fade_length, scale);
    cloud.fade_altitude = band.x;
    cloud.fade_length = band.y;
    // (the layer stands over the planet's radius, whatever the shells' is)
    if (cloud.height_with_layer && sky.cloud_reference_radius > 0.0f)
      cloud.height = (planet_radius + cloud.height *
                                          sky.cloud_reference_radius * scale) /
                         radius -
                     1.0f;
    // Its map too, read over the reference planet's shell scaled
    if (cloud.map_with_layer && sky.cloud_reference_radius > 0.0f)
      cloud.map_scale *= (1.0f + cloud.height) * radius /
                         ((1.0f + stage.cloud.height) *
                          sky.cloud_reference_radius * scale);
    const Worldgen::CloudShellParams params =
        Worldgen::CloudShell(*state.clouds, state.cloud_cover.cover,
                             state.cloud_cover.event_cover, state.atmosphere);
    cloud.layers = glm::make_vec4(params.layers);
    cloud.shape = glm::make_vec4(params.shape);
    // Following the volumetric layer: its settings as its sky entity has
    // them (made with the planet, so from space too) and its wind now
    if (cloud.follow_layer > 0.0f && ecs.Reg().valid(state.sky)) {
      cloud.layer = ecs.Get<VolumetricCloudComponent>(state.sky);
      cloud.layer_ground = state.sky_radius;
      cloud.layer_offset = VolumetricClouds::WindOffset(
          cloud.layer.wind_, cloud.layer.shape_scale_, Time::Now());
    }
    // The layer's cover from the map, read as this shell reads it now
    if (ecs.Reg().valid(state.sky)) {
      if (stage.layer_weather > 0.0f && state.cloud_map != INVALID_TEXTURE) {
        WeatherMapComponent weather;
        weather.map_ = state.cloud_map;
        weather.weight_ = stage.layer_weather;
        weather.map_scale_ = cloud.map_scale;
        weather.reads_ = cloud.layers;
        weather.shape_ = cloud.shape;
        ecs.Reg().emplace_or_replace<WeatherMapComponent>(state.sky, weather);
      } else {
        ecs.Reg().remove<WeatherMapComponent>(state.sky);
      }
    }
    if (state.cloud_material == INVALID_MATERIAL || textures_changed ||
        !(cloud == state.cloud_data)) {
      for (const bool shade : {false, true}) {
        MaterialHandle& handle =
            shade ? state.shade_material : state.cloud_material;
        Material material = CloudShellMaterial::Build(
            cloud, state.cloud_map, state.cloud_normal_map, shade);
        if (handle == INVALID_MATERIAL)
          handle = MaterialRegistry::Instance().Register(std::move(material));
        else
          MaterialRegistry::Instance().Replace(handle, std::move(material));
      }
      state.cloud_data = cloud;
    }
    shell(state.cloud_shell, "Cloud Shell", "cloud_shell",
          1.0f + cloud.height, state.cloud_material);
    shell(state.cloud_shade, "Cloud Shade", "cloud_shade",
          1.0f + std::max(cloud.height - cloud.shade_gap, 0.0f),
          state.shade_material);
  }

  AtmosphereShellMaterialData air = stage.air;
  air.radius = radius;
  if (stage.content_fog_fade && state.haze) {
    air.fog_fade_height = state.haze->haze.fade_start;
    air.fog_fade_length = state.haze->haze.fade_length;
  }
  // Its heights scaled as the cloud shell's
  const float air_scale =
      CloudScale(generator.sky.clouds, planet_radius,
                 generator.sky.cloud_reference_radius,
                 generator.sky.cloud_min_gap);
  const glm::vec2 air_band =
      stage.air_follows_transition
          ? ShellBand(generator.sky.transition_altitude,
                      generator.sky.transition_length, air_scale)
          : ShellBand(air.fade_altitude, air.fade_length, air_scale);
  air.fade_altitude = air_band.x;
  air.fade_length = air_band.y;
  air.fog_fade_height *= air_scale;
  air.fog_fade_length *= air_scale;
  if (stage.sky_colours) {
    // For the nearest viewer: how low the sun stands from where it is and
    // its height over the radius (none: from far off, the day colours)
    const glm::mat4& model = ecs.Get<TransformComponent>(volume).model_;
    const glm::mat4 to_planet = glm::inverse(model);
    const glm::vec3 centre = glm::vec3(model[3]);
    float height = std::numeric_limits<float>::infinity();
    glm::vec3 viewer = centre;
    for (const glm::vec3& position : Viewers::Positions()) {
      const float h =
          glm::length(glm::vec3(to_planet * glm::vec4(position, 1.0f))) -
          radius;
      if (h < height) {
        height = h;
        viewer = position;
      }
    }
    float sun_low = 0.0f;
    float local_time = 0.5f;  // noon
    if (viewer != centre) {
      const AtmosphereView view = Atmosphere::Gather(ecs, viewer);
      const float cosine = glm::clamp(
          glm::dot(glm::normalize(view.sun_direction),
                   glm::normalize(viewer - centre)),
          -1.0f, 1.0f);
      const float degrees = glm::degrees(std::acos(cosine));
      sun_low = Worldgen::SunLow(degrees);
      // The midnight ramp is the same either side of midnight, so the sun's
      // angle from up stands in for the day's (exact on the sun's plane)
      local_time = 0.5f + degrees / 360.0f;
    }
    const Worldgen::SkyBlend blend =
        Worldgen::SkyBlendAt(sun_low, height, stage.blend);
    // The planet's picked sets, else the far sky's own
    const bool picked = stage.content_sky_sets;
    const Worldgen::SkyColours& day =
        picked && state.sky_day ? *state.sky_day : stage.day;
    const Worldgen::SkyColours& dusk =
        picked && state.sky_dusk ? *state.sky_dusk : stage.dusk;
    const Worldgen::SkyColours& own_night =
        picked && state.sky_night ? *state.sky_night : stage.night;
    Worldgen::SkyColours night = own_night;
    if (stage.night_variation) {
      const float u = Worldgen::Random::FromSeed(generator.seed, true).NextFloat();
      night = Worldgen::VaryNight(
          own_night, stage.dark,
          Worldgen::DarkWeight(u, local_time, stage.darkness_variation,
                               stage.night_rules),
          u, state.night_hue.value_or(stage.night_hue), blend.night,
          stage.night_rules);
    }
    // The weather's colours: extreme, and the event's kind's by its strength
    // (where the kind under way is still the content's kind at its index)
    const Worldgen::SkyColourModifiers* extreme = nullptr;
    const Worldgen::SkyColourModifiers* event = nullptr;
    if (stage.weather_colours) {
      if (state.extreme_colours)
        extreme = &*state.extreme_colours;
      const auto& kinds = state.weather_event_kinds.kinds;
      const int kind =
          ContentKindIndex(generator.weather_event_option, kinds.size());
      if (kind >= 0 && kinds[kind].colours)
        event = &*kinds[kind].colours;
    }
    Worldgen::SkyColours colours = Worldgen::BlendSkyColours(
        day, dusk, night, blend, state.atmosphere, extreme, event,
        generator.weather_event_strength);
    // The event's storm clouds, by its strength, each through a share drawn
    // from the planet's stream
    if (stage.weather_colours)
      colours = Worldgen::StormClouds(
          colours, state.storm_clouds,
          Worldgen::Random::FromSeed(generator.seed, true),
          generator.weather_event_strength);
    // Seen from high up, the sky toward the day sky's hue and the light
    // toward the system's, as the height fade falls
    if (stage.height_fade)
      colours = Worldgen::HeightFade(colours, day, blend.fade,
                                     stage.height_fade_rules,
                                     stage.system_light);
    const Worldgen::AtmosphereShell sky = Worldgen::AtmosphereShellFor(
        colours,
        Worldgen::ShadingAt(stage.weather_shading && state.weather_shading
                                ? *state.weather_shading
                                : stage.shading,
                            blend));
    if (ecs.Reg().valid(state.sky))
      _SkyFromColours(ecs, state.sky, generator.sky, colours, sky,
                      state.fog_sets, state.haze, state.extreme_weather,
                      generator.weather_event_strength, air_scale,
                      state.clouds ? state.cloud_cover.cover : -1.0f,
                      state.atmosphere);
    air.sky_colour = glm::make_vec4(sky.sky);
    air.sky_upper_colour = glm::make_vec4(sky.sky_upper);
    air.sky_solar_colour = glm::make_vec4(sky.sky_solar);
    air.sky_gradient_speed = glm::make_vec4(sky.gradient_speed);
    air.horizon_colour = glm::make_vec4(sky.horizon);
    air.sun_colour = glm::make_vec4(sky.sun);
    air.scattering = glm::make_vec4(sky.scattering);
    air.sun_strength = sky.sun_strength;
    air.sky_upper_start = sky.upper_fade_offset;
  }
  // The near sky graded by the same colours, where its Graded share says
  if (ecs.Reg().valid(state.sky))
    ecs.Get<SkyAtmosphereComponent>(state.sky).grade_ = air;
  if (state.atmosphere_material == INVALID_MATERIAL ||
      !(air == state.atmosphere_data)) {
    Material material = AtmosphereShellMaterial::Build(air);
    if (state.atmosphere_material == INVALID_MATERIAL)
      state.atmosphere_material =
          MaterialRegistry::Instance().Register(std::move(material));
    else
      MaterialRegistry::Instance().Replace(state.atmosphere_material,
                                           std::move(material));
    state.atmosphere_data = air;
  }
  shell(state.atmosphere_shell, "Atmosphere Shell", "atmosphere_shell", 1.1f,
        state.atmosphere_material);
}

void Subsystem::Clear(Entity volume, const std::vector<Entity>& keep) {
  auto& ecs = ECS::Main();
  // Copy: destroying changes the children list
  const std::vector<Entity> children =
      ecs.Get<TransformComponent>(volume).children_;
  for (Entity child : children) {
    if (ecs.Has<ProceduralInstanceComponent>(child) &&
        ecs.Get<ProceduralInstanceComponent>(child).source_ == volume &&
        std::find(keep.begin(), keep.end(), child) == keep.end())
      ecs.DestroyEntity(child);
  }
  meshes_.erase(volume);
  if (auto it = planets_.find(volume); it != planets_.end()) {
    it->second.regions.clear();
    it->second.leaving.clear();  // destroyed above
    it->second.building.Clear();
    it->second.herds.clear();  // destroyed above
    it->second.old_herds.clear();
    it->second.herd_building.Clear();
    it->second.placements.clear();  // destroyed above
    it->second.old_placements.clear();
    it->second.placing.Clear();
    it->second.making.clear();  // their entities destroyed above
    it->second.herd_making.clear();
    it->second.building_making.clear();
  }
}

void Subsystem::SwitchActive(Entity volume, const PlanetGenerator& generator,
                             PlanetState& state) {
  if (state.active) {
    MakeSea(volume, generator, state, *state.content);
    return;
  }
  // Its streamed regions, herds, objects and buildings, and its sea
  Clear(volume, {state.sky, state.weather, state.far_terrain,
                 state.cloud_shell, state.cloud_shade,
                 state.atmosphere_shell});
  state.sea = entt::null;  // destroyed by Clear
  state.ground_job = {};   // a job still running finishes unread
}

void Subsystem::MakeSea(Entity volume, const PlanetGenerator& generator,
                        PlanetState& state,
                        const Worldgen::RegionContent& content) {
  auto& ecs = ECS::Main();
  if (!state.active || !state.water_waves ||
      content.terrain.sea_level <= 0.0f || ecs.Reg().valid(state.sea))
    return;
  // TODO: coarse terrain LODs move the coastline where they cross sea
  // level; keep the shore height across LOD switches
  auto [sea, transform] = ecs.CreateEntity("Sea", volume);
  ecs.Add<ProceduralInstanceComponent>(sea, volume, "sea");
  EngineContext::PCG().GetWater().Make(
      ecs, sea, state.water_waves, content.radius + content.terrain.sea_level,
      generator.sea.water, volume);
  state.sea = sea;
  // Every tile draws until the grid is made
  if (!ecs.Has<HeightGridComponent>(volume) && !state.ground_job.valid())
    state.ground_job = Jobs::Submit(
        [terrain = content.terrain, radius = content.radius,
         size = generator.sea.ground_grid] {
          return GroundGrid(terrain, radius, size);
        });
}

// TODO: build on a worker thread; the editor stalls while a region builds
// on the main thread
void Subsystem::Build(Entity volume, RegionGenerator& generator) {
  auto& ecs = ECS::Main();
  Clear(volume);
  generator.error.clear();
  generator.vertex_count = generator.instance_count = 0;

  Worldgen::RegionContent content;
  if (!_LoadContent(root_, generator.content_path, content, generator.error))
    return;

  // The planet's buildings, when it has any
  std::unique_ptr<BuildingLibrary> buildings;
  if (!generator.planet_path.empty()) {
    Worldgen::PlanetContent planet;
    if (!_LoadContent(root_, generator.planet_path, planet, generator.error))
      return;
    if (planet.buildings.active) {
      Worldgen::PlanetInput input;
      input.seed = generator.seed;
      content.buildings = Worldgen::BuildPlanet(planet, input).buildings;
      content.buildings.radius = content.radius;  // the terrain's
      buildings =
          std::make_unique<BuildingLibrary>(planet.building_styles, root_);
    }
  }

  glm::ivec3 cell = generator.cell;
  if (cell == glm::ivec3(0))
    cell = glm::ivec3(0, static_cast<int>(content.radius) + 16, 0);
  const int level = ecs.Get<VolumeComponent>(volume).lod_level;

  const auto start = Clock::now();
  const Worldgen::Region region =
      Worldgen::BuildRegion(content, cell.x, cell.y, cell.z, level);
  auto result = RegionInstancer::Instance(ecs, region, volume,
                                          looks_[volume].material);
  // Its objects, creatures and buildings, all at once
  const auto all = [] { return true; };
  std::vector<Entity> made;
  std::vector<std::string> missing;
  const auto objects = PointInstancer::Start(
      RegionInstancer::ObjectPlacements(region, content), {}, {}, root_);
  PointInstancer::Make(ecs, volume, *objects, made, missing, all);
  const auto herds =
      RegionInstancer::StartHerds(ecs, region, content, volume, root_);
  std::vector<Entity> creatures;
  RegionInstancer::MakeHerds(ecs, volume, *herds, creatures, all);
  size_t built = 0;
  if (buildings) {
    const auto pieces =
        RegionInstancer::GatherBuildings(region, *buildings, root_);
    PointInstancer::Make(ecs, volume,
                         *RegionInstancer::StartBuildings(pieces, root_), made,
                         missing, all);
    built = pieces.buildings;
  }
  generator.build_ms = _Milliseconds(start);

  generator.vertex_count = region.mesh.size();
  generator.instance_count =
      objects->placements.size() + creatures.size() + built;
  if (result.terrain_mesh)
    meshes_[volume] = std::move(result.terrain_mesh);

  Logger::getInstance().Log(
      LogLevel::Info, "[ProcWorld] " + generator.content_path + ": " +
                          std::to_string(generator.vertex_count) +
                          " vertices, " +
                          std::to_string(generator.instance_count) +
                          " objects, " +
                          std::to_string(generator.build_ms) + " ms");
}

// Whether two cells of one face overlap (either holds the other)
static bool _Overlap(const Worldgen::PlanetCell& a,
                     const Worldgen::PlanetCell& b) {
  if (a.face != b.face)
    return false;
  const int level = std::max(a.level, b.level);
  return a.i >> (level - a.level) == b.i >> (level - b.level) &&
         a.j >> (level - a.level) == b.j >> (level - b.level);
}

static Worldgen::PlanetCell _CellOf(uint64_t key) {
  return {static_cast<int>(key >> 60),
          static_cast<int>(key >> 26 & 0x3ffffff),
          static_cast<int>(key & 0x3ffffff),
          static_cast<int>(key >> 52 & 0xff)};
}

// Makes the entities fade in over `seconds` (0: they show at once)
static void _FadeIn(ECS& ecs, const std::vector<Entity>& entities,
                    float seconds) {
  if (seconds <= 0.0f)
    return;
  for (const Entity entity : entities)
    ecs.Reg().emplace_or_replace<FadeComponent>(entity, 0.0f, 1.0f, seconds,
                                                false);
}

// Fades the entity out from where it is over `seconds`, then destroys it
// (0: at once)
static void _FadeOut(ECS& ecs, Entity entity, float seconds) {
  if (!ecs.Reg().valid(entity))
    return;
  if (seconds <= 0.0f) {
    ecs.DestroyEntity(entity);
    return;
  }
  const auto* fade = ecs.Reg().try_get<FadeComponent>(entity);
  ecs.Reg().emplace_or_replace<FadeComponent>(
      entity, fade ? fade->visibility_ : 1.0f, 0.0f, seconds, true);
}

// Fades a stage's entity in or out as its stage is on or off; one already
// fading out to go is left to it
static void _ShowStage(ECS& ecs, Entity entity, bool shown, float seconds) {
  if (!ecs.Reg().valid(entity))
    return;
  const auto* fade = ecs.Reg().try_get<FadeComponent>(entity);
  if (fade && fade->destroy_when_hidden_)
    return;
  const float target = shown ? 1.0f : 0.0f;
  if (fade ? fade->target_ == target : shown)
    return;
  ecs.Reg().emplace_or_replace<FadeComponent>(
      entity, fade ? fade->visibility_ : 1.0f, target, seconds, false);
}

// Whether the entity has finished fading in
static bool _Shown(ECS& ecs, Entity entity) {
  const auto* fade = ecs.Reg().try_get<FadeComponent>(entity);
  return !fade || fade->visibility_ >= 1.0f;
}

// A project file's JSON; null when it can't be read
static nlohmann::json _ReadJson(const std::filesystem::path& root,
                                const std::string& path) {
  std::ifstream file(root / path);
  return file ? nlohmann::json::parse(file, nullptr, false) : nlohmann::json();
}

const LevelBands::Mask* Subsystem::LevelMask(
    const TerrainStage& terrain, PlanetState& state, float nearest,
    float sea_level,
    const std::function<bool(const LevelBands::Gate&)>& holds) const {
  const std::filesystem::path& root = root_;
  if (state.read_ladder != terrain.ladder ||
      state.read_bands != terrain.bands ||
      state.level_revision != LevelBands::Revision()) {
    state.read_ladder = terrain.ladder;
    state.read_bands = terrain.bands;
    state.level_revision = LevelBands::Revision();
    state.ladder = {};
    state.bands = {};
    state.masks.clear();
    state.band = -1;
    if (!terrain.ladder.empty())
      LevelBands::Read(_ReadJson(root, terrain.ladder), state.ladder);
    if (!terrain.bands.empty())
      LevelBands::Read(_ReadJson(root, terrain.bands), state.bands);
    for (const LevelBands::Band& band : state.bands.bands)
      if (!band.mask.empty() && !state.masks.count(band.mask))
        LevelBands::Read(_ReadJson(root, band.mask), state.masks[band.mask]);
  }
  if (terrain.bands.empty())
    return nullptr;
  const float radius = state.content->radius;
  float measure = nearest;
  switch (state.bands.measure) {
    case LevelBands::Measure::AltitudeAboveSea:
      measure = nearest - radius - sea_level;
      break;
    case LevelBands::Measure::AltitudeAboveRadius:
      measure = nearest - radius;
      break;
    case LevelBands::Measure::DistanceToCentre:
      break;
  }
  const int was = state.band;
  state.band = LevelBands::Select(state.bands, state.band, measure, holds);
  if (state.band != was)
    Logger::getInstance().Log(
        LogLevel::Info,
        "[ProcWorld] " + terrain.bands + ": band " +
            (state.band < 0 ? std::string("none")
                            : state.bands.bands[state.band].name) +
            " at " + std::to_string(static_cast<int>(measure)) +
            " (viewer " + std::to_string(static_cast<int>(nearest)) +
            " from the centre, radius " +
            std::to_string(static_cast<int>(radius)) + ", sea level " +
            std::to_string(static_cast<int>(sea_level)) + ")");
  static const LevelBands::Mask none;
  if (state.band < 0)
    return &none;
  const auto mask = state.masks.find(state.bands.bands[state.band].mask);
  return mask != state.masks.end() ? &mask->second : &none;
}

// The planet's regions form a quadtree per cube face: a region splits while
// the viewer is near it, and the leaves are the regions wanted. They build on
// worker threads, nearest first; a region stays until the regions replacing
// it are loaded, so no holes show.
// TODO: floating origin; positions are planet-relative floats
void Subsystem::Stream(Entity volume, PlanetGenerator& generator,
                       PlanetState& state, bool reload,
                       std::shared_ptr<const PCG::EditLayer> edits) {
  auto& ecs = ECS::Main();
  // A changed edit layer remakes the object cells whose edits changed
  // (below); one naming an object not loaded yet reloads
  std::shared_ptr<const PCG::EditLayer> previous_edits;
  bool edits_changed = false;
  if (!reload && edits != state.edits) {
    if (edits && state.edit_objects)
      for (const std::string& object : edits->Objects("objects"))
        reload |= !state.edit_objects->count(object);
    if (!reload) {
      previous_edits = std::exchange(state.edits, edits);
      edits_changed = true;
    }
  }
  // A reloaded archetype (its descriptor saved) reloads the planet's objects
  auto& procmodels = EngineContext::PCG().GetProcModel();
  if (!reload && state.draw_version != procmodels.DrawVersion()) {
    static constexpr std::string_view prefix = "procmodel:";
    for (const auto& [id, archetype] : state.archetypes)
      reload |= archetype && archetype != procmodels.LoadedArchetype(
                                              (root_ / id.substr(prefix.size()))
                                                  .string());
  }
  if (reload) {
    Clear(volume);
    generator.error.clear();
    state.edits = std::move(edits);

    // The planet itself, from its own content: its terrain settings and tile
    // colours replace the region content's and the look's
    state.tile_colours = {};
    state.archetypes.clear();  // reloaded with the content
    state.textures = {};
    state.buildings = nullptr;
    state.water_states = nullptr;
    state.water_waves = nullptr;
    state.sea = entt::null;  // destroyed by Clear
    state.ground_job = {};  // a job still running finishes unread
    state.sky = entt::null;
    state.weather = entt::null;  // destroyed by Clear
    ReleaseFar(state);
    state.far_terrain = entt::null;  // destroyed by Clear
    ReleaseFarSky(state);
    state.cloud_shell = state.cloud_shade = state.atmosphere_shell =
        entt::null;  // destroyed by Clear
    state.clouds.reset();
    state.atmosphere = false;
    state.night_hue.reset();
    state.weather_shading.reset();
    state.extreme_colours.reset();
    state.storm_clouds = {};
    state.fog_sets.reset();
    state.cloud_layer.reset();
    state.space_fog_heights.reset();
    state.extreme_weather = false;
    state.haze.reset();
    state.sky_day.reset();
    state.sky_dusk.reset();
    state.sky_night.reset();
    state.cloud_cover = {};
    generator.water_state = generator.water_state_from = -1;
    state.weather_events = {.never = true};
    state.weather_event_kinds = {};
    state.weather_seed = generator.seed;
    generator.planet_tile_colours = 0;
    generator.planet_terrain = false;
    generator.planet_radius = 0.0f;
    Worldgen::PlanetContent planet;
    Worldgen::Planet built;
    if (!generator.planet_path.empty() &&
        _LoadContent(root_, generator.planet_path, planet, generator.error)) {
      Worldgen::PlanetInput input;
      input.seed = generator.seed;
      input.biome = generator.biome;
      input.subtype = generator.subtype;
      input.size = generator.size;
      input.atmosphere_variant = generator.atmosphere_variant;
      input.terrain_variant = generator.terrain_variant;
      built = Worldgen::BuildPlanet(planet, input);
      state.textures.seed = generator.seed;
      state.textures.palettes = built.palettes;
      if (!planet.palettes.lists.empty())
        state.night_hue = Worldgen::LookupColour(
            planet.palettes, {generator.biome, generator.subtype}, 0, 0);
      if (built.weather.weather >= 0 &&
          built.weather.weather < (int)planet.weather_types.size())
      {
        state.weather_shading =
            planet.weather_types[built.weather.weather].sky_shading;
        state.extreme_weather = built.weather.extreme == 1;
        if (built.weather.extreme == 1)
          state.extreme_colours =
              planet.weather_types[built.weather.weather].extreme_colours;
      }
      state.fog_sets = built.fog;
      state.cloud_layer = built.cloud_layer;
      state.space_fog_heights = built.space_fog_heights;
      state.storm_clouds = planet.storm_clouds;
      generator.planet_terrain = !planet.terrain_types.empty();
      generator.planet_radius = built.radius;
      state.haze = built.haze;
      state.sky_day = built.sky_day;
      state.sky_dusk = built.sky_dusk;
      state.sky_night = built.sky_night;
      state.weather_events = built.weather_events;
      state.weather_event_kinds = built.weather_event_kinds;
      if (!planet.water_states.weights[0].empty() ||
          !planet.water_states.weights[1].empty() ||
          !planet.water_states.fallback[0].empty() ||
          !planet.water_states.fallback[1].empty())
        state.water_states = std::make_shared<Worldgen::WaterStateRules>(
            planet.water_states);
      for (int i = 0; i < TerrainMaterialData::tile_count; ++i) {
        const Worldgen::Colour& c = built.tile_colours[i];
        if (c.a > 0.0f) {
          state.tile_colours[i] = glm::vec4(c.r, c.g, c.b, 1.0f);
          ++generator.planet_tile_colours;
        }
      }
    }

    auto content = std::make_shared<Worldgen::RegionContent>();
    if (_LoadContent(root_, generator.content_path, *content,
                     generator.error)) {
      if (generator.planet_terrain)
        content->terrain = built.terrain;
      if (generator.planet_radius > 0.0f)
        content->radius = generator.planet_radius;
      // Its sea's waves, and the sea itself while it is active (made when
      // it turns active otherwise); the ground grid made again, the terrain
      // may have changed
      if (content->terrain.sea_level > 0.0f &&
          !planet.water_waves.states.empty())
        state.water_waves =
            std::make_shared<Worldgen::WaterWaveSettings>(planet.water_waves);
      ecs.Reg().remove<HeightGridComponent>(volume);
      MakeSea(volume, generator, state, *content);
      // Its look from far: the height cube, its sea level and water colour
      if (content->radius > 0.0f) {
        state.height_cube_job = Jobs::Submit(
            [terrain = content->terrain, radius = content->radius] {
              return HeightCube(terrain, radius);
            });
        state.far_data.radius = content->radius;
        state.far_data.liquid_level = content->terrain.sea_level;
        state.far_data.height_scale = HeightCubeScale(content->terrain);
        state.far_data.liquid_colour = generator.sea.water.look.colour;
      }
      // Its weather, following an event schedule beside it (_SetWeather)
      {
        auto [weather, weather_transform] =
            ecs.CreateEntity("Weather", volume);
        ecs.Add<ProceduralInstanceComponent>(weather, volume, "weather");
        ecs.Add<EventScheduleComponent>(weather);
        ecs.Add<WeatherComponent>(weather).schedule_ = LinkTo(ecs, weather);
        state.weather = weather;
      }
      // Its sky; the content's cloud cover when it has cloud ranges
      // Made inactive too, so it can be edited from anywhere; the renderer
      // draws only the nearest sky
      if (content->radius > 0.0f) {
        auto [sky, transform] = ecs.CreateEntity("Sky", volume);
        ecs.Add<ProceduralInstanceComponent>(sky, volume, "sky");
        ecs.Add<SkyAtmosphereComponent>(sky);
        ecs.Add<VolumetricCloudComponent>(sky);
        ecs.Add<HeightFogComponent>(sky);
        state.sky = sky;
        state.sky_radius = content->radius;
        state.sky_cover =
            planet.clouds_max == Worldgen::Clouds{}
                ? -1.0f
                : std::clamp(built.clouds.coverage1, 0.0f, 1.0f);
        if (!(planet.clouds_max == Worldgen::Clouds{}))
          state.clouds = built.clouds;
        state.atmosphere = built.weather.atmosphere != 0;
      }
      if (planet.buildings.active) {
        content->buildings = built.buildings;
        content->buildings.radius = content->radius;  // the terrain's
        state.buildings = std::make_shared<BuildingLibrary>(
            planet.building_styles, root_);
      }
      // The planet's object kinds; one that doesn't load is left out (and
      // logged)
      for (const std::string& path : generator.objects.assets) {
        Worldgen::RegionObject object;
        std::string error;
        if (_LoadContent(root_, path, object, error))
          content->objects.push_back(std::move(object));
      }
      auto herds = std::make_shared<Worldgen::RegionContent>(*content);
      herds->objects.clear();
      // A planet with an ecosystem replaces the region content's herds with
      // its filled roles
      // TODO: air, water and cave roles; only ground herds walk the navmesh
      if (!planet.creatures.tables.empty()) {
        herds->herds.clear();
        herds->herd_sizes.clear();
        herds->herd_ids.clear();
        herds->herd_seeds.clear();
        for (const Worldgen::PlanetHerd& herd : built.herds) {
          if (herd.domain != 0)
            continue;
          const Worldgen::CreatureKind& kind =
              planet.creatures.creatures[herd.creature];
          herds->herds.push_back(herd.spawn);
          herds->herd_sizes.push_back(kind.size);
          herds->herd_ids.push_back(kind.id);
          herds->herd_seeds.push_back(herd.seed);
        }
      }
      state.herd_content = std::move(herds);
      content->herds.clear();
      // The objects' content keeps the buildings, which objects keep clear of
      auto objects = std::make_shared<Worldgen::RegionContent>(*content);
      content->objects.clear();
      // Their procmodels load here, on the main thread, so the workers can
      // generate the instances
      static constexpr std::string_view prefix = "procmodel:";
      const auto load = [&](const std::string& id) {
        if (id.rfind(prefix, 0) != 0 || state.archetypes.count(id))
          return;
        state.archetypes[id] =
            EngineContext::PCG().GetProcModel().Archetype(
                (root_ / id.substr(prefix.size())).string());
      };
      // The objects the edits name, after the planet's own: no rule places
      // them. One that doesn't load is left out (and logged)
      auto instancing = std::shared_ptr<Worldgen::RegionContent>(objects);
      auto edit_objects = std::make_shared<std::unordered_map<std::string, int>>();
      if (state.edits)
        for (const std::string& path : state.edits->Objects("objects")) {
          Worldgen::RegionObject object;
          std::string error;
          if (!_LoadContent(root_, path, object, error))
            continue;
          if (instancing == objects)
            instancing = std::make_shared<Worldgen::RegionContent>(*objects);
          (*edit_objects)[path] = static_cast<int>(instancing->objects.size());
          instancing->objects.push_back(std::move(object));
        }
      for (const auto& object : instancing->objects)
        load(object.id);
      // The levels of the objects, the edits' too
      state.object_levels.clear();
      for (const Worldgen::RegionObject& object : instancing->objects)
        for (int level = 0; level <= 9; ++level) {
          if (object.placement_size != 32 << level)
            continue;
          auto found = std::find_if(
              state.object_levels.begin(), state.object_levels.end(),
              [&](const auto& objects) { return objects.level == level; });
          if (found == state.object_levels.end())
            found = state.object_levels.insert(found, {level, 0.0f});
          const bool limited = object.spawn.fade_end > object.spawn.fade_start;
          found->reach = std::max(
              found->reach, limited ? object.spawn.fade_end
                                    : std::numeric_limits<float>::infinity());
        }
      for (const std::string& id : state.herd_content->herd_ids)
        load(id);
      state.content = std::move(content);
      state.object_content = std::move(objects);
      state.instance_content = std::move(instancing);
      state.edit_objects = std::move(edit_objects);
      state.draw_version = UINT64_MAX;  // imposters looked up below
    } else {
      state.content = state.herd_content = state.object_content =
          state.instance_content = nullptr;
      state.edit_objects = nullptr;
    }
  }
  // A stage that is off shows nothing of what it keeps; the sky and the
  // far terrain are there inactive too
  const float fade = generator.fade_time;
  // The sea is a grid round the viewer covering the half of the planet below
  // them: drawn only while the planet streams, the far terrain's liquid
  // showing it from far
  _ShowStage(ecs, state.sea, generator.sea.enabled && state.active, fade);
  _ShowStage(ecs, state.sky, generator.sky.enabled, fade);
  _ShowStage(ecs, state.far_terrain, generator.far_terrain.enabled, fade);
  _ShowStage(ecs, state.cloud_shell,
             generator.far_sky.enabled && generator.far_sky.clouds, fade);
  _ShowStage(ecs, state.cloud_shade,
             generator.far_sky.enabled && generator.far_sky.clouds &&
                 generator.far_sky.cloud.shade > 0.0f,
             fade);
  _ShowStage(ecs, state.atmosphere_shell,
             generator.far_sky.enabled && generator.far_sky.atmosphere, fade);
  if (ecs.Reg().valid(state.weather)) {
    const nlohmann::json* overrides = nullptr;
    if (state.edits)
      if (const auto it = state.edits->settings_.find("weather");
          it != state.edits->settings_.end())
        overrides = &it->second;
    _SetWeather(ecs, state.weather, generator.weather, state.weather_events,
                state.weather_event_kinds, state.weather_seed, overrides);
  }
  if (ecs.Reg().valid(state.sky)) {
    const nlohmann::json* overrides = nullptr;
    if (state.edits)
      if (const auto it = state.edits->settings_.find("sky");
          it != state.edits->settings_.end())
        overrides = &it->second;
    // The layer takes the cover the far shell does (the game's one cover,
    // stepped over time in FarSky), else the content's fixed one
    _SetSky(ecs, state.sky, state.weather, generator.sky, state.sky_radius,
            state.far_data.liquid_level,
            state.clouds ? state.cloud_cover.cover : state.sky_cover,
            state.cloud_layer ? &*state.cloud_layer : nullptr,
            state.space_fog_heights ? &*state.space_fog_heights : nullptr,
            overrides);
  }
  if (!state.content || !state.active) {
    generator.loaded_regions = generator.queued_regions =
        generator.building_regions = 0;
    return;
  }

  // The object kinds' imposters bake over the frames before the cells need
  // them. Draw-settings edits remake them: the cells are made again, each old
  // one going as its new one is made
  if (state.draw_version != procmodels.DrawVersion()) {
    if (state.draw_version != UINT64_MAX)
      for (auto& [key, cell] : state.placements) {
        if (auto old = state.old_placements.find(key);
            old != state.old_placements.end())
          _FadeOut(ecs, old->second.entity, generator.fade_time);
        state.old_placements[key] = cell;
      }
    state.placements.clear();
    state.draw_version = procmodels.DrawVersion();
    state.object_archetypes.clear();
    static constexpr std::string_view prefix = "procmodel:";
    if (state.instance_content)
      for (const auto& object : state.instance_content->objects) {
        const auto archetype = state.archetypes.find(object.id);
        if (archetype == state.archetypes.end() ||
            procmodels.Imposter(
                (root_ / object.id.substr(prefix.size())).string(),
                &state.textures))
          continue;
        state.object_archetypes.insert(*archetype);
      }
  }
  // A region's buildings, made again from the edits now within the frame
  // budget (one still being made gives way to it)
  const auto remake_buildings = [&](uint64_t key, const LoadedRegion& loaded,
                                    const RegionInstancer::BuildingPieces&
                                        pieces) {
    std::erase_if(state.building_making,
                  [&](const PlanetState::BuildingWork& work) {
                    if (work.key != key)
                      return false;
                    for (const Entity entity : work.made)
                      if (ecs.Reg().valid(entity))
                        ecs.DestroyEntity(entity);
                    return true;
                  });
    state.building_making.push_back(
        {key, loaded.entity,
         RegionInstancer::StartBuildings(pieces, root_, &state.textures,
                                         "buildings"),
         {},
         pieces.orphan_edits});
  };
  const auto gather_buildings = [&](const LoadedRegion& loaded) {
    Worldgen::Region region;
    region.buildings = loaded.buildings;
    for (int k = 0; k < 3; ++k)
      region.origin[k] = loaded.origin[k];
    return RegionInstancer::GatherBuildings(region, *state.buildings, root_,
                                            state.edits.get());
  };
  // Herd cells whose edits changed are made again, each old one kept until
  // its new one is made
  if (edits_changed)
    for (auto it = state.herds.begin(); it != state.herds.end();) {
      const PCG::CellEdits* before =
          previous_edits ? previous_edits->Find("herds", it->first) : nullptr;
      const PCG::CellEdits* after =
          state.edits ? state.edits->Find("herds", it->first) : nullptr;
      if (before == after || (before && after && *before == *after)) {
        ++it;
        continue;
      }
      if (auto old = state.old_herds.find(it->first);
          old != state.old_herds.end())
        _FadeOut(ecs, old->second, 0.0f);
      state.old_herds[it->first] = it->second.entity;
      it = state.herds.erase(it);
    }
  // Regions with a building whose edits changed make their buildings again
  if (edits_changed && state.buildings)
    for (auto& [key, loaded] : state.regions) {
      const auto changed = [&](const Worldgen::RegionBuilding& building) {
        const PCG::CellEdits* before =
            previous_edits ? previous_edits->Find("buildings", building.seed)
                           : nullptr;
        const PCG::CellEdits* after =
            state.edits ? state.edits->Find("buildings", building.seed)
                        : nullptr;
        return before != after && (!before || !after || *before != *after);
      };
      if (loaded.has_buildings &&
          std::any_of(loaded.buildings.begin(), loaded.buildings.end(),
                      changed))
        remake_buildings(key, loaded, gather_buildings(loaded));
    }
  // Cells whose edits changed are made again, each old one kept until its
  // new one is made
  if (edits_changed)
    for (auto it = state.placements.begin(); it != state.placements.end();) {
      const PCG::CellEdits* before =
          previous_edits ? previous_edits->Find("objects", it->first) : nullptr;
      const PCG::CellEdits* after =
          state.edits ? state.edits->Find("objects", it->first) : nullptr;
      if (before == after || (before && after && *before == *after)) {
        ++it;
        continue;
      }
      if (auto old = state.old_placements.find(it->first);
          old != state.old_placements.end())
        _FadeOut(ecs, old->second.entity, generator.fade_time);
      state.old_placements[it->first] = it->second;
      it = state.placements.erase(it);
    }
  // Fades out the cell's old one, if any
  const auto retire = [&](uint64_t key) {
    if (const auto old = state.old_placements.find(key);
        old != state.old_placements.end()) {
      _FadeOut(ecs, old->second.entity, generator.fade_time);
      state.old_placements.erase(old);
    }
  };

  const float radius = state.content->radius;
  const TerrainStage& terrain = generator.terrain;
  int finest = std::max(terrain.grid, 0);
  int coarsest = std::clamp(terrain.coarsest_level, finest, 9);
  // The viewers in the planet's space; it loads around each of them
  const glm::mat4 to_planet =
      glm::inverse(ecs.Get<TransformComponent>(volume).model_);
  std::vector<glm::vec3> viewers;
  for (const glm::vec3& position : Viewers::Positions())
    viewers.push_back(to_planet * glm::vec4(position, 1.0f));
  // From the nearest viewer (infinite: none)
  const auto viewer_distance = [&](const glm::vec3& point) {
    float nearest = std::numeric_limits<float>::infinity();
    for (const glm::vec3& viewer : viewers)
      nearest = std::min(nearest, glm::distance(viewer, point));
    return nearest;
  };

  // From the nearest viewer to a cell's centre on the surface
  const auto distance_to = [&](const Worldgen::PlanetCell& cell) {
    int centre[3];
    Worldgen::PlanetGrid::CellCentre(cell, radius, centre);
    return viewer_distance(
        glm::normalize(glm::vec3(centre[0], centre[1], centre[2])) * radius);
  };

  // The levels that stream: the band's mask (LevelBands), within the stage's
  // finest and coarsest; null: no band set, every level between
  const LevelBands::Mask* mask = LevelMask(terrain, state, [&] {
    float nearest = std::numeric_limits<float>::infinity();
    for (const glm::vec3& viewer : viewers)
      nearest = std::min(nearest, glm::length(viewer));
    return nearest;
  }(), state.content->terrain.sea_level, [&](const LevelBands::Gate& gate) {
    // Ready: the regions of the level wanted last update are all loaded and
    // shown; Idle: none of the level is loaded
    int loaded = 0;
    for (const auto& [key, region] : state.regions)
      if (_CellOf(key).level == gate.level &&
          (gate.kind == LevelBands::Gate::Kind::Idle ||
           _Shown(ecs, region.entity)))
        ++loaded;
    if (gate.kind == LevelBands::Gate::Kind::Idle)
      return loaded == 0;
    const int wanted_before =
        gate.level >= 0 &&
                gate.level < static_cast<int>(state.wanted_per_level.size())
            ? state.wanted_per_level[gate.level]
            : 0;
    return wanted_before > 0 && loaded >= wanted_before;
  });
  if (mask) {
    finest = std::max(finest, mask->Finest());
    coarsest = std::min(coarsest, mask->Coarsest());
  }
  const bool rings = terrain.selection == TerrainStage::Selection::Rings;
  const auto streamed = [&](int level) {
    return level >= finest && level <= coarsest &&
           (!mask || mask->Streamed(level));
  };
  // Rings: how far a level's cells load (its ladder reach in its widths;
  // none: it doesn't), and the farthest any finer streamed level loads
  const bool square = state.ladder.shape == LevelBands::Ladder::Shape::Square;
  const auto square_count = [&](int level) {
    const auto& reach = state.ladder.reach;
    return level < static_cast<int>(reach.size())
               ? LevelBands::SquareCount(state.ladder, reach[level])
               : 0;
  };
  const auto ring = [&](int level) {
    const auto& reach = state.ladder.reach;
    if (level >= static_cast<int>(reach.size()))
      return 0.0f;
    const float width = static_cast<float>(32 << level);
    // Square: past its outermost ring's corner cells (a face's cells are
    // smallest on the sphere at its middle)
    if (square)
      return square_count(level) > 0
                 ? (LevelBands::SquareRings(square_count(level)) + 1.0f) *
                       width * terrain.cell_margin
                 : 0.0f;
    return reach[level] * width;
  };
  std::array<float, 11> finer_ring{};
  for (int level = 1; level <= 10; ++level)
    finer_ring[level] =
        std::max(finer_ring[level - 1], streamed(level - 1) ? ring(level - 1)
                                                            : 0.0f);

  // The regions around the viewers, with their distance: Split's leaves, or
  // each streamed level's ring (nested: finer rings hide what they cover)
  struct Wanted {
    Worldgen::PlanetCell cell;
    float distance;
  };
  std::vector<Wanted> wanted;
  // Rings centred on the ground below the viewers: from the nearest such
  // point to a cell's centre on the surface
  std::vector<glm::vec3> grounds;
  for (const glm::vec3& viewer : viewers)
    if (glm::length(viewer) > 0.0f)
      grounds.push_back(glm::normalize(viewer) * radius);
  // Square: within the count of the cells nearest the cell below a viewer,
  // in the cell's face's coordinates (the viewer's ground projected onto that
  // face's plane, so the order runs on past a face's edge)
  // TODO: past an edge the plane stretches, so fewer cells load there than
  // a grid turned onto the next face would give
  const auto in_square = [&](const Worldgen::PlanetCell& cell) {
    const int count = square_count(cell.level);
    const int axis = cell.face / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
    const float sign = cell.face % 2 ? -1.0f : 1.0f;
    const float size = static_cast<float>(32 << cell.level);
    const float half = static_cast<float>(static_cast<int>(radius));
    for (const glm::vec3& ground : grounds) {
      if (ground[axis] * sign <= 0.0f)
        continue;
      const float scale = half / std::abs(ground[axis]);
      const int i = static_cast<int>(std::floor((ground[u] * scale + half) / size));
      const int j = static_cast<int>(std::floor((ground[v] * scale + half) / size));
      if (LevelBands::SquareOrder(cell.i - i, cell.j - j) < count)
        return true;
    }
    return false;
  };
  const auto ring_distance = [&](const Worldgen::PlanetCell& cell,
                                 float distance) {
    if (!square && state.ladder.centre != LevelBands::Ladder::Centre::Ground)
      return distance;
    int centre[3];
    Worldgen::PlanetGrid::CellCentre(cell, radius, centre);
    const glm::vec3 point =
        glm::normalize(glm::vec3(centre[0], centre[1], centre[2])) * radius;
    float nearest = std::numeric_limits<float>::infinity();
    for (const glm::vec3& ground : grounds)
      nearest = std::min(nearest, glm::distance(ground, point));
    return nearest;
  };
  std::function<void(const Worldgen::PlanetCell&)> visit =
      [&](const Worldgen::PlanetCell& cell) {
        const float distance = distance_to(cell);
        const float width = static_cast<float>(32 << cell.level);
        // Rings' distances are from their centre, the generation radius too
        const float reach_distance =
            rings ? ring_distance(cell, distance) : distance;
        // How far its ground may lie from its centre: its width; cells
        // coarser than any streamed level (only walked through) are large
        // enough for their centre to sit off their middle, so more
        const float extent =
            cell.level > coarsest ? terrain.cell_margin * width : width;
        if (terrain.generation_radius > 0.0f &&
            reach_distance - extent > terrain.generation_radius)
          return;
        if (rings) {
          if (streamed(cell.level) && reach_distance <= ring(cell.level) &&
              (!square || in_square(cell)))
            wanted.push_back({cell, distance});
          if (cell.level <= finest ||
              reach_distance - extent > finer_ring[cell.level])
            return;
        } else if (cell.level <= finest ||
                   distance >= terrain.split_distance * width) {
          wanted.push_back({cell, distance});
          return;
        }
        const int cells =
            Worldgen::PlanetGrid::CellsPerSide(radius, cell.level - 1);
        for (int i = cell.i * 2; i < std::min(cell.i * 2 + 2, cells); i++)
          for (int j = cell.j * 2; j < std::min(cell.j * 2 + 2, cells); j++)
            visit({cell.face, i, j, cell.level - 1});
      };
  // Rings start from cells coarser than any streamed level (a few per face),
  // so the walk skips whole parts of the planet beyond the rings rather than
  // testing each of their coarsest cells (about 390k on a real-size planet).
  // Split wants every coarsest cell, so it starts there
  if (finest <= coarsest) {
    Diagnostics::ScopedSection selection("Region selection");
    int top = coarsest;
    if (rings)
      while (top < 10 && Worldgen::PlanetGrid::CellsPerSide(radius, top) >
                             terrain.walk_root_cells)
        ++top;
    const int roots = Worldgen::PlanetGrid::CellsPerSide(radius, top);
    for (int face = 0; face < 6; face++)
      for (int i = 0; i < roots; i++)
        for (int j = 0; j < roots; j++)
          visit({face, i, j, top});
  }
  std::unordered_map<uint64_t, bool> is_wanted;
  state.wanted_per_level.assign(10, 0);
  for (const Wanted& w : wanted) {
    is_wanted[_CellKey(w.cell)] = true;
    ++state.wanted_per_level[std::clamp(w.cell.level, 0, 9)];
  }

  // The herd-level cells over the wanted regions that fine or finer (coarser
  // ones are too far for creatures), within the stage's radius
  const HerdStage& herds = generator.herds;
  const int herd_level = herds.grid;
  std::unordered_map<uint64_t, Worldgen::PlanetCell> herd_cells;
  if (herds.enabled && herd_level >= 0 && state.herd_content &&
      !state.herd_content->herds.empty())
    for (const Wanted& w : wanted)
      if (w.cell.level <= herd_level &&
          (herds.generation_radius <= 0.0f ||
           w.distance <= herds.generation_radius)) {
        const int shift = herd_level - w.cell.level;
        const Worldgen::PlanetCell cell{w.cell.face, w.cell.i >> shift,
                                        w.cell.j >> shift, herd_level};
        herd_cells.emplace(_CellKey(cell), cell);
      }
  // Off, it keeps (hidden) those it has
  if (!herds.enabled)
    for (const auto& entry : state.herds)
      herd_cells.emplace(entry.first, _CellOf(entry.first));
  // Old cells go once their new one is made, or no longer wanted
  std::erase_if(state.old_herds, [&](const auto& entry) {
    if (herd_cells.count(entry.first))
      return false;
    _FadeOut(ecs, entry.second, generator.fade_time);
    return true;
  });
  state.herd_building.Finish([&](uint64_t key, RegionBuild build) {
    const Worldgen::Region& region = build.region;
    if (herd_cells.count(key)) {
      const Worldgen::PlanetCell cell = _CellOf(key);
      auto [entity, transform] = ecs.CreateEntity(
          "Herds " + std::to_string(cell.face) + "/" +
              std::to_string(cell.level) + "/" + std::to_string(cell.i) + "/" +
              std::to_string(cell.j),
          volume);
      transform.position_ =
          glm::vec3(region.origin[0], region.origin[1], region.origin[2]);
      ecs.Add<ProceduralInstanceComponent>(entity, volume, "herds");
      ecs.Add<HerdComponent>(entity).settings_ = herds.creatures;
      PlanetState::HerdCell& made = state.herds[key];
      made.entity = entity;
      const auto herd_build = RegionInstancer::StartHerds(
          ecs, region, *state.herd_content, entity, root_, &state.textures,
          &build.objects, "herds", key,
          state.edits ? state.edits->Find("herds", key) : nullptr);
      made.orphan_edits = herd_build->orphans;
      // Its creatures made within the frame budget; one made again for its
      // edits hidden until it replaces its old one at once
      const bool replacing = state.old_herds.count(key) > 0;
      if (replacing)
        ecs.Reg().emplace_or_replace<FadeComponent>(entity, 0.0f, 0.0f, 1.0f,
                                                    false);
      else
        _FadeIn(ecs, {entity}, generator.fade_time);
      state.herd_making.push_back({key, entity, herd_build, replacing});
    }
  });
  std::erase_if(state.herds, [&](auto& entry) {
    if (herd_cells.count(entry.first)) {
      if (auto* herd = ecs.Reg().try_get<HerdComponent>(entry.second.entity))
        herd->settings_ = herds.creatures;
      return false;
    }
    _FadeOut(ecs, entry.second.entity, generator.fade_time);
    return true;
  });

  // The cells of each object level within its kinds' reach, whatever the
  // terrain's detail there (their regions are built apart): their objects
  // fade out by distance before the cells go. A level without a reach places
  // as far as the terrain is that fine
  struct Placement {
    Worldgen::PlanetCell cell;
    float distance;
  };
  std::unordered_map<uint64_t, Placement> placement_cells;
  const auto place = [&](const Worldgen::PlanetCell& cell, float distance) {
    auto [it, added] =
        placement_cells.try_emplace(_CellKey(cell), Placement{cell, distance});
    it->second.distance = std::min(it->second.distance, distance);
  };
  // The farthest an object of the level draws (infinite: no limit), within
  // the stage's radius
  const auto reach_of = [&](int level) {
    for (const auto& objects : state.object_levels)
      if (objects.level == level)
        return generator.objects.generation_radius > 0.0f
                   ? std::min(objects.reach, generator.objects.generation_radius)
                   : objects.reach;
    return 0.0f;
  };
  // A cell's objects lie within this share of its width from its centre
  constexpr float extent = 0.75f;
  // Cells load this many of their widths before their objects' reach, so
  // they're made before the objects can show
  constexpr float lead = 1.0f;
  // Off, it keeps (hidden) those it has
  if (!generator.objects.enabled)
    for (const auto& entry : state.placements) {
      const Worldgen::PlanetCell cell = _CellOf(entry.first);
      place(cell, distance_to(cell));
    }
  else if (state.object_content)
    for (const auto& objects : state.object_levels) {
      const int level = objects.level;
      const bool limited = std::isfinite(reach_of(level));
      const float cell_width = static_cast<float>(32 << level);
      const float reach = reach_of(level) + lead * cell_width;
      for (const Wanted& w : wanted) {
        const float width = static_cast<float>(32 << w.cell.level);
        if (limited && w.distance - extent * width > reach)
          continue;
        if (w.cell.level <= level) {
          const int shift = level - w.cell.level;
          place({w.cell.face, w.cell.i >> shift, w.cell.j >> shift, level},
                w.distance);
          continue;
        }
        if (!limited)
          continue;
        // A coarser leaf: its cells of the level within reach
        const int shift = w.cell.level - level;
        const int cells = Worldgen::PlanetGrid::CellsPerSide(radius, level);
        for (int i = w.cell.i << shift;
             i < std::min((w.cell.i + 1) << shift, cells); ++i)
          for (int j = w.cell.j << shift;
               j < std::min((w.cell.j + 1) << shift, cells); ++j) {
            const Worldgen::PlanetCell cell{w.cell.face, i, j, level};
            const float distance = distance_to(cell);
            if (distance - extent * cell_width <= reach)
              place(cell, distance);
          }
      }
    }
  // The terrain's own regions, while its stage is on: off, it keeps (hidden)
  // those it has
  if (!terrain.enabled) {
    wanted.clear();
    is_wanted.clear();
    for (const auto& entry : state.regions) {
      const Worldgen::PlanetCell cell = _CellOf(entry.first);
      wanted.push_back({cell, distance_to(cell)});
      is_wanted[entry.first] = true;
    }
  }
  // A built region's objects as placements, made a few per frame with the
  // instances its worker generated, keyed in `stage` and `cell`
  const auto start_objects = [&](RegionBuild& build,
                                 const Worldgen::RegionContent& content,
                                 const std::string& stage, uint64_t cell) {
    PointInstancer::Options options;
    options.stage = stage;
    options.cell = cell;
    options.textures = &state.textures;
    return PointInstancer::Start(
        RegionInstancer::ObjectPlacements(
            build.region, content,
            build.tags.empty() ? nullptr : &build.tags),
        std::move(options), std::move(build.objects), root_);
  };
  state.placing.Finish([&](uint64_t key, RegionBuild build) {
    const Worldgen::Region& region = build.region;
    // One built with edits since changed is started again
    if (placement_cells.count(key) &&
        _SameEdits(build.edits, state.edits.get(), key)) {
      const Worldgen::PlanetCell cell = _CellOf(key);
      auto [entity, transform] = ecs.CreateEntity(
          "Objects " + std::to_string(cell.face) + "/" +
              std::to_string(cell.level) + "/" + std::to_string(cell.i) + "/" +
              std::to_string(cell.j),
          volume);
      transform.position_ =
          glm::vec3(region.origin[0], region.origin[1], region.origin[2]);
      ecs.Add<ProceduralInstanceComponent>(entity, volume, "objects");
      PlanetState::ObjectCell& placed = state.placements[key];
      placed.entity = entity;
      placed.orphan_edits = build.orphan_edits;
      glm::vec3 low(std::numeric_limits<float>::max());
      glm::vec3 high(std::numeric_limits<float>::lowest());
      for (const Worldgen::ObjectInstances& kind : region.objects)
        for (const auto& matrix : kind.matrices) {
          const glm::vec3 origin(matrix[12], matrix[13], matrix[14]);
          low = glm::min(low, origin);
          high = glm::max(high, origin);
        }
      if (low.x <= high.x) {
        placed.centre = transform.position_ + 0.5f * (low + high);
        placed.radius = 0.5f * glm::length(high - low);
      }
      // Made a few per frame, with the other regions' objects
      if (!build.region.objects.empty())
        state.making.push_back(
            {entity, start_objects(build, *state.instance_content, "objects",
                                   key)});
      else
        retire(key);
    }
  });
  // Those no longer wanted fade out once their objects are all past their
  // reach (the cells' test goes by their centres, roughly), then go
  std::erase_if(state.placements, [&](auto& entry) {
    if (placement_cells.count(entry.first))
      return false;
    const PlanetState::ObjectCell& placed = entry.second;
    const float reach = reach_of(_CellOf(entry.first).level);
    if (placed.radius >= 0.0f && std::isfinite(reach) &&
        viewer_distance(placed.centre) - placed.radius <= reach)
      return false;
    _FadeOut(ecs, placed.entity, generator.fade_time);
    return true;
  });
  for (auto it = state.old_placements.begin();
       it != state.old_placements.end();) {
    if (placement_cells.count(it->first) || state.placements.count(it->first)) {
      ++it;
      continue;
    }
    _FadeOut(ecs, it->second.entity, generator.fade_time);
    it = state.old_placements.erase(it);
  }

  // Within the frame budget: the objects of regions loaded before, then
  // finished builds still wanted (their terrain and buildings; their objects
  // join the queue)
  const FrameBudget::Spend spend;
  const auto start = Clock::now();
  const std::function<bool()> more = FrameBudget::More;
  size_t objects_made = 0;
  // Buildings: those replacing others hidden until done, then swapped
  while (!state.building_making.empty() && more()) {
    auto& work = state.building_making.front();
    const auto loaded = state.regions.find(work.key);
    const bool alive = loaded != state.regions.end() &&
                       loaded->second.entity == work.region &&
                       ecs.Reg().valid(work.region);
    bool done = true;
    if (alive) {
      Diagnostics::ScopedSection section("Buildings");
      std::vector<Entity> made;
      std::vector<std::string> missing;
      done = PointInstancer::Make(ecs, work.region, *work.build, made, missing,
                                  more);
      const bool replacing = !loaded->second.building_entities.empty();
      for (const Entity building : made) {
        ecs.Get<ProceduralInstanceComponent>(building).stage_ = "buildings";
        if (replacing)
          ecs.Reg().emplace_or_replace<FadeComponent>(building, 0.0f, 0.0f,
                                                      1.0f, false);
      }
      if (!replacing)
        _FadeIn(ecs, made, generator.fade_time);
      work.made.insert(work.made.end(), made.begin(), made.end());
    }
    if (!done)
      break;
    if (alive) {
      LoadedRegion& region = loaded->second;
      if (!region.building_entities.empty()) {
        for (const Entity entity : region.building_entities)
          if (ecs.Reg().valid(entity))
            ecs.DestroyEntity(entity);
        for (const Entity building : work.made)
          if (ecs.Reg().valid(building))
            ecs.Reg().remove<FadeComponent>(building);
      }
      region.building_entities = std::move(work.made);
      region.orphan_edits = work.orphan_edits;
    }
    state.building_making.pop_front();
  }
  // Creatures, spread as they are made
  while (!state.herd_making.empty() && more()) {
    auto& work = state.herd_making.front();
    const auto cell = state.herds.find(work.key);
    const bool alive = cell != state.herds.end() &&
                       cell->second.entity == work.entity &&
                       ecs.Reg().valid(work.entity);
    bool done = true;
    if (alive) {
      std::vector<Entity> made;
      done = RegionInstancer::MakeHerds(ecs, work.entity, *work.herds, made,
                                        more);
      if (!work.replacing)
        _FadeIn(ecs, made, generator.fade_time);
    }
    if (!done)
      break;
    if (alive && work.replacing) {
      ecs.Reg().remove<FadeComponent>(work.entity);
      if (const auto old = state.old_herds.find(work.key);
          old != state.old_herds.end() && old->second != work.entity) {
        _FadeOut(ecs, old->second, 0.0f);
        state.old_herds.erase(old);
      }
    }
    state.herd_making.pop_front();
  }
  while (!state.making.empty() && more()) {
    auto& work = state.making.front();
    const size_t before = work.objects->made;
    std::vector<Entity> made;
    std::vector<std::string> missing;
    bool done = true;
    if (ecs.Reg().valid(work.region)) {
      Diagnostics::ScopedSection section("Objects");
      done = PointInstancer::Make(ecs, work.region, *work.objects, made,
                                  missing, more);
    }
    _FadeIn(ecs, made, generator.fade_time);
    objects_made += work.objects->made - before;
    if (done) {
      // A cell made again replaces its old one now its objects show
      for (const auto& [key, old] : state.old_placements)
        if (const auto now = state.placements.find(key);
            now != state.placements.end() && now->second.entity == work.region) {
          retire(key);
          break;
        }
      state.making.pop_front();
    }
  }
  // The slowest region made, for the warning below
  float slowest_ms = 0.0f;
  Worldgen::PlanetCell slowest{};
  const auto make_region = [&](uint64_t key, RegionBuild build) {
    const Worldgen::Region& region = build.region;
    const Worldgen::PlanetCell cell = _CellOf(key);
    if (is_wanted.count(key)) {
      const auto region_start = Clock::now();
      // The terrain's content has no objects: the placement regions place them
      const std::shared_ptr<const Worldgen::RegionContent>& content_of =
          state.content;
      const Worldgen::RegionContent& content = *content_of;
      const std::string name =
          "Region " + std::to_string(cell.face) + "/" +
          std::to_string(cell.level) + "/" + std::to_string(cell.i) + "/" +
          std::to_string(cell.j);
      auto [entity, transform] = ecs.CreateEntity(name, volume);
      transform.position_ =
          glm::vec3(region.origin[0], region.origin[1], region.origin[2]);
      ecs.Add<ProceduralInstanceComponent>(entity, volume, "terrain");
      auto result = RegionInstancer::Instance(
          ecs, region, entity, looks_[volume].material, _SkirtDepth(cell.level),
          &generator.terrain.buffers, build.mesh ? &*build.mesh : nullptr);
      // Its buildings fade in and out with it; gathered with edits since
      // changed, they're gathered again
      LoadedRegion loaded{entity, std::move(result.terrain_mesh)};
      if (build.has_buildings && state.buildings) {
        loaded.has_buildings = true;
        loaded.buildings = region.buildings;
        loaded.origin =
            glm::vec3(region.origin[0], region.origin[1], region.origin[2]);
        remake_buildings(key, loaded,
                         build.layer == state.edits ? build.pieces
                                                    : gather_buildings(loaded));
      }
      _FadeIn(ecs, {entity}, generator.fade_time);
      state.regions[key] = std::move(loaded);
      if (!build.region.objects.empty())
        state.making.push_back(
            {entity, start_objects(build, content, "", 0)});
      if (const float ms = _Milliseconds(region_start); ms > slowest_ms) {
        slowest_ms = ms;
        slowest = cell;
      }
    }
  };
  state.building.Finish(make_region, more);
  // One object or region can still take longer than the budget on its own
  if (const float ms = _Milliseconds(start); ms > 4.0f * FrameBudget::Total())
    Logger::getInstance().Log(
        LogLevel::Warning,
        "[ProcWorld] Region making took " + std::to_string(ms) + " ms (" +
            std::to_string(objects_made) + " objects, " +
            std::to_string(state.making.size()) +
            " regions still making; slowest region " +
            std::to_string(slowest_ms) + " ms, level " +
            std::to_string(slowest.level) + ")");

  // Unload the regions no longer wanted once every wanted region over their
  // ground is loaded and shown (two half-faded layers would leave holes):
  // they fade out over them
  std::erase_if(state.leaving, [&](const LoadedRegion& region) {
    return !ecs.Reg().valid(region.entity);
  });
  {
    Diagnostics::ScopedSection unloading("Region unloading");
    std::erase_if(state.regions, [&](auto& entry) {
      if (is_wanted.count(entry.first))
        return false;
      const Worldgen::PlanetCell cell = _CellOf(entry.first);
      for (const Wanted& w : wanted) {
        if (!_Overlap(cell, w.cell))
          continue;
        const auto loaded = state.regions.find(_CellKey(w.cell));
        if (loaded == state.regions.end() ||
            !_Shown(ecs, loaded->second.entity))
          return false;
      }
      _FadeOut(ecs, entry.second.entity, generator.fade_time);
      state.leaving.push_back(std::move(entry.second));
      return true;
    });
  }

  // Start the missing ones, those seen soonest first: terrain and herds by
  // their distance, object cells by how far they are inside their reach (so
  // far terrain doesn't hold up the objects about to show)
  std::erase_if(wanted, [&](const Wanted& w) {
    const uint64_t key = _CellKey(w.cell);
    return state.regions.count(key) > 0 || state.building.Contains(key);
  });
  std::vector<std::pair<uint64_t, Worldgen::PlanetCell>> missing_herds;
  for (const auto& [key, cell] : herd_cells)
    if (!state.herds.count(key) && !state.herd_building.Contains(key))
      missing_herds.emplace_back(key, cell);
  std::vector<Placement> missing;
  for (const auto& [key, placement] : placement_cells)
    if (!state.placements.count(key) && !state.placing.Contains(key))
      missing.push_back(placement);
  const size_t jobs = generator.worker_jobs > 0
                          ? static_cast<size_t>(generator.worker_jobs)
                          : Jobs::Workers();
  size_t started = 0;
  const auto busy = [&] {
    return state.building.Size() + state.herd_building.Size() +
               state.placing.Size() >=
           jobs;
  };
  // Whether the stage gathers a region's buildings
  const auto building_reach = [&](const Wanted& w) {
    const PCG::Stage& buildings = generator.buildings;
    return buildings.enabled && (buildings.generation_radius <= 0.0f ||
                                 w.distance <= buildings.generation_radius);
  };
  // The stamp scatter regions of `level` take, when they take one
  const auto stamps_at = [&](int level) {
    return generator.stamps.enabled && level <= generator.stamps.grid
               ? std::optional<StampScatter>(generator.stamps.scatter)
               : std::nullopt;
  };
  Paging::StartQueue starts;
  for (const Wanted& w : wanted)
    starts.Add(w.distance, [&, w] {
      std::shared_ptr<const Worldgen::RegionContent> content = state.content;
      int centre[3];
      Worldgen::PlanetGrid::CellCentre(w.cell, radius, centre);
      const int level = w.cell.level;
      // The region's buildings are made here too, off the main thread
      state.building.Start(
          _CellKey(w.cell),
          [content,
           buildings =
               level <= generator.buildings.grid && building_reach(w)
                   ? state.buildings
                   : nullptr,
           edits = state.edits, x = centre[0], y = centre[1], z = centre[2],
           level, root = root_, archetypes = state.archetypes,
           meshing = generator.worker_meshing,
           stamps = stamps_at(level),
           &procmodel = EngineContext::PCG().GetProcModel()] {
            RegionBuild build{Worldgen::BuildRegion(*content, x, y, z, level)};
            _Stamp(stamps, *content, build.region, x, y, z, level);
            if (meshing && !build.region.mesh.empty())
              build.mesh = RegionMesher(
                               build.region.mesh,
                               glm::vec3(build.region.origin[0],
                                         build.region.origin[1],
                                         build.region.origin[2]),
                               _SkirtDepth(level))
                               .Generate();
            build.objects = RegionInstancer::GenerateObjects(
                build.region, *content, false, archetypes, procmodel, nullptr);
            if (buildings) {
              build.has_buildings = true;
              build.layer = edits;
              build.pieces = RegionInstancer::GatherBuildings(
                  build.region, *buildings, root, edits.get());
            }
            return build;
          });
      started++;
    });
  for (const auto& [key, cell] : missing_herds)
    starts.Add(distance_to(cell), [&, key = key, cell = cell] {
      int centre[3];
      Worldgen::PlanetGrid::CellCentre(cell, radius, centre);
      state.herd_building.Start(
          key, [content = state.herd_content, x = centre[0], y = centre[1],
                z = centre[2], level = cell.level,
                stamps = stamps_at(cell.level),
                archetypes = state.archetypes, planet = state.textures,
                &procmodel = EngineContext::PCG().GetProcModel()] {
            RegionBuild build{Worldgen::BuildRegion(*content, x, y, z, level)};
            _Stamp(stamps, *content, build.region, x, y, z, level);
            build.objects = RegionInstancer::GenerateObjects(
                build.region, *content, true, archetypes, procmodel, &planet);
            return build;
          });
    });
  for (const Placement& placement : missing) {
    const float reach = reach_of(placement.cell.level);
    starts.Add(
        placement.distance - (std::isfinite(reach) ? reach : 0.0f),
        [&, placement] {
          int centre[3];
          Worldgen::PlanetGrid::CellCentre(placement.cell, radius, centre);
          // Its edits, copied: the layer can change while it builds
          const uint64_t key = _CellKey(placement.cell);
          const PCG::CellEdits* edits =
              state.edits ? state.edits->Find("objects", key) : nullptr;
          state.placing.Start(
              key,
              [content = state.object_content,
               instancing = state.instance_content,
               edit_objects = state.edit_objects,
               edits = edits ? *edits : PCG::CellEdits(),
               x = centre[0], y = centre[1], z = centre[2],
               level = placement.cell.level,
               stamps = stamps_at(placement.cell.level),
               archetypes = state.object_archetypes,
               &procmodel = EngineContext::PCG().GetProcModel()] {
                RegionBuild build{
                    Worldgen::BuildRegion(*content, x, y, z, level)};
                _Stamp(stamps, *content, build.region, x, y, z, level);
                // Keyed even unedited, so the first edit finds its object
                build.orphan_edits = _EditObjects(
                    edits, *instancing, *edit_objects, build.region,
                    build.tags);
                build.edits = edits;
                build.objects = RegionInstancer::GenerateObjects(
                    build.region, *instancing, false, archetypes, procmodel,
                    nullptr, &build.tags);
                return build;
              });
        });
  }
  starts.Run(busy);
  // TODO: a herd cell that is also a wanted region is built twice

  for (const auto& entry : state.herds)
    _ShowStage(ecs, entry.second.entity, herds.enabled, fade);
  for (const auto& entry : state.placements)
    _ShowStage(ecs, entry.second.entity, generator.objects.enabled, fade);
  // A region holds the terrain and its buildings
  for (const auto& entry : state.regions)
    if (const auto* transform =
            ecs.Reg().try_get<TransformComponent>(entry.second.entity))
      for (const Entity child : transform->children_) {
        const auto* instance =
            ecs.Reg().try_get<ProceduralInstanceComponent>(child);
        _ShowStage(ecs, child,
                   instance && instance->stage_ == "buildings"
                       ? generator.buildings.enabled
                       : terrain.enabled,
                   fade);
      }

  // Rings: a region hides while the next finer streamed level, when it may
  // replace its parents, has shown enough of the ground under it (the band
  // set's cover share). Split's regions don't overlap; those it hid show
  std::unordered_map<uint64_t, int> shown_children;  // by the parent's key
  const auto next_streamed = [&](int level, int step) {
    for (level += step; level >= finest && level <= coarsest; level += step)
      if (streamed(level))
        return level;
    return -1;
  };
  if (rings)
    for (const auto& [key, region] : state.regions) {
      const Worldgen::PlanetCell cell = _CellOf(key);
      const int parent = next_streamed(cell.level, 1);
      if (parent < 0 || (mask && !mask->ReplacesParent(cell.level)) ||
          !_Shown(ecs, region.entity))
        continue;
      const int shift = parent - cell.level;
      ++shown_children[_CellKey(
          {cell.face, cell.i >> shift, cell.j >> shift, parent})];
    }
  for (auto& [key, region] : state.regions) {
    bool covered = false;
    if (const auto it = shown_children.find(key);
        it != shown_children.end()) {
      const Worldgen::PlanetCell cell = _CellOf(key);
      const int finer = next_streamed(cell.level, -1);
      const int shift = cell.level - finer;
      const int cells = Worldgen::PlanetGrid::CellsPerSide(radius, finer);
      const int across_i =
          std::min((cell.i + 1) << shift, cells) - (cell.i << shift);
      const int across_j =
          std::min((cell.j + 1) << shift, cells) - (cell.j << shift);
      covered = it->second >= state.bands.cover_share *
                                  static_cast<float>(across_i * across_j);
    }
    // Or loaded ahead, by a level that doesn't replace its parent yet
    if (mask && !state.bands.Shows(*mask, _CellOf(key).level))
      covered = true;
    if (covered == region.covered || !ecs.Reg().valid(region.entity))
      continue;
    region.covered = covered;
    if (covered)
      ecs.Reg().emplace_or_replace<HiddenTag>(region.entity);
    else
      ecs.Reg().remove<HiddenTag>(region.entity);
  }

  const bool was_loading =
      generator.queued_regions + generator.building_regions > 0;
  generator.loaded_regions = state.regions.size();
  generator.orphan_edits = 0;
  for (const auto& entry : state.placements)
    generator.orphan_edits += entry.second.orphan_edits;
  for (const auto& entry : state.regions)
    generator.orphan_edits += entry.second.orphan_edits;
  for (const auto& entry : state.herds)
    generator.orphan_edits += entry.second.orphan_edits;
  generator.building_regions = state.building.Size();
  generator.queued_regions = wanted.size() - started;
  if (was_loading &&
      generator.queued_regions + generator.building_regions == 0) {
    // By level, and how many of each are hidden under finer ones
    std::array<int, 10> per_level{}, hidden{};
    for (const auto& [key, region] : state.regions) {
      const int level = std::clamp(_CellOf(key).level, 0, 9);
      ++per_level[level];
      hidden[level] += region.covered;
    }
    std::string levels;
    for (int level = 0; level < 10; ++level)
      if (per_level[level] > 0)
        levels += " L" + std::to_string(level) + " " +
                  std::to_string(per_level[level]) +
                  (hidden[level] ? " (" + std::to_string(hidden[level]) +
                                       " hidden)"
                                 : "");
    Logger::getInstance().Log(
        LogLevel::Info, "[ProcWorld] " + generator.content_path + ": " +
                            std::to_string(generator.loaded_regions) +
                            " regions loaded:" + levels +
                            (state.band >= 0
                                 ? " (band " +
                                       state.bands.bands[state.band].name + ")"
                                 : ""));
  }
}

}  // namespace ProcWorld
