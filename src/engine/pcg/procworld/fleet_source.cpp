#include "fleet_source.h"

#include <fstream>
#include <sstream>
#include <unordered_map>

#include <glm/gtc/quaternion.hpp>

#include "api/vehicle.h"
#include "content_json.h"
#include "core/random.h"

namespace ProcWorld {

nlohmann::json FleetSource::Write() const {
  return {{"type", Type()},
          {"content", content_path},
          {"seed", seed},
          {"lawless", lawless},
          {"legacy_colours", legacy_colours},
          {"bounds_min", {bounds_min.x, bounds_min.y, bounds_min.z}},
          {"bounds_max", {bounds_max.x, bounds_max.y, bounds_max.z}}};
}

void FleetSource::Read(const nlohmann::json& in) {
  content_path = in.value("content", content_path);
  seed = in.value("seed", seed);
  lawless = in.value("lawless", lawless);
  legacy_colours = in.value("legacy_colours", legacy_colours);
  for (const auto& [key, bound] :
       {std::pair{"bounds_min", &bounds_min}, {"bounds_max", &bounds_max}})
    if (const auto it = in.find(key); it != in.end() && it->size() == 3)
      *bound = {it->at(0).get<float>(), it->at(1).get<float>(),
                it->at(2).get<float>()};
}

bool FleetSource::Build(const std::filesystem::path& root,
                        std::vector<PCG::Point>& points,
                        std::string& error) const {
  std::ifstream file(root / content_path);
  if (content_path.empty() || !file) {
    error = "Can't open " + (root / content_path).string();
    return false;
  }
  std::stringstream text;
  text << file.rdbuf();
  Worldgen::VehicleContent content;
  if (!Worldgen::Json::LoadVehicleContent(text.str(), content, &error))
    return false;

  std::unordered_map<std::string, int> named;
  for (const Worldgen::FleetEntry& entry :
       Worldgen::BuildFleet(content, seed, lawless)) {
    const std::string model =
        Worldgen::BuildVehicle(content, entry.slot, entry.seed).model;
    if (model.empty())
      continue;  // no model fits its slot
    PCG::Point& point = points.emplace_back();
    const std::string stem = std::filesystem::path(model).stem().string();
    point.name = stem + " " + std::to_string(++named[stem]);
    // Apart from the stream that picks the model and its parts
    Worldgen::Random r =
        Worldgen::Random::FromSeed(entry.seed ^ 0x9e3779b97f4a7c15ull, true);
    const glm::vec3 t(r.NextFloat(), r.NextFloat(), r.NextFloat());
    point.position = glm::mix(bounds_min, bounds_max, t);
    point.rotation = glm::quat(glm::radians(
        glm::vec3(0.0f, r.NextFloat() * 360.0f, 0.0f)));
    point.attributes = {
        {"model", model},
        {"seed", entry.seed},
        {"group", entry.slot.group},
        {"role", entry.slot.role},
        {"class", entry.slot.class_id},
        {"hint", entry.slot.hint},
        {"textures",
         nlohmann::json::parse(Worldgen::Json::SaveTextureInput(
             Worldgen::BuildVehicleTextures(content, entry.seed,
                                            legacy_colours)))}};
  }
  return true;
}

}  // namespace ProcWorld
