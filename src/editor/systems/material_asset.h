#ifndef MATERIAL_ASSET_H
#define MATERIAL_ASSET_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "editor/systems/editor_asset.h"
#include "engine/core/types/material_data.h"
#include "engine/pcg/texture/shader_graph.h"
#include "engine/renderer/model/mesh.h"

// A material asset (a .material file, MaterialFile's JSON): its inspector
// edits and saves it, and whatever draws it (MaterialLibrary) shows the
// change at once
class MaterialAsset : public EditorAsset {
public:
  void OnDefaultLoad(const std::filesystem::path& meta_path) override;
  void OnUnload() override {}
  void OnReload() override;
  void DrawInspectorUI() override;
  uint32_t GetIcon() const override;
  // A sphere in its base colour
  // TODO: drawn with the material itself (its textures, metal, roughness)
  std::vector<PreviewMesh> PreviewMeshes() override;

private:
  void Save();
  // Its shader graph's inputs, read again when the graph changes
  const std::vector<PCG::ShaderGraph::Input>& GraphInputs();
  void DrawShaderGraph();

  Content::MaterialData data_;
  // data_'s base colour without alpha: the colour picker edits a value it
  // keeps the address of, live
  glm::vec3 base_rgb_{1.0f};
  bool readable_ = true;  // false: the file isn't saved over
  bool pending_ = false;  // edited, saved once no field is being edited
  std::unique_ptr<Mesh> sphere_;
  std::string inputs_of_;  // the shader graph inputs_ are from
  std::vector<PCG::ShaderGraph::Input> inputs_;
};

#endif  // MATERIAL_ASSET_H
