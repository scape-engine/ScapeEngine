#include "pcg_graph_panel.h"

#include "editor/events.h"
#include "editor/gui/components/generator_properties.h"
#include "editor/gui/components/im_components.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/core/logger.h"
#include "engine/pcg/graph/graph_serializer.h"

PCGGraphPanel::PCGGraphPanel()
    : view_({"PCG Graph", [](PCG::NodeTypeID id, const PCG::NodeType& type) {
               // A texture graph's own nodes are the texture panel's
               return type.category != PCG::Category::TEXTURE &&
                      id != PCG::NodeTypeID::OutputColour &&
                      id != PCG::NodeTypeID::ValueInput &&
                      id != PCG::NodeTypeID::ColourInput;
             }}) {
  opened_ = EditorEvents::open_pcg_graph.connect(
      [this](const std::string& graph) { Open(graph); });
  selected_ = EditorEvents::entity_selected.connect(
      [](Entity entity) { GeneratorProperties::OpenGraph(entity); });
}

void PCGGraphPanel::Open(const std::string& graph) {
  if (graph == path_)
    return;
  // Another graph replaces this one only once its edits are dealt with
  if (view_.Dirty()) {
    Logger::getInstance().Log(
        LogLevel::Warning,
        "[PCGGraph] Save or discard " + path_ + " before opening another");
    close_asked_ = true;
    return;
  }
  PCG::ProgramGraph loaded;
  if (!PCG::GraphSerializer::LoadFromFile(
          Runtime::Project().AbsolutePath(graph).string(), loaded)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "[PCGGraph] Can't read " + graph);
    return;
  }
  path_ = graph;
  error_.clear();
  close_asked_ = false;
  view_.Load(loaded, graph);
}

void PCGGraphPanel::Close() {
  if (view_.Dirty()) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  error_.clear();
  view_.Clear();
}

bool PCGGraphPanel::Save() {
  if (!PCG::GraphSerializer::SaveToFile(
          view_.Graph(), Runtime::Project().AbsolutePath(path_).string())) {
    error_ = "Can't write " + path_;
    return false;
  }
  error_.clear();
  view_.Saved();
  GeneratorProperties::ReloadGraph(path_);
  return true;
}

void PCGGraphPanel::Render() {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  const bool visible = ImGui::Begin("PCG Graph", nullptr);
  ImGui::PopStyleVar();
  if (!visible || !IsOpen()) {
    ImGui::End();
    return;
  }
  DrawToolbar();
  view_.SetPreviewSquare(glm::vec2(-preview_area_ * 0.5f), preview_area_,
                         std::to_string(static_cast<int>(preview_area_)) +
                             " m");
  view_.Draw();
  DrawClosePrompt();
  ImGui::End();
}

void PCGGraphPanel::DrawToolbar() {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  ImGui::BeginChild("##toolbar", ImVec2(0.0f, ImGui::GetFrameHeight() + 12.0f),
                    ImGuiChildFlags_AlwaysUseWindowPadding,
                    ImGuiWindowFlags_NoScrollbar);
  const bool focused =
      ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  const bool dirty = view_.Dirty();
  ImGui::BeginDisabled(!dirty);
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save") ||
      (focused && dirty &&
       ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip(
      "Write the graph (Ctrl+S); generators using it reload it");
  ImGui::SameLine();
  view_.DrawHistory(focused);
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_EXPAND " Frame"))
    view_.Frame();
  IMComponents::Tooltip("Show the whole graph");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(150.0f);
  ImGui::DragFloat("##area", &preview_area_, 1.0f, 1.0f, 100000.0f,
                   ICON_FA_EYE " Preview area %.0f m");
  IMComponents::Tooltip(
      "How wide the node previews are: the eye on a node shows its output "
      "over a square this many metres a side, about the origin. Drag to "
      "change it");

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
}

void PCGGraphPanel::DrawClosePrompt() {
  if (close_asked_) {
    ImGui::OpenPopup("Unsaved Changes##pcg_graph");
    close_asked_ = false;
  }
  if (!ImGui::BeginPopupModal("Unsaved Changes##pcg_graph", nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::TextUnformatted(("Save the changes to " + path_ + "?").c_str());
  if (ImGui::Button("Save")) {
    if (Save())
      Close();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard")) {
    view_.Saved();
    Close();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel"))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}
