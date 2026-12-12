#include "part_grammar.h"

#include <algorithm>
#include <deque>
#include <limits>

namespace Math {

namespace {

// SplitMix64: small, and the same everywhere
struct Random {
  uint64_t state;
  uint64_t Next() {
    uint64_t z = (state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
  }
  double Uniform() { return static_cast<double>(Next() >> 11) * 0x1.0p-53; }
};

std::string _Check(const PartGrammar& g) {
  const int n = static_cast<int>(g.parts.size());
  if (n == 0)
    return "The grammar has no parts";
  if (g.base < 0 || g.base >= n)
    return "The base part isn't one of the parts";
  if (g.max_parts < 1)
    return "Max parts is below 1";
  for (const GrammarPart& part : g.parts)
    for (const PartRule& rule : part.rules)
      for (const PartOption& option : rule.options)
        if (option.part < -1 || option.part >= n)
          return part.name + "'s rule for \"" + rule.locator_type +
                 "\" names a part that isn't there";
  for (const PartLimit& limit : g.limits)
    if (limit.part < 0 || limit.part >= n)
      return "A count limit names a part that isn't there";
  return {};
}

class Growth {
public:
  explicit Growth(const PartGrammar& g) : g_(g) {
    const size_t n = g.parts.size();
    cap_.assign(n, std::numeric_limits<int>::max());
    least_.assign(n, 0);
    hard_.assign(n, 0);
    for (const PartLimit& limit : g.limits) {
      if (limit.kind == PartLimitKind::NoMoreThan)
        cap_[limit.part] = std::min(cap_[limit.part], limit.amount);
      else
        least_[limit.part] = std::max(least_[limit.part], limit.amount);
      if (limit.kind == PartLimitKind::AtLeast)
        hard_[limit.part] = std::max(hard_[limit.part], limit.amount);
    }
  }

  // One build; "" or the AtLeast count it fell short of
  std::string Run(uint64_t seed, std::vector<PartPlacement>& build) {
    Random random{seed};
    const size_t n = g_.parts.size();
    std::vector<int> count(n, 0);
    std::vector<std::vector<int>> on_parent;  // per placement, per part
    std::deque<std::pair<int, int>> open;     // placement, locator
    build.clear();
    const auto place = [&](int part, int parent, const glm::mat4& frame) {
      build.push_back({part, parent, frame});
      on_parent.emplace_back(n, 0);
      ++count[part];
      for (int l = 0; l < static_cast<int>(g_.parts[part].locators.size());
           ++l)
        open.emplace_back(static_cast<int>(build.size()) - 1, l);
    };
    place(g_.base, -1, glm::mat4(1.0f));

    std::vector<const PartOption*> choices;
    while (!open.empty() &&
           static_cast<int>(build.size()) < g_.max_parts) {
      const auto [at, l] = open.front();
      open.pop_front();
      const GrammarPart& parent = g_.parts[build[at].part];
      const PartLocator& locator = parent.locators[l];
      const PartRule* rule = nullptr;
      for (const PartRule& r : parent.rules)
        if (r.locator_type == locator.type) {
          rule = &r;
          break;
        }
      if (!rule)
        continue;
      // What it may still take; parts short of a count first
      choices.clear();
      bool urgent = false;
      for (const PartOption& option : rule->options) {
        if (option.part >= 0 &&
            (count[option.part] >= cap_[option.part] ||
             (option.max_per_parent > 0 &&
              on_parent[at][option.part] >= option.max_per_parent)))
          continue;
        const bool short_of =
            option.part >= 0 && count[option.part] < least_[option.part];
        if (short_of && !urgent) {
          urgent = true;
          choices.clear();
        }
        if (short_of || !urgent)
          choices.push_back(&option);
      }
      if (choices.empty())
        continue;
      double total = 0.0;
      for (const PartOption* option : choices)
        total += std::max(0.0f, option->weight);
      const PartOption* chosen = urgent ? choices.front() : nullptr;
      if (total > 0.0) {
        double pick = random.Uniform() * total;
        for (const PartOption* option : choices)
          if ((pick -= std::max(0.0f, option->weight)) < 0.0) {
            chosen = option;
            break;
          }
        if (!chosen)
          chosen = choices.back();
      }
      if (!chosen || chosen->part < 0)
        continue;
      ++on_parent[at][chosen->part];
      // Copied: place() may grow `build`
      const glm::mat4 frame = build[at].transform * locator.transform;
      place(chosen->part, at, frame);
    }
    for (size_t p = 0; p < n; ++p)
      if (count[p] < hard_[p])
        return "Only " + std::to_string(count[p]) + " of " +
               g_.parts[p].name + " grew, at least " +
               std::to_string(hard_[p]) + " wanted";
    return {};
  }

private:
  const PartGrammar& g_;
  std::vector<int> cap_, least_, hard_;
};

}  // namespace

bool GrowParts(const PartGrammar& grammar, uint64_t seed,
               std::vector<PartPlacement>& build, std::string& error,
               int attempts) {
  error = _Check(grammar);
  if (!error.empty())
    return false;
  Growth growth(grammar);
  Random seeds{seed};
  for (int attempt = 0; attempt < std::max(1, attempts); ++attempt) {
    error = growth.Run(seeds.Next(), build);
    if (error.empty())
      return true;
  }
  build.clear();
  error += " after " + std::to_string(std::max(1, attempts)) + " attempts";
  return false;
}

}  // namespace Math
