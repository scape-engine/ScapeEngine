#ifndef PROCWORLD_REGION_STAMPS_H
#define PROCWORLD_REGION_STAMPS_H

#include <cstdint>
#include <span>
#include <vector>

#include <nlohmann/json.hpp>

#include "api/planet_grid.h"
#include "api/region.h"
#include "engine/math/shape_stamp.h"

namespace ProcWorld {

// A value picked by chance between two bounds
struct StampRange {
  float min = 0.0f;
  float max = 0.0f;

  bool operator==(const StampRange&) const = default;
};

// Shape stamps (Math::ShapeStamp) scattered over a planet: on each cell of
// `cell_level` (PlanetGrid, 32 << level metres), `per_cell` of them on
// average, each at the ground (VoxelGenerator::TerrainHeight: the terrain's
// noise layers, without grid layers, features or caves) with `sink` of its
// height below it, leaning up to `tilt` degrees, turned about the up by
// chance, sized and shaped by chance within the ranges. `size` is half its
// width; a supershape is scaled so its farthest point is there
struct StampScatter {
  // A superformula's ranges (a and b stay 1)
  struct CurveRange {
    StampRange m{0.0f, 8.0f};
    StampRange n1{1.0f, 4.0f};
    StampRange n2{1.0f, 4.0f};
    StampRange n3{1.0f, 4.0f};

    bool operator==(const CurveRange&) const = default;
  };

  Math::ShapeStamp::Shape shape = Math::ShapeStamp::Shape::SuperShape;
  Math::ShapeStamp::Operation operation = Math::ShapeStamp::Operation::Add;
  uint64_t seed = 1;
  int cell_level = 3;
  float per_cell = 1.0f;
  StampRange size{3.0f, 8.0f};    // metres
  StampRange height{0.6f, 1.2f};  // times its size
  float sink = 0.3f;
  float tilt = 15.0f;
  float blend = 1.0f;  // metres
  int material = -1;   // the voxel material it adds (0-15); -1: the ground's
  // A region shows a stamp only when the stamp is at least this many of its
  // voxels across: coarser regions leave out what they couldn't draw, and
  // it shows as the viewer nears, as small objects fade in
  float min_voxels = 1.0f;
  CurveRange longitude;
  CurveRange latitude;

  bool operator==(const StampScatter&) const = default;
};

nlohmann::json WriteStampScatter(const StampScatter& scatter);
// Missing values keep what it has
void ReadStampScatter(const nlohmann::json& in, StampScatter& scatter);

// The stamps scattered on one cell of the scatter's level; the same on any
// thread and from any region
std::vector<Math::ShapeStamp> CellStamps(const StampScatter& scatter,
                                         const Worldgen::RegionContent& content,
                                         const Worldgen::PlanetCell& cell);

// The stamps that may reach `region`'s voxels
std::vector<Math::ShapeStamp> RegionStamps(
    const StampScatter& scatter, const Worldgen::RegionContent& content,
    const Worldgen::Region& region);

// `stamps` applied to the region's voxels (a voxel at row r, layer y,
// column k stands at region-local ((r - 1) sx, y sy, (k - 1) sx), placed on
// the terrain as the polygoniser places it), then what BuildRegion makes
// from them made again: its mesh, navmesh, herds and objects (as
// Worldgen::BuildRegion does, for the region of cell centre `centre` at
// `level`). Its buildings and voxel surface heights stay as built. False
// when no voxel changed
bool StampRegion(std::span<const Math::ShapeStamp> stamps,
                 const Worldgen::RegionContent& content,
                 Worldgen::Region& region, const int centre[3], int level);

}  // namespace ProcWorld

#endif  // PROCWORLD_REGION_STAMPS_H
