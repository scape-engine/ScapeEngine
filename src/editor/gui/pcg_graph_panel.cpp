#include "pcg_graph_panel.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <vector>

#include "editor/events.h"
#include "editor/gui/components/generator_properties.h"
#include "editor/gui/components/curve_field.h"
#include "editor/gui/components/im_components.h"
#include "editor/gui/graph/graph_ids.h"
#include "editor/gui/inspectables/callback_inspectable.h"
#include "editor/gui/modals/popup_menu.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/core/logger.h"
#include "engine/pcg/graph/graph_runtime.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/graph/node_types.h"

namespace {

constexpr float node_width = 220.0f;
constexpr float label_width = 84.0f;  // a parameter's name, before its field
constexpr uint16_t preview_size = 64;  // a node preview's pixels a side

std::string _Lower(std::string text) {
  for (char& c : text)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

const char* _CategoryName(PCG::Category category) {
  switch (category) {
    case PCG::Category::INPUT:
      return "Input";
    case PCG::Category::OUTPUT:
      return "Output";
    case PCG::Category::MATH:
      return "Math";
    case PCG::Category::CONVERT:
      return "Convert";
    case PCG::Category::NOISE:
      return "Noise";
    case PCG::Category::FILTER:
      return "Filters";
    case PCG::Category::EROSION:
      return "Erosion";
    default:
      return "Utility";
  }
}

// Unreal tells node kinds apart by their title bar
ImU32 _Header(PCG::Category category) {
  switch (category) {
    case PCG::Category::INPUT:
      return EditorStyles::WithAlpha(EditorColor::success, 120);
    case PCG::Category::OUTPUT:
      return EditorStyles::WithAlpha(EditorColor::error, 200);
    case PCG::Category::NOISE:
      return EditorStyles::WithAlpha(EditorColor::orange_dim, 160);
    case PCG::Category::MATH:
    case PCG::Category::CONVERT:
      return EditorColor::accent_deep;
    default:
      return EditorColor::surface_4;
  }
}

// A float parameter's slider: logarithmic when its range spans a hundredfold
// or more from above 0 (frequencies), so its small values can be set
bool _SliderFloat(const PCG::NodeType::Param& param, float& value) {
  const bool wide =
      param.min_value > 0.0f && param.max_value >= param.min_value * 100.0f;
  return ImGui::SliderFloat("##value", &value, param.min_value,
                            param.max_value, wide ? "%.4g" : "%.3f",
                            wide ? ImGuiSliderFlags_Logarithmic : 0);
}

}  // namespace

PCGGraphPanel::PCGGraphPanel() {
  opened_ = EditorEvents::open_pcg_graph.connect(
      [this](const std::string& graph) { Open(graph); });
  selected_ = EditorEvents::entity_selected.connect(
      [](Entity entity) { GeneratorProperties::OpenGraph(entity); });
}

void PCGGraphPanel::Open(const std::string& graph) {
  if (graph == path_)
    return;
  // Another graph replaces this one only once its edits are dealt with
  if (dirty_) {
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
  graph_.CopyFrom(loaded);
  previews_.clear();
  dirty_ = close_asked_ = false;
  place_ = frame_ = true;
  Edited();
  dirty_ = unrecorded_ = false;
  history_.Reset(PCG::GraphSerializer::ToJson(graph_));
  ShowDetails(0);
}

void PCGGraphPanel::Close() {
  if (dirty_) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  graph_.Clear();
  error_.clear();
  previews_.clear();
  history_.Reset({});
  unrecorded_ = false;
  ShowDetails(0);
}

bool PCGGraphPanel::Save() {
  if (!PCG::GraphSerializer::SaveToFile(
          graph_, Runtime::Project().AbsolutePath(path_).string())) {
    error_ = "Can't write " + path_;
    return false;
  }
  dirty_ = false;
  GeneratorProperties::ReloadGraph(path_);
  return true;
}

void PCGGraphPanel::Edited() {
  dirty_ = true;
  // The engine's own compiler says whether generators can run it
  PCG::GraphRuntime runtime;
  const PCG::CompilationResult result = runtime.Compile(graph_);
  error_ = result.success ? "" : result.message;
  previews_stale_ = true;
  unrecorded_ = true;
}

void PCGGraphPanel::Restore(const nlohmann::json& state) {
  graph_.Clear();
  PCG::GraphSerializer::FromJson(state, graph_);
  place_ = true;
  Edited();
  unrecorded_ = false;  // it is the history's own
}

void PCGGraphPanel::UpdatePreviews() {
  previews_stale_ = false;
  // Gone nodes take their previews with them
  for (auto it = previews_.begin(); it != previews_.end();)
    it = graph_.TryGetNode(it->first) ? std::next(it) : previews_.erase(it);
  if (previews_.empty())
    return;
  PCG::GraphRuntime runtime;
  const bool ran = runtime.Compile(graph_, true).success;
  // The square, row by row from its -y edge, x to the right
  const size_t count = size_t(preview_size) * preview_size;
  std::vector<glm::vec2> positions(count);
  const float step = preview_area_ / (preview_size - 1);
  for (size_t i = 0; i < count; ++i)
    positions[i] = glm::vec2(float(i % preview_size), float(i / preview_size)) *
                       step -
                   preview_area_ * 0.5f;
  std::vector<PCG::Sample> samples(count);
  if (ran) {
    runtime.PrepareState(preview_state_, static_cast<unsigned int>(count));
    runtime.GenerateSet(preview_state_, positions, samples);
  }
  std::vector<uint32_t> pixels(count);
  for (auto& [id, preview] : previews_) {
    const int address = ran ? runtime.OutputAddress(id, 0) : -1;
    preview->shown = address >= 0;
    if (!preview->shown)
      continue;
    const float* values = preview_state_.GetBuffer(address).data;
    preview->min = FLT_MAX;
    preview->max = -FLT_MAX;
    for (size_t i = 0; i < count; ++i)
      if (std::isfinite(values[i])) {
        preview->min = std::min(preview->min, values[i]);
        preview->max = std::max(preview->max, values[i]);
      }
    const float span = preview->max - preview->min;
    for (size_t i = 0; i < count; ++i) {
      const float t = !std::isfinite(values[i]) ? 0.0f
                      : span > 0.0f ? (values[i] - preview->min) / span
                                    : 0.5f;
      const uint32_t grey = static_cast<uint32_t>(t * 255.0f + 0.5f);
      pixels[i] = 0xff000000u | grey << 16 | grey << 8 | grey;
    }
    preview->image.Set(preview_size, preview_size, pixels);
  }
}

void PCGGraphPanel::Render() {
  // Edits (here or in the Inspector) go in as one step once no mouse button
  // is down: a whole drag
  if (unrecorded_ && !ImGui::IsAnyMouseDown()) {
    history_.Record(PCG::GraphSerializer::ToJson(graph_));
    unrecorded_ = false;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  const bool visible = ImGui::Begin("PCG Graph", nullptr);
  ImGui::PopStyleVar();
  if (!visible || !IsOpen()) {
    ImGui::End();
    return;
  }
  DrawToolbar();
  if (previews_stale_)
    UpdatePreviews();
  if (canvas_.Begin("PCG Graph")) {
    if (place_) {
      graph_.ForEachNode([](const PCG::ProgramGraph::Node& node) {
        ed::SetNodePosition(node.id,
                            ImVec2(node.gui_position.x, node.gui_position.y));
      });
      place_ = false;
      if (frame_)
        canvas_.FrameContent();
      frame_ = false;
    }
    std::vector<uint32_t> ids;
    graph_.GetNodeIds(ids);
    for (const uint32_t id : ids)
      DrawNode(graph_.GetNode(id));
    DrawLinks();
    HandleCreate();
    HandleDelete();
    HandleMenus();
    // The node selected alone in the Inspector; clicked again, it shows
    // there again after something else was selected
    ed::NodeId selected[2];
    const int count = ed::GetSelectedNodes(selected, 2);
    const uint32_t node =
        count == 1 ? static_cast<uint32_t>(selected[0].Get()) : 0;
    if (node != details_node_ ||
        (node != 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
         ed::GetHoveredNode() == selected[0]))
      ShowDetails(node);
    canvas_.End();
  }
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
  ImGui::BeginDisabled(!dirty_);
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save") ||
      (focused && dirty_ &&
       ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip(
      "Write the graph (Ctrl+S); generators using it reload it");
  ImGui::SameLine();
  const int step =
      HistoryButtons(focused, history_.CanUndo(), history_.CanRedo());
  if (step != 0)
    Restore(step < 0 ? history_.Undo() : history_.Redo());
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_EXPAND " Frame"))
    canvas_.FrameContent();
  IMComponents::Tooltip("Show the whole graph");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(150.0f);
  if (ImGui::DragFloat("##area", &preview_area_, 1.0f, 1.0f, 100000.0f,
                       ICON_FA_EYE " Preview area %.0f m"))
    previews_stale_ = true;
  IMComponents::Tooltip(
      "How wide the node previews are: the eye on a node shows its output "
      "over a square this many metres a side, about the origin. Drag to "
      "change it");

  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  IMComponents::Label(path_ + (dirty_ ? " *" : ""), EditorColor::text_dim);
  if (!error_.empty()) {
    ImGui::SameLine();
    IMComponents::Label(error_, EditorColor::console_error);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
}

void PCGGraphPanel::DrawNode(PCG::ProgramGraph::Node& node) {
  const PCG::NodeType& type = PCG::NodeTypeDB::Instance().Get(node.type_id);
  ImGui::PushID(static_cast<int>(node.id));
  GraphNode::Begin(node.id, node_width);

  const ImVec2 header = ImGui::GetCursorScreenPos();
  ImGui::TextUnformatted(type.name.c_str());
  if (!node.name.empty()) {
    ImGui::SameLine();
    IMComponents::Label(node.name, EditorColor::text_dim);
  }
  // Its output shown under it, or not
  const float button = ImGui::GetFrameHeight();
  ImGui::SameLine();
  ImGui::SetCursorScreenPos(
      ImVec2(header.x + node_width - button, header.y));
  const auto preview = previews_.find(node.id);
  const bool previewing = preview != previews_.end();
  if (IMComponents::ToolButton(ICON_FA_EYE, previewing,
                               ImVec2(button, button))) {
    if (previewing)
      previews_.erase(preview);
    else
      previews_.emplace(node.id, std::make_unique<NodePreview>());
    previews_stale_ = true;
  }
  IMComponents::Tooltip(previewing ? "Hide its output"
                                   : "Its output over the preview square");
  GraphNode::EndHeader(_Header(type.category));

  // Inputs on the left, outputs on the right, row by row
  const size_t rows = std::max(node.inputs.size(), node.outputs.size());
  for (size_t row = 0; row < rows; ++row) {
    ImGui::PushID(static_cast<int>(row));
    if (row < node.inputs.size()) {
      const bool linked = !node.inputs[row].connections.empty();
      GraphNode::InputPin(PinID::Encode(node.id, row, true),
                          type.inputs[row].name.c_str(), linked);
      // An unlinked input takes its value here
      if (!linked) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(56.0f);
        if (ImGui::DragFloat("##default", &node.default_inputs[row], 0.01f,
                             0.0f, 0.0f, "%.2f"))
          Edited();
      }
    } else {
      ImGui::Dummy(ImVec2(0.0f, ImGui::GetFrameHeight()));
    }
    if (row < node.outputs.size())
      GraphNode::OutputPin(PinID::Encode(node.id, row, false),
                           type.outputs[row].name.c_str(),
                           !node.outputs[row].connections.empty());
    ImGui::PopID();
  }
  DrawParams(node);
  if (const auto shown = previews_.find(node.id); shown != previews_.end()) {
    const NodePreview& image = *shown->second;
    if (image.shown && image.image.Valid()) {
      ImGui::Image(image.image.Id(), ImVec2(node_width, node_width));
      char range[64];
      std::snprintf(range, sizeof(range), "%.3g to %.3g", image.min,
                    image.max);
      IMComponents::Label(range, EditorColor::text_dim);
    } else {
      IMComponents::Label("Nothing to show: the graph doesn't run",
                          EditorColor::text_dim);
    }
  }

  GraphNode::End();
  ImGui::PopID();

  // Moving a node is an edit too: its place is saved
  const ImVec2 at = ed::GetNodePosition(node.id);
  if (!place_ && (at.x != node.gui_position.x || at.y != node.gui_position.y)) {
    node.gui_position = glm::vec2(at.x, at.y);
    dirty_ = unrecorded_ = true;
  }
}

void PCGGraphPanel::DrawParams(PCG::ProgramGraph::Node& node) {
  const PCG::NodeType& type = PCG::NodeTypeDB::Instance().Get(node.type_id);
  using Type = PCG::NodeType::Param::Type;
  for (size_t i = 0; i < type.params.size(); ++i) {
    const auto& param = type.params[i];
    ImGui::PushID(static_cast<int>(i));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(param.name.c_str());
    ImGui::SameLine(label_width);
    ImGui::SetNextItemWidth(node_width - label_width);
    bool changed = false;
    switch (param.type) {
      case Type::Float: {
        float value = std::get<float>(node.params[i]);
        changed = param.has_range
                      ? _SliderFloat(param, value)
                      : ImGui::DragFloat("##value", &value, 0.01f);
        if (changed)
          node.params[i] = value;
        break;
      }
      case Type::Int: {
        int value = std::get<int>(node.params[i]);
        changed = param.has_range
                      ? ImGui::SliderInt("##value", &value,
                                         static_cast<int>(param.min_value),
                                         static_cast<int>(param.max_value))
                      : ImGui::DragInt("##value", &value);
        if (changed)
          node.params[i] = value;
        break;
      }
      case Type::Bool: {
        bool value = std::get<bool>(node.params[i]);
        changed = IMComponents::Checkbox("##value", &value);
        if (changed)
          node.params[i] = value;
        break;
      }
      case Type::Enum:
        // A combo's popup can't open inside the canvas: the menu chooses
        if (ImGui::Button(std::get<std::string>(node.params[i]).c_str(),
                          ImVec2(node_width - label_width, 0.0f))) {
          menu_ = Menu::Choice;
          menu_node_ = node.id;
          menu_param_ = i;
          PopupMenu::Open();
        }
        break;
      case Type::Curve:
        // Edited in the node's details: the canvas only shows it
        CurveField::Draw("##value", std::get<Math::Curve>(node.params[i]),
                         ImVec2(node_width - label_width, 40.0f), false);
        IMComponents::Tooltip("Select the node to edit its curve in the "
                              "Inspector");
        break;
    }
    if (changed)
      Edited();
    ImGui::PopID();
  }
}

void PCGGraphPanel::DrawLinks() {
  std::vector<PCG::ProgramGraph::Connection> connections;
  graph_.GetConnections(connections);
  for (const auto& link : connections)
    ed::Link(MakeLinkID(link.src.node_id, link.src.port_index,
                        link.dst.node_id, link.dst.port_index),
             PinID::Encode(link.src.node_id, link.src.port_index, false),
             PinID::Encode(link.dst.node_id, link.dst.port_index, true),
             ImGui::ColorConvertU32ToFloat4(EditorColor::accent_border), 2.0f);
}

void PCGGraphPanel::HandleCreate() {
  if (ed::BeginCreate(
          ImGui::ColorConvertU32ToFloat4(EditorColor::accent_border), 2.0f)) {
    ed::PinId a, b;
    if (ed::QueryNewLink(&a, &b)) {
      PinID from = PinID::Decode(a), to = PinID::Decode(b);
      if (from.is_input)
        std::swap(from, to);
      const PCG::ProgramGraph::PortLocation src{from.node_id,
                                                from.port_index};
      const PCG::ProgramGraph::PortLocation dst{to.node_id, to.port_index};
      if (from.is_input || !to.is_input || !graph_.CanConnect(src, dst)) {
        ed::RejectNewItem(
            ImGui::ColorConvertU32ToFloat4(EditorColor::console_error), 2.0f);
      } else if (ed::AcceptNewItem()) {
        // An input takes one link: a new one replaces it
        auto& input = graph_.GetNode(dst.node_id).inputs[dst.port_index];
        if (!input.connections.empty())
          graph_.Disconnect(input.connections[0], dst);
        graph_.Connect(src, dst);
        Edited();
      }
    }
  }
  ed::EndCreate();
}

void PCGGraphPanel::HandleDelete() {
  if (ed::BeginDelete()) {
    ed::LinkId link;
    while (ed::QueryDeletedLink(&link)) {
      if (!ed::AcceptDeletedItem())
        continue;
      const LinkEnds ends = DecodeLinkID(link);
      graph_.Disconnect({ends.src_node, ends.src_port},
                        {ends.dst_node, ends.dst_port});
      Edited();
    }
    ed::NodeId node;
    while (ed::QueryDeletedNode(&node)) {
      if (!ed::AcceptDeletedItem())
        continue;
      graph_.RemoveNode(static_cast<uint32_t>(node.Get()));
      Edited();
    }
  }
  ed::EndDelete();
}

void PCGGraphPanel::HandleMenus() {
  ed::Suspend();
  if (ed::ShowBackgroundContextMenu()) {
    menu_ = Menu::AddNode;
    menu_at_ = ed::ScreenToCanvas(ImGui::GetMousePos());
    PopupMenu::Open();
  } else if (ed::ShowNodeContextMenu(&menu_node_)) {
    menu_ = Menu::Node;
    PopupMenu::Open();
  }
  if (PopupMenu::Begin()) {
    switch (menu_) {
      case Menu::AddNode: {
        // Typing finds a node by name (Enter adds the first found); else a
        // submenu per category, as Unreal's palette
        if (ImGui::IsWindowAppearing()) {
          search_[0] = '\0';
          ImGui::SetKeyboardFocusHere();
        }
        IMComponents::SearchField(
            *ImGui::GetWindowDrawList(), "##add_search", search_,
            sizeof(search_), ImGui::GetCursorScreenPos(),
            ImVec2(220.0f, ImGui::GetFrameHeight()), "Search nodes...");
        const std::string query = _Lower(search_);
        if (!query.empty()) {
          const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter) ||
                             ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
          bool none = true;
          PCG::NodeTypeDB::Instance().ForEachType(
              [&](uint32_t id, const PCG::NodeType& type) {
                if (_Lower(type.name).find(query) == std::string::npos)
                  return;
                if (PopupMenu::ItemLight(type.name)) {
                  AddNode(id);
                } else if (none && enter) {
                  AddNode(id);
                  ImGui::CloseCurrentPopup();
                }
                none = false;
              });
          if (none)
            IMComponents::Label("No node is called that",
                                EditorColor::text_dim);
          break;
        }
        for (int category = 0;
             category < static_cast<int>(PCG::Category::COUNT); ++category) {
          const auto kind = static_cast<PCG::Category>(category);
          bool any = false;
          PCG::NodeTypeDB::Instance().ForEachType(
              [&](uint32_t, const PCG::NodeType& type) {
                any |= type.category == kind;
              });
          if (!any || !PopupMenu::Menu(nullptr, _CategoryName(kind)))
            continue;
          PCG::NodeTypeDB::Instance().ForEachType(
              [&](uint32_t id, const PCG::NodeType& type) {
                if (type.category == kind && PopupMenu::ItemLight(type.name))
                  AddNode(id);
              });
          PopupMenu::EndMenu();
        }
        break;
      }
      case Menu::Node:
        if (PopupMenu::Item(ICON_FA_TRASH, "Delete Node"))
          ed::DeleteNode(menu_node_);
        break;
      case Menu::Choice:
        if (auto* node = graph_.TryGetNode(
                static_cast<uint32_t>(menu_node_.Get()))) {
          const auto& param = PCG::NodeTypeDB::Instance()
                                  .Get(node->type_id)
                                  .params[menu_param_];
          for (const std::string& item : param.enum_items)
            if (PopupMenu::ItemLight(item)) {
              node->params[menu_param_] = item;
              Edited();
            }
        }
        break;
    }
    PopupMenu::End();
  }
  PopupMenu::Pop();
  ed::Resume();
}

void PCGGraphPanel::ShowDetails(uint32_t node_id) {
  const bool shown = details_node_ != 0;
  details_node_ = node_id;
  const PCG::ProgramGraph::Node* node = graph_.TryGetNode(node_id);
  if (!node) {
    details_node_ = 0;
    if (shown)
      EditorEvents::inspect_item(nullptr);
    return;
  }
  const PCG::NodeType& type = PCG::NodeTypeDB::Instance().Get(node->type_id);
  EditorEvents::inspect_item(std::make_shared<CallbackInspectable>(
      type.name,
      std::string(_CategoryName(type.category)) + " node in " + path_,
      [this, node_id] { DrawDetails(node_id); }));
}

void PCGGraphPanel::DrawDetails(uint32_t node_id) {
  PCG::ProgramGraph::Node* node = graph_.TryGetNode(node_id);
  if (!node) {
    IMComponents::Label("The node is no longer in the graph",
                        EditorColor::text_dim);
    return;
  }
  const PCG::NodeType& type = PCG::NodeTypeDB::Instance().Get(node->type_id);
  // The name of the node a port comes from, as its header shows it
  const auto node_name = [&](uint32_t id) {
    const PCG::ProgramGraph::Node* from = graph_.TryGetNode(id);
    if (!from)
      return std::string("?");
    return from->name.empty()
               ? PCG::NodeTypeDB::Instance().Get(from->type_id).name
               : from->name;
  };

  IMComponents::SectionTitle("Node", 0.0f);
  std::string name = node->name;
  if (IMComponents::InputText("Name", name, type.name.c_str(),
                              "Shown beside its type on the node")) {
    node->name = name;
    Edited();
  }

  if (!type.inputs.empty()) {
    IMComponents::SectionTitle("Inputs");
    for (size_t i = 0; i < type.inputs.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      const auto& links = node->inputs[i].connections;
      if (!links.empty()) {
        const auto& from = links.front();
        const auto* source = graph_.TryGetNode(from.node_id);
        const std::string port =
            source ? PCG::NodeTypeDB::Instance()
                         .Get(source->type_id)
                         .outputs[from.port_index]
                         .name
                   : "";
        IMComponents::KeyValue(type.inputs[i].name.c_str(),
                               node_name(from.node_id) + " (" + port + ")",
                               EditorColor::text_dim);
      } else if (IMComponents::Drag(type.inputs[i].name,
                                    node->default_inputs[i], 0.01f, 0.0f,
                                    0.0f, "%.3f",
                                    "Its value while nothing is linked")) {
        Edited();
      }
      ImGui::PopID();
    }
  }

  if (!type.params.empty()) {
    IMComponents::SectionTitle("Parameters");
    using Type = PCG::NodeType::Param::Type;
    for (size_t i = 0; i < type.params.size(); ++i) {
      const auto& param = type.params[i];
      auto& value = node->params[i];
      ImGui::PushID(static_cast<int>(i));
      // A curve takes the whole width, under its name
      if (param.type == Type::Curve) {
        IMComponents::Label(param.name);
        if (CurveField::Draw("##value", std::get<Math::Curve>(value),
                             ImVec2(0.0f, 160.0f)))
          Edited();
        ImGui::PopID();
        continue;
      }
      const bool changed = IMComponents::Row(param.name, [&] {
        ImGui::SetNextItemWidth(-FLT_MIN);
        switch (param.type) {
          case Type::Float: {
            float v = std::get<float>(value);
            const bool edited =
                param.has_range
                    ? _SliderFloat(param, v)
                    : ImGui::DragFloat("##value", &v, 0.01f);
            if (edited)
              value = v;
            return edited;
          }
          case Type::Int: {
            int v = std::get<int>(value);
            const bool edited =
                param.has_range
                    ? ImGui::SliderInt("##value", &v,
                                       static_cast<int>(param.min_value),
                                       static_cast<int>(param.max_value))
                    : ImGui::DragInt("##value", &v);
            if (edited)
              value = v;
            return edited;
          }
          case Type::Bool: {
            bool v = std::get<bool>(value);
            const bool edited = IMComponents::Checkbox("##value", &v);
            if (edited)
              value = v;
            return edited;
          }
          case Type::Curve:
            return false;  // drawn above
          case Type::Enum: {
            bool edited = false;
            const std::string& now = std::get<std::string>(value);
            if (ImGui::BeginCombo("##value", now.c_str())) {
              for (const std::string& item : param.enum_items)
                if (ImGui::Selectable(item.c_str(), item == now)) {
                  value = item;
                  edited = true;
                }
              ImGui::EndCombo();
            }
            return edited;
          }
        }
        return false;
      });
      if (changed)
        Edited();
      ImGui::PopID();
    }
  }

  if (!type.outputs.empty()) {
    IMComponents::SectionTitle("Outputs");
    for (size_t i = 0; i < type.outputs.size(); ++i) {
      const auto& links = node->outputs[i].connections;
      std::string to = links.empty() ? "Not linked" : "";
      for (const auto& link : links)
        to += (to.empty() ? "" : ", ") + node_name(link.node_id);
      IMComponents::KeyValue(type.outputs[i].name.c_str(), to,
                             EditorColor::text_dim);
    }
  }

  // Its preview, larger, while the node shows one
  if (const auto it = previews_.find(node_id);
      it != previews_.end() && it->second->shown &&
      it->second->image.Valid()) {
    IMComponents::SectionTitle("Preview");
    const float side = ImGui::GetContentRegionAvail().x;
    ImGui::Image(it->second->image.Id(), ImVec2(side, side));
    char range[64];
    std::snprintf(range, sizeof(range), "%.3g to %.3g over %.0f m",
                  it->second->min, it->second->max, preview_area_);
    IMComponents::Label(range, EditorColor::text_dim);
  }
}

void PCGGraphPanel::AddNode(uint32_t type_id) {
  const PCG::NodeType& type = PCG::NodeTypeDB::Instance().Get(type_id);
  PCG::ProgramGraph::Node* node = graph_.CreateNode(type_id);
  node->inputs.resize(type.inputs.size());
  node->outputs.resize(type.outputs.size());
  node->default_inputs.resize(type.inputs.size());
  node->params.resize(type.params.size());
  for (size_t i = 0; i < type.inputs.size(); ++i)
    node->default_inputs[i] = type.inputs[i].default_value;
  for (size_t i = 0; i < type.params.size(); ++i)
    node->params[i] = type.params[i].default_value;
  node->gui_position = glm::vec2(menu_at_.x, menu_at_.y);
  ed::SetNodePosition(node->id, menu_at_);
  Edited();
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
    dirty_ = false;
    Close();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel"))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}
