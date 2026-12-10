#include "star_system_source.h"

#include <algorithm>
#include <fstream>
#include <sstream>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "content_json.h"
#include "engine/pcg/procworld/planet_generator.h"
#include "engine/scene/sky_json.h"
#include "world/day_cycle.h"

namespace ProcWorld {

nlohmann::json StarSystemSource::Write() const {
  return {{"type", Type()},
          {"content", content_path},
          {"address",
           {{"x", address.x},
            {"y", address.y},
            {"z", address.z},
            {"galaxy", address.galaxy},
            {"index", address.index}}},
          {"grid",
           {{"seed", grid_seed},
            {"level", asteroid_level},
            {"centre", grid_centre}}},
          {"prime_atmosphere_variant", prime_atmosphere_variant},
          {"prime_terrain_variant", prime_terrain_variant},
          {"special_terrain_variant", special_terrain_variant},
          {"points", output}};
}

void StarSystemSource::Read(const nlohmann::json& in) {
  content_path = in.value("content", content_path);
  prime_atmosphere_variant =
      in.value("prime_atmosphere_variant", prime_atmosphere_variant);
  prime_terrain_variant =
      in.value("prime_terrain_variant", prime_terrain_variant);
  special_terrain_variant =
      in.value("special_terrain_variant", special_terrain_variant);
  if (const auto it = in.find("address"); it != in.end()) {
    address.x = it->value("x", address.x);
    address.y = it->value("y", address.y);
    address.z = it->value("z", address.z);
    address.galaxy = it->value("galaxy", address.galaxy);
    address.index = it->value("index", address.index);
  }
  if (const auto it = in.find("grid"); it != in.end()) {
    grid_seed = it->value("seed", grid_seed);
    asteroid_level = it->value("level", asteroid_level);
    const auto centre = it->find("centre");
    if (centre != it->end() && centre->is_array() && centre->size() == 3)
      for (int i = 0; i < 3; ++i)
        grid_centre[i] = (*centre)[i].get<int>();
  }
  output = in.value("points", output);
}

namespace {
constexpr const char* kPlanets = "planets";
constexpr const char* kSuns = "suns";
constexpr const char* kPois = "space_pois";
constexpr const char* kStation = "station";
constexpr const char* kAsteroids = "asteroids";
constexpr const char* kVoxelAsteroids = "voxel_asteroids";
constexpr const char* kSpaceSky = "space_sky";

bool _Read(const std::filesystem::path& path, std::string& text,
           std::string& error) {
  std::ifstream file(path);
  if (!file) {
    error = "Can't open " + path.string();
    return false;
  }
  std::stringstream read;
  read << file.rdbuf();
  text = read.str();
  return true;
}
}  // namespace

std::vector<std::string> StarSystemSource::Outputs(
    const std::filesystem::path& root) const {
  std::vector<std::string> outputs = {kPlanets, kSuns};
  std::string text, error;
  if (content_path.empty() || !_Read(root / content_path, text, error))
    return outputs;
  const nlohmann::json content = nlohmann::json::parse(text, nullptr, false);
  if (!content.is_object())
    return outputs;
  for (const auto& [output, section] :
       {std::pair{kPois, "pois"}, {kStation, "station"},
        {kAsteroids, "asteroids"}})
    if (content.contains(section))
      outputs.push_back(output);
  if (content.contains("asteroid_fields") &&
      content.value("voxel_grid_side", 0) > 0)
    outputs.push_back(kVoxelAsteroids);
  if (content.contains("space_fog"))
    outputs.push_back(kSpaceSky);
  return outputs;
}

bool StarSystemSource::Build(const std::filesystem::path& root,
                             std::vector<PCG::Point>& points,
                             std::string& error) const {
  std::string text;
  if (content_path.empty()) {
    error = "Choose the system content";
    return false;
  }
  if (!_Read(root / content_path, text, error))
    return false;
  Worldgen::SystemContent content;
  if (!Worldgen::Json::LoadSystemContent(text, content, &error))
    return false;
  const std::string made = output.empty() ? kPlanets : output;
  const std::vector<std::string> outputs = Outputs(root);
  if (std::find(outputs.begin(), outputs.end(), made) == outputs.end()) {
    error = "The content has no " + made;
    return false;
  }

  const Worldgen::StarSystem system = Worldgen::BuildSystem(content, address);
  const auto position = [](const Worldgen::Vec4& at) {
    return glm::vec3(at.x, at.y, at.z);
  };
  if (made == kPois) {
    const Worldgen::SpacePoiRules& rules = content.pois;
    for (size_t i = 0; i < system.pois.size(); ++i) {
      if (i >= system.poi_placements.size() || !system.poi_placements[i].placed)
        continue;
      const Worldgen::SpacePoi& poi = system.pois[i];
      const Worldgen::PoiItem* item =
          poi.item >= 0 && poi.item < static_cast<int>(rules.items.size())
              ? &rules.items[poi.item]
              : nullptr;
      nlohmann::json type = poi.type;
      if (poi.type >= 0 &&
          poi.type < static_cast<int>(rules.type_names.size()))
        type = rules.type_names[poi.type];
      PCG::Point& point = points.emplace_back();
      point.name = (item && !item->id.empty() ? item->id
                    : type.is_string()        ? type.get<std::string>()
                                              : "POI") +
                   " " + std::to_string(i + 1);
      point.position = position(system.poi_placements[i].position);
      point.scale = glm::vec3(item ? item->scale : 1.0f);
      point.attributes = {{"seed", poi.seed},
                          {"index", i},
                          {"type", type},
                          {"item", item ? item->id : std::string()},
                          {"hidden", poi.hidden},
                          {"discovery", poi.discovery},
                          {"radius", item ? item->radius : 0.0f}};
    }
    return true;
  }
  if (made == kStation) {
    const Worldgen::StationPlacement& station = system.station;
    PCG::Point& point = points.emplace_back();
    point.name = "Station";
    point.position = position(station.position);
    const glm::vec3 facing = position(station.facing);
    if (glm::length(facing) > 0.0f)
      point.rotation =
          glm::quatLookAt(glm::normalize(facing), glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 warp_in = position(station.warp_in[3]);
    point.attributes = {{"seed", station.seed},
                        {"warp_in", {warp_in.x, warp_in.y, warp_in.z}}};
    return true;
  }
  if (made == kAsteroids) {
    for (size_t i = 0; i < system.asteroids.size(); ++i) {
      const Worldgen::Asteroid& asteroid = system.asteroids[i];
      PCG::Point& point = points.emplace_back();
      point.name = "Asteroid " + std::to_string(i + 1);
      point.position = {asteroid.position[0], asteroid.position[1],
                        asteroid.position[2]};
      point.attributes = {{"index", i},
                          {"data",
                           {asteroid.data[0], asteroid.data[1],
                            asteroid.data[2], asteroid.data[3]}}};
    }
    return true;
  }
  if (made == kVoxelAsteroids) {
    for (const Worldgen::VoxelAsteroid& asteroid :
         Worldgen::BuildVoxelAsteroids(content, system, grid_seed,
                                       asteroid_level, grid_centre)) {
      const float* m = asteroid.matrix.m;
      PCG::Point& point = points.emplace_back();
      point.name = "Voxel asteroid " + std::to_string(points.size());
      point.position = {m[12], m[13], m[14]};
      point.rotation = glm::normalize(glm::quat_cast(
          glm::mat3(glm::make_vec3(m), glm::make_vec3(m + 4),
                    glm::make_vec3(m + 8))));
      point.attributes = {{"seed", asteroid.pick.seed},
                          {"size", asteroid.pick.size},
                          {"material", asteroid.pick.type},
                          {"cell", asteroid.cell}};
    }
    return true;
  }
  if (made == kSpaceSky) {
    // None when the system's colour set has no colour at its index
    if (system.fog_layer) {
      PCG::Point& point = points.emplace_back();
      point.name = "Space Sky";
      const FogLayer layer = ToFogLayer(*system.fog_layer);
      point.attributes = {{"gradient", layer.gradient_},
                          {"fog_layers", nlohmann::json::array({layer})}};
    }
    return true;
  }
  if (made == kSuns) {
    // Every sun starts on the day's direction at angle 0; turned by the day,
    // the others are spread off it each frame (SpreadComponent), as the
    // reference game moves its stars
    const Worldgen::Vec4 noon = Worldgen::SunDirection(system.day_axis, 0.0f);
    const glm::vec3 direction =
        glm::normalize(glm::vec3(noon.x, noon.y, noon.z));
    for (size_t i = 0; i < system.suns.size(); ++i) {
      const Worldgen::StarSystem::Sun& sun = system.suns[i];
      PCG::Point& point = points.emplace_back();
      point.name = "Sun " + std::to_string(i + 1);
      const float distance =
          sun.placed ? glm::length(glm::vec3(sun.position.x, sun.position.y,
                                             sun.position.z))
                     : 1.0f;
      const glm::vec3 at = direction * distance;
      point.position = {at.x, at.y, at.z};
      point.attributes = {
          {"index", i},
          {"spread", content.sky.sun_spread},
          {"scale", sun.scale},
          {"look", sun.look},
          {"placed", sun.placed},
          {"star_type", system.star.type},
          {"axis",
           {system.day_axis.x, system.day_axis.y, system.day_axis.z}},
          {"light_clamp", content.day.light_clamp},
          {"clamp_fade_start", content.day.clamp_fade_start},
          {"clamp_fade_length", content.day.clamp_fade_length},
          {"darken_distance", sun.placed ? content.suns.darken_distance : 0.0f},
          {"darken_extent_scale", content.suns.darken_extent_scale},
          {"extent", system.extent}};
      // Content without a day has none to bind
      if (content.day.day_length > 0)
        point.attributes["day_length"] = content.day.day_length;
    }
    return true;
  }
  // The system's fog layer as a HeightFogComponent's layers (none: empty)
  nlohmann::json fog_layers = nlohmann::json::array();
  if (system.fog_layer)
    fog_layers.push_back(ToFogLayer(*system.fog_layer));
  for (size_t slot = 0; slot < system.planets.size(); ++slot) {
    const Worldgen::SystemPlanet& planet = system.planets[slot];
    PCG::Point& point = points.emplace_back();
    point.name = (planet.parent < 0 ? "Planet " : "Moon ") +
                 std::to_string(slot + 1);
    if (slot < system.orbits.positions.size()) {
      const Worldgen::OrbitPoint& at = system.orbits.positions[slot];
      point.position = {at.x, at.y, at.z};
    }
    nlohmann::json& attributes = point.attributes;
    attributes["seed"] = planet.seed;
    attributes["size"] = planet.size;
    // planets, then prime planets
    const bool prime = (int)slot >= system.star.planets;
    attributes["prime"] = prime;
    attributes["atmosphere_variant"] = prime ? prime_atmosphere_variant : -1;
    attributes["terrain_variant"] =
        system.star.type == content.stars.special_type &&
                special_terrain_variant >= 0
            ? special_terrain_variant
        : prime ? prime_terrain_variant
                : -1;
    attributes["parent"] = planet.parent;
    attributes["radius"] = slot < system.orbits.radius.size()
                               ? system.orbits.radius[slot]
                               : 0.0f;
    attributes["rings"] = slot < system.orbits.rings.size() &&
                          system.orbits.rings[slot];
    if (slot < system.biomes.size()) {
      attributes["biome"] = system.biomes[slot].biome;
      attributes["subtype"] = system.biomes[slot].subtype;
      attributes["force_continents"] = system.biomes[slot].force_continents;
    }
    attributes["star_type"] = system.star.type;
    attributes["race"] = system.star.race;
    // Its own day (a Spin turning its lighting): the system's day axis and
    // length, as the reference game turns every planet's sky
    attributes["axis"] = {system.day_axis.x, system.day_axis.y,
                          system.day_axis.z};
    if (content.day.day_length > 0)
      attributes["day_length"] = content.day.day_length;
    // A sun of its own, for scenes that give each planet one (the reference
    // game's main sun is sun 0 for all)
    attributes["sun"] =
        system.suns.empty() ? 0 : static_cast<int>(slot % system.suns.size());
    attributes["fog_layers"] = fog_layers;
  }
  return true;
}

}  // namespace ProcWorld
