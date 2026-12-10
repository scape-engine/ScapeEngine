#ifndef STAR_SYSTEM_SOURCE_H
#define STAR_SYSTEM_SOURCE_H

#include <string>

#include "engine/pcg/points/point_source.h"

#include "api/star_system.h"

namespace ProcWorld {

// The star system at an address (worldgen's BuildSystem over the system
// content, JSON, project-relative), the star at the origin. Its outputs are
// the content's: "planets" and "suns", then "space_pois", "station" and
// "asteroids" when the content has their rules, and
// "voxel_asteroids" when it has a voxel asteroid grid, and "space_sky" when
// it has a space fog layer.
// "planets": one point per planet slot at its orbit position. Each point's
// attributes: "seed", "size",
// "parent" (a moon's planet slot; -1: a planet), "radius" (its orbit
// layout's), "rings", and, when the star type has biome rules, "biome",
// "subtype" and "force_continents"; the star's "star_type" and "race"; and
// "sun", a sun of its own (slot modulo the suns) for planets that don't
// share the first's, and "fog_layers", the system's fog layer as a
// HeightFogComponent's "layers_" (none: empty). "suns": one point per sun, on the day's
// direction at angle 0, as far out as its star sits (unplaced, 1 m), with
// "index", "spread" (how far the day's turn spreads it off that direction:
// SpreadComponent), "scale", "look", "placed", "star_type", the day's "axis"
// ([x, y, z]) and "day_length" (none when the content has no day), and the
// content's "light_clamp", "clamp_fade_start" and "clamp_fade_length", and
// how it darkens the space sky (SunDarkeningComponent): "darken_distance" (0
// unplaced: never), "darken_extent_scale" and the system's "extent".
// "space_pois": one per placed POI, named after its item, scaled as it is,
// with "seed", "index", "type" (the content's name for it, else its number),
// "item" (its id), "hidden", "discovery" and "radius" (its clearance).
// "station": the station, its -z along its facing, with "seed" and
// "warp_in" (where a traveller arrives, [x, y, z]).
// "asteroids": one per asteroid of the ring and the surround, with "index"
// and "data" (what an instance reads: two random rotations, a seed-like value
// and the scale).
// "voxel_asteroids": one per filled cell of the voxel asteroid grid about
// `grid_centre` (a viewer's cell), turned as the grid turns it, with "seed",
// "size" (its region's scale), "material" and "cell": what a "voxel:" model
// makes it from.
// "space_sky": one point at the origin with "gradient", the system's sky
// colours about the sun as seen from space (a SpaceSkyComponent's
// "gradient_"), and "fog_layers", its fog layer (an in-space
// HeightFogComponent's "layers_")
class StarSystemSource : public PCG::PointSource {
public:
  std::string Type() const override { return "StarSystem"; }
  std::unique_ptr<PCG::PointSource> Clone() const override {
    return std::make_unique<StarSystemSource>(*this);
  }
  nlohmann::json Write() const override;
  void Read(const nlohmann::json& in) override;
  std::vector<std::string> Outputs(
      const std::filesystem::path& root) const override;
  bool Build(const std::filesystem::path& root,
             std::vector<PCG::Point>& points,
             std::string& error) const override;

  std::string content_path = "worldgen/system.json";
  Worldgen::SystemAddress address;
  // The voxel asteroid grid's inputs: the reference game draws its grid seeds
  // from a counter running through its session
  uint64_t grid_seed = 0;
  int asteroid_level = 1;  // 1, 2: more of the rare kind
  int grid_centre[3] = {0, 0, 0};
  // The planet content's atmosphere variant prime planets' points carry
  // (atmosphere_variant; export_planet writes the prime one first); -1: none
  int prime_atmosphere_variant = 0;
  // The planet content's terrain rules variants prime planets' and a special
  // system's planets' points carry (terrain_variant; export_planet writes
  // prime 0, special 1); -1: none
  int prime_terrain_variant = 0;
  int special_terrain_variant = 1;
};

}  // namespace ProcWorld

#endif  // STAR_SYSTEM_SOURCE_H
