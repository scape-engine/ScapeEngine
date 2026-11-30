#include "asset_graph_panel.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

#include "editor/events.h"
#include "editor/gui/components/json_fields.h"
#include "editor/gui/graph/graph_ids.h"
#include "editor/gui/inspectables/callback_inspectable.h"
#include "editor/gui/inspectables/procmodel_inspectable.h"
#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
#include "engine/pcg/pcg_engine.h"
#include "engine/pcg/procmodel/descriptor/model_descriptor_parser.h"

namespace Edits = ProcModel::DescriptorEdits;

namespace {

constexpr float node_width = 260.0f;
constexpr float column_gap = 120.0f;
constexpr float row_gap = 32.0f;

// The object's array `key`, by reference; empty when it has none
const Edits::Document& _List(const Edits::Document& object, const char* key) {
  static const Edits::Document empty = Edits::Document::array();
  const auto it = object.find(key);
  return it != object.end() && it->is_array() ? *it : empty;
}

// A text field applied when left (Enter, or a click away): the new text
// then, so a half-typed id is never used
std::optional<std::string> _Text(const char* id, const std::string& value,
                                 float width) {
  static std::unordered_map<ImGuiID, std::array<char, 128>> buffers;
  const ImGuiID key = ImGui::GetID(id);
  std::array<char, 128>& buffer = buffers[key];
  if (ImGui::GetActiveID() != key)
    std::snprintf(buffer.data(), buffer.size(), "%s", value.c_str());
  ImGui::SetNextItemWidth(width);
  ImGui::InputText(id, buffer.data(), buffer.size());
  if (!ImGui::IsItemDeactivatedAfterEdit() || value == buffer.data())
    return std::nullopt;
  return std::string(buffer.data());
}

uint32_t _Node(size_t group) {
  return static_cast<uint32_t>(group) + 1;
}

// One selection group's parts in the model previewed, for its node's view
class _GroupView : public InspectableBase {
public:
  _GroupView(ProcModelPreview& model, std::string group)
      : model_(model), group_(std::move(group)) {}

  void RenderStaticContent(ImDrawList& draw_list) override {}
  void RenderDynamicContent(ImDrawList& draw_list) override {}
  std::vector<PreviewMesh> PreviewMeshes() override {
    return model_.GroupMeshes(group_);
  }

private:
  ProcModelPreview& model_;
  std::string group_;
};

}  // namespace

AssetGraphPanel::AssetGraphPanel() {
  opened_ = EditorEvents::open_asset_graph.connect(
      [this](const std::string& descriptor) { Open(descriptor); });
}

void AssetGraphPanel::Open(const std::string& descriptor) {
  if (descriptor == path_)
    return;
  // Another model replaces this one only once its edits are dealt with
  if (dirty_) {
    Logger::getInstance().Log(
        LogLevel::Warning,
        "[AssetGraph] Save or discard " + path_ + " before opening another");
    close_asked_ = true;
    return;
  }
  std::ifstream file(Runtime::Project().AbsolutePath(descriptor));
  Document doc = Document::parse(file, nullptr, false);
  if (!file || doc.is_discarded() || !doc.is_object()) {
    Logger::getInstance().Log(LogLevel::Error,
                              "[AssetGraph] Can't read " + descriptor);
    return;
  }
  path_ = descriptor;
  doc_ = std::move(doc);
  dirty_ = close_asked_ = false;
  node_previews_.clear();
  Edited(false, true);
  history_.Reset(doc_);
  ShowDetails(kNoDetails);
  // The saved model beside it
  model_ = std::make_shared<ProcModelInspectable>(descriptor);
  EditorEvents::view_asset(model_);
}

void AssetGraphPanel::Close() {
  if (dirty_) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  doc_ = Document();
  error_.clear();
  history_.Reset(doc_);
  ShowDetails(kNoDetails);
  if (model_)
    EditorEvents::view_asset(nullptr);
  model_.reset();
}

bool AssetGraphPanel::Save() {
  if (!error_.empty())
    return false;
  std::ofstream file(Runtime::Project().AbsolutePath(path_));
  file << doc_.dump(2) << "\n";
  if (!file) {
    error_ = "Can't write " + path_;
    return false;
  }
  dirty_ = false;
  // Previews and planets show it as saved
  EngineContext::PCG().GetProcModel().ReloadArchetype(
      Runtime::Project().AbsolutePath(path_));
  return true;
}

void AssetGraphPanel::Edited(bool changed, bool relayout) {
  dirty_ |= changed;
  unrecorded_ |= changed;
  if (relayout)
    layout_in_ = 2;
  // The engine's own parser says whether the model still loads
  ProcModel::ModelDescriptor parsed;
  error_ = ProcModel::ModelDescriptorParser::FromJson(
               nlohmann::json::parse(doc_.dump()), parsed)
               ? ""
               : "The descriptor doesn't load as it is";
}

void AssetGraphPanel::Restore(const Document& state) {
  // Groups coming or going move the others' nodes: laid out again
  const bool relayout = _List(state, "selection_groups").size() !=
                        _List(doc_, "selection_groups").size();
  doc_ = state;
  Edited(true, relayout);
  unrecorded_ = false;  // it is the history's own
}

void AssetGraphPanel::ShowDetails(int details) {
  const bool shown = details_ != kNoDetails;
  details_ = details;
  const auto& groups = _List(doc_, "selection_groups");
  if (details == kModelDetails) {
    EditorEvents::inspect_item(std::make_shared<CallbackInspectable>(
        std::filesystem::path(path_).stem().string(), "Model in " + path_,
        [this] { DrawModelDetails(); }));
  } else if (details >= 0 && static_cast<size_t>(details) < groups.size()) {
    EditorEvents::inspect_item(std::make_shared<CallbackInspectable>(
        groups[details].value("group_id", "Group"), "Group in " + path_,
        [this, details] { DrawGroupDetails(static_cast<size_t>(details)); }));
  } else {
    details_ = kNoDetails;
    if (shown)
      EditorEvents::inspect_item(nullptr);
  }
}

void AssetGraphPanel::DrawGroupDetails(size_t group) {
  if (!doc_.contains("selection_groups") ||
      group >= doc_["selection_groups"].size()) {
    IMComponents::Label("The group is no longer in the model",
                        EditorColor::text_dim);
    return;
  }
  Document& node = doc_["selection_groups"][group];
  IMComponents::SectionTitle("Group", 0.0f);
  // Ids are what links name: renamed through the edits that keep them
  std::string id = node.value("group_id", "");
  if (IMComponents::InputText("Id", id, "", "What the model calls the group"))
    Edited(Edits::RenameGroup(doc_, group, id));
  if (IMComponents::JsonFields(node, {"group_id", "parts"}))
    Edited(true);

  IMComponents::SectionTitle("Parts");
  Document& parts = node["parts"];
  for (size_t part = 0; part < parts.size(); ++part) {
    ImGui::PushID(static_cast<int>(part));
    const std::string part_id = parts[part].value("id", "");
    if (IMComponents::Foldout((part_id + "###part").c_str(), true)) {
      ImGui::Indent();
      std::string renamed = part_id;
      if (IMComponents::InputText("Id", renamed, "",
                                  "The model's part (its scene's node)"))
        Edited(Edits::SetPart(doc_, group, part, renamed));
      float weight = parts[part].value("weight", 1.0f);
      if (IMComponents::Drag("Weight", weight, 0.01f, 0.0f, 100.0f, "%.2f",
                             "Its chance against the group's other parts"))
        Edited(Edits::SetWeight(doc_, group, part, weight));
      if (IMComponents::JsonFields(parts[part], {"id", "weight"}))
        Edited(true);
      ImGui::Unindent();
    }
    ImGui::PopID();
  }
}

void AssetGraphPanel::DrawModelDetails() {
  IMComponents::SectionTitle("Model", 0.0f);
  if (IMComponents::JsonFields(doc_, {"selection_groups"}))
    Edited(true);
}

bool AssetGraphPanel::Activates(const std::string& part_id) const {
  for (const auto& group : _List(doc_, "selection_groups")) {
    const Document parent = group.value("parent", Document());
    if (parent == part_id ||
        (parent.is_array() &&
         std::find(parent.begin(), parent.end(), part_id) != parent.end()))
      return true;
  }
  return false;
}

void AssetGraphPanel::Render() {
  // Edits (here or in the Inspector) go in as one step once no mouse button
  // is down: a whole drag
  if (unrecorded_ && !ImGui::IsAnyMouseDown()) {
    history_.Record(doc_);
    unrecorded_ = false;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  const bool visible = ImGui::Begin("Asset Graph", nullptr);
  ImGui::PopStyleVar();
  if (!visible || !IsOpen()) {
    ImGui::End();
    return;
  }
  DrawToolbar();
  node_views_used_ = 0;
  if (canvas_.Begin("Asset Graph")) {
    const size_t groups = _List(doc_, "selection_groups").size();
    for (size_t group = 0; group < groups; ++group)
      DrawNode(group);
    DrawLinks();
    HandleCreate();
    HandleDelete();
    HandleMenus();
    // A group selected alone in the Inspector, the model after a click on
    // the background until a group is; clicked again, it shows there again
    // after something else was selected
    ed::NodeId selected[2];
    const int count = ed::GetSelectedNodes(selected, 2);
    int details = count == 1 ? static_cast<int>(selected[0].Get()) - 1
                             : kNoDetails;
    if (ed::IsBackgroundClicked() ||
        (details == kNoDetails && details_ == kModelDetails))
      details = kModelDetails;
    if (details != details_ ||
        (count == 1 && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
         ed::GetHoveredNode() == selected[0]))
      ShowDetails(details);
    if (layout_in_ > 0 && --layout_in_ == 0) {
      Layout();
      canvas_.FrameContent();
    }
    canvas_.End();
  }
  DrawClosePrompt();
  ImGui::End();
}

void AssetGraphPanel::DrawToolbar() {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  ImGui::BeginChild("##toolbar", ImVec2(0.0f, ImGui::GetFrameHeight() + 12.0f),
                    ImGuiChildFlags_AlwaysUseWindowPadding,
                    ImGuiWindowFlags_NoScrollbar);
  const bool focused =
      ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  ImGui::BeginDisabled(!dirty_ || !error_.empty());
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save") ||
      (focused && dirty_ &&
       ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip("Write the descriptor (Ctrl+S)");
  ImGui::SameLine();
  const int step =
      HistoryButtons(focused, history_.CanUndo(), history_.CanRedo());
  if (step != 0)
    Restore(step < 0 ? history_.Undo() : history_.Redo());
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_PLUS " Group")) {
    const std::string id = Edits::UniqueGroupId(doc_, "group");
    Edited(Edits::AddGroup(doc_, id, Edits::UniquePartId(doc_, id + "_A")),
           true);
  }
  IMComponents::Tooltip("A new root group with one part");
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_EXPAND " Frame"))
    canvas_.FrameContent();
  IMComponents::Tooltip("Show the whole graph");
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_SITEMAP " Arrange"))
    layout_in_ = 1;
  IMComponents::Tooltip("Lay the groups out as their tree again");
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_EYE " Preview"))
    EditorEvents::view_asset(model_);
  IMComponents::Tooltip("The saved model in the Asset Viewer");

  ImGui::SameLine();
  const std::string title = path_ + (dirty_ ? " *" : "");
  ImGui::AlignTextToFramePadding();
  IMComponents::Label(title, EditorColor::text_dim);
  if (!error_.empty()) {
    ImGui::SameLine();
    IMComponents::Label(error_, EditorColor::console_error);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
}

void AssetGraphPanel::DrawNodePreview(const std::string& group_id) {
  _GroupView item(model_->Preview(), group_id);
  if (item.PreviewMeshes().empty()) {
    IMComponents::Label("Not picked by the seed previewed",
                        EditorColor::text_dim);
    return;
  }
  if (node_views_used_ == node_views_.size())
    node_views_.push_back({std::make_unique<AssetPreview>(), group_id});
  NodeView& view = node_views_[node_views_used_++];
  if (view.group != group_id) {
    view.group = group_id;
    view.view->Reset();
  }
  ImGui::PushID("##node_preview");
  view.view->RenderView(item, ImVec2(node_width, node_width * 0.75f), false);
  ImGui::PopID();
}

void AssetGraphPanel::DrawNode(size_t group) {
  Document& node = doc_["selection_groups"][group];
  const std::string group_id = node.value("group_id", "");
  const bool root = !node.contains("parent") || node["parent"].empty();
  ImGui::PushID(static_cast<int>(group));
  GraphNode::Begin(_Node(group), node_width);

  const float button = ImGui::GetFrameHeight();
  if (auto renamed = _Text("##group", group_id, node_width - button - 4.0f))
    Edited(Edits::RenameGroup(doc_, group, *renamed));
  ImGui::SameLine(0.0f, 4.0f);
  const auto previewed =
      std::find(node_previews_.begin(), node_previews_.end(), group_id);
  const bool previewing = previewed != node_previews_.end();
  if (IMComponents::ToolButton(ICON_FA_EYE, previewing,
                               ImVec2(button, button))) {
    if (previewing)
      node_previews_.erase(previewed);
    else
      node_previews_.push_back(group_id);
  }
  IMComponents::Tooltip(previewing ? "Hide its parts"
                                   : "Its parts in the model previewed");
  // A root group is placed on the model itself
  GraphNode::EndHeader(root ? EditorColor::accent_deep
                            : EditorColor::surface_4);

  GraphNode::InputPin(PinID::Encode(_Node(group), 0, true), "Activated by",
                      !root);
  bool required = node.value("required", true);
  if (IMComponents::Checkbox("Required", &required))
    Edited(Edits::SetRequired(doc_, group, required));
  if (node.contains("locators")) {
    IMComponents::Label(
        std::to_string(node["locators"].size()) + " locators" +
            (node.value("unique_per_locator", false) ? ", a part each" : ""),
        EditorColor::text_dim);
  }

  // Its parts, each a pin to the groups it activates
  const ImVec2 line = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddLine(
      line, ImVec2(line.x + node_width, line.y), EditorColor::line_strong);
  ImGui::Dummy(ImVec2(0.0f, 4.0f));
  Document& parts = node["parts"];
  const bool last = parts.size() < 2;
  for (size_t part = 0; part < parts.size(); ++part) {
    const std::string part_id = parts[part].value("id", "");
    ImGui::PushID(static_cast<int>(part));
    float weight = parts[part].value("weight", 1.0f);
    ImGui::SetNextItemWidth(56.0f);
    ImGui::DragFloat("##weight", &weight, 0.01f, 0.0f, 100.0f, "%.2f");
    if (ImGui::IsItemDeactivatedAfterEdit())
      Edited(Edits::SetWeight(doc_, group, part, weight));
    IMComponents::Tooltip("Its chance against the group's other parts");
    ImGui::SameLine();
    // TODO: pick from the model's parts (its scene's nodes), not typed
    if (auto renamed = _Text("##part", part_id, node_width - 120.0f))
      Edited(Edits::SetPart(doc_, group, part, *renamed));
    ImGui::SameLine();
    ImGui::BeginDisabled(last);
    if (ImGui::SmallButton(ICON_FA_XMARK))
      Edited(Edits::RemovePart(doc_, group, part));
    ImGui::EndDisabled();
    IMComponents::Tooltip(last ? "A group keeps one part at least"
                               : "Remove the part");
    GraphNode::OutputPin(PinID::Encode(_Node(group), part + 1, false),
                         Activates(part_id));
    ImGui::PopID();
  }
  if (ImGui::SmallButton(ICON_FA_PLUS " Part"))
    Edited(Edits::AddPart(doc_, group,
                          Edits::UniquePartId(doc_, group_id + "_part")));
  if (previewing)
    DrawNodePreview(group_id);

  GraphNode::End();
  ImGui::PopID();
}

void AssetGraphPanel::DrawLinks() {
  // Each part's pins: a part offered by several groups activates from
  // every one of them
  std::unordered_map<std::string, std::vector<std::pair<uint32_t, uint32_t>>>
      pins;
  const Document& groups = _List(doc_, "selection_groups");
  for (size_t group = 0; group < groups.size(); ++group) {
    const Document& parts = _List(groups[group], "parts");
    for (size_t part = 0; part < parts.size(); ++part)
      pins[parts[part].value("id", "")].push_back(
          {_Node(group), static_cast<uint32_t>(part) + 1});
  }
  const auto link = [&](size_t group, const std::string& parent) {
    const auto from = pins.find(parent);
    if (from == pins.end())
      return;
    for (const auto& [node, port] : from->second)
      ed::Link(MakeLinkID(node, port, _Node(group), 0),
               PinID::Encode(node, port, false),
               PinID::Encode(_Node(group), 0, true),
               ImGui::ColorConvertU32ToFloat4(EditorColor::accent_border),
               2.0f);
  };
  for (size_t group = 0; group < groups.size(); ++group) {
    const Document parent = groups[group].value("parent", Document());
    if (parent.is_string())
      link(group, parent.get<std::string>());
    else if (parent.is_array())
      for (const auto& id : parent)
        link(group, id.get<std::string>());
  }
}

void AssetGraphPanel::HandleCreate() {
  if (ed::BeginCreate(
          ImGui::ColorConvertU32ToFloat4(EditorColor::accent_border), 2.0f)) {
    ed::PinId a, b;
    if (ed::QueryNewLink(&a, &b)) {
      PinID from = PinID::Decode(a), to = PinID::Decode(b);
      if (from.is_input)
        std::swap(from, to);
      // From a part (output) to a group's input; to its own group too, as
      // branches recurse
      const bool valid = !from.is_input && to.is_input && from.port_index > 0;
      if (!valid) {
        ed::RejectNewItem(
            ImGui::ColorConvertU32ToFloat4(EditorColor::console_error), 2.0f);
      } else if (ed::AcceptNewItem()) {
        const std::string part_id =
            doc_["selection_groups"][from.node_id - 1]["parts"]
                [from.port_index - 1]
                    .value("id", "");
        Edited(Edits::Link(doc_, to.node_id - 1, part_id));
      }
    }
  }
  ed::EndCreate();
}

void AssetGraphPanel::HandleDelete() {
  std::vector<size_t> removed;
  if (ed::BeginDelete()) {
    ed::LinkId link;
    while (ed::QueryDeletedLink(&link)) {
      if (!ed::AcceptDeletedItem())
        continue;
      const LinkEnds ends = DecodeLinkID(link);
      const std::string part_id =
          doc_["selection_groups"][ends.src_node - 1]["parts"]
              [ends.src_port - 1]
                  .value("id", "");
      Edited(Edits::Unlink(doc_, ends.dst_node - 1, part_id));
    }
    ed::NodeId node;
    while (ed::QueryDeletedNode(&node))
      if (ed::AcceptDeletedItem())
        removed.push_back(static_cast<size_t>(node.Get()) - 1);
  }
  ed::EndDelete();
  // Last first, so the indices still hold
  std::sort(removed.rbegin(), removed.rend());
  for (const size_t group : removed)
    Edited(Edits::RemoveGroup(doc_, group), true);
}

void AssetGraphPanel::HandleMenus() {
  ed::Suspend();
  if (ed::ShowBackgroundContextMenu()) {
    menu_node_ = 0;
    menu_at_ = ed::ScreenToCanvas(ImGui::GetMousePos());
    PopupMenu::Open();
  } else if (ed::ShowNodeContextMenu(&menu_node_)) {
    PopupMenu::Open();
  }
  if (PopupMenu::Begin()) {
    if (menu_node_) {
      if (PopupMenu::Item(ICON_FA_TRASH, "Delete Group"))
        ed::DeleteNode(menu_node_);
    } else if (PopupMenu::Item(ICON_FA_PLUS, "Add Group")) {
      const std::string id = Edits::UniqueGroupId(doc_, "group");
      if (Edits::AddGroup(doc_, id, Edits::UniquePartId(doc_, id + "_A"))) {
        const size_t groups = doc_["selection_groups"].size();
        ed::SetNodePosition(_Node(groups - 1), menu_at_);
        Edited(true);
      }
    }
    PopupMenu::End();
  }
  PopupMenu::Pop();
  ed::Resume();
}

void AssetGraphPanel::DrawClosePrompt() {
  if (close_asked_) {
    ImGui::OpenPopup("Unsaved Changes##asset_graph");
    close_asked_ = false;
  }
  if (!ImGui::BeginPopupModal("Unsaved Changes##asset_graph", nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::TextUnformatted(("Save the changes to " + path_ + "?").c_str());
  if (!error_.empty())
    IMComponents::Label(error_, EditorColor::console_error);
  ImGui::BeginDisabled(!error_.empty());
  if (ImGui::Button("Save")) {
    if (Save())
      Close();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Discard")) {
    dirty_ = false;
    Close();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel"))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void AssetGraphPanel::Layout() {
  const Document& groups = _List(doc_, "selection_groups");
  std::unordered_map<std::string, size_t> part_group;
  for (size_t group = 0; group < groups.size(); ++group)
    for (const auto& part : _List(groups[group], "parts"))
      part_group[part.value("id", "")] = group;

  // Each group under its first parent's group; the others are roots
  std::vector<std::vector<size_t>> children(groups.size());
  std::vector<size_t> roots;
  for (size_t group = 0; group < groups.size(); ++group) {
    const Document parent = groups[group].value("parent", Document());
    const std::string first =
        parent.is_string()                       ? parent.get<std::string>()
        : parent.is_array() && !parent.empty() ? parent[0].get<std::string>()
                                                 : "";
    const auto found = part_group.find(first);
    if (found == part_group.end() || found->second == group)
      roots.push_back(group);
    else
      children[found->second].push_back(group);
  }

  const auto height = [](size_t group) {
    return ed::GetNodeSize(_Node(group)).y;
  };
  // A subtree's height; each group once, so a cycle can't recurse forever
  std::vector<float> span(groups.size(), -1.0f);
  std::function<float(size_t)> measure = [&](size_t group) {
    if (span[group] >= 0.0f)
      return span[group];
    span[group] = height(group);
    float below = 0.0f;
    for (const size_t child : children[group])
      below += measure(child) + row_gap;
    span[group] = std::max(height(group), below - row_gap);
    return span[group];
  };
  std::vector<bool> placed(groups.size(), false);
  std::function<void(size_t, int, float)> place = [&](size_t group, int depth,
                                                      float top) {
    if (placed[group])
      return;
    placed[group] = true;
    ed::SetNodePosition(
        _Node(group),
        ImVec2(depth * (node_width + column_gap),
               top + (span[group] - height(group)) * 0.5f));
    for (const size_t child : children[group]) {
      place(child, depth + 1, top);
      top += span[child] + row_gap;
    }
  };
  float top = 0.0f;
  for (const size_t root : roots) {
    measure(root);
    place(root, 0, top);
    top += span[root] + row_gap * 2.0f;
  }
}
