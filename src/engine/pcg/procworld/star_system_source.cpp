#include "star_system_source.h"

#include <fstream>
#include <sstream>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "content_json.h"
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
          {"points", suns ? "suns" : "planets"}};
}

void StarSystemSource::Read(const nlohmann::json& in) {
  content_path = in.value("content", content_path);
  if (const auto it = in.find("address"); it != in.end()) {
    address.x = it->value("x", address.x);
    address.y = it->value("y", address.y);
    address.z = it->value("z", address.z);
    address.galaxy = it->value("galaxy", address.galaxy);
    address.index = it->value("index", address.index);
  }
  suns = in.value("points", std::string(suns ? "suns" : "planets")) == "suns";
}

bool StarSystemSource::Build(const std::filesystem::path& root,
                             std::vector<PCG::Point>& points,
                             std::string& error) const {
  std::ifstream file(root / content_path);
  if (content_path.empty() || !file) {
    error = "Can't open " + (root / content_path).string();
    return false;
  }
  std::stringstream text;
  text << file.rdbuf();
  Worldgen::SystemContent content;
  if (!Worldgen::Json::LoadSystemContent(text.str(), content, &error))
    return false;

  const Worldgen::StarSystem system = Worldgen::BuildSystem(content, address);
  if (suns) {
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
          {"clamp_fade_length", content.day.clamp_fade_length}};
      // Content without a day has none to bind
      if (content.day.day_length > 0)
        point.attributes["day_length"] = content.day.day_length;
    }
    return true;
  }
  // The system's fog layer as a HeightFogComponent's layers (none: empty)
  nlohmann::json fog_layers = nlohmann::json::array();
  if (system.fog_layer) {
    const Worldgen::FogLayer& from = *system.fog_layer;
    const auto gradient = [](const Worldgen::DirectionalGradient& g) {
      DirectionalGradient to;
      to.base_ = glm::make_vec3(g.base);
      to.toward_ = glm::make_vec3(g.toward);
      to.away_ = glm::make_vec3(g.away);
      to.power_ = g.power;
      return to;
    };
    FogLayer layer;
    layer.density_ = from.density;
    layer.max_opacity_ = from.max;
    layer.ground_max_opacity_ = from.ground_max;
    layer.min_height_ = from.min_height;
    layer.gradient_ = gradient(from.gradient);
    layer.low_gradient_ = gradient(from.low_gradient);
    layer.colour_start_ = from.colour_start;
    layer.colour_length_ = from.colour_length;
    layer.near_colour_ = glm::make_vec3(from.near_colour);
    layer.near_distance_ = from.near_distance;
    layer.nearest_colour_ = glm::make_vec3(from.nearest_colour);
    layer.nearest_distance_ = from.nearest_distance;
    layer.follow_haze_ = from.follow_haze;
    fog_layers.push_back(layer);
  }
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
