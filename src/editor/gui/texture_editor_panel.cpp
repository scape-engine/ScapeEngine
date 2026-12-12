#include "texture_editor_panel.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <imgui_internal.h>

#include "editor/events.h"
#include "editor/gui/components/im_components.h"
#include "editor/gui/inspectables/inspectable_base.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/content/io/json.h"
#include "engine/core/logger.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/texture/texture_graph.h"
#include "engine/renderer/model/mesh.h"
#include "engine/renderer/primitives/shapes.h"
#include "engine/renderer/texture/texture_registry.h"

namespace {

constexpr float kShelfHeight = 190.0f;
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

// The texture on a shape, for AssetPreview: its buttons pick the shape
class TextureEditor::PreviewItem : public InspectableBase {
public:
  enum class Shape { Sphere, Cube, Plane };

  void RenderStaticContent(ImDrawList&) override {}
  void RenderDynamicContent(ImDrawList&) override {}

  std::vector<PreviewMesh> PreviewMeshes() override {
    std::unique_ptr<Mesh>& mesh = meshes_[static_cast<int>(shape_)];
    if (!mesh)
      mesh = std::make_unique<Mesh>(shape_ == Shape::Sphere ? Shapes::SphereData()
                                    : shape_ == Shape::Cube ? Shapes::CubeData()
                                                            : Shapes::PlaneData());
    return {{mesh.get(), glm::mat4(1.0f), glm::vec4(1.0f), texture}};
  }

  void RenderPreviewButtons(AssetPreview& preview) override {
    if (preview.Button(ICON_FA_CIRCLE, shape_ == Shape::Sphere, "On a sphere"))
      shape_ = Shape::Sphere;
    if (preview.Button(ICON_FA_SQUARE, shape_ == Shape::Cube, "On a cube"))
      shape_ = Shape::Cube;
    if (preview.Button(ICON_FA_MINUS, shape_ == Shape::Plane, "On a plane"))
      shape_ = Shape::Plane;
  }

  bgfx::TextureHandle texture = BGFX_INVALID_HANDLE;

private:
  Shape shape_ = Shape::Sphere;
  std::unique_ptr<Mesh> meshes_[3];
};

TextureEditor::TextureEditor()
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
              }}),
      item_(std::make_unique<PreviewItem>()) {
  // Its previews over the UV square, as the texture bakes
  view_.SetPreviewSquare(glm::vec2(0.0f), 1.0f, "the UV square");
  opened_ = EditorEvents::open_texture.connect(
      [this](const std::string& texture) { Open(texture); });
}

TextureEditor::~TextureEditor() = default;

void TextureEditor::Open(const std::string& texture) {
  if (texture == path_)
    return;
  if (Dirty()) {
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
  format_ = asset.format;
  error_.clear();
  settings_edited_ = false;
  baked_version_ = UINT64_MAX;
  view_.Load(graph, texture);
}

void TextureEditor::Close() {
  if (Dirty()) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  error_.clear();
  view_.Clear();
}

bool TextureEditor::Save() {
  PCG::TextureGraph::Asset asset;
  asset.width = width_;
  asset.height = height_;
  asset.format = format_;
  asset.graph = PCG::GraphSerializer::ToJson(view_.Graph());
  const std::filesystem::path file = Runtime::Project().AbsolutePath(path_);
  if (!Content::WriteJsonFile(file.string(),
                              PCG::TextureGraph::Write(asset))) {
    error_ = "Can't write " + path_;
    return false;
  }
  error_.clear();
  view_.Saved();
  settings_edited_ = false;
  shelf_.Refresh(path_);
  // What was made from it, made again
  TextureRegistry::Instance().Reload(file);
  return true;
}

void TextureEditor::RenderProperties() {
  IMComponents::SectionTitle("Textures", 0.0f);
  ImGui::BeginChild("##shelf", ImVec2(0.0f, kShelfHeight),
                    ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY |
                        ImGuiChildFlags_AlwaysUseWindowPadding);
  const std::string chosen = shelf_.Draw(path_);
  ImGui::EndChild();
  if (!chosen.empty())
    Open(chosen);

  if (!IsOpen()) {
    IMComponents::Label("Pick a texture on the shelf, or make one with New",
                        EditorColor::text_dim);
    DrawClosePrompt();
    return;
  }

  IMComponents::SectionTitle(
      (std::filesystem::path(path_).stem().string() + (Dirty() ? " *" : ""))
          .c_str());
  ImGui::BeginDisabled(!Dirty());
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save"))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip("Write the texture; what uses it shows it again");
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_DIAGRAM_PROJECT " Edit Graph"))
    EditorEvents::open_texture(path_);
  IMComponents::Tooltip("Its nodes, in the bottom panels");
  const std::string& error = error_.empty() ? view_.Error() : error_;
  if (!error.empty())
    IMComponents::HelpBox(error, IMComponents::Message::Error);

  for (int* side : {&width_, &height_}) {
    int index = _SizeIndex(*side);
    if (IMComponents::Choice(side == &width_ ? "Width" : "Height", index,
                             kSizes, kSizeCount,
                             "Its pixels, wherever it is used")) {
      *side = std::atoi(kSizes[index]);
      settings_edited_ = true;
      baked_version_ = UINT64_MAX;
    }
  }
  using Format = PCG::TextureGraph::Format;
  static const char* const kSpaces[] = {"sRGB", "Linear"};
  int space = static_cast<int>(format_.colour_space);
  if (IMComponents::Choice(
          "Colour Space", space, kSpaces, 2,
          "What it holds. sRGB: colours, stored with sRGB's curve so 8 bits "
          "go where the eye tells shades apart (colour slots decode it). "
          "Linear: data (normals, masks, heights), its values as they are. "
          "Its nodes work in linear light either way")) {
    format_.colour_space = static_cast<Format::ColourSpace>(space);
    settings_edited_ = true;
    baked_version_ = UINT64_MAX;
  }
  static const char* const kPrecisions[] = {"8-bit", "16-bit float"};
  int precision = static_cast<int>(format_.precision);
  if (IMComponents::Choice(
          "Precision", precision, kPrecisions, 2,
          "8-bit: 0 to 1 in 256 steps, a quarter of the memory. 16-bit "
          "float: fine steps and values past 0 to 1 (heights, HDR), always "
          "stored linear")) {
    format_.precision = static_cast<Format::Precision>(precision);
    settings_edited_ = true;
  }
  DrawInputs();
  DrawPreview();
  DrawClosePrompt();
}

void TextureEditor::DrawInputs() {
  // Its Value and Colour Input nodes' own values: what it shows unless
  // whatever uses it gives others by name
  PCG::ProgramGraph& graph = view_.EditGraph();
  std::vector<uint32_t> ids;
  graph.GetNodeIds(ids);
  bool titled = false;
  for (const uint32_t id : ids) {
    PCG::ProgramGraph::Node& node = graph.GetNode(id);
    const auto type = static_cast<PCG::NodeTypeID>(node.type_id);
    if ((type != PCG::NodeTypeID::ValueInput &&
         type != PCG::NodeTypeID::ColourInput) ||
        node.params.size() < 2)
      continue;
    if (!std::exchange(titled, true))
      IMComponents::SectionTitle("Inputs");
    ImGui::PushID(static_cast<int>(id));
    const std::string& name = std::get<std::string>(node.params[0]);
    const char* tooltip =
        "Its value here; whatever uses the texture may give its own by this "
        "name";
    bool changed = false;
    if (type == PCG::NodeTypeID::ValueInput)
      changed = IMComponents::Drag(name, std::get<float>(node.params[1]),
                                   0.01f, 0.0f, 0.0f, "%.3f", tooltip);
    else
      changed = IMComponents::ColorPicker(
          name, std::get<glm::vec4>(node.params[1]), tooltip, true);
    if (changed)
      view_.Edited();
    ImGui::PopID();
  }
}

void TextureEditor::DrawPreview() {
  IMComponents::SectionTitle("Preview");
  if (IMComponents::ToolButton(ICON_FA_IMAGE, flat_,
                               ImVec2(ImGui::GetFrameHeight(),
                                      ImGui::GetFrameHeight())))
    flat_ = true;
  IMComponents::Tooltip("Flat, as its pixels");
  ImGui::SameLine();
  if (IMComponents::ToolButton(ICON_FA_CUBE, !flat_,
                               ImVec2(ImGui::GetFrameHeight(),
                                      ImGui::GetFrameHeight())))
    flat_ = false;
  IMComponents::Tooltip("On a sphere, cube or plane");

  // Baked again after each edit, no bigger than the preview needs
  const float scale =
      std::min(1.0f, float(kPreviewSide) / std::max(width_, height_));
  const int width = std::max(1, int(width_ * scale));
  const int height = std::max(1, int(height_ * scale));
  if (baked_version_ != view_.Version()) {
    baked_version_ = view_.Version();
    Content::ImageData image;
    bake_error_.clear();
    // Shown as stored at 8 bits: a colour texture's sRGB, a data
    // texture's values
    if (PCG::TextureGraph::Bake(view_.Graph(), width, height, {}, image,
                                bake_error_, {format_.colour_space})) {
      std::vector<uint32_t> pixels(size_t(width) * height);
      std::memcpy(pixels.data(), image.pixels.data(), pixels.size() * 4);
      preview_.Set(static_cast<uint16_t>(width),
                   static_cast<uint16_t>(height), pixels);
      shape_texture_.Set(
          static_cast<uint16_t>(width), static_cast<uint16_t>(height), pixels,
          format_.colour_space == PCG::TextureGraph::Format::ColourSpace::sRGB
              ? BGFX_TEXTURE_SRGB
              : 0);
    }
  }
  if (!bake_error_.empty()) {
    IMComponents::HelpBox(bake_error_, IMComponents::Message::Warning);
    return;
  }
  if (!preview_.Valid())
    return;
  const float side = ImGui::GetContentRegionAvail().x;
  if (flat_) {
    ImGui::Image(preview_.Id(),
                 ImVec2(side, side * float(height_) / float(width_)));
  } else {
    item_->texture = shape_texture_.Handle();
    shape_view_.RenderView(*item_,
                           ImVec2(side, side + ImGui::GetFrameHeight() * 2.0f));
  }
  char size[64];
  std::snprintf(size, sizeof(size), "%d x %d, shown at %d x %d", width_,
                height_, width, height);
  IMComponents::Label(size, EditorColor::text_dim);
}

void TextureEditor::RenderGraph() {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  ImGui::BeginChild("##toolbar", ImVec2(0.0f, ImGui::GetFrameHeight() + 12.0f),
                    ImGuiChildFlags_AlwaysUseWindowPadding,
                    ImGuiWindowFlags_NoScrollbar);
  const bool focused =
      ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  const bool dirty = Dirty();
  ImGui::BeginDisabled(!dirty);
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save") ||
      (focused && dirty &&
       ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip("Write the texture (Ctrl+S); what uses it shows it "
                        "again");
  ImGui::SameLine();
  view_.DrawHistory(focused);
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_EXPAND " Frame"))
    view_.Frame();
  IMComponents::Tooltip("Show the whole graph");
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  IMComponents::Label(path_ + (dirty ? " *" : ""), EditorColor::text_dim);
  const std::string& error = error_.empty() ? view_.Error() : error_;
  if (!error.empty()) {
    ImGui::SameLine();
    IMComponents::Label(error, EditorColor::console_error);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  view_.Draw();
  DrawClosePrompt();
}

void TextureEditor::DrawClosePrompt() {
  if (prompt_frame_ == ImGui::GetFrameCount())
    return;
  prompt_frame_ = ImGui::GetFrameCount();
  // The same popup from either side
  ImGui::PushOverrideID(ImHashStr("texture_editor_prompt"));
  if (std::exchange(close_asked_, false))
    ImGui::OpenPopup("Unsaved Changes");
  if (ImGui::BeginPopupModal("Unsaved Changes", nullptr,
                             ImGuiWindowFlags_AlwaysAutoResize)) {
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
      settings_edited_ = false;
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
  ImGui::PopID();
}

void TexturePanel::Render() {
  const bool visible = ImGui::Begin("Texture", nullptr);
  if (visible)
    editor_->RenderProperties();
  ImGui::End();
}

void TextureGraphPanel::Render() {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  const bool visible = ImGui::Begin("Texture Graph", nullptr);
  ImGui::PopStyleVar();
  if (visible && editor_->IsOpen())
    editor_->RenderGraph();
  ImGui::End();
}
