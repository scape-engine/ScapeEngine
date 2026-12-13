#include "l_system_source.h"

#include <fstream>

#include <glm/gtc/quaternion.hpp>

#include "engine/content/loaders/mesh_loader.h"
#include "engine/core/logger.h"
#include "engine/renderer/material/material_library.h"
#include "engine/renderer/primitives/shapes.h"

namespace PCG {

nlohmann::json WriteLSystem(const LSystemFile& file) {
  const Math::LSystem& s = file.system;
  nlohmann::json rules = nlohmann::json::array();
  for (const Math::LSystemRule& rule : s.rules) {
    nlohmann::json& r = rules.emplace_back();
    r = {{"symbol", std::string(1, rule.symbol)},
         {"successor", rule.successor},
         {"weight", rule.weight}};
    if (!rule.parameters.empty())
      r["parameters"] = rule.parameters;
    if (!rule.condition.empty())
      r["condition"] = rule.condition;
    if (!rule.left.empty())
      r["left"] = rule.left;
    if (!rule.right.empty())
      r["right"] = rule.right;
  }
  nlohmann::json constants = nlohmann::json::array();
  for (const Math::LSystemConstant& constant : s.constants)
    constants.push_back({{"name", constant.name}, {"value", constant.value}});
  nlohmann::json marks = nlohmann::json::array();
  for (const auto& [symbol, model] : file.mark_models)
    marks.push_back({{"symbol", std::string(1, symbol)}, {"model", model}});
  return {{"axiom", s.axiom},
          {"rules", rules},
          {"constants", constants},
          {"ignore", s.ignore},
          {"iterations", s.iterations},
          {"angle", s.angle},
          {"angle_jitter", s.angle_jitter},
          {"step", s.step},
          {"step_scale", s.step_scale},
          {"radius", s.radius},
          {"radius_scale", s.radius_scale},
          {"marks", s.marks},
          {"max_symbols", s.max_symbols},
          {"taper", s.taper},
          {"tropism", {s.tropism.x, s.tropism.y, s.tropism.z}},
          {"tropism_strength", s.tropism_strength},
          {"seed", file.seed},
          {"sides", file.sides},
          {"material", file.material},
          {"mark_models", marks}};
}

bool ReadLSystem(const nlohmann::json& in, LSystemFile& file,
                 std::string& error) {
  if (!in.is_object() || !in.contains("axiom")) {
    error = "Not an L-system: it has no \"axiom\"";
    return false;
  }
  LSystemFile out;
  Math::LSystem& s = out.system;
  const auto symbol = [](const nlohmann::json& j) {
    const std::string text = j.value("symbol", std::string());
    return text.empty() ? '\0' : text[0];
  };
  try {
    s.axiom = in.value("axiom", s.axiom);
    for (const nlohmann::json& r : in.value("rules", nlohmann::json::array()))
      s.rules.push_back({symbol(r), r.value("successor", std::string()),
                         r.value("weight", 1.0f),
                         r.value("parameters", std::string()),
                         r.value("condition", std::string()),
                         r.value("left", std::string()),
                         r.value("right", std::string())});
    for (const nlohmann::json& c :
         in.value("constants", nlohmann::json::array()))
      s.constants.push_back(
          {c.value("name", std::string()), c.value("value", 0.0f)});
    s.iterations = in.value("iterations", s.iterations);
    s.angle = in.value("angle", s.angle);
    s.angle_jitter = in.value("angle_jitter", s.angle_jitter);
    s.step = in.value("step", s.step);
    s.step_scale = in.value("step_scale", s.step_scale);
    s.radius = in.value("radius", s.radius);
    s.radius_scale = in.value("radius_scale", s.radius_scale);
    s.marks = in.value("marks", s.marks);
    s.ignore = in.value("ignore", s.ignore);
    s.max_symbols = in.value("max_symbols", s.max_symbols);
    s.taper = in.value("taper", s.taper);
    if (const auto it = in.find("tropism"); it != in.end())
      s.tropism = {it->at(0).get<float>(), it->at(1).get<float>(),
                   it->at(2).get<float>()};
    s.tropism_strength = in.value("tropism_strength", s.tropism_strength);
    out.material = in.value("material", out.material);
    out.seed = in.value("seed", out.seed);
    out.sides = in.value("sides", out.sides);
    for (const nlohmann::json& m :
         in.value("mark_models", nlohmann::json::array()))
      out.mark_models.emplace_back(symbol(m), m.value("model", std::string()));
  } catch (const nlohmann::json::exception& e) {
    error = std::string("Not an L-system: ") + e.what();
    return false;
  }
  file = std::move(out);
  return true;
}

bool LoadLSystem(const std::filesystem::path& path, LSystemFile& file,
                 std::string& error) {
  std::ifstream stream(path);
  if (!stream) {
    error = "Can't open " + path.generic_string();
    return false;
  }
  const nlohmann::json in = nlohmann::json::parse(stream, nullptr, false);
  if (in.is_discarded()) {
    error = path.filename().string() + " isn't valid JSON";
    return false;
  }
  return ReadLSystem(in, file, error);
}

bool SaveLSystem(const std::filesystem::path& path, const LSystemFile& file,
                 std::string& error) {
  std::ofstream stream(path, std::ios::binary);
  if (!stream) {
    error = "Can't write " + path.generic_string();
    return false;
  }
  stream << WriteLSystem(file).dump(2) << '\n';
  return true;
}

uint64_t LSystemSeed(uint64_t seed, int variant) {
  if (variant == 0)
    return seed;
  // SplitMix64's finaliser over the pair
  uint64_t z = seed + 0x9e3779b97f4a7c15ull * static_cast<uint64_t>(variant);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

std::vector<Geometry::MeshData> LSystemMeshes(
    const std::filesystem::path& path) {
  const auto [file_path, variant] =
      Content::MeshLoader::SplitVariant(path.string());
  LSystemFile file;
  Math::LSystemShape shape;
  std::string error;
  if (!LoadLSystem(file_path, file, error) ||
      !Math::GrowLSystem(file.system, LSystemSeed(file.seed, variant), shape,
                         error)) {
    Logger::getInstance().Log(LogLevel::Error, "[LSystem] " + error);
    return {};
  }
  Geometry::MeshData mesh =
      Shapes::TubesData(shape.segments, static_cast<uint32_t>(file.sides));
  if (mesh.indices.empty())
    return {};
  return {std::move(mesh)};
}

std::vector<Content::MaterialData> LSystemMaterials(
    const std::filesystem::path& path) {
  const std::filesystem::path file_path =
      Content::MeshLoader::SplitVariant(path.string()).first;
  LSystemFile file;
  std::string error;
  if (!LoadLSystem(file_path, file, error) || file.material.empty())
    return {};
  for (std::filesystem::path root = file_path.parent_path();
       !root.empty(); root = root.parent_path()) {
    if (std::filesystem::exists(root / file.material)) {
      Content::MaterialData data;
      if (MaterialLibrary::Read(root, file.material, data))
        return {data};
      break;
    }
    if (root == root.parent_path())
      break;
  }
  Logger::getInstance().Log(LogLevel::Warning,
                            "[LSystem] No material " + file.material +
                                " for " + file_path.generic_string());
  return {};
}

void LSystemPoints(const LSystemFile& file, const Math::LSystemShape& shape,
                   const std::string& model, std::vector<Point>& points) {
  if (!shape.segments.empty()) {
    Point& point = points.emplace_back();
    point.name = "Branches";
    point.attributes = {{"model", model}, {"symbol", ""}};
  }
  for (size_t i = 0; i < shape.marks.size(); ++i) {
    const Math::TurtleMark& mark = shape.marks[i];
    const std::string* mark_model = nullptr;
    for (const auto& [symbol, path] : file.mark_models)
      if (symbol == mark.symbol && !path.empty())
        mark_model = &path;
    if (!mark_model)
      continue;
    Point& point = points.emplace_back();
    point.name = "Mark " + std::to_string(i) + " " +
                 std::string(1, mark.symbol);
    point.position = glm::vec3(mark.transform[3]);
    point.rotation = glm::quat_cast(glm::mat3(mark.transform));
    point.scale = glm::vec3(mark.size);
    point.attributes = {{"model", *mark_model},
                        {"symbol", std::string(1, mark.symbol)}};
  }
}

nlohmann::json LSystemSource::Write() const {
  return {{"type", Type()}, {"system", system}, {"variant", variant}};
}

void LSystemSource::Read(const nlohmann::json& in) {
  system = in.value("system", system);
  variant = in.value("variant", variant);
}

bool LSystemSource::Build(const std::filesystem::path& root,
                          std::vector<Point>& points,
                          std::string& error) const {
  if (system.empty()) {
    error = "No L-system chosen";
    return false;
  }
  LSystemFile file;
  if (!LoadLSystem(root / system, file, error))
    return false;
  Math::LSystemShape shape;
  if (!Math::GrowLSystem(file.system, LSystemSeed(file.seed, variant), shape,
                         error))
    return false;
  LSystemPoints(file, shape,
                variant == 0 ? system : system + "#" + std::to_string(variant),
                points);
  return true;
}

}  // namespace PCG
