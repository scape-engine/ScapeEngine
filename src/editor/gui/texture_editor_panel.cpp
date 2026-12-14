#include "texture_editor_panel.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

#include <imgui_internal.h>

#include "editor/events.h"
#include "editor/gui/components/im_components.h"
#include "editor/gui/inspectables/inspectable_base.h"
#include "editor/gui/utils/gui_utils.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/content/io/json.h"
#include "engine/core/logger.h"
#include "editor/project/shader_graph_compiler.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/texture/shader_graph.h"
#include "engine/renderer/material/shader_graph_material.h"
#include "engine/pcg/texture/texture_graph.h"
#include "engine/renderer/material/material_library.h"
#include "engine/renderer/model/mesh.h"
#include "engine/renderer/primitives/shapes.h"
#include "engine/renderer/texture/texture_registry.h"

namespace {

constexpr int kPreviewSide = 256;  // the preview bakes this big at most
constexpr int kThumbnailSide = 64;
// A noise node's frequency when added to a texture: cycles across the UV
// square
constexpr float kUVFrequency = 8.0f;
// Edits are pushed to the scene once they pause this long (seconds)
constexpr double kShowDelay = 0.25;

const char* const kSizes[] = {"64",   "128",  "256",  "512",
                              "1024", "2048", "4096"};
constexpr int kSizeCount = 7;

int _SizeIndex(int size) {
  for (int i = 0; i < kSizeCount; ++i)
    if (std::atoi(kSizes[i]) >= size)
      return i;
  return kSizeCount - 1;
}

bool _IsShaderGraph(const std::filesystem::path& file) {
  return file.extension() == ".shadergraph";
}

// A shader graph's graph; false when the file isn't one
bool _ReadShaderGraph(const std::filesystem::path& file,
                      PCG::ProgramGraph& graph) {
  const auto json = Content::ReadJsonFile(file.string());
  PCG::ShaderGraph::Asset asset;
  return json && PCG::ShaderGraph::Read(*json, asset) &&
         PCG::GraphSerializer::FromJson(asset.graph, graph);
}

// A shader graph's base colour, baked as a colour texture
Content::ImageData _ShaderGraphImage(const std::filesystem::path& file,
                                     int side) {
  Content::ImageData image;
  PCG::ProgramGraph graph;
  std::string error;
  if (_ReadShaderGraph(file, graph))
    PCG::TextureGraph::Bake(graph, side, side, {}, image, error,
                            {PCG::TextureGraph::Format::ColourSpace::sRGB});
  return image;
}

}  // namespace

// The result flat or on a shape, for AssetPreview: its buttons pick which
class TextureEditor::PreviewItem : public InspectableBase {
public:
  enum class Shape { Flat, Sphere, Cube, Plane };

  void RenderStaticContent(ImDrawList&) override {}
  void RenderDynamicContent(ImDrawList&) override {}

  std::vector<PreviewMesh> PreviewMeshes() override {
    if (shape == Shape::Flat)
      return {};
    std::unique_ptr<Mesh>& mesh = meshes_[static_cast<int>(shape) - 1];
    if (!mesh)
      mesh = std::make_unique<Mesh>(shape == Shape::Sphere ? Shapes::SphereData()
                                    : shape == Shape::Cube ? Shapes::CubeData()
                                                           : Shapes::PlaneData());
    return {{mesh.get(), glm::mat4(1.0f), glm::vec4(1.0f), texture, material}};
  }

  void RenderPreviewButtons(AssetPreview& preview) override {
    if (preview.Button(ICON_FA_IMAGE, shape == Shape::Flat, "Flat, its pixels"))
      shape = Shape::Flat;
    if (preview.Button(ICON_FA_CIRCLE, shape == Shape::Sphere, "On a sphere"))
      shape = Shape::Sphere;
    if (preview.Button(ICON_FA_DICE_D6, shape == Shape::Cube, "On a cube"))
      shape = Shape::Cube;
    if (preview.Button(ICON_FA_SQUARE, shape == Shape::Plane, "On a plane"))
      shape = Shape::Plane;
  }

  Shape shape = Shape::Flat;
  bgfx::TextureHandle texture = BGFX_INVALID_HANDLE;
  MaterialHandle material = INVALID_MATERIAL;  // drawn with, when valid

private:
  std::unique_ptr<Mesh> meshes_[3];
};

TextureEditor::TextureEditor()
    : view_({"Texture Graph",
             [this](PCG::NodeTypeID id, const PCG::NodeType& type) {
               // A terrain's outputs and erosion are the PCG graph's; a
               // texture ends in Output Colour, a shader graph in Material
               // Output
               return type.category != PCG::Category::EROSION &&
                      id != PCG::NodeTypeID::OutputHeight &&
                      id != PCG::NodeTypeID::OutputWeight &&
                      id != (shader_ ? PCG::NodeTypeID::OutputColour
                                     : PCG::NodeTypeID::MaterialOutput);
             },
             false,
             [](PCG::ProgramGraph::Node& node) {
               // Noise over the UV square: a few cycles across, not a
               // terrain's per metre
               const PCG::NodeType& type =
                   PCG::NodeTypeDB::Instance().Get(node.type_id);
               if (type.category != PCG::Category::NOISE)
                 return;
               for (size_t i = 0; i < type.params.size(); ++i)
                 if (type.params[i].name == "frequency")
                   node.params[i] = kUVFrequency;
             }}),
      shelf_({{".texture", ".shadergraph"},
              {"Texture", "Shader Graph"},
              [this](const std::filesystem::path& file) {
                // The open one as edited, else as saved
                if (IsOpen() && Dirty() &&
                    file == Runtime::Project().AbsolutePath(path_)) {
                  Content::ImageData image;
                  std::string error;
                  PCG::TextureGraph::Bake(view_.Graph(), kThumbnailSide,
                                          kThumbnailSide, {}, image, error,
                                          {format_.colour_space}, tiling_);
                  return image;
                }
                return _IsShaderGraph(file)
                           ? _ShaderGraphImage(file, kThumbnailSide)
                           : PCG::TextureGraph::LoadFileAt(
                                 file, kThumbnailSide, kThumbnailSide);
              }}),
      item_(std::make_unique<PreviewItem>()) {
  // Its previews over the UV square, as the texture bakes
  view_.SetPreviewSquare(glm::vec2(0.0f), 1.0f, "the UV square");
  opened_ = EditorEvents::open_texture.connect(
      [this](const std::string& texture) { Open(texture); });
}

TextureEditor::~TextureEditor() = default;

void TextureEditor::Open(const std::string& texture) {
  focus_ = true;
  if (texture == path_)
    return;
  if (Dirty()) {
    next_ = texture;
    close_asked_ = true;
    return;
  }
  const std::filesystem::path file = Runtime::Project().AbsolutePath(texture);
  PCG::TextureGraph::Asset asset;
  PCG::ProgramGraph graph;
  const bool shader = _IsShaderGraph(file);
  bool read = false;
  if (shader) {
    read = _ReadShaderGraph(file, graph);
    // Its preview's size; as a colour; a material's UV needn't repeat
    asset.width = asset.height = kPreviewSide;
    asset.tiling = false;
  } else {
    const auto json = Content::ReadJsonFile(file.string());
    read = json && PCG::TextureGraph::Read(*json, asset) &&
           PCG::GraphSerializer::FromJson(asset.graph, graph);
  }
  if (!read) {
    Logger::getInstance().Log(LogLevel::Error,
                              "[TextureEditor] Can't read " + texture);
    return;
  }
  path_ = texture;
  shader_ = shader;
  MaterialRegistry::Instance().Unregister(
      std::exchange(shape_material_, INVALID_MATERIAL));
  shape_waiting_.reset();
  shape_error_.clear();
  checked_version_ = UINT64_MAX;
  shaders_error_.clear();
  width_ = asset.width;
  height_ = asset.height;
  format_ = asset.format;
  tiling_ = asset.tiling;
  compression_ = asset.compression;
  mips_ = asset.mips;
  view_.SetDomain({tiling_ ? 1.0f : 0.0f});
  error_.clear();
  settings_edited_ = false;
  baked_version_ = shown_version_ = UINT64_MAX;
  view_.Load(graph, texture);
  shown_version_ = view_.Version();  // as saved: nothing to show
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
  if (shader_) {
    // The graph now, its shaders once made (none meanwhile: a material
    // reading it draws standard until then)
    PCG::ShaderGraph::Asset asset;
    asset.graph = PCG::GraphSerializer::ToJson(view_.Graph());
    const std::filesystem::path file = Runtime::Project().AbsolutePath(path_);
    if (!Content::WriteJsonFile(file.string(),
                                PCG::ShaderGraph::Write(asset))) {
      error_ = "Can't write " + path_;
      return false;
    }
    error_.clear();
    shaders_error_.clear();
    view_.Saved();
    shelf_.Refresh(path_);
    PCG::ShaderGraph::Code code;
    std::string why;
    if (PCG::ShaderGraph::Generate(view_.Graph(), code, why))
      MakeShaders(path_, code);
    else
      shaders_error_ = "Saved without shaders: " + why;
    return true;
  }
  PCG::TextureGraph::Asset asset;
  asset.width = width_;
  asset.height = height_;
  asset.format = format_;
  asset.tiling = tiling_;
  asset.compression = compression_;
  asset.mips = mips_;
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
  shown_version_ = view_.Version();
  return true;
}

void TextureEditor::MakeShaders(const std::string& path,
                                const PCG::ShaderGraph::Code& code) {
  if (making_.valid()) {
    waiting_path_ = path;
    waiting_code_ = code;
    return;
  }
  making_ = std::async(std::launch::async, [path, code] {
    Shaders shaders;
    shaders.path = path;
    ShaderGraphCompiler::Compile(code, shaders.made, shaders.error);
    return shaders;
  });
}

void TextureEditor::PollShaders() {
  if (!making_.valid() ||
      making_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    return;
  Shaders shaders = making_.get();
  if (!waiting_path_.empty()) {
    // Saved again meanwhile: these are old
    MakeShaders(std::exchange(waiting_path_, {}),
                std::exchange(waiting_code_, {}));
    return;
  }
  const bool open = shaders.path == path_;
  if (!shaders.error.empty()) {
    if (open)
      shaders_error_ = shaders.error;
    Logger::getInstance().Log(LogLevel::Error, "[TextureEditor] " +
                                                   shaders.path + ": " +
                                                   shaders.error);
    return;
  }
  // Into the file as saved, then whatever draws it
  const std::filesystem::path file =
      Runtime::Project().AbsolutePath(shaders.path);
  const auto json = Content::ReadJsonFile(file.string());
  PCG::ShaderGraph::Asset asset;
  if (!json || !PCG::ShaderGraph::Read(*json, asset))
    return;
  asset.shaders = std::move(shaders.made);
  if (!Content::WriteJsonFile(file.string(), PCG::ShaderGraph::Write(asset)))
    return;
  MaterialLibrary::Instance().ReloadAll(Runtime::Project().AbsolutePath(""));
}

void TextureEditor::MakeShapeShader(const PCG::ShaderGraph::Code& code) {
  if (shape_making_.valid()) {
    shape_waiting_ = code;
    return;
  }
  shape_making_ =
      std::async(std::launch::async,
                 [path = path_, code, folder = ShaderGraphMaterial::Folder()] {
                   Shaders shaders;
                   shaders.path = path;
                   shaders.code = code;
                   ShaderGraphCompiler::Compile(code, shaders.made,
                                                shaders.error, folder);
                   return shaders;
                 });
}

MaterialHandle TextureEditor::ShapeMaterial() {
  if (!shader_)
    return INVALID_MATERIAL;
  if (!shape_making_.valid() ||
      shape_making_.wait_for(std::chrono::seconds(0)) !=
          std::future_status::ready)
    return shape_material_;
  Shaders shaders = shape_making_.get();
  if (shape_waiting_) {
    // Edited again meanwhile: these are old
    MakeShapeShader(*std::exchange(shape_waiting_, std::nullopt));
    return shape_material_;
  }
  if (shaders.path != path_)
    return shape_material_;
  shape_error_ = shaders.error;
  if (!shaders.error.empty())
    return shape_material_;
  Content::MaterialData data;
  data.name = path_;
  data.shader_graph = Runtime::Project().AbsolutePath(path_).string();
  if (std::optional<Material> material = ShaderGraphMaterial::Build(
          data, shaders.code, shaders.made, data.shader_graph + " (preview)")) {
    MaterialRegistry& registry = MaterialRegistry::Instance();
    registry.Unregister(shape_material_);
    shape_material_ = registry.Register(std::move(*material));
  }
  return shape_material_;
}

void TextureEditor::RenderShelf() {
  PollShaders();
  const std::string chosen = shelf_.Draw(path_);
  if (!chosen.empty())
    Open(chosen);
  if (IsOpen()) {
    ImGui::Spacing();
    if (ImGui::Button(ICON_FA_UP_RIGHT_FROM_SQUARE " Show Editor"))
      focus_ = true;
    IMComponents::Tooltip("Bring the Texture Editor window forward");
  }
  DrawClosePrompt();
}

void TextureEditor::RenderWindow() {
  PollShaders();
  if (!IsOpen()) {
    DrawClosePrompt();
    return;
  }
  // Floating, Blender's editor size, till moved or docked
  const ImGuiViewport* main = ImGui::GetMainViewport();
  ImGui::SetNextWindowSize(ImVec2(main->WorkSize.x * 0.7f,
                                  main->WorkSize.y * 0.7f),
                           ImGuiCond_FirstUseEver);
  // Opening one (or Show Editor) brings it over the editor, centred: one
  // left outside it, in its own OS window, comes back in rather than
  // staying hidden behind it
  const bool shown = std::exchange(focus_, false);
  ImGui::SetNextWindowPos(
      ImVec2(main->WorkPos.x + main->WorkSize.x * 0.5f,
             main->WorkPos.y + main->WorkSize.y * 0.5f),
      shown ? ImGuiCond_Always : ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
  if (shown) {
    ImGui::SetNextWindowViewport(main->ID);
    ImGui::SetNextWindowFocus();
  }
  const std::string title =
      std::filesystem::path(path_).filename().string() + (Dirty() ? " *" : "") +
      " - Texture Editor###TextureEditor";
  bool open = true;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  // The Asset Viewer's floating style: its own background and title bar
  const bool visible = GUIUtils::BeginFloatingWindow(
      title.c_str(), &open,
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  if (visible) {
    DrawToolbar();
    // The graph, a splitter, the sidebar
    const ImVec2 room = ImGui::GetContentRegionAvail();
    constexpr float splitter = 6.0f;
    sidebar_width_ =
        std::clamp(sidebar_width_, 240.0f, std::max(240.0f, room.x - 240.0f));
    ImGui::BeginChild("##graph", ImVec2(room.x - sidebar_width_ - splitter,
                                        room.y));
    view_.Draw();
    ImGui::EndChild();
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::InvisibleButton("##splitter", ImVec2(splitter, room.y));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActive())
      sidebar_width_ -= ImGui::GetIO().MouseDelta.x;
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
        ImGui::IsItemActive() ? EditorColor::accent : EditorColor::surface_2);
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##sidebar", ImVec2(0.0f, room.y),
                      ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    DrawSidebar();
    ImGui::EndChild();
  }
  ImGui::End();
  if (!open)
    Close();
  Bake();
  DrawClosePrompt();
}

void TextureEditor::DrawToolbar() {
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
  IMComponents::Tooltip(shader_ ? "Write the shader graph and make its shaders "
                                  "(Ctrl+S)"
                                : "Write the texture (Ctrl+S)");
  ImGui::SameLine();
  view_.DrawHistory(focused);
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_EXPAND " Frame"))
    view_.Frame();
  IMComponents::Tooltip("Show the whole graph");
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  IMComponents::Label(path_, EditorColor::text_dim);
  const std::string& error = error_.empty() ? view_.Error() : error_;
  if (!error.empty()) {
    ImGui::SameLine();
    IMComponents::Label(error, EditorColor::console_error);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
}

void TextureEditor::DrawSidebar() {
  DrawPreview(ImGui::GetContentRegionAvail().x);
  if (shader_) {
    if (making_.valid())
      IMComponents::Label(ICON_FA_SPINNER " Making its shaders...",
                          EditorColor::text_dim);
    if (!shaders_error_.empty())
      IMComponents::HelpBox(shaders_error_, IMComponents::Message::Error);
  } else {
    DrawSettings();
  }
  DrawInputs();
  IMComponents::SectionTitle("Node");
  view_.DrawSelected();
}

void TextureEditor::DrawSettings() {
  IMComponents::SectionTitle("Texture");
  for (int* side : {&width_, &height_}) {
    int index = _SizeIndex(*side);
    if (IMComponents::Choice(side == &width_ ? "Width" : "Height", index,
                             kSizes, kSizeCount,
                             "Its pixels, wherever it is used")) {
      *side = std::atoi(kSizes[index]);
      settings_edited_ = true;
      baked_version_ = shown_version_ = UINT64_MAX;
    }
  }
  using Format = PCG::TextureGraph::Format;
  static const char* const kSpaces[] = {"sRGB", "Linear"};
  int space = static_cast<int>(format_.colour_space);
  if (IMComponents::Choice(
          "Colour Space", space, kSpaces, 2,
          "What it holds. sRGB: colours, stored with sRGB's curve so 8 bits "
          "go where the eye tells shades apart (colour slots decode it). "
          "Linear: data (normals, masks, heights), its values as they are, "
          "so it looks darker shown flat. Its nodes work in linear light "
          "either way")) {
    format_.colour_space = static_cast<Format::ColourSpace>(space);
    settings_edited_ = true;
    baked_version_ = shown_version_ = UINT64_MAX;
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
    shown_version_ = UINT64_MAX;
  }
  if (IMComponents::Checkbox("Tiling", &tiling_)) {
    view_.SetDomain({tiling_ ? 1.0f : 0.0f});
    settings_edited_ = true;
    baked_version_ = shown_version_ = UINT64_MAX;
  }
  IMComponents::Tooltip(
      "Its edges meet: noise wraps round the UV square, so it repeats "
      "without seams (terrain tiles, anything repeated). Noise then makes "
      "whole cycles across it (its frequency rounds); patterns tile when "
      "their own scale is whole");
  // How the scene's copy goes to the GPU, once saved
  IMComponents::BeginDisabledIf(format_.precision == Format::Precision::Half,
                                "Precision: 8-bit only");
  int compression = static_cast<int>(compression_);
  if (IMComponents::Choice(
          "Compression", compression, Content::kCompressionNames,
          Content::kCompressionCount,
          "Block compression on the GPU, made when it loads: BC1 colour "
          "(an eighth of the memory, no alpha), BC3 colour and alpha (a "
          "quarter), BC5 two channels (normals: red and green). None: as "
          "it is. Shows in the scene once saved")) {
    compression_ = static_cast<Content::Compression>(compression);
    settings_edited_ = true;
  }
  IMComponents::EndDisabledIf();
  if (IMComponents::Checkbox("Mips", &mips_))
    settings_edited_ = true;
  IMComponents::Tooltip(
      "Smaller copies of it for when it's seen small or far, so it averages "
      "rather than shimmers. Off: only its full size (UI images, textures "
      "always seen close). Shows in the scene once saved");
  char size[64];
  std::snprintf(size, sizeof(size), "%d x %d", width_, height_);
  IMComponents::KeyValue("Pixels", size, EditorColor::text_dim);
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
        shader_ ? "Its value here; a material using the shader graph may give "
                  "its own by this name"
                : "Its value here; whatever uses the texture may give its own "
                  "by this name";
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

void TextureEditor::DrawPreview(float width) {
  // What keeps a shader graph from being a shader, as it is edited
  if (shader_ && checked_version_ != view_.Version()) {
    checked_version_ = view_.Version();
    PCG::ShaderGraph::Code code;
    shader_error_.clear();
    if (PCG::ShaderGraph::Generate(view_.Graph(), code, shader_error_))
      MakeShapeShader(code);
  }
  // A thumbnail, not the whole sidebar: as tall as wide up to 200
  const ImVec2 size(width, std::clamp(width, 120.0f, 200.0f));
  const ImVec2 at = ImGui::GetCursorScreenPos();
  if (preview_.Valid() && bake_error_.empty()) {
    if (item_->shape == PreviewItem::Shape::Flat) {
      shape_view_.RenderImage(*item_, preview_.Id(),
                              float(width_) / float(height_), size);
      ImGui::Dummy(ImVec2(0.0f, 0.0f));
    } else {
      // The real shader once made (a second or so after an edit), the
      // baked base colour till then
      item_->texture = shape_texture_.Handle();
      item_->material = ShapeMaterial();
      shape_view_.RenderView(
          *item_, ImVec2(size.x, size.y + ImGui::GetFrameHeight()));
    }
  } else {
    // Its frame, empty, with why
    ImGui::GetWindowDrawList()->AddRectFilled(at, at + size,
                                              EditorColor::surface_1);
    ImGui::Dummy(size);
  }
  // Its name in the top left corner, on a dark see-through tag
  {
    const std::string name = std::filesystem::path(path_).stem().string();
    constexpr float pad = 4.0f;
    const ImVec2 text = ImGui::CalcTextSize(name.c_str());
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(at + ImVec2(pad, pad),
                       at + ImVec2(3.0f * pad, 2.0f * pad) + text,
                       IM_COL32(0, 0, 0, 150), 3.0f);
    draw.AddText(at + ImVec2(2.0f * pad, 1.5f * pad), EditorColor::text_bright,
                 name.c_str());
  }
  if (shader_ && !shader_error_.empty())
    IMComponents::HelpBox("Not a shader yet: " + shader_error_,
                          IMComponents::Message::Warning);
  if (!shape_error_.empty() && item_->shape != PreviewItem::Shape::Flat)
    IMComponents::HelpBox("The shape's shader: " + shape_error_,
                          IMComponents::Message::Warning);
  if (!bake_error_.empty())
    IMComponents::HelpBox(bake_error_, IMComponents::Message::Warning);
}

void TextureEditor::Bake() {
  if (!IsOpen())
    return;
  // The preview, after each edit, no bigger than it needs
  if (baked_version_ != view_.Version()) {
    baked_version_ = view_.Version();
    const float scale =
        std::min(1.0f, float(kPreviewSide) / std::max(width_, height_));
    const int width = std::max(1, int(width_ * scale));
    const int height = std::max(1, int(height_ * scale));
    Content::ImageData image;
    bake_error_.clear();
    // Shown as stored at 8 bits: a colour texture's sRGB, a data
    // texture's values
    if (PCG::TextureGraph::Bake(view_.Graph(), width, height, {}, image,
                                bake_error_, {format_.colour_space},
                                tiling_)) {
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
    edited_at_ = ImGui::GetTime();
  }
  // The scene and the shelf, at its own size, once edits pause (not while
  // a value is dragged)
  if (shader_ || shown_version_ == view_.Version() ||
      ImGui::IsAnyMouseDown() || ImGui::GetTime() - edited_at_ < kShowDelay)
    return;
  shown_version_ = view_.Version();
  Content::ImageData image;
  std::string error;
  if (!PCG::TextureGraph::Bake(view_.Graph(), width_, height_, {}, image,
                               error, format_, tiling_))
    return;
  TextureRegistry::Instance().Show(Runtime::Project().AbsolutePath(path_),
                                   image);
  shelf_.Refresh(path_);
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
      // The scene and the shelf as saved again
      if (!shader_)
        TextureRegistry::Instance().Reload(
            Runtime::Project().AbsolutePath(path_));
      shelf_.Refresh(path_);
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
    editor_->RenderShelf();
  ImGui::End();
}

void TextureEditorWindow::Render() {
  editor_->RenderWindow();
}
