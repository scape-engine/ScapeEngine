#include "part_grammar_source.h"

#include <cctype>
#include <cmath>
#include <fstream>
#include <functional>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/content/loaders/mesh_loader.h"

namespace PCG {

namespace {

constexpr const char* kLimitNames[] = {"no_more_than", "at_least",
                                       "at_least_if_possible"};

// Rounded so float noise stays out of the file
double _Round(double v, double step) { return std::round(v / step) * step; }

nlohmann::json _Locator(const Math::PartLocator& locator) {
  const glm::vec3 position(locator.transform[3]);
  const glm::vec3 angles = LocatorAngles(locator.transform);
  nlohmann::json p = nlohmann::json::array(), r = nlohmann::json::array();
  for (int i = 0; i < 3; ++i) {
    p.push_back(_Round(position[i], 1e-6));
    r.push_back(_Round(angles[i], 1e-4));
  }
  return {{"type", locator.type}, {"position", p}, {"rotation", r}};
}

glm::vec3 _Vec3(const nlohmann::json& in, const char* key) {
  const auto it = in.find(key);
  if (it == in.end())
    return glm::vec3(0.0f);
  return {it->at(0).get<float>(), it->at(1).get<float>(),
          it->at(2).get<float>()};
}

}  // namespace

nlohmann::json WritePartGrammar(const PartGrammarFile& file) {
  const Math::PartGrammar& g = file.grammar;
  const auto name = [&](int part) {
    return part >= 0 && part < static_cast<int>(g.parts.size())
               ? g.parts[part].name
               : std::string();
  };
  nlohmann::json parts = nlohmann::json::array();
  for (size_t i = 0; i < g.parts.size(); ++i) {
    const Math::GrammarPart& part = g.parts[i];
    nlohmann::json locators = nlohmann::json::array();
    for (const Math::PartLocator& locator : part.locators)
      locators.push_back(_Locator(locator));
    nlohmann::json rules = nlohmann::json::array();
    for (const Math::PartRule& rule : part.rules) {
      nlohmann::json options = nlohmann::json::array();
      for (const Math::PartOption& option : rule.options)
        options.push_back({{"part", name(option.part)},
                           {"weight", option.weight},
                           {"max_per_parent", option.max_per_parent}});
      rules.push_back({{"locator", rule.locator_type}, {"options", options}});
    }
    nlohmann::json out = {
        {"name", part.name},
        {"model", i < file.models.size() ? file.models[i] : std::string()},
        {"locators", locators},
        {"rules", rules}};
    if (!part.attach_locator.empty())
      out["attach_locator"] = part.attach_locator;
    if (part.HasBounds())
      out["bounds"] = {
          {"min", {part.bounds_min.x, part.bounds_min.y, part.bounds_min.z}},
          {"max", {part.bounds_max.x, part.bounds_max.y, part.bounds_max.z}}};
    parts.push_back(std::move(out));
  }
  nlohmann::json limits = nlohmann::json::array();
  for (const Math::PartLimit& limit : g.limits)
    limits.push_back({{"part", name(limit.part)},
                      {"kind", kLimitNames[static_cast<int>(limit.kind)]},
                      {"amount", limit.amount}});
  return {{"base", name(g.base)},
          {"max_parts", g.max_parts},
          {"avoid_overlap", g.avoid_overlap},
          {"locator_prefix", file.locator_prefix},
          {"parts", parts},
          {"limits", limits}};
}

bool ReadPartGrammar(const nlohmann::json& in, PartGrammarFile& file,
                     std::string& error) {
  if (!in.is_object() || !in.contains("parts") || !in["parts"].is_array()) {
    error = "Not a part grammar: it has no \"parts\" list";
    return false;
  }
  PartGrammarFile out;
  Math::PartGrammar& g = out.grammar;
  try {
    for (const nlohmann::json& p : in["parts"]) {
      g.parts.emplace_back().name = p.value("name", std::string());
      out.models.push_back(p.value("model", std::string()));
    }
    const auto index = [&](const std::string& name, int& part) {
      if (name.empty()) {
        part = -1;
        return true;
      }
      for (size_t i = 0; i < g.parts.size(); ++i)
        if (g.parts[i].name == name) {
          part = static_cast<int>(i);
          return true;
        }
      error = "The grammar names a part it doesn't have: " + name;
      return false;
    };
    size_t i = 0;
    for (const nlohmann::json& p : in["parts"]) {
      Math::GrammarPart& part = g.parts[i++];
      part.attach_locator = p.value("attach_locator", std::string());
      if (const auto it = p.find("bounds"); it != p.end()) {
        part.bounds_min = _Vec3(*it, "min");
        part.bounds_max = _Vec3(*it, "max");
      }
      for (const nlohmann::json& l : p.value("locators", nlohmann::json::array())) {
        Math::PartLocator& locator = part.locators.emplace_back();
        locator.type = l.value("type", std::string());
        locator.transform =
            glm::translate(glm::mat4(1.0f), _Vec3(l, "position")) *
            glm::mat4_cast(glm::quat(glm::radians(_Vec3(l, "rotation"))));
      }
      for (const nlohmann::json& r : p.value("rules", nlohmann::json::array())) {
        Math::PartRule& rule = part.rules.emplace_back();
        rule.locator_type = r.value("locator", std::string());
        for (const nlohmann::json& o :
             r.value("options", nlohmann::json::array())) {
          Math::PartOption& option = rule.options.emplace_back();
          if (!index(o.value("part", std::string()), option.part))
            return false;
          option.weight = o.value("weight", 1.0f);
          option.max_per_parent = o.value("max_per_parent", 0);
        }
      }
    }
    if (!index(in.value("base", std::string()), g.base))
      return false;
    g.base = std::max(g.base, 0);
    g.max_parts = in.value("max_parts", g.max_parts);
    g.avoid_overlap = in.value("avoid_overlap", g.avoid_overlap);
    out.locator_prefix = in.value("locator_prefix", out.locator_prefix);
    for (const nlohmann::json& l : in.value("limits", nlohmann::json::array())) {
      Math::PartLimit& limit = g.limits.emplace_back();
      if (!index(l.value("part", std::string()), limit.part) ||
          limit.part < 0) {
        error = "A count limit names no part";
        return false;
      }
      const std::string kind = l.value("kind", std::string(kLimitNames[0]));
      for (int k = 0; k < 3; ++k)
        if (kind == kLimitNames[k])
          limit.kind = static_cast<Math::PartLimitKind>(k);
      limit.amount = l.value("amount", 1);
    }
  } catch (const nlohmann::json::exception& e) {
    error = std::string("Not a part grammar: ") + e.what();
    return false;
  }
  file = std::move(out);
  return true;
}

bool LoadPartGrammar(const std::filesystem::path& path, PartGrammarFile& file,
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
  return ReadPartGrammar(in, file, error);
}

bool SavePartGrammar(const std::filesystem::path& path,
                     const PartGrammarFile& file, std::string& error) {
  std::ofstream stream(path, std::ios::binary);
  if (!stream) {
    error = "Can't write " + path.generic_string();
    return false;
  }
  stream << WritePartGrammar(file).dump(2) << '\n';
  return true;
}

glm::vec3 LocatorAngles(const glm::mat4& transform) {
  glm::dmat3 m = glm::dmat3(glm::mat3(transform));
  for (int c = 0; c < 3; ++c)
    m[c] = glm::normalize(m[c]);
  return glm::vec3(glm::degrees(glm::eulerAngles(glm::quat_cast(m))));
}

std::string LocatorType(const std::string& node, const std::string& prefix) {
  if (prefix.empty() || node.size() <= prefix.size() ||
      node.compare(0, prefix.size(), prefix) != 0)
    return {};
  std::string type = node.substr(prefix.size());
  // "door.001", "door_2": copies of one locator
  size_t end = type.size();
  while (end > 0 && std::isdigit(static_cast<unsigned char>(type[end - 1])))
    --end;
  if (end < type.size() && end > 1 &&
      (type[end - 1] == '.' || type[end - 1] == '_' || type[end - 1] == '-'))
    type.resize(end - 1);
  return type;
}

void AddModelLocators(PartGrammarFile& file,
                      const std::filesystem::path& root) {
  for (size_t i = 0; i < file.grammar.parts.size() && i < file.models.size();
       ++i) {
    const std::string& model = file.models[i];
    Math::GrammarPart& part = file.grammar.parts[i];
    // Primitives span -1..1 (Shapes)
    if (model.starts_with("primitive:") && !part.HasBounds()) {
      part.bounds_min = glm::vec3(-1.0f);
      part.bounds_max = glm::vec3(1.0f);
    }
    if (model.empty() || model.starts_with("primitive:") ||
        model.starts_with("procmodel:"))
      continue;
    const Content::SceneData scene =
        Content::MeshLoader::LoadScene((root / model).string());
    glm::vec3 lo(std::numeric_limits<float>::max()), hi(-lo);
    const std::function<void(const Content::SceneNode&, const glm::mat4&)>
        walk = [&](const Content::SceneNode& node, const glm::mat4& parent) {
          const glm::mat4 frame = parent * node.local_transform;
          if (std::string type = LocatorType(node.name, file.locator_prefix);
              !type.empty())
            part.locators.push_back({std::move(type), frame});
          for (const int m : node.mesh_indices)
            if (m >= 0 && static_cast<size_t>(m) < scene.mesh_data.size())
              for (const auto& vertex : scene.mesh_data[m].vertices) {
                const glm::vec3 p(frame * glm::vec4(vertex.position, 1.0f));
                lo = glm::min(lo, p);
                hi = glm::max(hi, p);
              }
          for (const Content::SceneNode& child : node.children)
            walk(child, frame);
        };
    walk(scene.root, glm::mat4(1.0f));
    if (!part.HasBounds() && glm::all(glm::lessThan(lo, hi))) {
      part.bounds_min = lo;
      part.bounds_max = hi;
    }
  }
}

void PartPoints(const PartGrammarFile& file,
                const std::vector<Math::PartPlacement>& build,
                std::vector<Point>& points) {
  const auto name = [&](size_t i) {
    return "Part " + std::to_string(i) + " " +
           file.grammar.parts[build[i].part].name;
  };
  for (size_t i = 0; i < build.size(); ++i) {
    const Math::PartPlacement& placed = build[i];
    if (static_cast<size_t>(placed.part) >= file.models.size() ||
        file.models[placed.part].empty())
      continue;
    Point& point = points.emplace_back();
    point.name = name(i);
    const glm::mat4& m = placed.transform;
    point.position = glm::vec3(m[3]);
    point.scale = {glm::length(glm::vec3(m[0])), glm::length(glm::vec3(m[1])),
                   glm::length(glm::vec3(m[2]))};
    point.rotation = glm::quat_cast(
        glm::mat3(glm::vec3(m[0]) / point.scale.x,
                  glm::vec3(m[1]) / point.scale.y,
                  glm::vec3(m[2]) / point.scale.z));
    point.attributes = {
        {"model", file.models[placed.part]},
        {"part", file.grammar.parts[placed.part].name},
        {"parent", placed.parent < 0 ? std::string() : name(placed.parent)}};
  }
}

nlohmann::json PartGrammarSource::Write() const {
  return {{"type", Type()},
          {"grammar", grammar},
          {"seed", seed},
          {"attempts", attempts}};
}

void PartGrammarSource::Read(const nlohmann::json& in) {
  grammar = in.value("grammar", grammar);
  seed = in.value("seed", seed);
  attempts = in.value("attempts", attempts);
}

bool PartGrammarSource::Build(const std::filesystem::path& root,
                              std::vector<Point>& points,
                              std::string& error) const {
  if (grammar.empty()) {
    error = "No part grammar chosen";
    return false;
  }
  PartGrammarFile file;
  if (!LoadPartGrammar(root / grammar, file, error))
    return false;
  AddModelLocators(file, root);
  std::vector<Math::PartPlacement> build;
  if (!Math::GrowParts(file.grammar, seed, build, error, attempts))
    return false;
  PartPoints(file, build, points);
  return true;
}

}  // namespace PCG
