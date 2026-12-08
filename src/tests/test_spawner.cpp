// Checks must run in release builds too
#undef NDEBUG
#include <cassert>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/ecs/components/activation_component.h"
#include "engine/ecs/components/light_component.h"
#include "engine/ecs/components/motion_component.h"
#include "engine/ecs/components/transform_component.h"
#include "engine/paging/activation.h"
#include "engine/paging/viewers.h"
#include "engine/pcg/points/spawner_generator.h"
#include "engine/pcg/procworld/generator_settings.h"
#include "engine/pcg/procworld/instancing/point_instancer.h"
#include "engine/pcg/procworld/instancing/region_instancer.h"
#include "engine/pcg/procworld/star_system_source.h"
#include "engine/renderer/skybox/atmosphere.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/sky_json.h"

#include "content_json.h"

namespace Tests {

// A grid's points are named and seeded apart; bindings set a point's
// attributes into a template's settings, through a table when given; a
// spawner's settings read back the same
void TestSpawner() {
  PCG::GridSource grid;
  grid.count = {3, 2};
  grid.spacing = 10.0f;
  std::vector<PCG::Point> points;
  std::string error;
  assert(grid.Build({}, points, error) && points.size() == 6);
  std::set<std::string> names;
  std::set<uint64_t> seeds;
  for (const PCG::Point& point : points) {
    names.insert(point.name);
    seeds.insert(point.attributes.at("seed").get<uint64_t>());
  }
  assert(names.size() == 6 && seeds.size() == 6);
  // Centred on the origin
  assert(points.front().position == glm::vec3(-10.0f, 0.0f, -5.0f));
  assert(points.back().position == glm::vec3(10.0f, 0.0f, 5.0f));

  PCG::Point point;
  point.attributes = {{"seed", 42}, {"biome", 1}, {"size", 2}};
  const nlohmann::json profile = {
      {"seed", 1}, {"planet", "worldgen/planet.json"}, {"stages", {}}};
  const std::vector<PCG::SpawnerGenerator::Binding> bindings = {
      {"seed", "/seed"},
      {"biome", "/planet", {{"1", "worldgen/lush.json"}}},
      {"size", "/stages/herds/grid", {{"5", 3}}},  // not in the table: kept
      {"missing", "/seed"},                        // no such attribute
      {"seed", "seed"}};                           // not a JSON pointer
  const nlohmann::json settings = PCG::SpawnSettings(profile, point, bindings);
  assert(settings.at("seed") == 42);
  assert(settings.at("planet") == "worldgen/lush.json");
  assert(settings.at("stages").empty());

  // Component bindings set the components' fields, never the settings
  const std::vector<PCG::SpawnerGenerator::Binding> to_components = {
      {"seed", "/components/orbit/period_"},
      {"biome", "/components/directional_light/enabled_", {{"1", true}}},
      {"size", "/seed"}};
  const nlohmann::json components = PCG::SpawnComponents(
      {{"orbit", nlohmann::json::object()},
       {"directional_light", {{"enabled_", false}}}},
      point, to_components);
  assert(components.at("orbit").at("period_") == 42);
  assert(components.at("directional_light").at("enabled_") == true);
  assert(PCG::SpawnSettings(profile, point, to_components).at("seed") == 2);
  assert(!PCG::SpawnSettings(profile, point, to_components)
              .contains("components"));
  // And they read onto an entity as a scene's do
  {
    ECS ecs;
    auto [entity, transform] = ecs.CreateEntity("Sun");
    SceneSerializer::ReadComponents(ecs, entity, components, {});
    assert(ecs.Get<OrbitComponent>(entity).period_ == 42.0);
    assert(ecs.Get<DirectionalLightComponent>(entity).enabled_);
  }

  PCG::SpawnerGenerator spawner;
  spawner.source = ProcWorld::CreatePointSource(
      {{"type", "StarSystem"},
       {"content", "worldgen/system.json"},
       {"address", {{"x", 5}, {"index", 7}}}});
  assert(spawner.source && spawner.source->Type() == "StarSystem");
  spawner.template_profile = "profiles/planet.generator";
  spawner.bindings = bindings;
  spawner.components = {{"look_at", nlohmann::json::object()}};
  const nlohmann::json written = ProcWorld::WriteSettings(spawner);
  const auto read = ProcWorld::CreateGenerator(written);
  assert(read && read->GetType() == PCG::GeneratorType::Spawner);
  const auto& back = static_cast<const PCG::SpawnerGenerator&>(*read);
  assert(back.template_profile == spawner.template_profile);
  assert(back.bindings == spawner.bindings);
  assert(back.source->Write() == spawner.source->Write());
  assert(back.components == spawner.components);

  // The example project's system: a point per planet slot, each with a
  // planet's inputs
  const std::filesystem::path example =
      std::filesystem::path(__FILE__).parent_path() /
      "../../projects/example-project";
  if (std::filesystem::exists(example / "worldgen/system.json")) {
    std::vector<PCG::Point> planets;
    assert(spawner.source->Build(example, planets, error));
    assert(!planets.empty());
    for (const PCG::Point& planet : planets)
      assert(planet.attributes.contains("seed") &&
             planet.attributes.contains("size"));
    std::cout << planets.size() << " planets, the first "
              << planets.front().attributes.dump() << "\n";

    // Its suns: one or more, all on the day's angle-0 direction (unplaced
    // ones 1 m out), each with the day's axis and its spread; each planet
    // has the same axis for its own day, and a sun of its own among them
    auto& system = static_cast<ProcWorld::StarSystemSource&>(*spawner.source);
    system.output = "suns";
    assert(ProcWorld::CreatePointSource(system.Write())->Write() ==
           system.Write());
    std::vector<PCG::Point> suns;
    assert(spawner.source->Build(example, suns, error) && !suns.empty());
    const glm::vec3 direction = glm::normalize(suns.front().position);
    for (const PCG::Point& sun : suns) {
      assert(sun.attributes.at("axis").size() == 3);
      assert(sun.attributes.contains("spread"));
      assert(glm::length(glm::normalize(sun.position) - direction) < 1e-5f);
      if (!sun.attributes.at("placed").get<bool>()) {
        assert(std::abs(glm::length(sun.position) - 1.0f) < 1e-4f);
        assert(sun.attributes.at("darken_distance").get<float>() == 0.0f);
      }
      assert(sun.attributes.contains("darken_extent_scale") &&
             sun.attributes.at("extent").get<float>() > 0.0f);
    }
    for (const PCG::Point& planet : planets) {
      assert(planet.attributes.at("axis") ==
             suns.front().attributes.at("axis"));
      assert(planet.attributes.at("sun").get<int>() <
             static_cast<int>(suns.size()));
    }

    // Its sky rules make systems of two and three suns too: the first of
    // each, for scenes to show
    int found[4] = {-1, -1, -1, -1};
    for (int index = 0; index < 256; ++index) {
      system.address.index = index;
      std::vector<PCG::Point> some;
      assert(system.Build(example, some, error));
      if (some.size() < 4 && found[some.size()] < 0)
        found[some.size()] = index;
    }
    assert(found[2] >= 0 && found[3] >= 0);
    std::cout << "two suns at index " << found[2] << ", three at "
              << found[3] << "\n";
    std::cout << suns.size() << " suns, the first "
              << suns.front().attributes.dump() << "\n";

    // With a fog layer in its content each planet carries it, bound into a
    // planet's sky fog by the default binding
    nlohmann::json content =
        nlohmann::json::parse(std::ifstream(example / "worldgen/system.json"));
    const nlohmann::json grey = {{"r", 0.5}, {"g", 0.5}, {"b", 0.5}, {"a", 1}};
    content["space_fog"] = {
        {"colours",
         {nlohmann::json::array({{{"mid", grey}, {"top", grey}}}),
          nlohmann::json::array({{{"mid", grey}}})}},
        {"layer", {{"density", 0.0004}, {"min_height", 3000}}}};
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "scape_fog_layer_test";
    std::filesystem::create_directories(root / "worldgen");
    std::ofstream(root / "worldgen/system.json") << content.dump();
    system.output = "planets";
    system.address.index = 1;
    std::vector<PCG::Point> fogged;
    assert(system.Build(root, fogged, error) && !fogged.empty());
    const nlohmann::json& layers = fogged.front().attributes.at("fog_layers");
    assert(layers.size() == 1);
    const FogLayer layer = layers[0].get<FogLayer>();
    assert(layer.density_ == 0.0004f && layer.min_height_ == 3000.0f &&
           std::abs(layer.gradient_.base_.r - 0.2150f) < 1e-3f);
    const nlohmann::json bound = PCG::SpawnSettings(
        {{"sky", {{"fog_settings", {{"density_", 0.001}}}}}}, fogged.front(),
        {{"fog_layers", "/sky/fog_settings/layers_"}});
    const HeightFogComponent fog =
        bound.at("sky").at("fog_settings").get<HeightFogComponent>();
    assert(fog.layers_.size() == 1 && fog.layers_[0] == layer &&
           fog.density_ == 0.001f);
    // Its space sky: one point with the layer's gradient, which a space sky
    // component takes and a scene keeps
    system.output = "space_sky";
    std::vector<PCG::Point> space;
    assert(system.Build(root, space, error) && space.size() == 1);
    SpaceSkyComponent sky;
    sky.gradient_ = space[0].attributes.at("gradient").get<DirectionalGradient>();
    assert(sky.gradient_ == layer.gradient_);
    assert(space[0].attributes.at("fog_layers") ==
           nlohmann::json::array({layer}));
    {
      ECS ecs;
      auto [entity, transform] = ecs.CreateEntity("Space");
      SceneSerializer::ReadComponents(ecs, entity, {{"space_sky", sky}}, {});
      assert(ecs.Get<SpaceSkyComponent>(entity) == sky);
      // With no atmosphere the sky has no air, not the default ground
      const AtmosphereView view = Atmosphere::Gather(ecs, glm::vec3(0.0f));
      assert(view.space == sky && view.settings.ground_radius_ == 0.0f &&
             view.settings.atmosphere_height_ == 0.0f);
      // In space the suns are seen from the viewer
      auto [sun, sun_transform] = ecs.CreateEntity("Sun");
      ecs.Add<DirectionalLightComponent>(sun).sun_index_ = 0;
      sun_transform.model_ =
          glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, 1000));
      const glm::vec3 from(0, 0, 2000);
      const AtmosphereView seen = Atmosphere::Gather(ecs, from);
      assert(seen.centre == from && seen.sun_light == sun &&
             glm::length(seen.sun_direction - glm::vec3(0, 0, -1)) < 1e-6f);
      ecs.Add<SkyAtmosphereComponent>(entity);
      assert(Atmosphere::Gather(ecs, glm::vec3(0.0f)).settings.ground_radius_ >
             0.0f);
    }
    std::filesystem::remove_all(root);

    // The content's other sets: its POIs, named after their items and of
    // its types; its station; its asteroids
    const std::vector<std::string> outputs = system.Outputs(example);
    for (const char* output : {"planets", "suns", "space_pois", "station",
                               "asteroids"})
      assert(std::find(outputs.begin(), outputs.end(), output) !=
             outputs.end());
    Worldgen::SystemContent read;
    {
      std::ifstream file(example / "worldgen/system.json");
      std::stringstream text;
      text << file.rdbuf();
      assert(Worldgen::Json::LoadSystemContent(text.str(), read, nullptr));
    }
    system.address.index = 1;
    const Worldgen::StarSystem built =
        Worldgen::BuildSystem(read, system.address);
    system.output = "space_pois";
    std::vector<PCG::Point> pois;
    assert(system.Build(example, pois, error) && !pois.empty());
    size_t placed = 0;
    for (const Worldgen::PoiPlacement& at : built.poi_placements)
      placed += at.placed;
    assert(pois.size() == placed);
    for (const PCG::Point& poi : pois) {
      const std::string type = poi.attributes.at("type").get<std::string>();
      const std::string item = poi.attributes.at("item").get<std::string>();
      assert((type == "Wreck" && item == "WRECK") ||
             (type == "Beacon" && item == "BEACON"));
      assert(poi.name.starts_with(item + " "));
      const size_t index = poi.attributes.at("index").get<size_t>();
      const Worldgen::Vec4& at = built.poi_placements[index].position;
      assert(poi.position == glm::vec3(at.x, at.y, at.z));
    }
    system.output = "station";
    std::vector<PCG::Point> station;
    assert(system.Build(example, station, error) && station.size() == 1);
    assert(station[0].attributes.at("seed").get<uint64_t>() ==
           built.station.seed);
    // Its -z along its facing
    const glm::vec3 facing = glm::normalize(
        glm::vec3(built.station.facing.x, built.station.facing.y,
                  built.station.facing.z));
    assert(glm::length(station[0].rotation * glm::vec3(0, 0, -1) - facing) <
           1e-4f);
    system.output = "asteroids";
    std::vector<PCG::Point> asteroids;
    assert(system.Build(example, asteroids, error) && !asteroids.empty() &&
           asteroids.size() == built.asteroids.size());
    // Its voxel asteroid grid: a point per filled cell with what a "voxel:"
    // model makes it from; the grid settings read back the same
    assert(std::find(outputs.begin(), outputs.end(), "voxel_asteroids") !=
           outputs.end());
    system.output = "voxel_asteroids";
    system.grid_seed = 7;
    system.grid_centre[1] = 2;
    const auto again = ProcWorld::CreatePointSource(system.Write());
    assert(again->Write() == system.Write());
    std::vector<PCG::Point> voxels;
    assert(system.Build(example, voxels, error) && !voxels.empty());
    const auto grid = Worldgen::BuildVoxelAsteroids(
        read, built, system.grid_seed, system.asteroid_level,
        system.grid_centre);
    assert(voxels.size() == grid.size());
    std::set<int> cells;
    for (size_t i = 0; i < voxels.size(); ++i) {
      const PCG::Point& voxel = voxels[i];
      assert(voxel.attributes.at("seed").get<uint64_t>() == grid[i].pick.seed);
      cells.insert(voxel.attributes.at("cell").get<int>());
      // Turned as the grid turns it: its rotation takes x to the matrix's
      const float* m = grid[i].matrix.m;
      assert(glm::length(voxel.rotation * glm::vec3(1, 0, 0) -
                         glm::normalize(glm::vec3(m[0], m[1], m[2]))) < 1e-4f);
    }
    assert(cells.size() == voxels.size());
    std::vector<Worldgen::TerrainVertex> mesh;
    assert(Worldgen::MakeAsteroidMesh(
               {voxels[0].attributes.at("size").get<int>(),
                voxels[0].attributes.at("material").get<int>(),
                voxels[0].attributes.at("seed").get<uint64_t>()},
               read.asteroid_voxels, read.asteroid_mesh, mesh) &&
           !mesh.empty());
    std::cout << voxels.size() << " voxel asteroids, the first "
              << mesh.size() << " vertices\n";
    system.output = "asteroids";
    // A set the content doesn't have
    std::filesystem::create_directories(root / "worldgen");
    nlohmann::json bare =
        nlohmann::json::parse(std::ifstream(example / "worldgen/system.json"));
    bare.erase("pois");
    std::ofstream(root / "worldgen/system.json") << bare.dump();
    std::vector<PCG::Point> none;
    system.output = "space_pois";
    assert(!system.Build(root, none, error) && none.empty());
    std::filesystem::remove_all(root);
    std::cout << pois.size() << " POIs, " << asteroids.size()
              << " asteroids\n";
  }

  // Instances: each point's model by its attribute's table entry, else the
  // default; the settings read back the same
  {
    ProcWorld::PointInstancer::Models models{
        "primitive:sphere", "type", false, {{"Wreck", "primitive:cube"}}};
    PCG::Point wreck, beacon;
    wreck.attributes = {{"type", "Wreck"}};
    beacon.attributes = {{"type", "Beacon"}};
    assert(ProcWorld::PointInstancer::ModelOf(wreck, models) ==
           "primitive:cube");
    assert(ProcWorld::PointInstancer::ModelOf(beacon, models) ==
           "primitive:sphere");
    models.model.clear();
    assert(ProcWorld::PointInstancer::ModelOf(beacon, models).empty());
    // The value itself as the model
    models.by_value = true;
    assert(ProcWorld::PointInstancer::ModelOf(beacon, models) == "Beacon");

    PCG::SpawnerGenerator instancing;
    instancing.output = PCG::SpawnOutput::Instances;
    instancing.model = "models/rock.glb";
    instancing.model_attribute = "type";
    instancing.attribute_is_model = true;
    instancing.models = {{"Wreck", "primitive:cube"}};
    instancing.texture_size = 256;
    const auto back =
        ProcWorld::CreateGenerator(ProcWorld::WriteSettings(instancing));
    const auto& again = static_cast<const PCG::SpawnerGenerator&>(*back);
    assert(again.output == PCG::SpawnOutput::Instances &&
           again.model == instancing.model &&
           again.model_attribute == "type" && again.attribute_is_model &&
           again.models == instancing.models && again.texture_size == 256);
  }

  // A region's objects as placements: each the next seed from the region's
  // first (Tags'), unless tagged, in the region, the decorator's w lanes
  // cleared, with its kind's fade distances
  {
    Worldgen::RegionContent content;
    content.objects.resize(2);
    content.objects[0].id = "primitive:cube";
    content.objects[1].id = "procmodel:tree.json";
    content.objects[1].spawn.fade_start = 100.0f;
    content.objects[1].spawn.fade_end = 150.0f;
    Worldgen::Region region;
    region.origin[0] = 10.0f;
    region.origin[1] = 20.0f;
    region.origin[2] = 30.0f;
    std::array<float, 16> rows{};
    rows[0] = rows[5] = rows[10] = 2.0f;
    rows[3] = rows[7] = rows[11] = 9.0f;  // w lanes: not a projective row
    rows[12] = 1.0f;
    rows[13] = 2.0f;
    rows[14] = 3.0f;
    rows[15] = 5.0f;
    region.objects = {{1, {rows, rows}}, {0, {rows}}};
    const auto tags = ProcWorld::RegionInstancer::Tags(region);
    auto placements =
        ProcWorld::RegionInstancer::ObjectPlacements(region, content);
    assert(placements.size() == 3);
    assert(placements[0].id == "procmodel:tree.json" &&
           placements[2].id == "primitive:cube");
    assert(placements[0].seed == tags[0][0].seed &&
           placements[1].seed == tags[0][1].seed &&
           placements[2].seed == tags[1][0].seed &&
           placements[1].seed == placements[0].seed + 1);
    assert(placements[0].fade_start == 100.0f &&
           placements[0].fade_end == 150.0f && placements[2].fade_end == 0.0f);
    const glm::mat4 expected =
        glm::translate(glm::mat4(1.0f), glm::vec3(1, 2, 3)) *
        glm::scale(glm::mat4(1.0f), glm::vec3(2.0f));
    assert(placements[0].matrix == expected);
    auto tagged = tags;
    tagged[1][0].seed = 77;
    tagged[1][0].key.index = 4;
    placements =
        ProcWorld::RegionInstancer::ObjectPlacements(region, content, &tagged);
    assert(placements[2].seed == 77 && placements[2].key.index == 4);
  }

  std::cout << "Spawner tests passed\n";
}

// Active within the distance of the extent, staying so a little farther;
// at most max_active of a parent's, the nearest; 0: always
void TestActivation() {
  ECS ecs;
  const Entity parent = std::get<0>(ecs.CreateEntity("System"));
  const auto place = [&](Entity entity, float x) {
    ecs.Get<TransformComponent>(entity).model_ =
        glm::translate(glm::mat4(1.0f), {x, 0.0f, 0.0f});
  };
  const auto make = [&](float x) {
    auto [entity, transform] = ecs.CreateEntity("Planet", parent);
    place(entity, x);
    auto& activation = ecs.Add<ActivationComponent>(entity);
    activation.distance = 100.0f;
    activation.extent = 50.0f;
    return entity;
  };
  const Entity near = make(120.0f), far = make(500.0f), edge = make(140.0f);
  const auto active = [&](Entity entity) {
    return ecs.Get<ActivationComponent>(entity).active_;
  };
  // The host alone: viewer entities need ECS::Main
  Viewers::SetHost(glm::vec3(0.0f));
  Viewers::Update(ecs);
  Activation::Update(ecs);
  assert(active(near) && active(edge) && !active(far));

  // 105 m past the edge's extent: within the slack only once active
  place(edge, 155.0f);
  Activation::Update(ecs);
  assert(active(edge));
  ecs.Get<ActivationComponent>(edge).active_ = false;
  Activation::Update(ecs);
  assert(!active(edge));

  place(edge, 140.0f);
  ecs.Get<ActivationComponent>(near).max_active = 1;
  ecs.Get<ActivationComponent>(edge).max_active = 1;
  Activation::Update(ecs);
  assert(active(near) && !active(edge));

  ecs.Get<ActivationComponent>(far).distance = 0.0f;
  Activation::Update(ecs);
  assert(active(far));
  Viewers::SetHost(std::nullopt);
  std::cout << "Activation tests passed\n";
}

}  // namespace Tests
