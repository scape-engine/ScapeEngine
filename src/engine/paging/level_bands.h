#ifndef LEVEL_BANDS_H
#define LEVEL_BANDS_H

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

// Which detail levels of a streamed volume load, and which may hide the level
// above them, chosen by a measure of the viewer (its altitude, say). All of
// it is data in project assets, nothing is built in:
// - a ladder (.levelladder) says how far each level reaches;
// - masks (.levelmask) say which levels a band streams and which hide their
//   parents; bands name them, so they swap freely;
// - a band set (.levelbands) says which band holds over which range of the
//   measure, how sticky each is, and what must be true before one starts.
// The volume's system measures the viewer, LevelBands::Select picks the band,
// and its streaming and visibility read the band's mask
namespace LevelBands {

// Each level's reach, as a number of its own cells round the ring's centre
// (a ring of cells per level). Levels are counted from the finest, 0
struct Ladder {
  enum class Centre {
    // The viewer itself: rings reach the ground only when it's near
    Viewer,
    // The point on the volume's surface below the viewer: rings stay under
    // it however high it is
    Ground,
  };
  enum class Shape {
    // The cells whose centres lie within the reach of the ring's centre
    Round,
    // The cells nearest the cell below the viewer, counted in the grid's
    // own cells: square rings outwards, each from the middles of its sides
    // to its corners (SquareOrder), until the level holds (2 x reach)^2
    // cells, at most most_cells. Always centred on the ground below the
    // viewer
    Square,
  };
  Centre centre = Centre::Viewer;
  std::vector<float> reach;
  Shape shape = Shape::Round;
  // Square: the most cells a level takes; 0: no limit
  int most_cells = 0;
};

// Square: the cells a level of `reach` takes
int SquareCount(const Ladder& ladder, float reach);
// Square: where the cell (dx, dy) cells from the centre's cell comes in the
// fill order, from 0. By ring, max(|dx|, |dy|); in a ring k the middles of
// its sides (0, k), (0, -k), (k, 0), (-k, 0) first; then for each distance
// a from a middle, 1..k-1, (a, k), (a, -k), (-a, -k), (-a, k), (k, a),
// (-k, a), (-k, -a), (k, -a); the corners (k, k), (k, -k), (-k, -k), (-k, k)
// last
int SquareOrder(int dx, int dy);
// Square: the outermost ring a level of `count` cells reaches into
int SquareRings(int count);

// Per level: whether it streams, and whether its loaded cells hide the level
// above them once they cover enough of it. Levels past the end: neither
struct Mask {
  std::vector<bool> streamed;
  std::vector<bool> replaces_parent;

  bool Streamed(int level) const;
  bool ReplacesParent(int level) const;
  // The finest and coarsest streamed levels; -1: none streamed
  int Finest() const;
  int Coarsest() const;
};

// What must hold before a band starts: a level all loaded and shown
// (Ready), or none of it loaded (Idle)
struct Gate {
  enum class Kind { Ready, Idle };
  int level = 0;
  Kind kind = Kind::Ready;
};

struct Band {
  std::string name;
  std::string mask;  // a .levelmask asset, project-relative
  // It holds while the measure is in [from, to); once in it, until the
  // measure leaves [from - margin, to + margin)
  float from = 0.0f;
  float to = 0.0f;
  float margin = 0.0f;
  std::vector<Gate> gates;
};

// What the bands' ranges measure
enum class Measure {
  // From the viewer to the volume's surface at sea level (a planet's radius
  // plus its sea level)
  AltitudeAboveSea,
  // From the viewer to the volume's base radius
  AltitudeAboveRadius,
  // From the viewer to the volume's centre
  DistanceToCentre,
};

struct BandSet {
  Measure measure = Measure::AltitudeAboveSea;
  std::vector<Band> bands;
  // The share of a cell's children (of the next finer streamed level) that
  // must be loaded and shown before they hide it, in (0, 1]
  float cover_share = 1.0f;
  // Loaded levels show only while they may replace their parent (the
  // coarsest's: what draws beyond the volume, such as a far planet); the
  // others load hidden, ready for a band where they do. Off: every loaded
  // level shows
  bool hide_unreplacing = false;

  // Whether `mask`'s loaded cells of `level` show
  bool Shows(const Mask& mask, int level) const;
};

// The band that holds now, from the one that held (`current`, -1: none):
// it stays while the measure is within its margin; otherwise the first band
// whose range holds the measure, once its gates `holds` passes (gates hold
// back a change from a band, not the first pick). -1: no band holds (the
// current one stays while a new one's gates aren't met yet)
int Select(const BandSet& set, int current, float measure,
           const std::function<bool(const Gate&)>& holds);

// Problems a set has, for the editor to show; empty: none
std::vector<std::string> Check(const BandSet& set);

// JSON forms of the assets; missing values keep the defaults
nlohmann::json Write(const Ladder& ladder);
nlohmann::json Write(const Mask& mask);
nlohmann::json Write(const BandSet& set);
void Read(const nlohmann::json& in, Ladder& ladder);
void Read(const nlohmann::json& in, Mask& mask);
void Read(const nlohmann::json& in, BandSet& set);

// Bumped when one of their assets is saved (by the editor), so the volumes
// using them read them again
void Changed();
uint64_t Revision();

// The names Measure has in files and the editor, in its order
extern const char* const kMeasureNames[3];

}  // namespace LevelBands

#endif  // LEVEL_BANDS_H
