#include "material_asset.h"

#include <imgui.h>

#include <array>
#include <fstream>

#include "editor/gui/components/im_components.h"
#include "editor/gui/components/inspectable_components.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/content/io/json.h"
#include "engine/renderer/icons/icon_loader.h"
#include "engine/renderer/material/material_library.h"
#include "engine/renderer/primitives/shapes.h"

namespace {

const std::filesystem::path& _Root() {
  return Runtime::Project().GetProject().path_;
}

// A texture slot: an AssetField of the project's images, `path` absolute
bool _Texture(const char* label, std::string& path, const char* tooltip) {
  static const IMComponents::AssetKind texture = {
      "Texture", ICON_FA_IMAGE,
      {".png", ".jpg", ".jpeg", ".bmp", ".tga", ".gif", ".hdr", ".texture"}};
  std::string relative =
      path.empty()
          ? std::string()
          : std::filesystem::path(path).lexically_relative(_Root())
                .generic_string();
  if (!IMComponents::AssetField(
          label, relative, texture,
          [] { return Runtime::Project().Files(texture.extensions); },
          tooltip))
    return false;
  path = relative.empty() ? std::string() : (_Root() / relative).string();
  return true;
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

void MaterialAsset::OnReload() {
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

  if (BeginSection("Surface")) {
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

  if (BeginSection("Emission")) {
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
  return {{sphere_.get(), glm::mat4(1.0f), data_.base_color}};
}
