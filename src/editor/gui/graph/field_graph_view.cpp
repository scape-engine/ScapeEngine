#include "field_graph_view.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

#include "editor/events.h"
#include "editor/gui/components/curve_field.h"
#include "editor/gui/components/gradient_field.h"
#include "editor/gui/components/im_components.h"
#include "editor/gui/graph/graph_ids.h"
#include "editor/gui/inspectables/callback_inspectable.h"
#include "editor/gui/modals/popup_menu.h"
#include "editor/gui/styles/editor_styles.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/math/colour_space.h"
#include "engine/pcg/graph/graph_serializer.h"

namespace {

constexpr float node_width = 220.0f;
constexpr float label_width = 84.0f;  // a parameter's name, before its field
constexpr uint16_t preview_size = 64;  // a node preview's pixels a side

using PortType = PCG::NodeType::PortType;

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
    case PCG::Category::TEXTURE:
      return "Texture";
    case PCG::Category::SHAPE:
      return "Shapes";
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
    case PCG::Category::TEXTURE:
      return EditorStyles::WithAlpha(EditorColor::orange, 110);
    case PCG::Category::SHAPE:
      return EditorStyles::WithAlpha(EditorColor::success, 70);
    default:
      return EditorColor::surface_4;
  }
}

// A pin's colour by what it carries, as Blender's sockets: colours apart
ImU32 _PinColour(PortType type) {
  return type == PortType::Colour ? EditorColor::orange
                                  : EditorColor::accent_border;
}

// A graph's colours are linear light: shown as sRGB, as Blender's
ImVec4 _Swatch(const glm::vec4& colour) {
  const glm::vec4 c = Math::LinearToSRGB(glm::clamp(colour, 0.0f, 1.0f));
  return ImVec4(c.r, c.g, c.b, c.a);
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

FieldGraphView::FieldGraphView(Options options)
    : options_(std::move(options)) {}

void FieldGraphView::Load(const PCG::ProgramGraph& graph, std::string where) {
  where_ = std::move(where);
  graph_.CopyFrom(graph);
  previews_.clear();
  place_ = frame_ = true;
  Edited();
  dirty_ = unrecorded_ = false;
  history_.Reset(PCG::GraphSerializer::ToJson(graph_));
  ShowDetails(0);
}

void FieldGraphView::Clear() {
  where_.clear();
  graph_.Clear();
  error_.clear();
  previews_.clear();
  history_.Reset({});
  dirty_ = unrecorded_ = false;
  ShowDetails(0);
}

void FieldGraphView::SetPreviewSquare(glm::vec2 min, float side,
                                      std::string over) {
  if (min == preview_min_ && side == preview_side_)
    return;
  preview_min_ = min;
  preview_side_ = side;
  preview_over_ = std::move(over);
  previews_stale_ = true;
}

void FieldGraphView::Edited() {
  dirty_ = true;
  ++version_;
  // The engine's own compiler says whether it runs
  PCG::GraphRuntime runtime;
  const PCG::CompilationResult result =
      runtime.Compile(graph_, false, domain_);
  error_ = result.success ? "" : result.message;
  previews_stale_ = true;
  unrecorded_ = true;
}

void FieldGraphView::SetDomain(PCG::GraphRuntime::Domain domain) {
  domain_ = domain;
  // Its results change, not the graph: no edit to save or undo
  ++version_;
  PCG::GraphRuntime runtime;
  const PCG::CompilationResult result =
      runtime.Compile(graph_, false, domain_);
  error_ = result.success ? "" : result.message;
  previews_stale_ = true;
}

void FieldGraphView::Restore(const nlohmann::json& state) {
  graph_.Clear();
  PCG::GraphSerializer::FromJson(state, graph_);
  place_ = true;
  Edited();
  unrecorded_ = false;  // it is the history's own
}

void FieldGraphView::DrawHistory(bool focused) {
  const int step =
      HistoryButtons(focused, history_.CanUndo(), history_.CanRedo());
  if (step != 0)
    Restore(step < 0 ? history_.Undo() : history_.Redo());
}

void FieldGraphView::UpdatePreviews() {
  previews_stale_ = false;
  // Gone nodes take their previews with them
  for (auto it = previews_.begin(); it != previews_.end();)
    it = graph_.TryGetNode(it->first) ? std::next(it) : previews_.erase(it);
  if (previews_.empty())
    return;
  PCG::GraphRuntime runtime;
  const bool ran = runtime.Compile(graph_, true, domain_).success;
  // The square, row by row from its min edge, x to the right
  const size_t count = size_t(preview_size) * preview_size;
  std::vector<glm::vec2> positions(count);
  const float step = preview_side_ / (preview_size - 1);
  for (size_t i = 0; i < count; ++i)
    positions[i] =
        preview_min_ +
        glm::vec2(float(i % preview_size), float(i / preview_size)) * step;
  // One batch: the buffers hold every sample after it
  if (ran) {
    runtime.PrepareState(preview_state_, static_cast<unsigned int>(count));
    runtime.Run(preview_state_, positions, [](size_t, uint32_t) {});
  }
  std::vector<uint32_t> pixels(count);
  // Colours shown as sRGB
  const auto shown = [](float v) {
    return Math::LinearToSRGB(std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f,
                                         1.0f));
  };
  const auto byte = [](float v) {
    return static_cast<uint32_t>(std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f,
                                            1.0f) *
                                     255.0f +
                                 0.5f);
  };
  for (auto& [id, preview] : previews_) {
    const PCG::ProgramGraph::Node& node = graph_.GetNode(id);
    const PCG::NodeType& type = PCG::NodeTypeDB::Instance().Get(node.type_id);
    // An output node's port 0 is what it outputs
    const PortType port = !type.outputs.empty() ? type.outputs[0].type
                          : !type.inputs.empty() ? type.inputs[0].type
                                                 : PortType::Float;
    preview->colour = port == PortType::Colour;
    const int address = ran ? runtime.OutputAddress(id, 0) : -1;
    preview->shown = address >= 0;
    if (!preview->shown)
      continue;
    if (preview->colour) {
      // Its four lanes side by side; an output's where its input has them
      const float* lanes[4];
      for (int lane = 0; lane < 4; ++lane)
        lanes[lane] = preview_state_.GetBuffer(address + lane).data;
      if (type.outputs.empty())
        for (unsigned int o = 0; o < runtime.OutputCount(); ++o)
          if (runtime.OutputNode(o) == id)
            for (int lane = 0; lane < 4; ++lane)
              lanes[lane] = runtime.OutputLane(preview_state_, o, lane);
      for (size_t i = 0; i < count; ++i)
        pixels[i] = byte(lanes[3][i]) << 24 | byte(shown(lanes[2][i])) << 16 |
                    byte(shown(lanes[1][i])) << 8 | byte(shown(lanes[0][i]));
      preview->image.Set(preview_size, preview_size, pixels);
      continue;
    }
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
      const uint32_t grey = byte(t);
      pixels[i] = 0xff000000u | grey << 16 | grey << 8 | grey;
    }
    preview->image.Set(preview_size, preview_size, pixels);
  }
}

void FieldGraphView::Draw() {
  // Edits (here or in the Inspector) go in as one step once no mouse button
  // is down: a whole drag
  if (unrecorded_ && !ImGui::IsAnyMouseDown()) {
    history_.Record(PCG::GraphSerializer::ToJson(graph_));
    unrecorded_ = false;
  }
  if (previews_stale_)
    UpdatePreviews();
  if (!canvas_.Begin(options_.id))
    return;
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
  // Topmost first: ImGui gives a click to the first widget under it, so a
  // node drawn over another takes its own clicks (new nodes, not yet
  // ordered, first)
  std::vector<uint32_t> ids;
  graph_.GetNodeIds(ids);
  std::vector<ed::NodeId> drawn(static_cast<size_t>(ed::GetNodeCount()));
  drawn.resize(static_cast<size_t>(
      ed::GetOrderedNodeIds(drawn.data(), static_cast<int>(drawn.size()))));
  std::vector<uint32_t> order;
  for (const uint32_t id : ids)
    if (std::find(drawn.begin(), drawn.end(), ed::NodeId(id)) == drawn.end())
      order.push_back(id);
  for (auto it = drawn.rbegin(); it != drawn.rend(); ++it)
    if (graph_.TryGetNode(static_cast<uint32_t>(it->Get())))
      order.push_back(static_cast<uint32_t>(it->Get()));
  for (const uint32_t id : order)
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

void FieldGraphView::DrawNode(PCG::ProgramGraph::Node& node) {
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
      const auto& port = type.inputs[row];
      const bool linked = !node.inputs[row].connections.empty();
      GraphNode::InputPin(PinID::Encode(node.id, row, true),
                          port.name.c_str(), linked, _PinColour(port.type));
      // An unlinked input takes its value here (a colour's in a picker
      // opened from its swatch); a coordinate is the sample's position
      if (!linked && port.position != PCG::NodeType::Port::Position::None) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        IMComponents::Label("position", EditorColor::text_dim);
        IMComponents::Tooltip("Unlinked, it reads where it is sampled: the "
                              "texture's UV, the terrain's metres");
      } else if (!linked && port.type == PortType::Colour) {
        ImGui::SameLine();
        if (ImGui::ColorButton("##default",
                               _Swatch(PCG::InputColour(node, type, row)),
                               ImGuiColorEditFlags_AlphaPreviewHalf,
                               ImVec2(56.0f, ImGui::GetFrameHeight())))
          EditValue(node.id, row, true);
        IMComponents::Tooltip("Click to pick its colour");
      } else if (!linked) {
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
                           !node.outputs[row].connections.empty(),
                           _PinColour(type.outputs[row].type));
    ImGui::PopID();
  }
  DrawParams(node);
  if (const auto shown = previews_.find(node.id); shown != previews_.end()) {
    const NodePreview& image = *shown->second;
    if (image.shown && image.image.Valid()) {
      ImGui::Image(image.image.Id(), ImVec2(node_width, node_width));
      if (!image.colour) {
        char range[64];
        std::snprintf(range, sizeof(range), "%.3g to %.3g", image.min,
                      image.max);
        IMComponents::Label(range, EditorColor::text_dim);
      }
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

void FieldGraphView::DrawParams(PCG::ProgramGraph::Node& node) {
  const PCG::NodeType& type = PCG::NodeTypeDB::Instance().Get(node.type_id);
  using Type = PCG::NodeType::Param::Type;
  const float field = node_width - label_width;
  for (size_t i = 0; i < type.params.size(); ++i) {
    const auto& param = type.params[i];
    ImGui::PushID(static_cast<int>(i));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(param.name.c_str());
    ImGui::SameLine(label_width);
    ImGui::SetNextItemWidth(field);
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
                          ImVec2(field, 0.0f))) {
          menu_ = Menu::Choice;
          menu_node_ = node.id;
          menu_param_ = i;
          PopupMenu::Open();
        }
        break;
      case Type::Curve:
        // Shown here, edited in a popup from a click
        CurveField::Draw("##value", std::get<Math::Curve>(node.params[i]),
                         ImVec2(field, 40.0f), false);
        if (ImGui::IsItemClicked())
          EditValue(node.id, i, false);
        IMComponents::Tooltip("Click to edit its curve");
        break;
      case Type::Colour:
        if (ImGui::ColorButton("##value",
                               _Swatch(std::get<glm::vec4>(node.params[i])),
                               ImGuiColorEditFlags_AlphaPreviewHalf,
                               ImVec2(field, ImGui::GetFrameHeight())))
          EditValue(node.id, i, false);
        IMComponents::Tooltip("Click to pick its colour");
        break;
      case Type::Gradient:
        GradientField::Draw("##value",
                            std::get<Math::Gradient>(node.params[i]),
                            ImVec2(field, ImGui::GetFrameHeight()), false,
                            true);
        if (ImGui::IsItemClicked())
          EditValue(node.id, i, false);
        IMComponents::Tooltip("Click to edit its stops");
        break;
      case Type::Text: {
        // A line typed here; longer text (JSON) in the Inspector
        std::string& text = std::get<std::string>(node.params[i]);
        if (text.find('\n') != std::string::npos || text.size() >= 127) {
          IMComponents::Label("Edit in the Inspector", EditorColor::text_dim);
          break;
        }
        char buffer[128];
        std::snprintf(buffer, sizeof(buffer), "%s", text.c_str());
        if (ImGui::InputText("##value", buffer, sizeof(buffer))) {
          text = buffer;
          changed = true;
        }
        break;
      }
      case Type::File: {
        const std::string& path = std::get<std::string>(node.params[i]);
        IMComponents::Label(
            path.empty() ? std::string("None")
                         : std::filesystem::path(path).filename().string(),
            EditorColor::text_dim);
        IMComponents::Tooltip(path.empty() ? "Select the node to pick a file "
                                             "in the Inspector"
                                           : path);
        break;
      }
    }
    if (changed)
      Edited();
    ImGui::PopID();
  }
}

void FieldGraphView::DrawLinks() {
  std::vector<PCG::ProgramGraph::Connection> connections;
  graph_.GetConnections(connections);
  for (const auto& link : connections) {
    const auto* from = graph_.TryGetNode(link.src.node_id);
    const PCG::NodeType* type =
        from ? &PCG::NodeTypeDB::Instance().Get(from->type_id) : nullptr;
    const PortType port = type && link.src.port_index < type->outputs.size()
                              ? type->outputs[link.src.port_index].type
                              : PortType::Float;
    ed::Link(MakeLinkID(link.src.node_id, link.src.port_index,
                        link.dst.node_id, link.dst.port_index),
             PinID::Encode(link.src.node_id, link.src.port_index, false),
             PinID::Encode(link.dst.node_id, link.dst.port_index, true),
             ImGui::ColorConvertU32ToFloat4(_PinColour(port)), 2.0f);
  }
}

void FieldGraphView::HandleCreate() {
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

void FieldGraphView::HandleDelete() {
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

void FieldGraphView::HandleMenus() {
  ed::Suspend();
  if (ed::ShowBackgroundContextMenu()) {
    menu_ = Menu::AddNode;
    menu_at_ = ed::ScreenToCanvas(ImGui::GetMousePos());
    PopupMenu::Open();
  } else if (ed::ShowNodeContextMenu(&menu_node_)) {
    menu_ = Menu::Node;
    PopupMenu::Open();
  }
  const auto offered = [&](uint32_t id, const PCG::NodeType& type) {
    return !options_.offers ||
           options_.offers(static_cast<PCG::NodeTypeID>(id), type);
  };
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
                if (!offered(id, type) ||
                    _Lower(type.name).find(query) == std::string::npos)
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
              [&](uint32_t id, const PCG::NodeType& type) {
                any |= type.category == kind && offered(id, type);
              });
          if (!any || !PopupMenu::Menu(nullptr, _CategoryName(kind)))
            continue;
          PCG::NodeTypeDB::Instance().ForEachType(
              [&](uint32_t id, const PCG::NodeType& type) {
                if (type.category == kind && offered(id, type) &&
                    PopupMenu::ItemLight(type.name))
                  AddNode(id);
              });
          PopupMenu::EndMenu();
        }
        break;
      }
      case Menu::Value:
        if (auto* node = graph_.TryGetNode(
                static_cast<uint32_t>(menu_node_.Get()))) {
          using Type = PCG::NodeType::Param::Type;
          const PCG::NodeType& type =
              PCG::NodeTypeDB::Instance().Get(node->type_id);
          bool changed = false;
          // Colours picked as sRGB, kept linear (Blender's)
          const auto pick = [&](glm::vec4& colour) {
            glm::vec4 shown = Math::LinearToSRGB(colour);
            if (!ImGui::ColorPicker4("##pick", &shown.x,
                                     ImGuiColorEditFlags_AlphaBar |
                                         ImGuiColorEditFlags_AlphaPreviewHalf))
              return false;
            colour = Math::SRGBToLinear(shown);
            return true;
          };
          if (menu_input_ && menu_param_ < type.inputs.size()) {
            if (node->default_colours.size() < type.inputs.size())
              node->default_colours.resize(type.inputs.size());
            glm::vec4 colour = PCG::InputColour(*node, type, menu_param_);
            if (pick(colour)) {
              node->default_colours[menu_param_] = colour;
              changed = true;
            }
          } else if (!menu_input_ && menu_param_ < type.params.size()) {
            auto& value = node->params[menu_param_];
            switch (type.params[menu_param_].type) {
              case Type::Colour:
                changed = pick(std::get<glm::vec4>(value));
                break;
              case Type::Gradient:
                changed = GradientField::Draw(
                    "##gradient", std::get<Math::Gradient>(value),
                    ImVec2(320.0f, 36.0f), true, true);
                break;
              case Type::Curve:
                changed = CurveField::Draw("##curve",
                                           std::get<Math::Curve>(value),
                                           ImVec2(320.0f, 200.0f));
                break;
              default:
                break;
            }
          }
          if (changed)
            Edited();
        }
        break;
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

void FieldGraphView::DrawSelected() {
  if (details_node_ == 0 || !graph_.TryGetNode(details_node_)) {
    IMComponents::Label("Select a node to edit it here",
                        EditorColor::text_dim);
    return;
  }
  const PCG::NodeType& type =
      PCG::NodeTypeDB::Instance().Get(graph_.GetNode(details_node_).type_id);
  IMComponents::Label(type.name);
  DrawDetails(details_node_);
}

void FieldGraphView::ShowDetails(uint32_t node_id) {
  if (!options_.inspector) {
    details_node_ = graph_.TryGetNode(node_id) ? node_id : 0;
    return;
  }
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
      std::string(_CategoryName(type.category)) + " node in " + where_,
      [this, node_id] { DrawDetails(node_id); }));
}

void FieldGraphView::DrawDetails(uint32_t node_id) {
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
      } else if (type.inputs[i].position !=
                 PCG::NodeType::Port::Position::None) {
        IMComponents::KeyValue(type.inputs[i].name.c_str(),
                               "Position (unlinked)", EditorColor::text_dim);
      } else if (type.inputs[i].type == PortType::Colour) {
        // Nodes saved before colours had none: their type's default
        if (node->default_colours.size() < type.inputs.size())
          node->default_colours.resize(type.inputs.size());
        glm::vec4 colour = PCG::InputColour(*node, type, i);
        if (IMComponents::ColorPicker(type.inputs[i].name, colour,
                                      "Its colour while nothing is linked",
                                      true)) {
          node->default_colours[i] = colour;
          Edited();
        }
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
      bool changed = false;
      switch (param.type) {
        // These take the whole width, under their name
        case Type::Curve:
          IMComponents::Label(param.name);
          changed = CurveField::Draw("##value", std::get<Math::Curve>(value),
                                     ImVec2(0.0f, 160.0f));
          break;
        case Type::Gradient:
          IMComponents::Label(param.name);
          changed = GradientField::Draw("##value",
                                        std::get<Math::Gradient>(value),
                                        ImVec2(0.0f, 36.0f), true, true);
          break;
        case Type::Text:
          changed = IMComponents::TextArea(param.name,
                                           std::get<std::string>(value),
                                           ImGui::GetTextLineHeight() * 6.0f);
          break;
        case Type::Colour:
          changed = IMComponents::ColorPicker(
              param.name, std::get<glm::vec4>(value), "", true);
          break;
        case Type::File: {
          const IMComponents::AssetKind kind = {"File", ICON_FA_FILE,
                                                param.extensions};
          changed = IMComponents::AssetField(
              param.name, std::get<std::string>(value), kind,
              [&kind] { return Runtime::Project().Files(kind.extensions); },
              "A file in the project");
          break;
        }
        default:
          changed = IMComponents::Row(param.name, [&] {
            ImGui::SetNextItemWidth(-FLT_MIN);
            switch (param.type) {
              case Type::Float: {
                float v = std::get<float>(value);
                const bool edited =
                    param.has_range ? _SliderFloat(param, v)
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
              default:
                return false;
            }
          });
      }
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
    char range[96];
    if (it->second->colour)
      std::snprintf(range, sizeof(range), "Over %s", preview_over_.c_str());
    else
      std::snprintf(range, sizeof(range), "%.3g to %.3g over %s",
                    it->second->min, it->second->max, preview_over_.c_str());
    IMComponents::Label(range, EditorColor::text_dim);
  }
}

void FieldGraphView::EditValue(uint32_t id, size_t index, bool input) {
  menu_ = Menu::Value;
  menu_node_ = id;
  menu_param_ = index;
  menu_input_ = input;
  PopupMenu::Open();
}

void FieldGraphView::AddNode(uint32_t type_id) {
  PCG::ProgramGraph::Node& node =
      PCG::NodeTypeDB::Instance().AddNode(graph_, type_id);
  node.gui_position = glm::vec2(menu_at_.x, menu_at_.y);
  if (options_.added)
    options_.added(node);
  ed::SetNodePosition(node.id, menu_at_);
  Edited();
}
