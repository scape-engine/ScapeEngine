#include "texture_editor_panel.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "editor/events.h"
#include "editor/gui/components/im_components.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/content/io/json.h"
#include "engine/core/logger.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/texture/texture_graph.h"

namespace {

constexpr float kShelfWidth = 200.0f;
constexpr float kPreviewWidth = 280.0f;
constexpr int kPreviewSide = 256;  // the preview bakes this big at most
constexpr int kThumbnailSide = 64;

const char* const kSizes[] = {"64",   "128",  "256",  "512",
                              "1024", "2048", "4096"};
constexpr int kSizeCount = 7;

int _SizeIndex(int size) {
  for (int i = 0; i < kSizeCount; ++i)
    if (std::atoi(kSizes[i]) >= size)
      return i;
  return kSizeCount - 1;
}

}  // namespace

TextureEditorPanel::TextureEditorPanel()
    : view_({"Texture Graph",
             [](PCG::NodeTypeID id, const PCG::NodeType&) {
               // A terrain's outputs are the PCG graph's
               return id != PCG::NodeTypeID::OutputHeight &&
                      id != PCG::NodeTypeID::OutputWeight;
             }}),
      shelf_({{".texture"}, "Texture",
              [](const std::filesystem::path& file) {
                return PCG::TextureGraph::LoadFileAt(file, kThumbnailSide,
                                                     kThumbnailSide);
              }}) {
  // Its previews over the UV square, as the texture bakes
  view_.SetPreviewSquare(glm::vec2(0.0f), 1.0f, "the UV square");
  opened_ = EditorEvents::open_texture.connect(
      [this](const std::string& texture) { Open(texture); });
}

void TextureEditorPanel::Open(const std::string& texture) {
  if (texture == path_)
    return;
  if (view_.Dirty() || size_edited_) {
    next_ = texture;
    close_asked_ = true;
    return;
  }
  const auto json =
      Content::ReadJsonFile(Runtime::Project().AbsolutePath(texture).string());
  PCG::TextureGraph::Asset asset;
  PCG::ProgramGraph graph;
  if (!json || !PCG::TextureGraph::Read(*json, asset) ||
      !PCG::GraphSerializer::FromJson(asset.graph, graph)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "[TextureEditor] Can't read " + texture);
    return;
  }
  path_ = texture;
  width_ = asset.width;
  height_ = asset.height;
  error_.clear();
  size_edited_ = false;
  baked_version_ = UINT64_MAX;
  view_.Load(graph, texture);
}

void TextureEditorPanel::Close() {
  if (view_.Dirty() || size_edited_) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  error_.clear();
  view_.Clear();
}

bool TextureEditorPanel::Save() {
  PCG::TextureGraph::Asset asset;
  asset.width = width_;
  asset.height = height_;
  asset.graph = PCG::GraphSerializer::ToJson(view_.Graph());
  if (!Content::WriteJsonFile(Runtime::Project().AbsolutePath(path_).string(),
                              PCG::TextureGraph::Write(asset))) {
    error_ = "Can't write " + path_;
    return false;
  }
  error_.clear();
  view_.Saved();
  size_edited_ = false;
  shelf_.Refresh(path_);
  return true;
}

void TextureEditorPanel::Render() {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  const bool visible = ImGui::Begin("Texture Editor", nullptr);
  ImGui::PopStyleVar();
  if (!visible) {
    ImGui::End();
    return;
  }
  DrawToolbar();

  // The shelf, the graph, the texture
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  ImGui::BeginChild("##shelf_side", ImVec2(kShelfWidth, 0.0f),
                    ImGuiChildFlags_AlwaysUseWindowPadding |
                        ImGuiChildFlags_Borders);
  const std::string chosen = shelf_.Draw(path_);
  ImGui::EndChild();
  ImGui::PopStyleVar();
  if (!chosen.empty())
    Open(chosen);
  ImGui::SameLine(0.0f, 0.0f);

  const float canvas =
      std::max(ImGui::GetContentRegionAvail().x - kPreviewWidth, 40.0f);
  ImGui::BeginChild("##graph_side", ImVec2(canvas, 0.0f));
  if (path_.empty()) {
    ImGui::Dummy(ImVec2(0.0f, 24.0f));
    IMComponents::BeginCentered("##empty");
    IMComponents::Label("Pick a texture on the shelf, or make one with New",
                        EditorColor::text_dim);
    IMComponents::EndCentered();
  } else {
    view_.Draw();
  }
  ImGui::EndChild();
  ImGui::SameLine(0.0f, 0.0f);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  ImGui::BeginChild("##preview_side", ImVec2(0.0f, 0.0f),
                    ImGuiChildFlags_AlwaysUseWindowPadding |
                        ImGuiChildFlags_Borders);
  DrawPreview();
  ImGui::EndChild();
  ImGui::PopStyleVar();

  DrawClosePrompt();
  ImGui::End();
}

void TextureEditorPanel::DrawToolbar() {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  ImGui::BeginChild("##toolbar", ImVec2(0.0f, ImGui::GetFrameHeight() + 12.0f),
                    ImGuiChildFlags_AlwaysUseWindowPadding,
                    ImGuiWindowFlags_NoScrollbar);
  const bool focused =
      ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  const bool dirty = view_.Dirty() || size_edited_;
  ImGui::BeginDisabled(path_.empty());
  ImGui::BeginDisabled(!dirty);
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save") ||
      (focused && dirty &&
       ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip("Write the texture (Ctrl+S)");
  ImGui::SameLine();
  view_.DrawHistory(focused);
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_EXPAND " Frame"))
    view_.Frame();
  IMComponents::Tooltip("Show the whole graph");
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Size");
  ImGui::SameLine();
  for (int* side : {&width_, &height_}) {
    ImGui::PushID(side);
    int index = _SizeIndex(*side);
    ImGui::SetNextItemWidth(70.0f);
    if (ImGui::Combo("##size", &index, kSizes, kSizeCount)) {
      *side = std::atoi(kSizes[index]);
      size_edited_ = true;
      baked_version_ = UINT64_MAX;
    }
    ImGui::PopID();
    if (side == &width_) {
      ImGui::SameLine();
      ImGui::TextUnformatted("x");
      ImGui::SameLine();
    }
  }
  IMComponents::Tooltip("Its pixels across and down, wherever it is used");
  ImGui::EndDisabled();

  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  IMComponents::Label(path_.empty() ? std::string("No texture open")
                                    : path_ + (dirty ? " *" : ""),
                      EditorColor::text_dim);
  const std::string& error = error_.empty() ? view_.Error() : error_;
  if (!path_.empty() && !error.empty()) {
    ImGui::SameLine();
    IMComponents::Label(error, EditorColor::console_error);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
}

void TextureEditorPanel::DrawPreview() {
  IMComponents::SectionTitle("Texture", 0.0f);
  if (path_.empty())
    return;
  // Baked again after each edit, no bigger than the preview needs
  const float scale =
      std::min(1.0f, float(kPreviewSide) / std::max(width_, height_));
  const int width = std::max(1, int(width_ * scale));
  const int height = std::max(1, int(height_ * scale));
  if (baked_version_ != view_.Version()) {
    baked_version_ = view_.Version();
    Content::ImageData image;
    bake_error_.clear();
    if (PCG::TextureGraph::Bake(view_.Graph(), width, height, {}, image,
                                bake_error_)) {
      std::vector<uint32_t> pixels(size_t(width) * height);
      std::memcpy(pixels.data(), image.pixels.data(), pixels.size() * 4);
      preview_.Set(static_cast<uint16_t>(width),
                   static_cast<uint16_t>(height), pixels);
    }
  }
  if (!bake_error_.empty()) {
    IMComponents::HelpBox(bake_error_, IMComponents::Message::Warning);
    return;
  }
  if (preview_.Valid()) {
    const float side = ImGui::GetContentRegionAvail().x;
    ImGui::Image(preview_.Id(),
                 ImVec2(side, side * float(height_) / float(width_)));
  }
  char size[64];
  std::snprintf(size, sizeof(size), "%d x %d, shown at %d x %d", width_,
                height_, width, height);
  IMComponents::Label(size, EditorColor::text_dim);
}

void TextureEditorPanel::DrawClosePrompt() {
  if (close_asked_) {
    ImGui::OpenPopup("Unsaved Changes##texture_editor");
    close_asked_ = false;
  }
  if (!ImGui::BeginPopupModal("Unsaved Changes##texture_editor", nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::TextUnformatted(("Save the changes to " + path_ + "?").c_str());
  // Then the one asked for, if any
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
    view_.Saved();
    size_edited_ = false;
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
