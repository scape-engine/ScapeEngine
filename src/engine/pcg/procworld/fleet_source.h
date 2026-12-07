#ifndef FLEET_SOURCE_H
#define FLEET_SOURCE_H

#include <cstdint>
#include <string>

#include <glm/glm.hpp>

#include "engine/pcg/points/point_source.h"

namespace ProcWorld {

// An area's vehicles (worldgen's BuildFleet over the vehicle content, JSON,
// project-relative, for the seed): one point per vehicle a model fits, at a
// place and heading (about +y) its seed gives inside [bounds_min,
// bounds_max], named after its model. Each point's attributes: "model" (the
// content's source for it), "seed", "group", "role", "class", "hint" and
// "textures" (its procedural textures' input, worldgen's TextureInput as
// JSON: the palettes its seed draws, the older way with legacy_colours)
// TODO: vehicles can overlap; space them by their models' bounds
class FleetSource : public PCG::PointSource {
public:
  std::string Type() const override { return "Fleet"; }
  std::unique_ptr<PCG::PointSource> Clone() const override {
    return std::make_unique<FleetSource>(*this);
  }
  nlohmann::json Write() const override;
  void Read(const nlohmann::json& in) override;
  bool Build(const std::filesystem::path& root,
             std::vector<PCG::Point>& points,
             std::string& error) const override;

  std::string content_path = "worldgen/vehicles.json";
  uint64_t seed = 1;
  // A lawless area: its fleet's vehicles change class at the content's
  // chances
  bool lawless = false;
  // Vehicles keeping legacy colours (an old save's flag): their palettes are
  // drawn the older way
  bool legacy_colours = false;
  glm::vec3 bounds_min{0.0f};
  glm::vec3 bounds_max{512.0f};
};

}  // namespace ProcWorld

#endif  // FLEET_SOURCE_H
