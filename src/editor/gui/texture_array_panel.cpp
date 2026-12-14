#include "texture_array_panel.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <utility>

#include "editor/events.h"
#include "editor/gui/icons/asset_icons.h"
#include "engine/core/logger.h"
#include "engine/renderer/texture/texture_registry.h"

namespace {

constexpr int kThumbnail = 48;
constexpr const char* kLayerDrag = "TEXTURE_ARRAY_LAYER";

const IMComponents::AssetKind& _ImageKind() {
  static const IMComponents::AssetKind kind = {
      "Image", ICON_FA_IMAGE,
      EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Texture)};
  return kind;
}

std::vector<uint32_t> _Pixels(const Content::ImageData& image) {
  std::vector<uint32_t> pixels(size_t(image.width) * image.height);
  std::memcpy(pixels.data(), image.pixels.data(), pixels.size() * 4);
  return pixels;
}

std::filesystem::path _Absolute(const std::string& path) {
  return Runtime::Project().AbsolutePath(path);
}

}  // namespace

TextureArrayPanel::TextureArrayPanel() {
  opened_ = EditorEvents::open_texture_array.connect(
      [this](const std::string& path) { Open(path); });
}

void TextureArrayPanel::Open(const std::string& path) {
  if (path == path_)
    return;
  if (IsOpen() && Dirty()) {
    next_ = path;
    close_asked_ = true;
    return;
  }
  Content::TextureArray array;
  std::string error;
  if (!Content::LoadTextureArray(_Absolute(path), array, error)) {
    Logger::getInstance().Log(LogLevel::Error, "[TextureArray] " + error);
    return;
  }
  path_ = path;
  array_ = saved_ = std::move(array);
  error_.clear();
  selected_ = array_.layers.empty() ? -1 : 0;
  LoadLayers();
}

void TextureArrayPanel::Close() {
  if (Dirty()) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  array_ = saved_ = {};
  layers_.clear();
  error_.clear();
  selected_ = preview_of_ = -1;
}

bool TextureArrayPanel::Save() {
  const std::filesystem::path file = _Absolute(path_);
  if (!Content::SaveTextureArray(file, array_, error_))
    return false;
  error_.clear();
  saved_ = array_;
  // Whatever reads it loads it again
  TextureRegistry::Instance().Reload(file);
  reloads_ = TextureRegistry::Instance().Reloads();
  return true;
}

TextureArrayPanel::Layer TextureArrayPanel::LoadLayer(size_t index) const {
  Layer layer;
  layer.image =
      Content::LoadArrayLayer(array_, index, _Absolute(""), layer.error);
  if (layer.image.Valid()) {
    const Content::ImageData small =
        Content::ResizeImage(layer.image, kThumbnail, kThumbnail);
    layer.thumbnail = std::make_unique<ImageTexture>();
    layer.thumbnail->Set(kThumbnail, kThumbnail, _Pixels(small));
  }
  return layer;
}

void TextureArrayPanel::LoadLayers() {
  layers_.clear();
  for (size_t i = 0; i < array_.layers.size(); ++i)
    layers_.push_back(LoadLayer(i));
  preview_of_ = -1;
  reloads_ = TextureRegistry::Instance().Reloads();
}

void TextureArrayPanel::Extract(size_t index) {
  // Next to the array, named after it and the layer, never over a file
  const std::filesystem::path file = _Absolute(path_);
  const std::string stem =
      file.stem().string() + "_layer" + std::to_string(index);
  std::filesystem::path out = file.parent_path() / (stem + ".png");
  for (int n = 2; std::filesystem::exists(out); ++n)
    out = file.parent_path() / (stem + "_" + std::to_string(n) + ".png");
  if (Content::SavePng(layers_[index].image, out))
    Logger::getInstance().Log(LogLevel::Info,
                              "[TextureArray] Wrote " + out.string());
  else
    error_ = "Can't write " + out.string();
}

void TextureArrayPanel::DrawLayers() {
  IMComponents::SectionTitle("Layers");
  if (array_.layers.empty())
    IMComponents::HelpBox("No layers yet: add images or .texture graphs",
                          IMComponents::Message::Info);
  int move_from = -1, move_to = -1;
  for (size_t i = 0; i < array_.layers.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    const Layer& layer = layers_[i];
    const ImVec2 start = ImGui::GetCursorPos();
    const std::string name =
        array_.layers[i].empty()
            ? std::string("(empty)")
            : std::filesystem::path(array_.layers[i]).filename().string();
    if (ImGui::Selectable("##layer", selected_ == int(i),
                          ImGuiSelectableFlags_AllowOverlap,
                          ImVec2(0.0f, float(kThumbnail))))
      selected_ = static_cast<int>(i);
    if (ImGui::IsItemHovered() && !array_.layers[i].empty())
      ImGui::SetTooltip("%s", array_.layers[i].c_str());
    // Drag a row onto another to move it there
    if (ImGui::BeginDragDropSource()) {
      const int from = static_cast<int>(i);
      ImGui::SetDragDropPayload(kLayerDrag, &from, sizeof(from));
      ImGui::Text("Layer %d: %s", from, name.c_str());
      ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* payload =
              ImGui::AcceptDragDropPayload(kLayerDrag)) {
        move_from = *static_cast<const int*>(payload->Data);
        move_to = static_cast<int>(i);
      }
      ImGui::EndDragDropTarget();
    }
    ImGui::SetCursorPos(start);
    if (layer.thumbnail)
      ImGui::Image(layer.thumbnail->Id(),
                   ImVec2(float(kThumbnail), float(kThumbnail)));
    else
      ImGui::Dummy(ImVec2(float(kThumbnail), float(kThumbnail)));
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::Text("%zu  %s", i, name.c_str());
    if (!layer.error.empty())
      IMComponents::Label(layer.error, EditorColor::console_error);
    ImGui::EndGroup();
    ImGui::PopID();
  }
  if (move_from >= 0 && move_from != move_to) {
    const auto rotate = [&](auto& list) {
      if (move_from < move_to)
        std::rotate(list.begin() + move_from, list.begin() + move_from + 1,
                    list.begin() + move_to + 1);
      else
        std::rotate(list.begin() + move_to, list.begin() + move_from,
                    list.begin() + move_from + 1);
    };
    rotate(array_.layers);
    rotate(layers_);
    selected_ = move_to;
    preview_of_ = -1;
  }

  const auto files = [] {
    return Runtime::Project().Files(_ImageKind().extensions);
  };
  if (IMComponents::AssetField("Add Layer", adding_, _ImageKind(), files,
                               "Adds an image or a .texture graph as the "
                               "last layer")) {
    array_.layers.push_back(std::exchange(adding_, {}));
    layers_.push_back(LoadLayer(array_.layers.size() - 1));
    selected_ = static_cast<int>(array_.layers.size()) - 1;
  }
  if (selected_ < 0 || selected_ >= int(array_.layers.size()))
    return;
  IMComponents::SectionTitle(("Layer " + std::to_string(selected_)).c_str());
  if (IMComponents::AssetField("Image", array_.layers[selected_],
                               _ImageKind(), files,
                               "This layer's image or .texture graph")) {
    layers_[selected_] = LoadLayer(selected_);
    preview_of_ = -1;
  }
  IMComponents::BeginDisabledIf(!layers_[selected_].image.Valid(),
                                "The layer has no image");
  if (ImGui::Button(ICON_FA_FILE_EXPORT " Extract"))
    Extract(selected_);
  IMComponents::Tooltip("Write the layer, at the array's size, as a PNG next "
                        "to the array");
  IMComponents::EndDisabledIf();
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_TRASH " Remove")) {
    array_.layers.erase(array_.layers.begin() + selected_);
    layers_.erase(layers_.begin() + selected_);
    selected_ = std::min(selected_, int(array_.layers.size()) - 1);
    preview_of_ = -1;
  }
}

void TextureArrayPanel::DrawPreview() {
  if (selected_ < 0 || selected_ >= int(layers_.size()) ||
      !layers_[selected_].image.Valid())
    return;
  const Content::ImageData& image = layers_[selected_].image;
  if (preview_of_ != selected_) {
    preview_.Set(image.width, image.height, _Pixels(image));
    preview_of_ = selected_;
  }
  const float side = std::min(ImGui::GetContentRegionAvail().x, 320.0f);
  ImGui::Image(preview_.Id(),
               ImVec2(side, side * float(image.height) / float(image.width)));
}

void TextureArrayPanel::Render() {
  const bool visible = ImGui::Begin("Texture Array", nullptr);
  if (!visible || !IsOpen()) {
    if (visible)
      IMComponents::Label("Open a .texarray from the asset browser",
                          EditorColor::text_dim);
    DrawClosePrompt();
    ImGui::End();
    return;
  }
  // Layer files saved meanwhile (a .texture graph) show
  if (reloads_ != TextureRegistry::Instance().Reloads())
    LoadLayers();

  IMComponents::SectionTitle(
      (std::filesystem::path(path_).stem().string() + (Dirty() ? " *" : ""))
          .c_str());
  ImGui::BeginDisabled(!Dirty());
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save"))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip("Write the array; whatever reads it loads it again");
  if (!error_.empty())
    IMComponents::HelpBox(error_, IMComponents::Message::Error);

  IMComponents::Row(
      "Size",
      [&] {
        int size[2] = {array_.width, array_.height};
        if (!ImGui::InputInt2("##size", size,
                              ImGuiInputTextFlags_EnterReturnsTrue))
          return false;
        array_.width = std::clamp(size[0], 1, 8192);
        array_.height = std::clamp(size[1], 1, 8192);
        LoadLayers();
        return true;
      },
      "Every layer's width and height in texels; layers of another size are "
      "resized to it");
  int compression = static_cast<int>(array_.compression);
  if (IMComponents::Choice(
          "Compression", compression, Content::kCompressionNames,
          Content::kCompressionCount,
          "Block compression on the GPU, made when it loads: BC1 colour (an "
          "eighth of the memory, no alpha: terrain tiles keep heights in "
          "alpha), BC3 colour and alpha (a quarter), BC5 two channels "
          "(normals). None: as it is"))
    array_.compression = static_cast<Content::Compression>(compression);
  IMComponents::Checkbox("Mips", &array_.mips);
  IMComponents::Tooltip(
      "Smaller copies of each layer for when it's seen small or far, so it "
      "averages rather than shimmers. Off: only full size");

  DrawLayers();
  DrawPreview();
  DrawClosePrompt();
  ImGui::End();
}

void TextureArrayPanel::DrawClosePrompt() {
  if (std::exchange(close_asked_, false))
    ImGui::OpenPopup("Unsaved Texture Array");
  if (!ImGui::BeginPopupModal("Unsaved Texture Array", nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::TextUnformatted(("Save the changes to " + path_ + "?").c_str());
  const auto then = [this] {
    const std::string next = std::exchange(next_, {});
    if (next.empty())
      Close();
    else
      Open(next);
  };
  if (ImGui::Button("Save")) {
    if (Save())
      then();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard")) {
    saved_ = array_;
    then();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    next_.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
