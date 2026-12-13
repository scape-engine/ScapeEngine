#ifndef PCG_PART_GRAMMAR_SOURCE_H
#define PCG_PART_GRAMMAR_SOURCE_H

#include <filesystem>
#include <string>
#include <vector>

#include "engine/math/part_grammar.h"
#include "engine/pcg/points/point_source.h"

namespace PCG {

// A part grammar asset (.partgrammar, JSON): Math::PartGrammar's parts,
// rules and counts, parts named rather than numbered, and each part's model
// source as a spawner names it (empty: the part places nothing but still
// carries its locators). A part's locators are its own (listed) plus its
// model's nodes named `locator_prefix` + type (a trailing number, as
// "door.001" or "door_2", dropped), added by AddModelLocators
struct PartGrammarFile {
  Math::PartGrammar grammar;
  std::vector<std::string> models;  // one per part
  std::string locator_prefix = "LOC_";
};

nlohmann::json WritePartGrammar(const PartGrammarFile& file);
// False, with `error`, when it isn't a part grammar or names missing parts
bool ReadPartGrammar(const nlohmann::json& in, PartGrammarFile& file,
                     std::string& error);
bool LoadPartGrammar(const std::filesystem::path& path, PartGrammarFile& file,
                     std::string& error);
bool SavePartGrammar(const std::filesystem::path& path,
                     const PartGrammarFile& file, std::string& error);

// A locator frame's turn as degrees about x, y and z (glm's order, worked
// in doubles: exact to 1e-6 degrees even near 90)
glm::vec3 LocatorAngles(const glm::mat4& transform);

// The locator type a model node's name gives with `prefix`; empty: none
std::string LocatorType(const std::string& node, const std::string& prefix);
// Adds each part's model's locators, and its box when the part has none of
// its own (model files under `root`; primitives have their -1..1 box and
// no locators, procmodels neither)
void AddModelLocators(PartGrammarFile& file, const std::filesystem::path& root);

// A point per part a grown build places (Math::GrowParts), in the build's
// frame. Attributes: "model" (its part's), "part" (its name) and "parent"
// (its parent's point name; empty: the base). Parts with no model make none
class PartGrammarSource : public PointSource {
public:
  std::string Type() const override { return "PartGrammar"; }
  std::unique_ptr<PointSource> Clone() const override {
    return std::make_unique<PartGrammarSource>(*this);
  }
  nlohmann::json Write() const override;
  void Read(const nlohmann::json& in) override;
  bool Build(const std::filesystem::path& root, std::vector<Point>& points,
             std::string& error) const override;

  std::string grammar;  // project-relative .partgrammar
  uint64_t seed = 1;
  int attempts = 10;
};

// The points a grown build gives (PartGrammarSource's)
void PartPoints(const PartGrammarFile& file,
                const std::vector<Math::PartPlacement>& build,
                std::vector<Point>& points);

}  // namespace PCG

#endif  // PCG_PART_GRAMMAR_SOURCE_H
