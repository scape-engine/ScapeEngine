#include "spawner_generator.h"

namespace PCG {

SpawnerGenerator::SpawnerGenerator() : source(std::make_unique<GridSource>()) {}

SpawnerGenerator::SpawnerGenerator(const SpawnerGenerator& other)
    : source(other.source->Clone()),
      output(other.output),
      model(other.model),
      model_attribute(other.model_attribute),
      attribute_is_model(other.attribute_is_model),
      models(other.models),
      texture_size(other.texture_size),
      model_variants(other.model_variants),
      template_profile(other.template_profile),
      bindings(other.bindings),
      components(other.components),
      edits_folder(other.edits_folder),
      activation_distance(other.activation_distance),
      max_active(other.max_active),
      hlod(other.hlod),
      hlod_source(other.hlod_source),
      error(other.error),
      points(other.points),
      spawned(other.spawned),
      build_ms(other.build_ms) {}

namespace {

constexpr std::string_view kComponents = "/components";

bool _OfComponents(const std::string& setting) {
  return setting.starts_with(kComponents) &&
         setting.size() > kComponents.size() &&
         setting[kComponents.size()] == '/';
}

// The binding's value at the point into `out` at `pointer`; skipped when
// its attribute or table entry is missing
void _Bind(nlohmann::json& out, const std::string& pointer,
           const Point& point, const SpawnerGenerator::Binding& binding) {
  const auto value = point.attributes.find(binding.attribute);
  if (value == point.attributes.end())
    return;
  nlohmann::json set = *value;
  if (binding.table.is_object()) {
    const std::string key =
        value->is_string() ? value->get<std::string>() : value->dump();
    const auto entry = binding.table.find(key);
    if (entry == binding.table.end())
      return;
    set = *entry;
  }
  out[nlohmann::json::json_pointer(pointer)] = std::move(set);
}

}  // namespace

nlohmann::json SpawnSettings(
    const nlohmann::json& profile, const Point& point,
    const std::vector<SpawnerGenerator::Binding>& bindings) {
  nlohmann::json settings = profile;
  for (const SpawnerGenerator::Binding& binding : bindings)
    if (!binding.setting.empty() && binding.setting[0] == '/' &&
        !_OfComponents(binding.setting))
      _Bind(settings, binding.setting, point, binding);
  return settings;
}

nlohmann::json SpawnComponents(
    const nlohmann::json& components, const Point& point,
    const std::vector<SpawnerGenerator::Binding>& bindings) {
  nlohmann::json out = components;
  for (const SpawnerGenerator::Binding& binding : bindings)
    if (_OfComponents(binding.setting))
      _Bind(out, binding.setting.substr(kComponents.size()), point, binding);
  return out;
}

}  // namespace PCG
