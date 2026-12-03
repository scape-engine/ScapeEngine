#include "level_bands.h"

#include <atomic>
#include <cmath>
#include <limits>

namespace LevelBands {

const char* const kMeasureNames[3] = {"Altitude Above Sea",
                                      "Altitude Above Radius",
                                      "Distance To Centre"};

static std::atomic<uint64_t> revision{0};

void Changed() { ++revision; }

uint64_t Revision() { return revision; }

static bool _At(const std::vector<bool>& flags, int level) {
  return level >= 0 && level < static_cast<int>(flags.size()) && flags[level];
}

bool Mask::Streamed(int level) const { return _At(streamed, level); }

bool Mask::ReplacesParent(int level) const {
  return _At(replaces_parent, level);
}

int Mask::Finest() const {
  for (int level = 0; level < static_cast<int>(streamed.size()); ++level)
    if (streamed[level])
      return level;
  return -1;
}

int Mask::Coarsest() const {
  for (int level = static_cast<int>(streamed.size()) - 1; level >= 0; --level)
    if (streamed[level])
      return level;
  return -1;
}

int Select(const BandSet& set, int current, float measure,
           const std::function<bool(const Gate&)>& holds) {
  const int count = static_cast<int>(set.bands.size());
  if (current >= 0 && current < count) {
    const Band& band = set.bands[current];
    if (measure >= band.from - band.margin && measure < band.to + band.margin)
      return current;
  } else {
    current = -1;
  }
  for (int i = 0; i < count; ++i) {
    const Band& band = set.bands[i];
    if (measure < band.from || measure >= band.to)
      continue;
    if (current >= 0)
      for (const Gate& gate : band.gates)
        if (!holds(gate))
          return current;
    return i;
  }
  return -1;
}

std::vector<std::string> Check(const BandSet& set) {
  std::vector<std::string> problems;
  if (set.bands.empty())
    problems.push_back("No bands: no level streams");
  if (!(set.cover_share > 0.0f && set.cover_share <= 1.0f))
    problems.push_back("Cover Share must be above 0 and at most 1");
  else if (set.cover_share < 1.0f)
    problems.push_back(
        "Cover Share below 1 hides a cell before its children cover it: "
        "holes may show");
  for (size_t i = 0; i < set.bands.size(); ++i) {
    const Band& band = set.bands[i];
    const std::string name =
        band.name.empty() ? "Band " + std::to_string(i + 1) : band.name;
    if (!(band.from < band.to))
      problems.push_back(name + ": From must be below To");
    if (band.margin < 0.0f)
      problems.push_back(name + ": Margin can't be negative");
    if (band.mask.empty())
      problems.push_back(name + ": no mask, so it streams nothing");
    for (size_t j = 0; j < i; ++j) {
      const Band& other = set.bands[j];
      if (band.from < other.to && other.from < band.to)
        problems.push_back(name + " overlaps " +
                           (other.name.empty()
                                ? "Band " + std::to_string(j + 1)
                                : other.name) +
                           ": the first in the list wins");
    }
  }
  return problems;
}

// Infinite ends are written as null
static nlohmann::json _Number(float value) {
  return std::isfinite(value) ? nlohmann::json(value) : nlohmann::json();
}

static float _Number(const nlohmann::json& in, const char* key,
                     float fallback, float infinite) {
  const auto it = in.find(key);
  if (it == in.end())
    return fallback;
  return it->is_number() ? it->get<float>() : infinite;
}

nlohmann::json Write(const Ladder& ladder) {
  return {{"centre",
           ladder.centre == Ladder::Centre::Ground ? "ground" : "viewer"},
          {"reach", ladder.reach}};
}

nlohmann::json Write(const Mask& mask) {
  return {{"streamed", mask.streamed},
          {"replaces_parent", mask.replaces_parent}};
}

nlohmann::json Write(const BandSet& set) {
  nlohmann::json bands = nlohmann::json::array();
  for (const Band& band : set.bands) {
    nlohmann::json gates = nlohmann::json::array();
    for (const Gate& gate : band.gates)
      gates.push_back({{"level", gate.level},
                       {"kind", gate.kind == Gate::Kind::Ready ? "ready"
                                                               : "idle"}});
    bands.push_back({{"name", band.name},
                     {"mask", band.mask},
                     {"from", _Number(band.from)},
                     {"to", _Number(band.to)},
                     {"margin", band.margin},
                     {"gates", gates}});
  }
  return {{"measure", kMeasureNames[static_cast<int>(set.measure)]},
          {"cover_share", set.cover_share},
          {"bands", bands}};
}

void Read(const nlohmann::json& in, Ladder& ladder) {
  if (!in.is_object())
    return;
  if (in.contains("centre"))
    ladder.centre = in["centre"] == "ground" ? Ladder::Centre::Ground
                                             : Ladder::Centre::Viewer;
  ladder.reach = in.value("reach", ladder.reach);
}

void Read(const nlohmann::json& in, Mask& mask) {
  if (!in.is_object())
    return;
  mask.streamed = in.value("streamed", mask.streamed);
  mask.replaces_parent = in.value("replaces_parent", mask.replaces_parent);
}

void Read(const nlohmann::json& in, BandSet& set) {
  if (!in.is_object())
    return;
  const std::string measure = in.value("measure", std::string());
  for (int i = 0; i < 3; ++i)
    if (measure == kMeasureNames[i])
      set.measure = static_cast<Measure>(i);
  set.cover_share = in.value("cover_share", set.cover_share);
  const auto bands = in.find("bands");
  if (bands == in.end() || !bands->is_array())
    return;
  constexpr float inf = std::numeric_limits<float>::infinity();
  set.bands.clear();
  for (const nlohmann::json& item : *bands) {
    if (!item.is_object())
      continue;
    Band band;
    band.name = item.value("name", band.name);
    band.mask = item.value("mask", band.mask);
    band.from = _Number(item, "from", band.from, -inf);
    band.to = _Number(item, "to", band.to, inf);
    band.margin = item.value("margin", band.margin);
    if (const auto gates = item.find("gates");
        gates != item.end() && gates->is_array())
      for (const nlohmann::json& g : *gates) {
        if (!g.is_object())
          continue;
        Gate gate;
        gate.level = g.value("level", gate.level);
        gate.kind = g.value("kind", std::string("ready")) == "idle"
                        ? Gate::Kind::Idle
                        : Gate::Kind::Ready;
        band.gates.push_back(gate);
      }
    set.bands.push_back(band);
  }
}

}  // namespace LevelBands
