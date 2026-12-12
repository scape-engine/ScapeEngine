#ifndef PCG_L_SYSTEM_SOURCE_H
#define PCG_L_SYSTEM_SOURCE_H

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/types/geometry_data.h"
#include "engine/math/l_system.h"
#include "engine/pcg/points/point_source.h"

namespace PCG {

// An L-system asset (.lsystem, JSON): Math::LSystem, the seed it grows
// from, the sides its branches' tubes have, and a model source for each
// mark symbol, as a spawner names one. It loads wherever models do (the
// mesh loader makes its tubes, LSystemMeshes), so a plant is a model path
struct LSystemFile {
  Math::LSystem system;
  uint64_t seed = 1;
  int sides = 8;
  std::vector<std::pair<char, std::string>> mark_models;
};

nlohmann::json WriteLSystem(const LSystemFile& file);
// False, with `error`, when it isn't an L-system
bool ReadLSystem(const nlohmann::json& in, LSystemFile& file,
                 std::string& error);
bool LoadLSystem(const std::filesystem::path& path, LSystemFile& file,
                 std::string& error);
bool SaveLSystem(const std::filesystem::path& path, const LSystemFile& file,
                 std::string& error);

// Its branches as one tube mesh (Shapes::TubesData); none, logged, when it
// can't be read or grown. The mesh loader's maker for ".lsystem"
std::vector<Geometry::MeshData> LSystemMeshes(const std::filesystem::path& path);

// The points of a grown plant: one at the origin for its branches (model:
// the asset itself) and one per mark whose symbol has a model, in the
// mark's frame. Attributes: "model" and "symbol" (empty: the branches)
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
};

// The points a grown shape gives (LSystemSource's); `model`: the asset's
void LSystemPoints(const LSystemFile& file, const Math::LSystemShape& shape,
                   const std::string& model, std::vector<Point>& points);

}  // namespace PCG

#endif  // PCG_L_SYSTEM_SOURCE_H
