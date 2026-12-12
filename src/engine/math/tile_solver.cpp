#include "tile_solver.h"

#include <bit>
#include <cmath>
#include <limits>

namespace Math {

namespace {

// The horizontal faces in the order a quarter turn carries them
constexpr int kRing[4] = {PosX, NegZ, NegX, PosZ};
constexpr glm::ivec3 kStep[kTileFaces] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                         {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};

int _Opposite(int face) { return face ^ 1; }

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

// A tile at one of its turns
struct Variant {
  int tile;
  int turn;
  double weight;
};

std::vector<int> _Turns(TileTurns turns) {
  switch (turns) {
    case TileTurns::Half: return {0, 2};
    case TileTurns::Quarter: return {0, 1, 2, 3};
    default: return {0};
  }
}

std::string _Cell(glm::ivec3 p) {
  return "(" + std::to_string(p.x) + ", " + std::to_string(p.y) + ", " +
         std::to_string(p.z) + ")";
}

class Solver {
public:
  Solver(const TileSet& set, glm::ivec3 size) : set_(set), size_(size) {
    for (int t = 0; t < static_cast<int>(set.tiles.size()); ++t) {
      const std::vector<int> turns = _Turns(set.tiles[t].turns);
      for (const int turn : turns)
        variants_.push_back({t, turn,
                             std::max(0.0, double(set.tiles[t].weight)) /
                                 turns.size()});
    }
    words_ = (variants_.size() + 63) / 64;
    cells_ = static_cast<size_t>(size.x) * size.y * size.z;
    // compat_[face][a]: the variants that may sit on a's `face`
    compat_.assign(kTileFaces * variants_.size() * words_, 0);
    for (int f = 0; f < kTileFaces; ++f)
      for (size_t a = 0; a < variants_.size(); ++a)
        for (size_t b = 0; b < variants_.size(); ++b)
          if (Fits(Socket(a, f), Socket(b, _Opposite(f))))
            Compat(f, a)[b / 64] |= 1ull << (b % 64);
  }

  // Each cell's starting choices, from the edges and the fixed cells; "" or
  // why a cell has none left
  std::string Start(const std::vector<TileFix>& fixed) {
    start_.assign(cells_ * words_, 0);
    for (size_t v = 0; v < variants_.size(); ++v)
      for (size_t c = 0; c < cells_; ++c)
        start_[c * words_ + v / 64] |= 1ull << (v % 64);
    for (size_t c = 0; c < cells_; ++c) {
      const glm::ivec3 p = Place(c);
      for (int f = 0; f < kTileFaces; ++f) {
        const std::string& edge = set_.boundary[f];
        if (edge.empty() || Inside(p + kStep[f]))
          continue;
        for (size_t v = 0; v < variants_.size(); ++v)
          if (!Fits(Socket(v, f), edge))
            start_[c * words_ + v / 64] &= ~(1ull << (v % 64));
      }
    }
    for (const TileFix& fix : fixed) {
      uint64_t* cell = &start_[Index(fix.cell) * words_];
      for (size_t v = 0; v < variants_.size(); ++v)
        if (variants_[v].tile != fix.value.tile ||
            (fix.value.turn >= 0 && variants_[v].turn != fix.value.turn))
          cell[v / 64] &= ~(1ull << (v % 64));
    }
    for (size_t c = 0; c < cells_; ++c)
      if (Count(&start_[c * words_]) == 0)
        return "No tile fits cell " + _Cell(Place(c)) +
               " with its fixed tile and the grid's edges";
    return {};
  }

  // One attempt from the starting choices; false at a dead end
  bool Run(uint64_t seed, bool first, std::string& error) {
    Random random{seed};
    choices_ = start_;
    entropy_.resize(cells_);
    std::vector<size_t> stack(cells_);
    for (size_t c = 0; c < cells_; ++c) {
      stack[c] = c;
      Measure(c);
    }
    if (!Spread(stack)) {
      // Before any pick: no seed does better
      if (first)
        error = "The edges and fixed tiles leave no way to fill the grid";
      return false;
    }
    for (;;) {
      size_t best = cells_;
      double least = std::numeric_limits<double>::max();
      for (size_t c = 0; c < cells_; ++c) {
        if (Count(&choices_[c * words_]) < 2)
          continue;
        const double e = entropy_[c] + random.Uniform() * 1e-6;
        if (e < least) {
          least = e;
          best = c;
        }
      }
      if (best == cells_)
        return true;
      uint64_t* cell = &choices_[best * words_];
      double total = 0.0;
      for (size_t v = 0; v < variants_.size(); ++v)
        if (Has(cell, v))
          total += variants_[v].weight;
      double pick = random.Uniform() * total;
      size_t chosen = variants_.size();
      for (size_t v = 0; v < variants_.size(); ++v)
        if (Has(cell, v)) {
          if (chosen == variants_.size())
            chosen = v;  // all weightless: the first
          if (total > 0.0 && (pick -= variants_[v].weight) < 0.0) {
            chosen = v;
            break;
          }
        }
      std::fill(cell, cell + words_, 0);
      cell[chosen / 64] |= 1ull << (chosen % 64);
      Measure(best);
      stack.assign(1, best);
      if (!Spread(stack))
        return false;
    }
  }

  void Write(TileGrid& grid) const {
    grid.size = size_;
    grid.cells.assign(cells_, {});
    for (size_t c = 0; c < cells_; ++c)
      for (size_t v = 0; v < variants_.size(); ++v)
        if (Has(&choices_[c * words_], v)) {
          grid.cells[c] = {variants_[v].tile, variants_[v].turn};
          break;
        }
  }

  bool Allowed(int tile, int turn) const {
    for (const Variant& v : variants_)
      if (v.tile == tile && v.turn == turn)
        return true;
    return false;
  }

  bool Inside(glm::ivec3 p) const {
    return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x &&
           p.y < size_.y && p.z < size_.z;
  }

private:
  bool Fits(const std::string& a, const std::string& b) const {
    if (a == b)
      return true;
    for (const auto& [x, y] : set_.pairs)
      if ((x == a && y == b) || (x == b && y == a))
        return true;
    return false;
  }
  const std::string& Socket(size_t v, int face) const {
    return TurnedSocket(set_.tiles[variants_[v].tile], variants_[v].turn,
                        face);
  }
  uint64_t* Compat(int face, size_t v) {
    return &compat_[(face * variants_.size() + v) * words_];
  }
  const uint64_t* Compat(int face, size_t v) const {
    return &compat_[(face * variants_.size() + v) * words_];
  }
  static bool Has(const uint64_t* cell, size_t v) {
    return cell[v / 64] >> (v % 64) & 1;
  }
  int Count(const uint64_t* cell) const {
    int n = 0;
    for (size_t w = 0; w < words_; ++w)
      n += std::popcount(cell[w]);
    return n;
  }
  size_t Index(glm::ivec3 p) const {
    return (static_cast<size_t>(p.y) * size_.z + p.z) * size_.x + p.x;
  }
  glm::ivec3 Place(size_t c) const {
    const int x = static_cast<int>(c % size_.x);
    const int z = static_cast<int>(c / size_.x % size_.z);
    const int y = static_cast<int>(c / (static_cast<size_t>(size_.x) * size_.z));
    return {x, y, z};
  }
  // Shannon entropy of the cell's choices by weight
  void Measure(size_t c) {
    const uint64_t* cell = &choices_[c * words_];
    double sum = 0.0, sum_log = 0.0;
    for (size_t v = 0; v < variants_.size(); ++v)
      if (Has(cell, v) && variants_[v].weight > 0.0) {
        sum += variants_[v].weight;
        sum_log += variants_[v].weight * std::log(variants_[v].weight);
      }
    entropy_[c] = sum > 0.0 ? std::log(sum) - sum_log / sum : 0.0;
  }
  // Rules out what the stacked cells' choices no longer allow next to them;
  // false when a cell is left with none
  bool Spread(std::vector<size_t>& stack) {
    std::vector<uint64_t> allowed(words_);
    while (!stack.empty()) {
      const size_t c = stack.back();
      stack.pop_back();
      const glm::ivec3 p = Place(c);
      const uint64_t* cell = &choices_[c * words_];
      for (int f = 0; f < kTileFaces; ++f) {
        const glm::ivec3 q = p + kStep[f];
        if (!Inside(q))
          continue;
        std::fill(allowed.begin(), allowed.end(), 0);
        for (size_t v = 0; v < variants_.size(); ++v)
          if (Has(cell, v)) {
            const uint64_t* fit = Compat(f, v);
            for (size_t w = 0; w < words_; ++w)
              allowed[w] |= fit[w];
          }
        const size_t n = Index(q);
        uint64_t* next = &choices_[n * words_];
        bool changed = false, any = false;
        for (size_t w = 0; w < words_; ++w) {
          const uint64_t kept = next[w] & allowed[w];
          changed |= kept != next[w];
          any |= kept != 0;
          next[w] = kept;
        }
        if (!any)
          return false;
        if (changed) {
          Measure(n);
          stack.push_back(n);
        }
      }
    }
    return true;
  }

  const TileSet& set_;
  glm::ivec3 size_;
  std::vector<Variant> variants_;
  size_t words_ = 0;
  size_t cells_ = 0;
  std::vector<uint64_t> compat_;
  std::vector<uint64_t> start_;
  std::vector<uint64_t> choices_;
  std::vector<double> entropy_;
};

}  // namespace

const std::string& TurnedSocket(const Tile& tile, int turn, int face) {
  if (face == PosY || face == NegY)
    return tile.sockets[face];
  int j = 0;
  while (kRing[j] != face)
    ++j;
  return tile.sockets[kRing[((j - turn) % 4 + 4) % 4]];
}

bool SolveTiles(const TileSet& set, glm::ivec3 size, uint64_t seed,
                const std::vector<TileFix>& fixed, TileGrid& grid,
                std::string& error, int attempts) {
  if (set.tiles.empty()) {
    error = "The tile set has no tiles";
    return false;
  }
  if (size.x <= 0 || size.y <= 0 || size.z <= 0) {
    error = "The grid has no cells";
    return false;
  }
  if (static_cast<uint64_t>(size.x) * size.y * size.z > (1u << 22)) {
    error = "The grid has over 4 million cells";
    return false;
  }
  Solver solver(set, size);
  for (const TileFix& fix : fixed) {
    if (!solver.Inside(fix.cell)) {
      error = "Fixed cell " + _Cell(fix.cell) + " is outside the grid";
      return false;
    }
    if (fix.value.tile < 0 ||
        fix.value.tile >= static_cast<int>(set.tiles.size())) {
      error = "Fixed cell " + _Cell(fix.cell) + " names no tile";
      return false;
    }
    if (fix.value.turn >= 0 && !solver.Allowed(fix.value.tile, fix.value.turn)) {
      error = "Fixed cell " + _Cell(fix.cell) + " turns its tile in a way " +
              "the tile doesn't allow";
      return false;
    }
  }
  error = solver.Start(fixed);
  if (!error.empty())
    return false;
  Random seeds{seed};
  for (int attempt = 0; attempt < std::max(1, attempts); ++attempt) {
    if (solver.Run(seeds.Next(), attempt == 0, error)) {
      solver.Write(grid);
      return true;
    }
    if (!error.empty())
      return false;
  }
  error = "Every attempt reached a dead end (" +
          std::to_string(std::max(1, attempts)) +
          "); the tiles may not fit together at this size";
  return false;
}

}  // namespace Math
