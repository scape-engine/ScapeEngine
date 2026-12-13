#ifndef PCG_SPAWNER_GENERATOR_H
#define PCG_SPAWNER_GENERATOR_H

#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "engine/pcg/generator_base.h"
#include "engine/pcg/points/point_source.h"

namespace PCG {

enum class SpawnOutput {
  Entities,   // an entity per point: its components, and a generator from
              // the template profile when there is one
  Instances,  // a model per point, drawn instanced where it can be
};

// Makes a generator at each point of its source, as UE's PCG spawns actors
// at points: each starts from the template profile (a .generator asset) with
// its point's attributes bound into its settings, so a spawned generator is
// the profile plus its point's overrides. They're children of its volume,
// remade with it and never saved; each keeps its hand edits in its own edit
// layer, named after its point.
// A star system's planets are a spawner over the system's points with a
// planet profile; a city's blocks one over a grid with a block's
// TODO: a points graph (as UE's PCG graphs) making the points; Scape's graph
// only evaluates height fields, so the source is a setting for now
class SpawnerGenerator : public Generator {
public:
  SpawnerGenerator();
  SpawnerGenerator(const SpawnerGenerator& other);

  GeneratorType GetType() const override { return GeneratorType::Spawner; }
  std::string GetDisplayName() const override { return "Spawner"; }
  std::unique_ptr<Generator> Clone() const override {
    return std::make_unique<SpawnerGenerator>(*this);
  }

  // Where the points come from; never null
  std::unique_ptr<PointSource> source;
  SpawnOutput output = SpawnOutput::Entities;
  // Instances: each point's model source, its model_attribute's value itself
  // when attribute_is_model, else the table's entry for it (as text), else
  // `model` (empty: none). Sources as a region's objects name them:
  // "primitive:<shape>", "procmodel:<descriptor>" or a model path,
  // project-relative. A procmodel's composited textures (from a point's
  // "textures") are at most texture_size a side
  std::string model = "primitive:sphere";
  std::string model_attribute;
  bool attribute_is_model = false;
  nlohmann::json models = nlohmann::json::object();
  int texture_size = 512;
  // Made models (.lsystem) in this many variants, picked per point by its
  // seed; 1: one
  int model_variants = 1;
  // The profile each spawned generator starts from, project-relative
  std::string template_profile;
  // A point's attribute set into a setting, by JSON pointer ("/seed",
  // "/stages/herds/enabled"); with a table, the setting takes the table's
  // value for the attribute's (as text: "3"), and stays when it has none
  struct Binding {
    std::string attribute;
    std::string setting;
    nlohmann::json table = nullptr;

    bool operator==(const Binding&) const = default;
  };
  std::vector<Binding> bindings;
  // Components each spawned entity gets, as a scene stores them
  // ({"orbit": {...}, "look_at": {}}); bindings whose setting starts with
  // "/components/" set their fields. With no template profile, the
  // spawner makes only these: suns as lights that orbit
  nlohmann::json components = nlohmann::json::object();
  // The folder (project-relative) of the spawned generators' edit layers,
  // one per point, named after it; empty: "edits/<its volume's name>"
  std::string edits_folder;
  // Their ActivationComponent's: a spawned generator works fully only with
  // a viewer this near (0: always), and at most max_active of them at once,
  // the nearest (0: no cap)
  float activation_distance = 0.0f;
  uint32_t max_active = 0;
  // Each one's HlodComponent, shown while it is inactive: a project-relative
  // model or "primitive:<shape>" (empty: a sphere), in the colour its
  // system gives it; none without `hlod`
  bool hlod = true;
  std::string hlod_source;

  // State, written by its spawner system
  std::string error;
  std::vector<Point> points;
  size_t spawned = 0;
  float build_ms = 0.0f;
};

// The settings a generator at `point` gets: the profile with the point's
// attributes bound in (bindings whose attribute or table entry is missing,
// or whose setting isn't a JSON pointer or is a component's, are skipped)
nlohmann::json SpawnSettings(
    const nlohmann::json& profile, const Point& point,
    const std::vector<SpawnerGenerator::Binding>& bindings);
// The components an entity at `point` gets: `components` with the
// "/components/..." bindings set
nlohmann::json SpawnComponents(
    const nlohmann::json& components, const Point& point,
    const std::vector<SpawnerGenerator::Binding>& bindings);

}  // namespace PCG

#endif  // PCG_SPAWNER_GENERATOR_H
