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
  for (const GrammarPart& part : g.parts) {
    if (part.attach_locator.empty())
      continue;
    bool found = false;
    for (const PartLocator& locator : part.locators)
      found |= locator.type == part.attach_locator;
    if (!found)
      return part.name + " attaches by a \"" + part.attach_locator +
             "\" locator it doesn't have";
  }
  return {};
}

// The index of `part`'s locator it attaches by; -1: none
int _AttachBy(const GrammarPart& part) {
  if (part.attach_locator.empty())
    return -1;
  for (size_t l = 0; l < part.locators.size(); ++l)
    if (part.locators[l].type == part.attach_locator)
      return static_cast<int>(l);
  return -1;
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
    // Where `part` goes on a locator's frame: by its origin, or its attach
    // locator
    const auto placed = [&](int part, const glm::mat4& frame) {
      const int by = _AttachBy(g_.parts[part]);
      return by < 0 ? frame
                    : frame * glm::inverse(g_.parts[part].locators[by].transform);
    };
    const auto place = [&](int part, int parent, const glm::mat4& transform) {
      build.push_back({part, parent, transform});
      on_parent.emplace_back(n, 0);
      ++count[part];
      const int by = parent < 0 ? -1 : _AttachBy(g_.parts[part]);
      for (int l = 0; l < static_cast<int>(g_.parts[part].locators.size());
           ++l)
        if (l != by)
          open.emplace_back(static_cast<int>(build.size()) - 1, l);
    };
    // Whether `part` at `transform`, on `parent`, overlaps a placed part
    const auto overlaps = [&](int part, int parent,
                              const glm::mat4& transform) {
      const GrammarPart& p = g_.parts[part];
      if (!g_.avoid_overlap || !p.HasBounds())
        return false;
      for (size_t i = 0; i < build.size(); ++i) {
        const GrammarPart& other = g_.parts[build[i].part];
        if (static_cast<int>(i) != parent && other.HasBounds() &&
            BoxesOverlap(p.bounds_min, p.bounds_max, transform,
                         other.bounds_min, other.bounds_max,
                         build[i].transform))
          return true;
      }
      return false;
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
      // Copied: place() may grow `build`
      const glm::mat4 frame = build[at].transform * locator.transform;
      // Picked by weight; one that overlaps is passed over for the rest
      const PartOption* chosen = nullptr;
      glm::mat4 transform(1.0f);
      while (!choices.empty()) {
        double total = 0.0;
        for (const PartOption* option : choices)
          total += std::max(0.0f, option->weight);
        size_t pick = urgent ? 0 : choices.size();
        if (total > 0.0) {
          double left = random.Uniform() * total;
          pick = choices.size() - 1;
          for (size_t c = 0; c < choices.size(); ++c)
            if ((left -= std::max(0.0f, choices[c]->weight)) < 0.0) {
              pick = c;
              break;
            }
        }
        if (pick == choices.size())
          break;
        const PartOption* option = choices[pick];
        if (option->part < 0)
          break;  // nothing
        transform = placed(option->part, frame);
        if (!overlaps(option->part, at, transform)) {
          chosen = option;
          break;
        }
        choices.erase(choices.begin() + pick);
      }
      if (!chosen)
        continue;
      ++on_parent[at][chosen->part];
      place(chosen->part, at, transform);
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

bool BoxesOverlap(const glm::vec3& a_min, const glm::vec3& a_max,
                  const glm::mat4& a, const glm::vec3& b_min,
                  const glm::vec3& b_max, const glm::mat4& b) {
  // Centres, half sizes and axes (scaled transforms keep their scale in the
  // half sizes)
  struct Box {
    glm::vec3 centre;
    glm::vec3 axis[3];
    glm::vec3 half;
  };
  const auto make = [](const glm::vec3& lo, const glm::vec3& hi,
                       const glm::mat4& m) {
    Box box;
    box.centre = glm::vec3(m * glm::vec4(0.5f * (lo + hi), 1.0f));
    for (int i = 0; i < 3; ++i) {
      const glm::vec3 column(m[i]);
      const float length = glm::length(column);
      box.axis[i] = length > 0.0f ? column / length : glm::vec3(0.0f);
      box.half[i] = 0.5f * (hi[i] - lo[i]) * length;
    }
    return box;
  };
  const Box p = make(a_min, a_max, a), q = make(b_min, b_max, b);
  const glm::vec3 d = q.centre - p.centre;
  // Touching faces are no overlap: a little slack on each axis
  const float slack =
      1e-4f * std::max(glm::length(p.half) + glm::length(q.half), 1e-6f);
  const auto separated = [&](const glm::vec3& axis) {
    const float length = glm::length(axis);
    if (length < 1e-6f)
      return false;
    const glm::vec3 n = axis / length;
    float reach = 0.0f;
    for (int i = 0; i < 3; ++i)
      reach += p.half[i] * std::abs(glm::dot(p.axis[i], n)) +
               q.half[i] * std::abs(glm::dot(q.axis[i], n));
    return std::abs(glm::dot(d, n)) >= reach - slack;
  };
  for (int i = 0; i < 3; ++i)
    if (separated(p.axis[i]) || separated(q.axis[i]))
      return false;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      if (separated(glm::cross(p.axis[i], q.axis[j])))
        return false;
  return true;
}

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
