// Checks must run in release builds too
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>

#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <set>

#include <nlohmann/json.hpp>

#include "content_json.h"
#include "water/wave_cascades.h"
#include "api/planet_grid.h"
#include "api/region.h"
#include "terrain/polygonizer.h"
#include "engine/pcg/procmodel/descriptor/model_descriptor_parser.h"
#include "engine/pcg/points/spawner_generator.h"
#include "engine/pcg/procworld/fleet_source.h"
#include "engine/pcg/procworld/generator_settings.h"
#include "engine/pcg/procworld/instancing/building_library.h"
#include "engine/pcg/procworld/instancing/point_instancer.h"
#include "core/random.h"

namespace Tests {

static const char* project = "projects/example-project";

// A turned, scaled and moved matrix comes back from its scene transform
static void TestSceneTransform() {
  glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(1, -2, 3));
  m = glm::rotate(m, glm::radians(30.0f), glm::vec3(0, 1, 0));
  m = glm::rotate(m, glm::radians(-50.0f), glm::vec3(1, 0, 0));
  m = glm::rotate(m, glm::radians(70.0f), glm::vec3(0, 0, 1));
  m = glm::scale(m, glm::vec3(2, 0.5f, 3));
  float rows[4][3];
  Worldgen::SceneMatrix(ProcWorld::SceneTransformOf(m), rows);
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 3; ++k)
      assert(std::fabs(rows[r][k] - m[r][k]) < 1e-4f);
}

// The example glbs as scenes: a module's part locators, a tower level's mesh
// and the locators levels snap on
static void TestGlbScenes() {
  const auto room = ProcWorld::LoadGlbScene(
      std::string(project) + "/models/buildings/room_door.glb");
  assert(room && room->children.size() == 6);
  for (const Worldgen::SceneNode& n : room->children)
    assert(n.kind == Worldgen::SceneNodeKind::Locator);
  assert(room->children[0].name == "FLOOR_1");

  const auto level = ProcWorld::LoadGlbScene(
      std::string(project) + "/models/buildings/tower_mid.glb");
  assert(level && level->children.size() == 3);
  assert(level->children[0].kind == Worldgen::SceneNodeKind::Mesh);
  assert(level->children[0].attributes.size() == 6);
  assert(level->children[2].name == "LEVEL_OUT_1" &&
         level->children[2].transform.translation[1] == 3.0f);
  assert(!ProcWorld::LoadGlbScene("missing.glb"));
}

// The example planet's styles: outposts solve for most seeds, from the kit's
// parts; towers grow from their base
static void TestExampleStyles() {
  std::ifstream file(std::string(project) + "/worldgen/planet.json");
  std::stringstream text;
  text << file.rdbuf();
  Worldgen::PlanetContent planet;
  assert(Worldgen::Json::LoadPlanetContent(text.str(), planet));
  assert(planet.building_styles.size() == 3);
  ProcWorld::BuildingLibrary library(planet.building_styles, project);
  int solved = 0;
  for (uint64_t seed = 1; seed <= 20; ++seed) {
    const auto pieces = library.Structure(0, seed);
    assert(pieces == library.Structure(0, seed));  // kept
    solved += !pieces->empty();
    for (const Worldgen::BuildingPiece& piece : *pieces)
      assert(piece.model.rfind("models/buildings/", 0) == 0);
  }
  assert(solved >= 15);
  const auto tower = library.Structure(1, 5);
  assert(tower->size() >= 2 &&
         tower->front().model == "models/buildings/tower_base.glb");
  assert(library.Structure(7, 5)->empty());
  std::cout << "Buildings: OK (" << solved << "/20 outposts)" << std::endl;
}

// The example vehicles: a fleet of six weighted vehicles and a patrol, each
// taking a rover or a skiff, whose descriptors parse. The Fleet source's
// points carry what the craft generator made them from: the same models,
// seeds, texture inputs and places; an old save's craft reads as a spawner
// instancing one
static void TestExampleVehicles() {
  std::ifstream file(std::string(project) + "/worldgen/vehicles.json");
  std::stringstream text;
  text << file.rdbuf();
  Worldgen::VehicleContent content;
  assert(Worldgen::Json::LoadVehicleContent(text.str(), content));
  std::set<std::string> models;
  for (uint64_t seed = 1; seed <= 20; ++seed) {
    const auto fleet = Worldgen::BuildFleet(content, seed, seed % 2 == 0);
    if (seed % 2 == 1)
      assert(fleet.size() == 7 && fleet.back().slot.hint == "PATROL");
    for (const Worldgen::FleetEntry& entry : fleet)
      models.insert(
          Worldgen::BuildVehicle(content, entry.slot, entry.seed).model);

    ProcWorld::FleetSource source;
    source.seed = seed;
    source.lawless = seed % 2 == 0;
    source.legacy_colours = seed % 3 == 0;
    source.bounds_min = glm::vec3(-10.0f, 0.0f, -20.0f);
    source.bounds_max = glm::vec3(30.0f, 5.0f, 40.0f);
    std::vector<PCG::Point> points;
    std::string error;
    assert(source.Build(project, points, error));
    assert(points.size() == fleet.size());  // every slot has a model
    const ProcWorld::PointInstancer::Models by_model{"", "model", true};
    for (size_t at = 0; at < points.size(); at++) {
      const Worldgen::FleetEntry& entry = fleet[at];
      const PCG::Point& point = points[at];
      assert(ProcWorld::PointInstancer::ModelOf(point, by_model) ==
             Worldgen::BuildVehicle(content, entry.slot, entry.seed).model);
      assert(point.attributes.at("seed").get<uint64_t>() == entry.seed);
      assert(point.attributes.at("hint").get<std::string>() ==
             entry.slot.hint);
      const Worldgen::TextureInput expected = Worldgen::BuildVehicleTextures(
          content, entry.seed, source.legacy_colours);
      Worldgen::TextureInput input;
      assert(Worldgen::Json::LoadTextureInput(
          point.attributes.at("textures").dump(), input));
      assert(input.seed == expected.seed &&
             input.palettes.size() == expected.palettes.size());
      for (size_t i = 0; i < input.palettes.size(); i++)
        for (int c = 0; c < 5; c++)
          assert(input.palettes[i].colours[c] ==
                 expected.palettes[i].colours[c]);
      Worldgen::Random r = Worldgen::Random::FromSeed(
          entry.seed ^ 0x9e3779b97f4a7c15ull, true);
      const glm::vec3 t(r.NextFloat(), r.NextFloat(), r.NextFloat());
      assert(point.position ==
             glm::mix(source.bounds_min, source.bounds_max, t));
      const glm::quat heading = glm::quat(
          glm::radians(glm::vec3(0.0f, r.NextFloat() * 360.0f, 0.0f)));
      assert(std::abs(glm::dot(point.rotation, heading)) > 0.9999f);
    }
  }
  assert(models ==
         std::set<std::string>({"procmodel:models/vehicles/rover.json",
                                "procmodel:models/vehicles/skiff.json"}));

  const auto old = ProcWorld::CreateGenerator({{"type", "Craft"},
                                               {"content", "worldgen/v.json"},
                                               {"seed", 9},
                                               {"lawless", true},
                                               {"legacy_colours", true}});
  assert(old && old->GetType() == PCG::GeneratorType::Spawner);
  const auto& spawner = static_cast<const PCG::SpawnerGenerator&>(*old);
  const auto* fleet =
      dynamic_cast<const ProcWorld::FleetSource*>(spawner.source.get());
  assert(fleet && fleet->content_path == "worldgen/v.json" &&
         fleet->seed == 9 && fleet->lawless && fleet->legacy_colours);
  assert(spawner.output == PCG::SpawnOutput::Instances &&
         spawner.model.empty() && spawner.model_attribute == "model" &&
         spawner.attribute_is_model && spawner.texture_size == 512);
  for (const std::string& model : models) {
    const std::filesystem::path path =
        std::filesystem::path(project) / model.substr(model.find(':') + 1);
    std::ifstream descriptor(path);
    ProcModel::ModelDescriptor d;
    assert(ProcModel::ModelDescriptorParser::FromJson(
        nlohmann::json::parse(descriptor), d));
    assert(std::filesystem::exists(path.parent_path() / d.path));
  }
  std::cout << "Vehicles: OK (" << models.size() << " models)" << std::endl;
}

// The example sea: the region terrain has a sea level and the planet a wave
// list per water state, rougher state by state, each split into cascades
static void TestExampleSea() {
  const auto read = [](const std::string& name) {
    std::ifstream file(std::string(project) + "/worldgen/" + name);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
  };
  Worldgen::RegionContent region;
  assert(Worldgen::Json::LoadRegionContent(read("region.json"), region));
  assert(region.terrain.sea_level > 0.0f);
  // A good share of the ground lies under it, so it shows: terrain heights
  // over a sample of coarse regions around the planet
  {
    const int level = 3;
    const int side = Worldgen::PlanetGrid::CellsPerSide(region.radius, level);
    std::vector<float> heights;
    for (int face = 0; face < 6; ++face)
      for (int i = 0; i < side; i += 2)
        for (int j = 0; j < side; j += 2) {
          int centre[3];
          Worldgen::PlanetGrid::CellCentre({face, i, j, level}, region.radius,
                                           centre);
          const Worldgen::Region built = Worldgen::BuildRegion(
              region, centre[0], centre[1], centre[2], level);
          for (const auto& vertex : built.mesh) {
            float p[3], n[3];
            Worldgen::Polygonizer::DecodeVertex(vertex, p, n);
            const float x = p[0] + built.origin[0], y = p[1] + built.origin[1],
                        z = p[2] + built.origin[2];
            heights.push_back(std::sqrt(x * x + y * y + z * z) - region.radius);
          }
        }
    std::sort(heights.begin(), heights.end());
    size_t under = 0;
    while (under < heights.size() && heights[under] < region.terrain.sea_level)
      ++under;
    const double share = double(under) / double(heights.size());
    assert(share > 0.2 && share < 0.8);
    std::cout << "Sea: " << int(share * 100.0) << "% of the ground under it"
              << std::endl;
  }
  Worldgen::PlanetContent planet;
  assert(Worldgen::Json::LoadPlanetContent(read("planet.json"), planet));
  const Worldgen::WaterWaveSettings& waves = planet.water_waves;
  assert(waves.states.size() == planet.water_states.weights[0].size());

  float previous = 0.0f;
  std::string sums;
  for (int state = 0; state < int(waves.states.size()); ++state) {
    Worldgen::WaveField field;
    Worldgen::SetWaterState(field, state, 0.0f);
    Worldgen::UpdateWaves(waves, 0.1f, field);
    assert(!field.waves.empty() && field.wave_sum > previous);
    previous = field.wave_sum;
    sums += " " + std::to_string(field.wave_sum).substr(0, 5);

    std::vector<Worldgen::Wave> sorted = field.waves;
    Worldgen::SortWaves(sorted);
    const Worldgen::WaveCascadeSettings settings;
    const Worldgen::WaveCascades cascades =
        Worldgen::BuildWaveCascades(sorted, settings, Worldgen::WaveFrame());
    assert(!cascades.groups.empty());
    assert(int(cascades.starts.size()) == settings.count + 1);
    for (int c = 0; c < settings.count; ++c)
      assert(cascades.starts[c] <= cascades.starts[c + 1]);
    assert(cascades.starts.back() == int(cascades.groups.size()));
  }
  // A storm stays a sea, not a mountain range
  assert(previous < 10.0f);
  std::cout << "Sea: OK (wave sums" << sums << ")" << std::endl;
}

void TestBuildings() {
  TestSceneTransform();
  TestGlbScenes();
  TestExampleStyles();
  TestExampleVehicles();
  TestExampleSea();
}

}  // namespace Tests
