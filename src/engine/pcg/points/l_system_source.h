#ifndef PCG_L_SYSTEM_SOURCE_H
#define PCG_L_SYSTEM_SOURCE_H

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/types/geometry_data.h"
#include "engine/core/types/material_data.h"
#include "engine/math/l_system.h"
#include "engine/pcg/points/point_source.h"

namespace PCG {

// An L-system asset (.lsystem, JSON): Math::LSystem, the seed it grows
// from, the sides its branches' tubes have, their material (a .material,
// project-relative; empty: the default), and a model source for each mark
// symbol, as a spawner names one. It loads wherever models do (the mesh
// loader makes its tubes, LSystemMeshes), so a plant is a model path; its
// variants are that path and a number ("tree.lsystem#3"), each grown from
// LSystemSeed
struct LSystemFile {
  Math::LSystem system;
  uint64_t seed = 1;
  int sides = 8;
  std::string material;
  std::vector<std::pair<char, std::string>> mark_models;
};

// The seed variant `variant` grows from: the file's own for 0
uint64_t LSystemSeed(uint64_t seed, int variant);

nlohmann::json WriteLSystem(const LSystemFile& file);
// False, with `error`, when it isn't an L-system
bool ReadLSystem(const nlohmann::json& in, LSystemFile& file,
                 std::string& error);
bool LoadLSystem(const std::filesystem::path& path, LSystemFile& file,
                 std::string& error);
bool SaveLSystem(const std::filesystem::path& path, const LSystemFile& file,
                 std::string& error);

// Its branches as one tube mesh (Shapes::TubesData); none, logged, when it
// can't be read or grown. The mesh loader's maker for ".lsystem", variants
// too
std::vector<Geometry::MeshData> LSystemMeshes(const std::filesystem::path& path);
// Its branches' material, read under the project folder holding the file
// (the first folder up from it with the material's path under it); none
// without one. The mesh loader's material maker for ".lsystem"
std::vector<Content::MaterialData> LSystemMaterials(
    const std::filesystem::path& path);

// The points of a grown plant: one at the origin for its branches (model:
// the asset itself, as its variant) and one per mark whose symbol has a
// model, in the mark's frame. Attributes: "model" and "symbol" (empty: the
// branches)
class LSystemSource : public PointSource {
public:
  std::string Type() const override { return "LSystem"; }
  std::unique_ptr<PointSource> Clone() const override {
    return std::make_unique<LSystemSource>(*this);
  }
  nlohmann::json Write() const override;
  void Read(const nlohmann::json& in) override;
  bool Build(const std::filesystem::path& root, std::vector<Point>& points,
             std::string& error) const override;

  std::string system;  // project-relative .lsystem
  int variant = 0;     // which of its variants (LSystemSeed)
};

// The points a grown shape gives (LSystemSource's); `model`: the asset's
void LSystemPoints(const LSystemFile& file, const Math::LSystemShape& shape,
                   const std::string& model, std::vector<Point>& points);

}  // namespace PCG

#endif  // PCG_L_SYSTEM_SOURCE_H
