#include "generator_settings.h"

#include <algorithm>

#include "engine/pcg/graph/generator_graph.h"
#include "engine/pcg/points/spawner_generator.h"
#include "engine/pcg/points/l_system_source.h"
#include "engine/pcg/points/part_grammar_source.h"
#include "engine/pcg/points/tile_solver_source.h"
#include "engine/pcg/procworld/fleet_source.h"
#include "engine/pcg/procworld/planet_generator.h"
#include "engine/pcg/procworld/region_generator.h"
#include "engine/pcg/procworld/star_system_source.h"
#include "engine/scene/glm_json.h"
#include "engine/scene/sky_json.h"
#include "engine/scene/weather_json.h"

namespace Content {
// By name, as material files write it
NLOHMANN_JSON_SERIALIZE_ENUM(MaterialBlend,
                             {{MaterialBlend::Opaque, "Opaque"},
                              {MaterialBlend::Mask, "Mask"},
                              {MaterialBlend::Blend, "Blend"},
                              {MaterialBlend::Additive, "Additive"},
                              {MaterialBlend::AlphaAdditive, "AlphaAdditive"}})
}  // namespace Content

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CloudShellMaterialData, height,
                                                height_with_layer,
                                                map_scale, map_with_layer,
                                                anisotropic,
                                                colour, ambient, tint,
                                                tint_mix, fade_altitude,
                                                fade_length, blend, order,
                                                shade, shade_cover,
                                                shade_order, shade_gap,
                                                follow_layer, layer_samples,
                                                detail, detail_size,
                                                detail_near, detail_far)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    AtmosphereShellMaterialData, fade_altitude, fade_length, fade_in,
    air_depth, march_steps, faded_depth, far_depth, fog_fade_height,
    fog_fade_length, scattering, space_scattering, space_far_density,
    sky_colour, sky_upper_colour, sky_upper_start, sky_solar_colour,
    sky_gradient_speed, horizon_colour, sun_colour, space_sun_colour,
    sun_strength, space_sun_strength, space_sun2_g, space_sun3_g, edge_scale,
    blend, order, far_side, hdr_layer)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    FarTerrainMaterialData, liquid_roughness, tile, near_size, far_size, bump,
    noise_scale, noise_strength, noise_roughness, liquid_flatten,
    tile_normals)
namespace Worldgen {
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Colour, r, g, b, a)
// By hand: the macro's defaults can't read an array (gradient_speed)
static void to_json(nlohmann::json& j, const SkyColours& c) {
  j = {{"cloud1", c.cloud1},       {"cloud2", c.cloud2},
       {"fog", c.fog},             {"height_fog", c.height_fog},
       {"horizon", c.horizon},     {"light", c.light},
       {"light_underground", c.light_underground},
       {"sky", c.sky},             {"sky_solar", c.sky_solar},
       {"sky_upper", c.sky_upper}, {"sun", c.sun},
       {"gradient_speed", c.gradient_speed},
       {"cirrus_density", c.cirrus_density}};
}
static void from_json(const nlohmann::json& j, SkyColours& c) {
  for (auto [name, colour] :
       {std::pair{"cloud1", &c.cloud1}, {"cloud2", &c.cloud2}, {"fog", &c.fog},
        {"height_fog", &c.height_fog}, {"horizon", &c.horizon},
        {"light", &c.light}, {"light_underground", &c.light_underground},
        {"sky", &c.sky}, {"sky_solar", &c.sky_solar},
        {"sky_upper", &c.sky_upper}, {"sun", &c.sun}})
    *colour = j.value(name, *colour);
  if (j.contains("gradient_speed"))
    j.at("gradient_speed").get_to(c.gradient_speed);
  c.cirrus_density = j.value("cirrus_density", c.cirrus_density);
}
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    SkyShading, atmosphere_thickness, day_horizon_tightness,
    horizon_multiplier, dusk_horizon_multiplier, night_horizon_multiplier,
    horizon_fade_speed, sun_size, sun_strength, sun_surround_size,
    sun_surround_strength, upper_fade_offset, upper_fade_speed)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SkyBlendRules, sunset_low,
                                                sunset_high, dusk_low,
                                                dusk_high, night_low,
                                                night_high, fade_height,
                                                fade_length)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NightVariationRules,
                                                midnight_weight, random_weight,
                                                ramp_width, hue_weight)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HeightFadeRules, saturation,
                                                value)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CloudAmbientRules, scale,
                                                gamma)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CloudCoverRules, max_cover,
                                                max_event_cover,
                                                cover_smooth_time,
                                                ratio_smooth_time,
                                                event_smooth_time)
}  // namespace Worldgen

namespace ProcWorld {

static nlohmann::json _WriteLayers(
    const std::vector<PCG::GeneratorGraph::Layer>& layers) {
  nlohmann::json out = nlohmann::json::array();
  for (const auto& layer : layers)
    out.push_back({{"material", layer.material}, {"tiling", layer.tiling}});
  return out;
}

static std::vector<PCG::GeneratorGraph::Layer> _ReadLayers(
    const nlohmann::json& in) {
  std::vector<PCG::GeneratorGraph::Layer> layers;
  if (!in.is_array())
    return layers;
  for (const auto& item : in) {
    if (!item.is_object() || layers.size() == PCG::Sample::kLayers)
      continue;
    PCG::GeneratorGraph::Layer layer;
    layer.material = item.value("material", layer.material);
    layer.tiling = item.value("tiling", layer.tiling);
    layers.push_back(layer);
  }
  return layers;
}

static nlohmann::json _WriteLook(const TerrainMaterialData& look) {
  nlohmann::json colours = nlohmann::json::array();
  for (const glm::vec3& colour : look.tile_colours)
    colours.push_back(colour);
  return {{"tile_colours", colours},
          {"tile_images", look.tile_images},
          {"tile_array", look.tile_array},
          {"tile_normal_array", look.tile_normal_array},
          {"tile_normal_images", look.tile_normal_images},
          {"tile_far_images", look.tile_far_images},
          {"tile_far_normal_images", look.tile_far_normal_images},
          {"tile_repeat", look.tile_repeat},
          {"normal_strength", look.normal_strength},
          {"green_down", look.green_down},
          {"far_tiles", look.far_tiles},
          {"tile_far_array", look.tile_far_array},
          {"tile_far_normal_array", look.tile_far_normal_array},
          {"far_repeat", look.far_repeat},
          {"far_start", look.far_start},
          {"far_end", look.far_end},
          {"height_offset", look.height_offset},
          {"height_scale", look.height_scale},
          {"roughness", look.roughness},
          {"tile_noise",
           {look.tile_noise.x, look.tile_noise.y, look.tile_noise.z,
            look.tile_noise.w}}};
}

// Missing values keep the defaults
static void _ReadLook(const nlohmann::json& in, TerrainMaterialData& look) {
  auto it = in.find("look");
  if (it == in.end())
    return;
  if (auto colours = it->find("tile_colours"); colours != it->end()) {
    for (size_t i = 0; i < colours->size() && i < look.tile_colours.size(); ++i)
      look.tile_colours[i] = colours->at(i).get<glm::vec3>();
  }
  auto read_tiles = [&](const char* key, auto& values) {
    if (auto list = it->find(key); list != it->end())
      for (size_t i = 0; i < list->size() && i < values.size(); ++i)
        list->at(i).get_to(values[i]);
  };
  read_tiles("tile_images", look.tile_images);
  read_tiles("tile_normal_images", look.tile_normal_images);
  read_tiles("tile_far_images", look.tile_far_images);
  read_tiles("tile_far_normal_images", look.tile_far_normal_images);
  look.tile_array = it->value("tile_array", look.tile_array);
  look.tile_normal_array =
      it->value("tile_normal_array", look.tile_normal_array);
  look.tile_repeat = it->value("tile_repeat", look.tile_repeat);
  look.normal_strength = it->value("normal_strength", look.normal_strength);
  look.green_down = it->value("green_down", look.green_down);
  look.far_tiles = it->value("far_tiles", look.far_tiles);
  look.tile_far_array = it->value("tile_far_array", look.tile_far_array);
  look.tile_far_normal_array =
      it->value("tile_far_normal_array", look.tile_far_normal_array);
  look.far_repeat = it->value("far_repeat", look.far_repeat);
  look.far_start = it->value("far_start", look.far_start);
  look.far_end = it->value("far_end", look.far_end);
  read_tiles("height_offset", look.height_offset);
  read_tiles("height_scale", look.height_scale);
  look.roughness = it->value("roughness", look.roughness);
  if (auto noise = it->find("tile_noise"); noise != it->end())
    look.tile_noise = {noise->at(0).get<float>(), noise->at(1).get<float>(),
                       noise->at(2).get<float>(), noise->at(3).get<float>()};
}

static nlohmann::json _WriteCreatures(const HerdSettings& herd) {
  const AnimatorSettings& a = herd.animation;
  return {{"roam", herd.roam},
          {"walk_speed", herd.walk_speed},
          {"turn_rate", herd.turn_rate},
          {"roam_radius", herd.roam_radius},
          {"rest_min", herd.rest_min},
          {"rest_max", herd.rest_max},
          {"nav_reach", herd.nav_reach},
          {"roam_distance", herd.roam_distance},
          {"walk_clip", herd.walk_clip},
          {"rest_clip", herd.rest_clip},
          {"fade", herd.fade},
          {"forward", herd.forward},
          {"match_stride", herd.match_stride},
          {"walk_min_rate", herd.walk_min_rate},
          {"walk_max_rate", herd.walk_max_rate},
          {"keep_pace", herd.keep_pace},
          {"animation",
           {{"plant_feet", a.plant_feet},
            {"plant_distance", a.plant_distance},
            {"plant_reach", a.plant_reach},
            {"full_rate_distance", a.full_rate_distance},
            {"max_step", a.max_step},
            {"sample_distance", a.sample_distance}}}};
}

// Missing values keep the defaults
static nlohmann::json _WriteWater(const Water::SurfaceSettings& water) {
  const Worldgen::WaveCascadeSettings& c = water.cascades;
  return {{"base_scale", c.base_scale},
          {"cascades", c.count},
          {"resolution", c.resolution},
          {"min_texels", c.min_texels},
          {"gravity", c.gravity},
          {"patch_size", water.patch_size},
          {"grid_resolution", water.grid_resolution},
          {"draw_altitude", water.draw_altitude},
          {"tiles", water.tiles},
          {"cull_margin", water.cull_margin},
          {"colour", water.look.colour},
          {"roughness", water.look.roughness}};
}

static void _ReadWater(const nlohmann::json& in,
                       Water::SurfaceSettings& water) {
  auto it = in.find("water");
  if (it == in.end())
    return;
  Worldgen::WaveCascadeSettings& c = water.cascades;
  c.base_scale = it->value("base_scale", c.base_scale);
  c.count = it->value("cascades", c.count);
  c.resolution = it->value("resolution", c.resolution);
  c.min_texels = it->value("min_texels", c.min_texels);
  c.gravity = it->value("gravity", c.gravity);
  water.patch_size = it->value("patch_size", water.patch_size);
  water.grid_resolution = it->value("grid_resolution", water.grid_resolution);
  water.draw_altitude = it->value("draw_altitude", water.draw_altitude);
  water.tiles = it->value("tiles", water.tiles);
  water.cull_margin = it->value("cull_margin", water.cull_margin);
  water.look.colour = it->value("colour", water.look.colour);
  water.look.roughness = it->value("roughness", water.look.roughness);
}

static void _ReadCreatures(const nlohmann::json& in, HerdSettings& herd) {
  auto it = in.find("creatures");
  if (it == in.end())
    return;
  herd.roam = it->value("roam", herd.roam);
  herd.walk_speed = it->value("walk_speed", herd.walk_speed);
  herd.turn_rate = it->value("turn_rate", herd.turn_rate);
  herd.roam_radius = it->value("roam_radius", herd.roam_radius);
  herd.rest_min = it->value("rest_min", herd.rest_min);
  herd.rest_max = it->value("rest_max", herd.rest_max);
  herd.nav_reach = it->value("nav_reach", herd.nav_reach);
  herd.roam_distance = it->value("roam_distance", herd.roam_distance);
  herd.walk_clip = it->value("walk_clip", herd.walk_clip);
  herd.rest_clip = it->value("rest_clip", herd.rest_clip);
  herd.fade = it->value("fade", herd.fade);
  herd.forward = it->value("forward", herd.forward);
  herd.match_stride = it->value("match_stride", herd.match_stride);
  herd.walk_min_rate = it->value("walk_min_rate", herd.walk_min_rate);
  herd.walk_max_rate = it->value("walk_max_rate", herd.walk_max_rate);
  herd.keep_pace = it->value("keep_pace", herd.keep_pace);
  auto animation = it->find("animation");
  if (animation == it->end())
    return;
  AnimatorSettings& a = herd.animation;
  a.plant_feet = animation->value("plant_feet", a.plant_feet);
  a.plant_distance = animation->value("plant_distance", a.plant_distance);
  a.plant_reach = animation->value("plant_reach", a.plant_reach);
  a.full_rate_distance =
      animation->value("full_rate_distance", a.full_rate_distance);
  a.max_step = animation->value("max_step", a.max_step);
  a.sample_distance = animation->value("sample_distance", a.sample_distance);
}

static void _ReadStages(const nlohmann::json& in, PlanetGenerator& planet) {
  const auto stages = in.find("stages");
  if (stages == in.end())
    return;
  const auto read = [&](const char* name, PCG::Stage& stage) {
    const auto it = stages->find(name);
    if (it == stages->end())
      return nlohmann::json::object();
    PCG::ReadStage(*it, stage);
    return *it;
  };
  const nlohmann::json terrain = read("terrain", planet.terrain);
  planet.terrain.coarsest_level =
      terrain.value("coarsest_level", planet.terrain.coarsest_level);
  planet.terrain.split_distance =
      terrain.value("split_distance", planet.terrain.split_distance);
  if (terrain.contains("selection"))
    planet.terrain.selection = terrain["selection"] == "rings"
                                   ? TerrainStage::Selection::Rings
                                   : TerrainStage::Selection::Split;
  planet.terrain.ladder = terrain.value("ladder", planet.terrain.ladder);
  planet.terrain.bands = terrain.value("bands", planet.terrain.bands);
  planet.terrain.walk_root_cells =
      std::max(1, terrain.value("walk_root_cells",
                                planet.terrain.walk_root_cells));
  planet.terrain.cell_margin =
      std::max(1.0f, terrain.value("cell_margin", planet.terrain.cell_margin));
  if (const auto buffers = terrain.find("buffers"); buffers != terrain.end()) {
    MeshPool::Settings& pool = planet.terrain.buffers;
    pool.page_vertices = std::max(
        buffers->value("page_vertices", pool.page_vertices), 1u);
    pool.page_indices =
        std::max(buffers->value("page_indices", pool.page_indices), 1u);
  }
  read("buildings", planet.buildings);
  ReadStampScatter(read("stamps", planet.stamps).value("scatter",
                                                      nlohmann::json()),
                   planet.stamps.scatter);
  planet.objects.assets =
      read("objects", planet.objects).value("assets", planet.objects.assets);
  _ReadCreatures(read("herds", planet.herds), planet.herds.creatures);
  const nlohmann::json sea = read("sea", planet.sea);
  _ReadWater(sea, planet.sea.water);
  planet.sea.ground_grid = sea.value("ground_grid", planet.sea.ground_grid);
  const nlohmann::json far_terrain = read("far_terrain", planet.far_terrain);
  FarTerrainStage& far = planet.far_terrain;
  far.segments = far_terrain.value("segments", far.segments);
  far.normal_map = far_terrain.value("normal_map", far.normal_map);
  far.noise_map = far_terrain.value("noise_map", far.noise_map);
  far.look = far_terrain.value("look", far.look);
  const nlohmann::json far_sky = read("far_sky", planet.far_sky);
  FarSkyStage& f = planet.far_sky;
  f.segments = far_sky.value("segments", f.segments);
  f.clouds = far_sky.value("clouds", f.clouds);
  f.atmosphere = far_sky.value("atmosphere", f.atmosphere);
  f.shells_from_sea = far_sky.value("shells_from_sea", f.shells_from_sea);
  f.layer_weather = far_sky.value("layer_weather", f.layer_weather);
  f.cloud_map = far_sky.value("cloud_map", f.cloud_map);
  f.cloud_normal_map = far_sky.value("cloud_normal_map", f.cloud_normal_map);
  f.cover_rules = far_sky.value("cover_rules", f.cover_rules);
  f.cloud = far_sky.value("cloud", f.cloud);
  f.air = far_sky.value("air", f.air);
  f.cloud_follows_transition =
      far_sky.value("cloud_follows_transition", f.cloud_follows_transition);
  f.air_follows_transition =
      far_sky.value("air_follows_transition", f.air_follows_transition);
  f.content_fog_fade = far_sky.value("content_fog_fade", f.content_fog_fade);
  f.sky_colours = far_sky.value("sky_colours", f.sky_colours);
  f.content_sky_sets = far_sky.value("content_sky_sets", f.content_sky_sets);
  f.day = far_sky.value("day", f.day);
  f.dusk = far_sky.value("dusk", f.dusk);
  f.night = far_sky.value("night", f.night);
  f.shading = far_sky.value("shading", f.shading);
  f.weather_shading = far_sky.value("weather_shading", f.weather_shading);
  f.weather_colours = far_sky.value("weather_colours", f.weather_colours);
  f.blend = far_sky.value("blend", f.blend);
  f.night_variation = far_sky.value("night_variation", f.night_variation);
  f.dark = far_sky.value("dark", f.dark);
  f.darkness_variation =
      far_sky.value("darkness_variation", f.darkness_variation);
  f.night_hue = far_sky.value("night_hue", f.night_hue);
  f.night_rules = far_sky.value("night_rules", f.night_rules);
  f.height_fade = far_sky.value("height_fade", f.height_fade);
  f.height_fade_rules =
      far_sky.value("height_fade_rules", f.height_fade_rules);
  f.system_light = far_sky.value("system_light", f.system_light);
  const nlohmann::json weather = read("weather", planet.weather);
  planet.weather.content_schedule =
      weather.value("content_schedule", planet.weather.content_schedule);
  planet.weather.schedule = weather.value("schedule", planet.weather.schedule);
  planet.weather.kinds = weather.value("kinds", planet.weather.kinds);
  const nlohmann::json sky = read("sky", planet.sky);
  planet.sky.content_cover =
      sky.value("content_cover", planet.sky.content_cover);
  planet.sky.content_cloud_layer =
      sky.value("content_cloud_layer", planet.sky.content_cloud_layer);
  planet.sky.content_space_fog_heights = sky.value(
      "content_space_fog_heights", planet.sky.content_space_fog_heights);
  planet.sky.content_space_fade =
      sky.value("content_space_fade", planet.sky.content_space_fade);
  // Over the stage's own defaults: a key a save lacks keeps the stage's
  if (sky.contains("atmosphere")) {
    nlohmann::json atmosphere = planet.sky.atmosphere;
    atmosphere.merge_patch(sky["atmosphere"]);
    planet.sky.atmosphere = atmosphere.get<SkyAtmosphereComponent>();
  }
  planet.sky.clouds = sky.value("clouds", planet.sky.clouds);
  planet.sky.cloud_reference_radius = sky.value(
      "cloud_reference_radius", planet.sky.cloud_reference_radius);
  planet.sky.cloud_min_gap =
      sky.value("cloud_min_gap", planet.sky.cloud_min_gap);
  planet.sky.transition_altitude =
      sky.value("transition_altitude", planet.sky.transition_altitude);
  planet.sky.transition_length =
      sky.value("transition_length", planet.sky.transition_length);
  planet.sky.layer_follows_transition = sky.value(
      "layer_follows_transition", planet.sky.layer_follows_transition);
  planet.sky.cloud_colours =
      sky.value("cloud_colours", planet.sky.cloud_colours);
  planet.sky.cloud_ambient =
      sky.value("cloud_ambient", planet.sky.cloud_ambient);
  planet.sky.cloud_ambient_scale =
      sky.value("cloud_ambient_scale", planet.sky.cloud_ambient_scale);
  planet.sky.cloud_ambient_from_cover = sky.value(
      "cloud_ambient_from_cover", planet.sky.cloud_ambient_from_cover);
  planet.sky.cloud_ambient_factor =
      sky.value("cloud_ambient_factor", planet.sky.cloud_ambient_factor);
  planet.sky.light_colour = sky.value("light_colour", planet.sky.light_colour);
  planet.sky.fog = sky.value("fog", planet.sky.fog);
  planet.sky.fog_colours = sky.value("fog_colours", planet.sky.fog_colours);
  planet.sky.fog_settings = sky.value("fog_settings", planet.sky.fog_settings);
  planet.sky.sky_weather = sky.value("sky_weather", planet.sky.sky_weather);
  planet.sky.sky_weather_settings =
      sky.value("sky_weather_settings", planet.sky.sky_weather_settings);
}

nlohmann::json WriteSettings(const PCG::Generator& generator) {
  switch (generator.GetType()) {
    case PCG::GeneratorType::Region: {
      const auto& region = static_cast<const RegionGenerator&>(generator);
      return {{"type", "Region"},
              {"content", region.content_path},
              {"cell", {region.cell.x, region.cell.y, region.cell.z}},
              {"planet", region.planet_path},
              {"seed", region.seed},
              {"look", _WriteLook(region.look)}};
    }
    case PCG::GeneratorType::Planet: {
      const auto& planet = static_cast<const PlanetGenerator&>(generator);
      nlohmann::json terrain = PCG::WriteStage(planet.terrain);
      terrain["coarsest_level"] = planet.terrain.coarsest_level;
      terrain["split_distance"] = planet.terrain.split_distance;
      terrain["selection"] =
          planet.terrain.selection == TerrainStage::Selection::Rings
              ? "rings"
              : "split";
      terrain["ladder"] = planet.terrain.ladder;
      terrain["bands"] = planet.terrain.bands;
      terrain["walk_root_cells"] = planet.terrain.walk_root_cells;
      terrain["cell_margin"] = planet.terrain.cell_margin;
      terrain["buffers"] = {
          {"page_vertices", planet.terrain.buffers.page_vertices},
          {"page_indices", planet.terrain.buffers.page_indices}};
      nlohmann::json stamps = PCG::WriteStage(planet.stamps);
      stamps["scatter"] = WriteStampScatter(planet.stamps.scatter);
      nlohmann::json objects = PCG::WriteStage(planet.objects);
      objects["assets"] = planet.objects.assets;
      nlohmann::json herds = PCG::WriteStage(planet.herds);
      herds["creatures"] = _WriteCreatures(planet.herds.creatures);
      nlohmann::json sea = PCG::WriteStage(planet.sea);
      sea["water"] = _WriteWater(planet.sea.water);
      sea["ground_grid"] = planet.sea.ground_grid;
      nlohmann::json weather = PCG::WriteStage(planet.weather);
      weather["content_schedule"] = planet.weather.content_schedule;
      weather["schedule"] = planet.weather.schedule;
      weather["kinds"] = planet.weather.kinds;
      nlohmann::json sky = PCG::WriteStage(planet.sky);
      sky["content_cover"] = planet.sky.content_cover;
      sky["content_cloud_layer"] = planet.sky.content_cloud_layer;
      sky["content_space_fog_heights"] = planet.sky.content_space_fog_heights;
      sky["content_space_fade"] = planet.sky.content_space_fade;
      sky["atmosphere"] = planet.sky.atmosphere;
      sky["clouds"] = planet.sky.clouds;
      sky["cloud_reference_radius"] = planet.sky.cloud_reference_radius;
      sky["cloud_min_gap"] = planet.sky.cloud_min_gap;
      sky["transition_altitude"] = planet.sky.transition_altitude;
      sky["transition_length"] = planet.sky.transition_length;
      sky["layer_follows_transition"] = planet.sky.layer_follows_transition;
      sky["cloud_colours"] = planet.sky.cloud_colours;
      sky["cloud_ambient"] = planet.sky.cloud_ambient;
      sky["cloud_ambient_scale"] = planet.sky.cloud_ambient_scale;
      sky["cloud_ambient_from_cover"] = planet.sky.cloud_ambient_from_cover;
      sky["cloud_ambient_factor"] = planet.sky.cloud_ambient_factor;
      sky["light_colour"] = planet.sky.light_colour;
      sky["fog"] = planet.sky.fog;
      sky["fog_colours"] = planet.sky.fog_colours;
      sky["fog_settings"] = planet.sky.fog_settings;
      sky["sky_weather"] = planet.sky.sky_weather;
      sky["sky_weather_settings"] = planet.sky.sky_weather_settings;
      nlohmann::json far_terrain = PCG::WriteStage(planet.far_terrain);
      far_terrain["segments"] = planet.far_terrain.segments;
      far_terrain["normal_map"] = planet.far_terrain.normal_map;
      far_terrain["noise_map"] = planet.far_terrain.noise_map;
      far_terrain["look"] = planet.far_terrain.look;
      nlohmann::json far_sky = PCG::WriteStage(planet.far_sky);
      far_sky["segments"] = planet.far_sky.segments;
      far_sky["clouds"] = planet.far_sky.clouds;
      far_sky["atmosphere"] = planet.far_sky.atmosphere;
      far_sky["shells_from_sea"] = planet.far_sky.shells_from_sea;
      far_sky["layer_weather"] = planet.far_sky.layer_weather;
      far_sky["cloud_map"] = planet.far_sky.cloud_map;
      far_sky["cloud_normal_map"] = planet.far_sky.cloud_normal_map;
      far_sky["cover_rules"] = planet.far_sky.cover_rules;
      far_sky["cloud"] = planet.far_sky.cloud;
      far_sky["air"] = planet.far_sky.air;
      far_sky["cloud_follows_transition"] =
          planet.far_sky.cloud_follows_transition;
      far_sky["air_follows_transition"] = planet.far_sky.air_follows_transition;
      far_sky["content_fog_fade"] = planet.far_sky.content_fog_fade;
      far_sky["sky_colours"] = planet.far_sky.sky_colours;
      far_sky["content_sky_sets"] = planet.far_sky.content_sky_sets;
      far_sky["day"] = planet.far_sky.day;
      far_sky["dusk"] = planet.far_sky.dusk;
      far_sky["night"] = planet.far_sky.night;
      far_sky["shading"] = planet.far_sky.shading;
      far_sky["weather_shading"] = planet.far_sky.weather_shading;
      far_sky["weather_colours"] = planet.far_sky.weather_colours;
      far_sky["blend"] = planet.far_sky.blend;
      far_sky["night_variation"] = planet.far_sky.night_variation;
      far_sky["dark"] = planet.far_sky.dark;
      far_sky["darkness_variation"] = planet.far_sky.darkness_variation;
      far_sky["night_hue"] = planet.far_sky.night_hue;
      far_sky["night_rules"] = planet.far_sky.night_rules;
      far_sky["height_fade"] = planet.far_sky.height_fade;
      far_sky["height_fade_rules"] = planet.far_sky.height_fade_rules;
      far_sky["system_light"] = planet.far_sky.system_light;
      return {{"type", "Planet"},
              {"content", planet.content_path},
              // By name, so a profile's overrides patch single settings
              {"stages",
               {{"terrain", terrain},
                {"buildings", PCG::WriteStage(planet.buildings)},
                {"objects", objects},
                {"herds", herds},
                {"sea", sea},
                {"stamps", stamps},
                {"weather", weather},
                {"sky", sky},
                {"far_terrain", far_terrain},
                {"far_sky", far_sky}}},
              {"worker_jobs", planet.worker_jobs},
              {"worker_meshing", planet.worker_meshing},
              {"fade_time", planet.fade_time},
              {"planet", planet.planet_path},
              {"seed", planet.seed},
              {"biome", planet.biome},
              {"subtype", planet.subtype},
              {"size", planet.size},
              {"atmosphere_variant", planet.atmosphere_variant},
              {"terrain_variant", planet.terrain_variant},
              {"look", _WriteLook(planet.look)}};
    }
    case PCG::GeneratorType::Spawner: {
      const auto& spawner =
          static_cast<const PCG::SpawnerGenerator&>(generator);
      nlohmann::json bindings = nlohmann::json::array();
      for (const auto& binding : spawner.bindings) {
        nlohmann::json out = {{"attribute", binding.attribute},
                              {"setting", binding.setting}};
        if (!binding.table.is_null())
          out["table"] = binding.table;
        bindings.push_back(std::move(out));
      }
      return {{"type", "Spawner"},
              {"source", spawner.source->Write()},
              {"output", spawner.output == PCG::SpawnOutput::Instances
                             ? "Instances"
                             : "Entities"},
              {"instances",
               {{"model", spawner.model},
                {"attribute", spawner.model_attribute},
                {"attribute_is_model", spawner.attribute_is_model},
                {"models", spawner.models},
                {"texture_size", spawner.texture_size},
                {"variants", spawner.model_variants}}},
              {"template", spawner.template_profile},
              {"bindings", std::move(bindings)},
              {"components", spawner.components},
              {"edits_folder", spawner.edits_folder},
              {"activation",
               {{"distance", spawner.activation_distance},
                {"max_active", spawner.max_active},
                {"hlod", spawner.hlod},
                {"hlod_source", spawner.hlod_source}}}};
    }
    case PCG::GeneratorType::Graph: {
      const auto& graph = static_cast<const PCG::GeneratorGraph&>(generator);
      const PCG::GeneratorGraph::Terrain& terrain = graph.terrain;
      return {{"type", "Graph"},
              {"graph", graph.graph_path},
              {"terrain",
               {{"block_size", terrain.block_size},
                {"block_samples", terrain.block_samples},
                {"levels", terrain.levels},
                {"view_distance", terrain.view_distance},
                {"endless", terrain.endless},
                {"material", terrain.material},
                {"layers", _WriteLayers(terrain.layers)}}}};
    }
    default:
      return nullptr;
  }
}

void ReadSettings(PCG::Generator& generator, const nlohmann::json& in) {
  switch (generator.GetType()) {
    case PCG::GeneratorType::Region: {
      auto* region = static_cast<RegionGenerator*>(&generator);
      region->content_path = in.value("content", region->content_path);
      region->planet_path = in.value("planet", region->planet_path);
      region->seed = in.value("seed", region->seed);
      _ReadLook(in, region->look);
      if (auto cell = in.find("cell"); cell != in.end())
        region->cell = {cell->at(0).get<int>(), cell->at(1).get<int>(),
                        cell->at(2).get<int>()};
      break;
    }
    case PCG::GeneratorType::Planet: {
      auto* planet = static_cast<PlanetGenerator*>(&generator);
      planet->content_path = in.value("content", planet->content_path);
      _ReadStages(in, *planet);
      planet->fade_time = in.value("fade_time", planet->fade_time);
      planet->worker_jobs = in.value("worker_jobs", planet->worker_jobs);
      planet->worker_meshing =
          in.value("worker_meshing", planet->worker_meshing);
      planet->planet_path = in.value("planet", planet->planet_path);
      planet->seed = in.value("seed", planet->seed);
      planet->biome = in.value("biome", planet->biome);
      planet->subtype = in.value("subtype", planet->subtype);
      planet->size = in.value("size", planet->size);
      planet->atmosphere_variant =
          in.value("atmosphere_variant", planet->atmosphere_variant);
      planet->terrain_variant =
          in.value("terrain_variant", planet->terrain_variant);
      _ReadLook(in, planet->look);
      break;
    }
    case PCG::GeneratorType::Spawner: {
      auto* spawner = static_cast<PCG::SpawnerGenerator*>(&generator);
      // Another type of source starts from its defaults
      if (const auto source = in.find("source"); source != in.end()) {
        if (source->value("type", std::string()) != spawner->source->Type()) {
          if (auto made = CreatePointSource(*source))
            spawner->source = std::move(made);
        } else {
          spawner->source->Read(*source);
        }
      }
      if (const auto it = in.find("output"); it != in.end())
        spawner->output = it->get<std::string>() == "Instances"
                              ? PCG::SpawnOutput::Instances
                              : PCG::SpawnOutput::Entities;
      if (const auto it = in.find("instances"); it != in.end()) {
        spawner->model = it->value("model", spawner->model);
        spawner->model_attribute =
            it->value("attribute", spawner->model_attribute);
        spawner->attribute_is_model =
            it->value("attribute_is_model", spawner->attribute_is_model);
        spawner->texture_size = it->value("texture_size", spawner->texture_size);
        spawner->model_variants =
            std::max(1, it->value("variants", spawner->model_variants));
        if (const auto table = it->find("models");
            table != it->end() && table->is_object())
          spawner->models = *table;
      }
      spawner->template_profile =
          in.value("template", spawner->template_profile);
      if (const auto bindings = in.find("bindings"); bindings != in.end()) {
        spawner->bindings.clear();
        for (const auto& binding : *bindings)
          spawner->bindings.push_back(
              {binding.value("attribute", std::string()),
               binding.value("setting", std::string()),
               binding.value("table", nlohmann::json())});
      }
      if (const auto it = in.find("components");
          it != in.end() && it->is_object())
        spawner->components = *it;
      spawner->edits_folder = in.value("edits_folder", spawner->edits_folder);
      if (const auto it = in.find("activation"); it != in.end()) {
        spawner->activation_distance =
            it->value("distance", spawner->activation_distance);
        spawner->max_active = it->value("max_active", spawner->max_active);
        spawner->hlod = it->value("hlod", spawner->hlod);
        spawner->hlod_source = it->value("hlod_source", spawner->hlod_source);
      }
      break;
    }
    case PCG::GeneratorType::Graph: {
      // The asset itself is loaded by whoever knows the project (Load)
      auto* graph = static_cast<PCG::GeneratorGraph*>(&generator);
      graph->graph_path = in.value("graph", graph->graph_path);
      if (auto it = in.find("terrain"); it != in.end() && it->is_object()) {
        PCG::GeneratorGraph::Terrain& terrain = graph->terrain;
        terrain.block_size = it->value("block_size", terrain.block_size);
        terrain.block_samples =
            it->value("block_samples", terrain.block_samples);
        terrain.levels = it->value("levels", terrain.levels);
        terrain.view_distance =
            it->value("view_distance", terrain.view_distance);
        terrain.endless = it->value("endless", terrain.endless);
        terrain.material = it->value("material", terrain.material);
        if (auto layers = it->find("layers"); layers != it->end())
          terrain.layers = _ReadLayers(*layers);
      }
      break;
    }
    default:
      break;
  }
}

std::unique_ptr<PCG::Generator> CreateGenerator(const nlohmann::json& in) {
  const std::string type = in.value("type", std::string());
  std::unique_ptr<PCG::Generator> generator;
  // An older save's craft: a spawner instancing a fleet
  if (type == "Craft") {
    nlohmann::json fleet = in;
    fleet["type"] = "Fleet";
    return CreateGenerator(
        {{"type", "Spawner"},
         {"source", fleet},
         {"output", "Instances"},
         {"instances",
          {{"model", ""}, {"attribute", "model"}, {"attribute_is_model", true}}}});
  }
  if (type == "Planet")
    generator = std::make_unique<PlanetGenerator>();
  else if (type == "Region")
    generator = std::make_unique<RegionGenerator>();
  else if (type == "Spawner")
    generator = std::make_unique<PCG::SpawnerGenerator>();
  else if (type == "Graph")
    generator = std::make_unique<PCG::GeneratorGraph>();
  else
    return nullptr;
  ReadSettings(*generator, in);
  return generator;
}

std::unique_ptr<PCG::PointSource> CreatePointSource(const nlohmann::json& in) {
  const std::string type = in.value("type", std::string());
  std::unique_ptr<PCG::PointSource> source;
  if (type == "Grid")
    source = std::make_unique<PCG::GridSource>();
  else if (type == "StarSystem")
    source = std::make_unique<StarSystemSource>();
  else if (type == "Fleet")
    source = std::make_unique<FleetSource>();
  else if (type == "TileSolver")
    source = std::make_unique<PCG::TileSolverSource>();
  else if (type == "PartGrammar")
    source = std::make_unique<PCG::PartGrammarSource>();
  else if (type == "LSystem")
    source = std::make_unique<PCG::LSystemSource>();
  else
    return nullptr;
  source->Read(in);
  return source;
}

}  // namespace ProcWorld
