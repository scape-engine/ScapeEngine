#ifndef PROCMODEL_PREVIEW_H
#define PROCMODEL_PREVIEW_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "editor/pipelines/preview_pipeline.h"
#include "engine/pcg/procmodel/procmodel.h"

class AssetPreview;

// What a procedural model adds to its AssetPreview: any seed of its
// descriptor, or a grid of seeds side by side to pick from, its parts (each
// alone, hidden or in its own colour) and its origin. Placed instances,
// .object assets and the asset graph preview through it
class ProcModelPreview {
public:
  // `descriptor`: project relative; `seed` the one it starts and resets to
  // (none: a random one)
  ProcModelPreview(std::string descriptor, uint64_t seed);
  explicit ProcModelPreview(std::string descriptor);

  // The parts shown; none when the model didn't generate (or animates).
  // Made again once its archetype reloads (a saved descriptor)
  const std::vector<PreviewMesh>& Meshes();
  // The meshes of one selection group's parts in the seed previewed; none
  // when the seed didn't pick it
  std::vector<PreviewMesh> GroupMeshes(const std::string& group);

  void RenderButtons(AssetPreview& preview);
  void RenderOverlay(AssetPreview& preview);
  // `use`, when given, makes the seed previewed the item's own
  void RenderRows(const std::function<void(uint64_t)>& use = {});

private:
  // A part of the descriptor: the selection groups it came from and its
  // meshes in the model's space
  struct Part {
    std::string id;
    std::vector<std::string> groups;
    std::vector<PreviewMesh> meshes;
  };
  // A seed's parts, `offset` from the origin (in the grid), and a sphere
  // around them there
  struct Cell {
    uint64_t seed = 0;
    glm::vec3 offset{0.0f};
    glm::vec3 centre{0.0f};
    float radius = 0.0f;
    std::vector<Part> parts;
    // What keeps its deformed meshes alive
    std::shared_ptr<const ProcModel::Subsystem::DeformedMeshes> deformed;
  };

  // The cells of `seed_`: it alone, or the grid's page it's on
  void Generate();
  // `meshes_` from the cells and what is shown
  void Show();
  // The cell of `seed_`; null when it didn't generate
  const Cell* Shown() const;

  std::string descriptor_;
  uint64_t start_seed_;
  uint64_t seed_;

  // What keeps the meshes alive, and the draw version it was made at
  std::shared_ptr<const ProcModel::ProcModelResource> archetype_;
  uint64_t draw_version_ = 0;

  std::vector<Cell> cells_;
  bool grid_ = false;
  int grid_side_ = 3;  // the grid's cells per row and column
  float spacing_ = 1.0f;  // between the cells' origins

  std::vector<std::string> hidden_;  // part ids
  std::string solo_;                 // the part shown alone; empty: none
  bool colours_ = false;             // each part in its own colour
  bool origin_ = false;
  float extent_ = 1.0f;  // about how far the model reaches from its origin
  std::vector<PreviewMesh> meshes_;
};

#endif  // PROCMODEL_PREVIEW_H
