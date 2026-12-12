#include "l_system_source.h"

#include <fstream>

#include <glm/gtc/quaternion.hpp>

#include "engine/core/logger.h"
#include "engine/renderer/primitives/shapes.h"

namespace PCG {

nlohmann::json WriteLSystem(const LSystemFile& file) {
  const Math::LSystem& s = file.system;
  nlohmann::json rules = nlohmann::json::array();
  for (const Math::LSystemRule& rule : s.rules)
    rules.push_back({{"symbol", std::string(1, rule.symbol)},
                     {"successor", rule.successor},
                     {"weight", rule.weight}});
  nlohmann::json marks = nlohmann::json::array();
  for (const auto& [symbol, model] : file.mark_models)
    marks.push_back({{"symbol", std::string(1, symbol)}, {"model", model}});
  return {{"axiom", s.axiom},
          {"rules", rules},
          {"iterations", s.iterations},
          {"angle", s.angle},
          {"angle_jitter", s.angle_jitter},
          {"step", s.step},
          {"step_scale", s.step_scale},
          {"radius", s.radius},
          {"radius_scale", s.radius_scale},
          {"marks", s.marks},
          {"max_symbols", s.max_symbols},
          {"seed", file.seed},
          {"sides", file.sides},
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
                         r.value("weight", 1.0f)});
    s.iterations = in.value("iterations", s.iterations);
    s.angle = in.value("angle", s.angle);
    s.angle_jitter = in.value("angle_jitter", s.angle_jitter);
    s.step = in.value("step", s.step);
    s.step_scale = in.value("step_scale", s.step_scale);
    s.radius = in.value("radius", s.radius);
    s.radius_scale = in.value("radius_scale", s.radius_scale);
    s.marks = in.value("marks", s.marks);
    s.max_symbols = in.value("max_symbols", s.max_symbols);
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

std::vector<Geometry::MeshData> LSystemMeshes(
    const std::filesystem::path& path) {
  LSystemFile file;
  Math::LSystemShape shape;
  std::string error;
  if (!LoadLSystem(path, file, error) ||
      !Math::GrowLSystem(file.system, file.seed, shape, error)) {
    Logger::getInstance().Log(LogLevel::Error, "[LSystem] " + error);
    return {};
  }
  Geometry::MeshData mesh =
      Shapes::TubesData(shape.segments, static_cast<uint32_t>(file.sides));
  if (mesh.indices.empty())
    return {};
  return {std::move(mesh)};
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
    point.attributes = {{"model", *mark_model},
                        {"symbol", std::string(1, mark.symbol)}};
  }
}

nlohmann::json LSystemSource::Write() const {
  return {{"type", Type()}, {"system", system}};
}

void LSystemSource::Read(const nlohmann::json& in) {
  system = in.value("system", system);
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
  if (!Math::GrowLSystem(file.system, file.seed, shape, error))
    return false;
  LSystemPoints(file, shape, system, points);
  return true;
}

}  // namespace PCG
