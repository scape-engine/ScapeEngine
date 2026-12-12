#ifndef MATH_PART_GRAMMAR_H
#define MATH_PART_GRAMMAR_H

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace Math {

// A place on a part others attach to: its type, which rules name, and its
// frame in the part's space (an attached part's origin and axes)
struct PartLocator {
  std::string type;
  glm::mat4 transform{1.0f};
};

// One of a rule's choices: a part (-1: nothing), how often it's picked
// against the others, and at most how many of it one parent takes this way
// (0: no cap)
struct PartOption {
  int part = -1;
  float weight = 1.0f;
  int max_per_parent = 0;
};

// What may attach at a part's locators of one type
struct PartRule {
  std::string locator_type;
  std::vector<PartOption> options;
};

struct GrammarPart {
  std::string name;
  std::vector<PartLocator> locators;
  std::vector<PartRule> rules;
};

// A count over the whole build: no more than `amount` of the part, at least
// that many (the build fails without them), or at least that many where it
// can
enum class PartLimitKind { NoMoreThan, AtLeast, AtLeastIfPossible };
struct PartLimit {
  int part = 0;
  PartLimitKind kind = PartLimitKind::NoMoreThan;
  int amount = 1;
};

// Parts that grow from a base part, each attaching others at its locators
// by its rules, as the reference game's L-system buildings grow
struct PartGrammar {
  std::vector<GrammarPart> parts;
  int base = 0;
  std::vector<PartLimit> limits;
  int max_parts = 1000;
};

// A placed part: which, what it's attached to (an index into the build;
// -1: the base) and its frame in the build's space
struct PartPlacement {
  int part = 0;
  int parent = -1;
  glm::mat4 transform{1.0f};
};

// Grows a build: the base part at the origin, then each open locator in
// placing order (breadth first) takes a pick of its parent's rule for its
// type, until none are left or max_parts are placed. Parts at their
// NoMoreThan count, or at their option's cap on that parent, aren't picked;
// parts short of an AtLeast count are picked first where a rule offers
// them. A build short of an AtLeast count starts again from another seed,
// at most `attempts` times. The same inputs give the same build. False,
// with `error`, when the inputs are wrong or no attempt met the counts
bool GrowParts(const PartGrammar& grammar, uint64_t seed,
               std::vector<PartPlacement>& build, std::string& error,
               int attempts = 10);

}  // namespace Math

#endif  // MATH_PART_GRAMMAR_H
