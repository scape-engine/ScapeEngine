#include "material_asset.h"

#include <imgui.h>

#include <array>
#include <fstream>

#include "editor/gui/components/im_components.h"
#include "editor/gui/components/inspectable_components.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/content/io/json.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/renderer/icons/icon_loader.h"
#include "engine/renderer/material/material_library.h"
#include "engine/renderer/primitives/shapes.h"

namespace {

const std::filesystem::path& _Root() {
  return Runtime::Project().GetProject().path_;
}

// An AssetField of the project's files of `kind`, `path` absolute
bool _File(const char* label, std::string& path,
           const IMComponents::AssetKind& texture, const char* tooltip) {
  std::string relative =
      path.empty()
          ? std::string()
          : std::filesystem::path(path).lexically_relative(_Root())
                .generic_string();
  if (!IMComponents::AssetField(
          label, relative, texture,
          [&texture] { return Runtime::Project().Files(texture.extensions); },
          tooltip))
    return false;
  path = relative.empty() ? std::string() : (_Root() / relative).string();
  return true;
}

// A texture slot
bool _Texture(const char* label, std::string& path, const char* tooltip) {
  static const IMComponents::AssetKind texture = {
      "Texture", ICON_FA_IMAGE,
      {".png", ".jpg", ".jpeg", ".bmp", ".tga", ".gif", ".hdr", ".texture"}};
  return _File(label, path, texture, tooltip);
}

}  // namespace

void MaterialAsset::OnDefaultLoad(const std::filesystem::path& meta_path) {
  data_ = {};
  pending_ = false;
  const auto json = Content::ReadJsonFile(
      Runtime::Project().AbsolutePath(GetPath()).string());
  readable_ = json && MaterialFile::Read(*json, _Root(), data_);
  base_rgb_ = glm::vec3(data_.base_color);
}

const std::vector<PCG::ShaderGraph::Input>& MaterialAsset::GraphInputs() {
  if (inputs_of_ != data_.shader_graph) {
    inputs_of_ = data_.shader_graph;
    inputs_.clear();
    const auto json = Content::ReadJsonFile(data_.shader_graph);
    PCG::ShaderGraph::Asset asset;
    PCG::ProgramGraph graph;
    PCG::ShaderGraph::Code code;
    std::string error;
    if (json && PCG::ShaderGraph::Read(*json, asset) &&
        PCG::GraphSerializer::FromJson(asset.graph, graph) &&
        PCG::ShaderGraph::Generate(graph, code, error))
      inputs_ = code.inputs;
  }
  return inputs_;
}

void MaterialAsset::DrawShaderGraph() {
  static const IMComponents::AssetKind graph = {"Shader Graph",
                                                ICON_FA_CIRCLE_NODES,
                                                {".shadergraph"}};
  _File("Shader Graph", data_.shader_graph, graph,
        "Shades it in place of the surface and emission below (made in the "
        "Texture tab); empty: the standard model");
  if (data_.shader_graph.empty())
    return;
  // Its inputs: the graph's values unless given here
  for (const PCG::ShaderGraph::Input& input : GraphInputs()) {
    ImGui::PushID(input.name.c_str());
    const auto given = data_.graph_inputs.find(input.name);
    glm::vec4 value = given != data_.graph_inputs.end() ? given->second
                                                        : input.value;
    const bool changed =
        input.colour
            ? IMComponents::ColorPicker(input.name, value,
                                        "The graph's Colour Input of this "
                                        "name",
                                        true)
            : IMComponents::Drag(input.name, value.x, 0.01f, 0.0f, 0.0f,
                                 "%.3f",
                                 "The graph's Value Input of this name");
    if (changed)
      data_.graph_inputs[input.name] = value;
    if (given != data_.graph_inputs.end()) {
      ImGui::SameLine();
      if (ImGui::SmallButton(ICON_FA_ROTATE_LEFT))
        data_.graph_inputs.erase(input.name);
      IMComponents::Tooltip("Back to the graph's value");
    }
    ImGui::PopID();
  }
}

void MaterialAsset::OnReload() {
  inputs_of_.clear();
  OnDefaultLoad({});
  MaterialLibrary::Instance().Reload(_Root(), GetPath().generic_string());
}

void MaterialAsset::Save() {
  // In place: Content::WriteJsonFile's rename reads to the project watcher
  // as the file removed and added, a new asset (and GUID), deselected
  std::ofstream(Runtime::Project().AbsolutePath(GetPath()), std::ios::binary)
      << MaterialFile::Write(data_, _Root()).dump(2);
  MaterialLibrary::Instance().Reload(_Root(), GetPath().generic_string());
}

void MaterialAsset::DrawInspectorUI() {
  using namespace InspectableComponents;
  if (!readable_) {
    ImGui::TextWrapped("Can't read this material");
    return;
  }
  const nlohmann::json before = MaterialFile::Write(data_, _Root());

  if (BeginSection("Shader")) {
    DrawShaderGraph();
    EndSection();
  }

  if (data_.shader_graph.empty() && BeginSection("Surface")) {
    IMComponents::ColorPicker("Base Color", base_rgb_);
    data_.base_color = glm::vec4(base_rgb_, data_.base_color.a);
    IMComponents::Slider("Alpha", data_.base_color.a, 0.0f, 1.0f);
    _Texture("Albedo", data_.albedo_map,
             "Multiplies the base colour; empty: none");
    IMComponents::Slider("Metallic", data_.metallic, 0.0f, 1.0f);
    IMComponents::Slider("Roughness", data_.roughness, 0.0f, 1.0f);
    _Texture("Metal/Rough", data_.metallic_roughness_map,
             "Roughness in green, metallic in blue (glTF); multiplies the "
             "values above");
    _Texture("Normal", data_.normal_map, "A tangent-space normal map");
    _Texture("Occlusion", data_.ao_map, "Ambient occlusion in red");
    EndSection();
  }

  if (data_.shader_graph.empty() && BeginSection("Emission")) {
    IMComponents::ColorPicker("Emissive", data_.emissive);
    IMComponents::Drag("Strength", data_.emissive_strength, 0.05f, 0.0f,
                       1000.0f);
    _Texture("Emissive Map", data_.emissive_map,
             "Multiplies the emissive colour");
    EndSection();
  }

  if (BeginSection("Rendering")) {
    static constexpr std::array<const char*, 5> blends = {
        "Opaque", "Mask", "Blend", "Additive", "Alpha Additive"};
    int blend = static_cast<int>(data_.blend);
    if (IMComponents::Choice(
            "Blend", blend, blends.data(), static_cast<int>(blends.size()),
            "Mask: cut away under the cutoff alpha; Blend: mixed in by "
            "alpha; Additive: its colour added; Alpha Additive: its colour "
            "times alpha added"))
      data_.blend = static_cast<Content::MaterialBlend>(blend);
    if (data_.blend == Content::MaterialBlend::Mask)
      IMComponents::Slider("Alpha Cutoff", data_.alpha_cutoff, 0.0f, 1.0f);
    IMComponents::Input("Unlit", data_.unlit,
                        "The base colour as it is, no lighting");
    IMComponents::Input("Double Sided", data_.double_sided,
                        "Both sides of each face drawn");
    EndSection();
  }

  // Saved once an edit ends, not every frame of a drag
  pending_ |= MaterialFile::Write(data_, _Root()) != before;
  if (pending_ && !ImGui::IsAnyItemActive()) {
    pending_ = false;
    Save();
  }
}

uint32_t MaterialAsset::GetIcon() const {
  return IconLoader::GetIconHandle("file");
}

std::vector<PreviewMesh> MaterialAsset::PreviewMeshes() {
  if (!sphere_)
    sphere_ = std::make_unique<Mesh>(Shapes::SphereData());
  // Drawn as the asset, as saved (each edit saves once it ends)
  return {{sphere_.get(), glm::mat4(1.0f), data_.base_color,
           BGFX_INVALID_HANDLE,
           MaterialLibrary::Instance().Get(_Root(),
                                           GetPath().generic_string())}};
}
