#include "im_components.h"

#include <functional>

#include <imgui_internal.h>
#include <implot.h>
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <unordered_map>
#include <utility>

#include "editor/editor_ui.h"
#include "editor/gui/styles/editor_styles.h"
#include "editor/gui/utils/asset_drag.h"
#include "editor/gui/utils/gui_utils.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/math/colour_space.h"
#include "engine/renderer/icons/icon_loader.h"

#include "engine/core/logger.h"

namespace IMComponents {

//=============================================================================
// FORMATTING FUNCTIONS
//=============================================================================
std::string _Format_Num(int32_t number) {
  std::string num_str = std::to_string(number);
  int32_t insert_position = num_str.length() - 3;

  while (insert_position > 0) {
    num_str.insert(insert_position, ",");
    insert_position -= 3;
  }

  return num_str;
}

std::string _Format_Num(uint32_t number) {
  std::string num_str = std::to_string(number);
  int32_t insert_position = num_str.length() - 3;

  while (insert_position > 0) {
    num_str.insert(insert_position, ",");
    insert_position -= 3;
  }

  return num_str;
}

std::string _Format_Num(float value, uint8_t precision = 2) {
  std::ostringstream oss;
  oss << std::fixed << std::setprecision(precision) << value;
  std::string result = oss.str();

  size_t decimal_pos = result.find('.');
  std::string integer_part = result.substr(0, decimal_pos);
  std::string fractional_part =
      (decimal_pos != std::string::npos) ? result.substr(decimal_pos) : "";

  int insert_pos = integer_part.length() - 3;
  while (insert_pos > 0) {
    integer_part.insert(insert_pos, ",");
    insert_pos -= 3;
  }

  return integer_part + fractional_part;
}

//=============================================================================
// HEADLINE
//=============================================================================
void Headline(std::string title, const char* icon, bool separator) {
  const float margin_top = 20.0f - ImGui::GetStyle().WindowPadding.y;
  const float margin_bottom = 3.0f;
  const float margin_sub_separator = 7.0f;

  ImGui::Dummy(ImVec2(0.0f, margin_top));
  {
    // ! Check if we actually need the if statement
    if (icon && icon[0] != '\0') {
      ImGui::Text("%s", icon);
      ImGui::SameLine();
    }
    ImGui::PushFont(EditorStyles::GetFonts().h3_bold);
    ImGui::Text("%s", title.c_str());
    ImGui::PopFont();
  }
  ImGui::Dummy(ImVec2(0.0f, margin_bottom));

  if (separator) {
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, margin_sub_separator));
  }
}

//=============================================================================
// TOOLTIP
//=============================================================================
void Tooltip(std::string tooltip) {
  if (!tooltip.empty() && ImGui::IsItemHovered()) {
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 0.8f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 6));

    ImGui::PushFont(EditorStyles::GetFonts().p);
    ImGui::SetTooltip("%s", tooltip.c_str());
    ImGui::PopFont();

    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
  }
}

//=============================================================================
// TOGGLE BUTTON
//=============================================================================
void ToggleButton(ImDrawList& draw_list, std::string text, bool& value,
                  std::string tooltip, ImVec2 position) {
  static const ImVec2 padding = ImVec2(8.0f, 8.0f);
  static const float rounding = 5.0f;
  ImFont* font = ImGui::GetFont();

  ImVec2 text_size =
      font->CalcTextSizeA(font->FontSize, FLT_MAX, -1.0f, text.c_str());
  ImVec2 button_size = text_size + padding * 2;
  ImVec2 p0 = position;
  ImVec2 p1 = position + button_size;

  bool hovered = ImGui::IsMouseHoveringRect(p0, p1);
  bool clicked = hovered && ImGui::IsMouseClicked(0);
  if (clicked)
    value = !value;

  // Draw background
  ImU32 bg_color =
      value ? EditorColor::accent : IM_COL32(0x40, 0x45, 0x4D, 0xFF);
  draw_list.AddRectFilled(p0, p1, bg_color, rounding);

  // Draw text
  draw_list.AddText(font, font->FontSize, p0 + padding, EditorColor::text,
                    text.c_str());
}

//=============================================================================
// TOOL BUTTON
//=============================================================================
bool ToolButton(const char* icon, bool selected, ImVec2 size, ImU32 color) {
  ImGui::PushID(icon);
  if (selected) {
    ImGui::PushStyleColor(ImGuiCol_Button, EditorColor::accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorColor::accent_hover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorColor::accent);
  }
  const bool clicked = ImGui::Button("##tool", size);
  if (selected)
    ImGui::PopStyleColor(3);

  const ImU32 fg = selected ? EditorColor::text_bright
                            : (color != 0 ? color : EditorColor::text);
  Glyph(*ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(),
        ImGui::GetItemRectSize(), icon, fg, ImGui::GetFont());

  ImGui::PopID();
  return clicked;
}

//=============================================================================
// ICON LABEL BUTTON
//=============================================================================
bool IconLabelButton(const char* icon, const char* label, ImVec2 size) {
  const ImGuiStyle& style = ImGui::GetStyle();
  const float slot = ImGui::GetFontSize();  // square icon slot
  const float gap = 6.0f;                   // icon to label
  const char* label_end = ImGui::FindRenderedTextEnd(label);
  const ImVec2 label_size = ImGui::CalcTextSize(label, label_end);

  const ImVec2 button_size = ImVec2(
      size.x > 0.0f ? size.x
                    : style.FramePadding.x * 2.0f + slot + gap + label_size.x,
      size.y > 0.0f ? size.y : ImGui::GetFrameHeight());

  ImGui::PushID(label);
  const bool clicked = ImGui::Button("##icon_label", button_size);
  ImGui::PopID();

  const ImVec2 min = ImGui::GetItemRectMin();
  const float height = ImGui::GetItemRectSize().y;
  const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
  ImDrawList* draw_list = ImGui::GetWindowDrawList();

  const float x = min.x + style.FramePadding.x;
  Glyph(*draw_list, ImVec2(x, min.y), ImVec2(slot, height), icon, color,
        ImGui::GetFont());
  draw_list->AddText(ImVec2(x + slot + gap,
                            std::floor(min.y + (height - label_size.y) * 0.5f)),
                     color, label, label_end);
  return clicked;
}

//=============================================================================
// BUTTONS
//=============================================================================
bool ButtonBig(std::string label, std::string _tooltip) {
  bool pressed = false;

  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 4.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, EditorSizes::control_radius);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        GUIUtils::Darken(EditorColor::accent, 0.3f));

  pressed = ImGui::Button(label.c_str());

  Tooltip(_tooltip);

  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();

  return pressed;
}

bool ButtonBig(std::string label, ImU32 color, std::string _tooltip) {
  bool pressed = false;

  ImGui::PushStyleColor(ImGuiCol_Button, color);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        GUIUtils::Lighten(color, 0.35f));

  pressed = ButtonBig(label, _tooltip);

  ImGui::PopStyleColor(2);

  return pressed;
}

//=============================================================================
// LABELS
//=============================================================================
void Label(std::string text) {
  ImGui::Text("%s", text.c_str());
}

void Label(std::string text, ImU32 color) {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::Text("%s", text.c_str());
  ImGui::PopStyleColor();
}

void Label(std::string text, ImFont* font) {
  ImGui::PushFont(font);
  ImGui::Text("%s", text.c_str());
  ImGui::PopFont();
}

void Label(std::string text, ImFont* font, ImU32 color) {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::PushFont(font);
  ImGui::Text("%s", text.c_str());
  ImGui::PopFont();
  ImGui::PopStyleColor();
}

void FlagLabel(std::string text, bool flag, bool bold) {
  ImFont* font = ImGui::GetFont();
  IMComponents::Label(text + ": ", font);
  ImGui::SameLine();
  IMComponents::Label(flag ? "Yes" : "No", flag ? IM_COL32(145, 255, 145, 200)
                                                : IM_COL32(255, 145, 145, 230));
}

void VectorLabel(std::string text, const glm::vec3& vector, bool bold) {
  ImFont* font = ImGui::GetFont();
  IMComponents::Label(text + ": ", font);
  ImGui::SameLine();
  IMComponents::Label(_Format_Num(vector.x) + "x ", EditorColor::axis_x);
  ImGui::SameLine();
  IMComponents::Label(_Format_Num(vector.y) + "y ", EditorColor::axis_y);
  ImGui::SameLine();
  IMComponents::Label(_Format_Num(vector.z) + "z ", EditorColor::axis_z);
}

//=============================================================================
// ICONS
//=============================================================================
void TryIcon(const char* icon, float y_padding) {
  if (icon && icon[0] != '\0') {
    float current_y = ImGui::GetCursorPosY();
    ImGui::SetCursorPosY(current_y + y_padding);
    ImGui::Text("%s", icon);
    ImGui::SetCursorPosY(current_y);
  }
}

void TryIcon(const char* icon, ImU32 color, float y_padding) {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  TryIcon(icon, y_padding);
  ImGui::PopStyleColor();
}

void Icon(ImDrawList& draw_list, const char* icon_id, const char* glyph,
          ImVec2 slot_min, ImVec2 slot_size, ImU32 color) {
  if (icon_id) {
    const float size = EditorSizes::s_icon_size;
    const ImVec2 min =
        ImVec2(std::floor(slot_min.x + (slot_size.x - size) * 0.5f),
               std::floor(slot_min.y + (slot_size.y - size) * 0.5f));
    draw_list.AddImage(IconLoader::ToImGuiTexture(icon_id), min,
                       min + ImVec2(size, size), ImVec2(0, 0), ImVec2(1, 1),
                       color);
  } else if (glyph) {
    Glyph(draw_list, slot_min, slot_size, glyph, color,
          EditorStyles::GetFonts().s);
  }
}

//=============================================================================
// INPUT WIDGETS
//=============================================================================
template <class Field>
static bool _Row(std::string label, Field field, const char* tooltip = "");

bool Input(std::string label, bool& value, const char* tooltip) {
  return _Row(
      std::move(label),
      [&] { return IMComponents::Checkbox("##value", &value); }, tooltip);
}

void Input(std::string label, int32_t& value, float speed,
           const char* tooltip) {
  _Row(
      std::move(label),
      [&] { return ImGui::DragInt("##value", &value, speed, 0, 0, "%d"); },
      tooltip);
}

void Input(std::string label, float& value, float speed, const char* tooltip) {
  _Row(
      std::move(label),
      [&] {
        return ImGui::DragFloat("##value", &value, speed, 0.0f, 0.0f, "%.2f");
      },
      tooltip);
}

// A row's label column: a third of the row, but wide enough that a label's
// words don't break as it wraps
static float _LabelWidth() {
  return std::max(0.3f * ImGui::GetContentRegionAvail().x,
                  6.5f * ImGui::GetFontSize());
}

// MarkOverride's state: for the next row, and what the last row's menu chose
static bool s_override = false;
static bool s_revert = false;

void MarkOverride(bool overridden) { s_override = overridden; }

bool RevertChosen() { return s_revert; }

// A property row's label at the cursor, `height` tall (its fields'); marked
// when an override, with its Revert menu
static void _RowLabel(const std::string& label, bool wrapped, float height,
                      const char* tooltip) {
  const bool overridden = std::exchange(s_override, false);
  s_revert = false;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  if (overridden) {
    // Unity's bar, in the margin left of the label
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(at.x - 6.0f, at.y), ImVec2(at.x - 4.0f, at.y + height),
        EditorColor::accent);
    ImGui::PushFont(EditorStyles::GetFonts().p_bold);
  }
  if (wrapped) {
    ImGui::TextWrapped("%s", label.c_str());
  } else {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label.c_str());
  }
  if (overridden)
    ImGui::PopFont();
  Tooltip(tooltip);
  if (!overridden)
    return;
  if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    ImGui::OpenPopup("##override");
  if (ImGui::BeginPopup("##override")) {
    s_revert = ImGui::MenuItem("Revert");
    ImGui::EndPopup();
  }
}

// A label and its field in two columns, as Input lays them out
template <class Field>
static bool _Row(std::string label, Field field, const char* tooltip) {
  label += ":";
  bool changed = false;
  ImGui::PushID(EditorUI::Get()->GenerateId());
  if (ImGui::BeginTable("##table", 2,
                        ImGuiTableFlags_SizingStretchProp |
                            ImGuiTableFlags_NoBordersInBody |
                            ImGuiTableFlags_NoSavedSettings)) {
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed,
                            _LabelWidth());
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableNextRow();

    ImGui::TableSetColumnIndex(0);
    _RowLabel(label, true, ImGui::GetFrameHeight(), tooltip);

    ImGui::TableSetColumnIndex(1);
    ImGui::PushItemWidth(-1);
    changed = field();
    Tooltip(tooltip);
    ImGui::PopItemWidth();

    ImGui::EndTable();
  }
  ImGui::PopID();
  return changed;
}

bool Slider(std::string label, float& value, float min, float max,
            const char* format, const char* tooltip) {
  return _Row(
      std::move(label),
      [&] { return ImGui::SliderFloat("##slider", &value, min, max, format); },
      tooltip);
}

bool Choice(std::string label, int& index, const char* const* names,
            int count, const char* tooltip) {
  return _Row(
      std::move(label),
      [&] { return ImGui::Combo("##choice", &index, names, count); }, tooltip);
}

bool Slider(std::string label, int& value, int min, int max,
            const char* tooltip) {
  return _Row(
      std::move(label),
      [&] {
        ImGui::SliderInt("##slider", &value, min, max);
        return ImGui::IsItemDeactivatedAfterEdit();
      },
      tooltip);
}

bool Drag(std::string label, float& value, float speed, float min, float max,
          const char* format, const char* tooltip) {
  return _Row(
      std::move(label),
      [&] {
        ImGui::DragFloat("##drag", &value, speed, min, max, format);
        return ImGui::IsItemDeactivatedAfterEdit();
      },
      tooltip);
}

bool DragRange(std::string label, float& low, float& high, float speed,
               float min, float max, const char* format, const char* tooltip) {
  return _Row(
      std::move(label),
      [&] {
        ImGui::DragFloatRange2("##range", &low, &high, speed, min, max, format);
        return ImGui::IsItemDeactivatedAfterEdit();
      },
      tooltip);
}

bool Row(std::string label, const std::function<bool()>& field,
         const char* tooltip) {
  return _Row(std::move(label), field, tooltip);
}

bool AssetField(std::string label, std::string& path, const AssetKind& kind,
                const std::function<std::vector<std::string>()>& list,
                const char* tooltip) {
  return _Row(std::move(label), [&] {
    bool changed = false;
    const float height = ImGui::GetFrameHeight();
    const float width = std::max(ImGui::GetContentRegionAvail().x, height);
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + width, min.y + height);
    // The picker: a square segment at the field's right end
    const ImVec2 picker_min(max.x - height, min.y);

    // The whole field is one item; a click anywhere opens the picker
    bool open = ImGui::InvisibleButton("##asset", ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool picker_hovered =
        hovered && ImGui::IsMouseHoveringRect(picker_min, max);
    bool dropping = false;
    if (ImGui::BeginDragDropTarget()) {
      dropping = AssetDrag::Peek(kind.extensions) != nullptr;
      if (const ImGuiPayload* dropped = AssetDrag::Accept(kind.extensions)) {
        path = AssetDrag::Path(*dropped);
        changed = true;
      }
      ImGui::EndDragDropTarget();
    }
    const bool picking = ImGui::IsPopupOpen("##assets");

    ImDrawList& draw_list = *ImGui::GetWindowDrawList();
    const float rounding = EditorSizes::control_radius;
    draw_list.AddRectFilled(min, max, EditorColor::surface_1, rounding);
    draw_list.AddRectFilled(
        picker_min, max,
        picker_hovered ? EditorColor::surface_5 : EditorColor::surface_3,
        rounding, ImDrawFlags_RoundCornersRight);
    draw_list.AddRect(min, max,
                      dropping || picking ? EditorColor::accent_border
                      : hovered           ? EditorColor::line_dim
                                          : EditorColor::line_strong,
                      rounding);

    // "None (<kind>)", or the kind's icon and the asset's name
    const ImVec2 padding = ImGui::GetStyle().FramePadding;
    ImVec2 at(min.x + padding.x, min.y + padding.y);
    ImGui::PushClipRect(min, ImVec2(picker_min.x - padding.x, max.y), true);
    if (path.empty()) {
      const std::string none = std::string("None (") + kind.name + ")";
      draw_list.AddText(at, EditorColor::text_dim, none.c_str());
    } else {
      if (kind.icon && kind.icon[0] != '\0') {
        draw_list.AddText(at, EditorColor::accent_border, kind.icon);
        at.x += ImGui::CalcTextSize(kind.icon).x + padding.x;
      }
      draw_list.AddText(at, EditorColor::text,
                        std::filesystem::path(path).stem().string().c_str());
    }
    ImGui::PopClipRect();
    const ImVec2 dot = ImGui::CalcTextSize(ICON_FA_CIRCLE_DOT);
    draw_list.AddText(ImVec2(picker_min.x + (height - dot.x) * 0.5f,
                             min.y + (height - dot.y) * 0.5f),
                      EditorColor::text, ICON_FA_CIRCLE_DOT);
    if (hovered && !picker_hovered && !path.empty())
      ImGui::SetTooltip("%s", path.c_str());

    // Listed when it opens, not every frame
    static std::vector<std::string> found;
    static std::array<char, 128> search;
    if (open) {
      found = list();
      search.fill('\0');
      ImGui::OpenPopup("##assets");
    }
    ImGui::SetNextWindowPos(ImVec2(min.x, max.y + 2.0f), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f),
                                        ImVec2(FLT_MAX, 300.0f));
    if (ImGui::BeginPopup("##assets")) {
      if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere();
      ImGui::SetNextItemWidth(-1.0f);
      ImGui::InputTextWithHint("##search", "Search", search.data(),
                               search.size());
      std::string needle = search.data();
      std::transform(needle.begin(), needle.end(), needle.begin(), ::tolower);
      if (ImGui::Selectable((std::string("None (") + kind.name + ")").c_str(),
                            path.empty())) {
        changed = !path.empty();
        path.clear();
      }
      for (const std::string& entry : found) {
        std::string lower = entry;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
        if (!needle.empty() && lower.find(needle) == std::string::npos)
          continue;
        if (ImGui::Selectable(entry.c_str(), entry == path)) {
          changed = entry != path;
          path = entry;
        }
      }
      if (found.empty())
        ImGui::TextDisabled("None in the project");
      ImGui::EndPopup();
    }
    return changed;
  }, tooltip);
}

bool Pick(std::string label, std::string& value,
          const std::function<std::vector<std::string>()>& list,
          const char* hint, const char* tooltip, const char* none,
          const char* empty) {
  return _Row(std::move(label), [&] {
    bool changed = false;
    const auto take = [&](const std::string& chosen) {
      changed = chosen != value;
      value = chosen;
    };
    // Listed when it opens, not every frame
    static std::vector<std::string> found;
    static std::array<char, 260> search;
    ImGui::SetNextItemWidth(-1.0f);
    const std::string preview =
        value.empty() ? (none ? none : hint) : value;
    if (!ImGui::BeginCombo("##pick", preview.c_str(),
                           ImGuiComboFlags_HeightLarge))
      return false;
    if (ImGui::IsWindowAppearing()) {
      found = list();
      search.fill('\0');
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputTextWithHint("##search", "Search, or type one + Enter",
                                 search.data(), search.size(),
                                 ImGuiInputTextFlags_EnterReturnsTrue) &&
        search[0] != '\0') {
      take(search.data());
      ImGui::CloseCurrentPopup();
    }
    std::string needle = search.data();
    std::transform(needle.begin(), needle.end(), needle.begin(), ::tolower);
    if (none && ImGui::Selectable(none, value.empty()))
      take("");
    for (const std::string& entry : found) {
      std::string lower = entry;
      std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
      if (!needle.empty() && lower.find(needle) == std::string::npos)
        continue;
      if (ImGui::Selectable(entry.c_str(), entry == value))
        take(entry);
    }
    if (found.empty()) {
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() +
                             ImGui::GetContentRegionAvail().x);
      ImGui::TextDisabled("%s", empty ? empty : "Nothing to list; type one");
      ImGui::PopTextWrapPos();
    }
    ImGui::EndCombo();
    return changed;
  }, tooltip);
}

bool HelpBox(const std::string& text, Message kind, const char* action) {
  const ImU32 colour = kind == Message::Error     ? EditorColor::console_error
                       : kind == Message::Warning ? EditorColor::warning
                                                  : EditorColor::accent;
  const char* icon = kind == Message::Error     ? ICON_FA_CIRCLE_XMARK
                     : kind == Message::Warning ? ICON_FA_TRIANGLE_EXCLAMATION
                                                : ICON_FA_CIRCLE_INFO;
  const ImVec2 padding(8.0f, 6.0f);
  const float width = ImGui::GetContentRegionAvail().x;
  const float left = ImGui::GetCursorPosX();
  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  // The panel goes under the text, drawn once the text's height is known
  draw_list.ChannelsSplit(2);
  draw_list.ChannelsSetCurrent(1);
  ImGui::BeginGroup();
  ImGui::Dummy(ImVec2(width, padding.y));
  ImGui::SetCursorPosX(left + padding.x);
  ImGui::PushStyleColor(ImGuiCol_Text, colour);
  ImGui::TextUnformatted(icon);
  ImGui::PopStyleColor();
  ImGui::SameLine();
  ImGui::PushTextWrapPos(left + width - padding.x);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  bool pressed = false;
  if (action) {
    ImGui::SetCursorPosX(left + padding.x);
    pressed = ImGui::SmallButton(action);
  }
  ImGui::Dummy(ImVec2(width, padding.y));
  ImGui::EndGroup();
  draw_list.ChannelsSetCurrent(0);
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max(min.x + width, ImGui::GetItemRectMax().y);
  const float rounding = EditorSizes::control_radius;
  draw_list.AddRectFilled(min, max, (colour & 0x00FFFFFFu) | (36u << 24),
                          rounding);
  draw_list.AddRect(min, max, (colour & 0x00FFFFFFu) | (140u << 24),
                    rounding);
  draw_list.ChannelsMerge();
  return pressed;
}

namespace {
// Each open BeginDisabledIf: whether it disabled, and why
std::vector<std::pair<bool, const char*>> disabled_groups;
}  // namespace

void BeginDisabledIf(bool disabled, const char* reason) {
  disabled_groups.emplace_back(disabled, reason);
  ImGui::BeginGroup();
  ImGui::BeginDisabled(disabled);
}

void EndDisabledIf() {
  const auto [disabled, reason] = disabled_groups.back();
  disabled_groups.pop_back();
  ImGui::EndDisabled();
  ImGui::EndGroup();
  if (disabled && reason && reason[0] != '\0' &&
      ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", reason);
}

bool InputText(std::string label, std::string& value, const char* hint,
               const char* tooltip) {
  return _Row(std::move(label), [&] {
    // One buffer per field, holding what is typed until it is left
    static std::unordered_map<ImGuiID, std::array<char, 260>> buffers;
    const ImGuiID id = ImGui::GetID("##text");
    std::array<char, 260>& buffer = buffers[id];
    if (ImGui::GetActiveID() != id)
      std::snprintf(buffer.data(), buffer.size(), "%s", value.c_str());
    ImGui::InputTextWithHint("##text", hint, buffer.data(), buffer.size());
    if (!ImGui::IsItemDeactivatedAfterEdit() || value == buffer.data())
      return false;
    value = buffer.data();
    return true;
  }, tooltip);
}

bool TextArea(std::string label, std::string& value, float height,
              const char* tooltip) {
  Label(label);
  if (*tooltip)
    Tooltip(tooltip);
  // One buffer per field, holding what is typed until it is left
  static std::unordered_map<ImGuiID, std::string> buffers;
  const std::string id = "##area" + label;
  std::string& buffer = buffers[ImGui::GetID(id.c_str())];
  if (ImGui::GetActiveID() != ImGui::GetID(id.c_str()))
    buffer = value;
  const auto resize = [](ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
      auto* text = static_cast<std::string*>(data->UserData);
      text->resize(static_cast<size_t>(data->BufTextLen));
      data->Buf = text->data();
    }
    return 0;
  };
  ImGui::InputTextMultiline(id.c_str(), buffer.data(), buffer.capacity() + 1,
                            ImVec2(-FLT_MIN, height),
                            ImGuiInputTextFlags_CallbackResize, resize,
                            &buffer);
  if (!ImGui::IsItemDeactivatedAfterEdit() || value == buffer)
    return false;
  value = buffer;
  return true;
}

void Input(std::string label, glm::vec3& value, float speed,
           const char* tooltip) {
  // EVALUATE
  const ImGuiStyle& style = ImGui::GetStyle();
  const float row_height = ImGui::GetFrameHeight();
  const float row_gap = 2.0f;
  const float strip_width = 3.0f;
  const float axis_gap = 6.0f;
  const float x_region_avail = ImGui::GetContentRegionAvail().x;
  const float label_width = std::floor(x_region_avail * 0.3f);
  const float axis_width = std::floor(ImGui::CalcTextSize("X").x + axis_gap);
  const float field_width =
      std::floor(ImMax(x_region_avail - label_width - axis_width, 40.0f));

  const char* axis_names[3] = {"X", "Y", "Z"};
  const ImU32 axis_colors[3] = {EditorColor::axis_x, EditorColor::axis_y,
                                EditorColor::axis_z};
  float* components[3] = {&value.x, &value.y, &value.z};

  ImGui::PushID(EditorUI::Get()->GenerateId());
  ImDrawList* draw_list = ImGui::GetWindowDrawList();
  const ImVec2 cursor = ImGui::GetCursorScreenPos();
  const ImVec2 origin = ImVec2(std::floor(cursor.x), std::floor(cursor.y));

  // LABEL
  _RowLabel(label, false, 3.0f * row_height + 2.0f * row_gap, tooltip);

  for (int i = 0; i < 3; ++i) {
    const float y = origin.y + i * (row_height + row_gap);
    const ImVec2 axis_min = ImVec2(origin.x + label_width, y);
    ImGui::PushID(i);

    // AXIS LETTER (right-aligned, click resets component)
    ImGui::SetCursorScreenPos(axis_min);
    if (ImGui::InvisibleButton("##reset", ImVec2(axis_width, row_height)))
      *components[i] = 0.0f;
    const ImVec2 letter_size = ImGui::CalcTextSize(axis_names[i]);
    draw_list->AddText(
        ImVec2(axis_min.x + axis_width - axis_gap - letter_size.x,
               y + (row_height - letter_size.y) * 0.5f),
        axis_colors[i], axis_names[i]);

    // FIELD
    ImGui::SetCursorScreenPos(ImVec2(axis_min.x + axis_width, y));
    ImGui::SetNextItemWidth(field_width);
    ImGui::DragFloat("##value", components[i], speed, 0.0f, 0.0f, "%.2f");

    // LEFT STRIP over the field's left edge
    const ImVec2 field_min = ImGui::GetItemRectMin();
    const ImVec2 field_max = ImGui::GetItemRectMax();

    // OUTLINE
    draw_list->AddRect(field_min, field_max, EditorColor::line_subtle,
                       style.FrameRounding, 0, 1.0f);

    // LEFT STRIP over the field's left edge
    draw_list->AddRectFilled(
        field_min, ImVec2(field_min.x + strip_width, field_max.y),
        axis_colors[i], style.FrameRounding, ImDrawFlags_RoundCornersLeft);
    ImGui::PopID();
  }

  // EXIT: move below the three rows
  ImGui::SetCursorScreenPos(
      ImVec2(origin.x, origin.y + 3.0f * row_height + 2.0f * row_gap));
  ImGui::Dummy(ImVec2(0.0f, 2.0f));
  ImGui::PopID();
}

//=============================================================================
// INDICATOR LABELS
//=============================================================================
void IndicatorLabel(std::string label, std::string value,
                    std::string additional) {
  ImGui::Text("%s", label.c_str());
  ImGui::SameLine();
  ImGui::Text("%s", value.c_str());
  if (!additional.empty()) {
    ImGui::SameLine();
    ImGui::Text("%s", additional.c_str());
  }
}

void IndicatorLabel(std::string label, int32_t value, std::string additional) {
  std::string text = _Format_Num(value);
  IndicatorLabel(label, text, additional);
}

void IndicatorLabel(std::string label, uint32_t value, std::string additional) {
  std::string text = _Format_Num(value);
  IndicatorLabel(label, text, additional);
}

void IndicatorLabel(std::string label, float value, std::string additional) {
  char buffer[32];
  snprintf(buffer, sizeof(buffer), "%.0f", value);
  IndicatorLabel(label, buffer, additional);
}

void IndicatorLabel(std::string label, double value, std::string additional) {
  char buffer[32];
  snprintf(buffer, sizeof(buffer), "%.0f", value);
  IndicatorLabel(label, buffer, additional);
}

//=============================================================================
// EXTENDABLE SETTINGS
//=============================================================================
bool ExtendableSettings(std::string label, bool& value, const char* icon) {
  ImVec2 cursor = ImGui::GetCursorPos();
  std::string id = EditorUI::Get()->GenerateIdString();
  IMComponents::Checkbox(id.c_str(), &value);

  cursor.x += 35.0f;
  ImGui::SetCursorPos(cursor);
  if (icon && icon[0] != '\0') {
    ImGui::Text("%s", icon);
  }

  cursor.x += 45.0f;
  ImGui::SetCursorPos(cursor);
  bool extended = ImGui::CollapsingHeader(label.c_str());

  if (extended)
    ImGui::SetCursorPos(ImGui::GetCursorPos() + ImVec2(0.0f, 16.0f));

  return extended;
}

//=============================================================================
// HEADER
//=============================================================================
bool Header(std::string label) {
  return ImGui::CollapsingHeader(label.c_str());
}

//=============================================================================
// COLOR PICKER
//=============================================================================
bool ColorPicker(std::string label, glm::vec4& value, const char* tooltip,
                 bool linear) {
  return _Row(
      std::move(label),
      [&] {
        glm::vec4 shown = linear ? Math::LinearToSRGB(value) : value;
        if (!ImGui::ColorEdit4("##colour", &shown.x,
                               ImGuiColorEditFlags_AlphaBar |
                                   ImGuiColorEditFlags_AlphaPreviewHalf |
                                   ImGuiColorEditFlags_Float))
          return false;
        value = linear ? Math::SRGBToLinear(shown) : shown;
        return true;
      },
      tooltip);
}

bool ColorPicker(std::string label, glm::vec3& value, const char* tooltip) {
  bool applied = false;
  static glm::vec3* opened_for = nullptr;
  static glm::vec3 initial_color;

  label += ":";
  ImU32 color = IM_COL32(static_cast<unsigned char>(value.r * 255.0f),
                         static_cast<unsigned char>(value.g * 255.0f),
                         static_cast<unsigned char>(value.b * 255.0f), 255);

  ImGui::PushID(EditorUI::Get()->GenerateId());
  if (ImGui::BeginTable("##table", 2,
                        ImGuiTableFlags_SizingStretchProp |
                            ImGuiTableFlags_NoBordersInBody |
                            ImGuiTableFlags_NoSavedSettings)) {
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed,
                            _LabelWidth());
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableNextRow();

    ImGui::TableSetColumnIndex(0);
    _RowLabel(label, true, ImGui::GetFrameHeight(), tooltip);

    ImGui::TableSetColumnIndex(1);
    if (ImGui::Button("Pick Color")) {
      opened_for = &value;
      initial_color = value;
    }

    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 5.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, color);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, color);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, color);
    std::string id = EditorUI::Get()->GenerateIdString();
    ImGui::Button(id.c_str(), ImVec2(-1.0f, 0.0f));
    ImGui::PopStyleColor(3);

    ImGui::EndTable();
  }
  ImGui::PopID();

  if (opened_for == &value) {
    ImGui::OpenPopup("Color Picker");
    ImGui::SetNextWindowPos(ImGui::GetCursorScreenPos());
  }

  if (ImGui::BeginPopup("Color Picker", ImGuiWindowFlags_NoMove)) {
    ImGui::Text("%s", ICON_FA_PALETTE);
    ImGui::SameLine();
    ImGui::Text(" Pick Color");

    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 6.0f));

    std::string id = EditorUI::Get()->GenerateIdString();
    float values[3] = {value.r, value.g, value.b};
    ImGui::PushItemWidth(140);
    ImGui::ColorPicker3(id.c_str(), values, ImGuiColorEditFlags_NoSidePreview);
    ImGui::PopItemWidth();
    value = glm::vec3(values[0], values[1], values[2]);

    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    if (ButtonBig(ICON_FA_XMARK " Cancel")) {
      ImGui::CloseCurrentPopup();
      opened_for = nullptr;
      value = initial_color;
    }
    ImGui::SameLine();
    if (ButtonBig(ICON_FA_CHECK " Apply")) {
      ImGui::CloseCurrentPopup();
      opened_for = nullptr;
      applied = true;
    }

    ImGui::EndPopup();
  }
  return applied;
}

//=============================================================================
// SPARKLINE GRAPH
//=============================================================================
void SparklineGraph(const char* id, const float* values, int32_t count,
                    float min_v, float max_v, int32_t offset,
                    const ImVec4& color, const ImVec2& size) {
  ImPlot::PushStyleVar(ImPlotStyleVar_PlotPadding, ImVec2(0, 0));
  if (ImPlot::BeginPlot(id, size, ImPlotFlags_CanvasOnly)) {
    ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoDecorations,
                      ImPlotAxisFlags_NoDecorations);
    ImPlot::SetupAxesLimits(0, count - 1, min_v, max_v, ImGuiCond_Always);
    ImPlot::SetNextLineStyle(color);
    ImPlot::SetNextFillStyle(color, 0.25);
    ImPlot::PlotLine(id, values, count, 1, 0, ImPlotLineFlags_Shaded, offset);
    ImPlot::EndPlot();
  }
  ImPlot::PopStyleVar();
}

//=============================================================================
// CLIPPED CHILD
//=============================================================================
void BeginClippedChild(const char* id, ImVec2 size, ImVec2 position) {
  ImGui::SetCursorScreenPos(position);
  ImGui::PushClipRect(position, position + size, true);
  ImGui::BeginChild(id, size);
}

void EndClippedChild() {
  ImGui::EndChild();
  ImGui::PopClipRect();
}

//=============================================================================
// CARET (EXPANSION ARROW)
//=============================================================================
bool Caret(bool& opened, ImDrawList& draw_list, ImVec2 position, ImVec2 offset,
           ImU32 color, ImU32 hovered_color) {
  float circle_radius = 9.0f;
  ImVec2 circle_position = ImVec2(position.x + circle_radius + offset.x,
                                  position.y + circle_radius * 0.5f + offset.y);
  const ImVec2 mouse_position = ImGui::GetMousePos();

  float circle_distance = (mouse_position.x - circle_position.x) *
                              (mouse_position.x - circle_position.x) +
                          (mouse_position.y - circle_position.y) *
                              (mouse_position.y - circle_position.y);

  bool circle_hovered = circle_distance <= (circle_radius * circle_radius);
  bool circle_clicked = ImGui::IsMouseClicked(0) && circle_hovered;

  ImU32 circle_color = circle_hovered ? hovered_color : color;

  draw_list.AddCircleFilled(circle_position, circle_radius, circle_color);

  const char* icon = opened ? ICON_FA_CARET_DOWN : ICON_FA_CARET_RIGHT;
  draw_list.AddText(position, EditorColor::text, icon);

  if (circle_clicked)
    opened = !opened;

  return circle_clicked;
}

//=============================================================================
// ICON BUTTON
//=============================================================================
bool IconButton(const char* icon, ImDrawList& draw_list, ImVec2 position,
                ImVec2 offset, ImU32 color, ImU32 hovered_color) {
  float circle_radius = 9.0f;
  ImVec2 circle_position = ImVec2(position.x + circle_radius + offset.x,
                                  position.y + circle_radius * 0.5f + offset.y);
  const ImVec2 mouse_position = ImGui::GetMousePos();

  float circle_distance = (mouse_position.x - circle_position.x) *
                              (mouse_position.x - circle_position.x) +
                          (mouse_position.y - circle_position.y) *
                              (mouse_position.y - circle_position.y);

  bool circle_hovered = circle_distance <= (circle_radius * circle_radius);
  bool circle_clicked = ImGui::IsMouseClicked(0) && circle_hovered;

  ImU32 circle_color = circle_hovered ? hovered_color : color;

  draw_list.AddCircleFilled(circle_position, circle_radius, circle_color);
  draw_list.AddText(position, EditorColor::text, icon);

  return circle_clicked;
}

//=============================================================================
// LOADING BUFFER (SPINNER)
//=============================================================================
void LoadingBuffer(ImDrawList& draw_list, ImVec2 position, float radius,
                   int thickness, const ImU32& color) {
  ImGuiContext& context = *ImGui::GetCurrentContext();

  ImVec2 size(radius * 2, radius * 2);
  const ImRect bb(position, ImVec2(position.x + size.x, position.y + size.y));
  ImGui::ItemSize(bb);
  ImGui::ItemAdd(bb, EditorUI::Get()->GenerateId());

  draw_list.PathClear();

  int n_segments = 30;
  const int start = abs(ImSin(context.Time * 1.8f) * (n_segments - 5));
  const float a_min = IM_PI * 2.0f * ((float)start) / (float)n_segments;
  const float a_max =
      IM_PI * 2.0f * ((float)n_segments - 3) / (float)n_segments;
  const ImVec2 center = ImVec2(position.x + radius, position.y + radius);

  for (int i = 0; i < n_segments; i++) {
    const float a = a_min + ((float)i / (float)n_segments) * (a_max - a_min);
    draw_list.PathLineTo(
        ImVec2(center.x + ImCos(a + context.Time * 8) * radius,
               center.y + ImSin(a + context.Time * 8) * radius));
  }

  draw_list.PathStroke(color, false, thickness);
}

void Glyph(ImDrawList& draw_list, ImVec2 slot_min, ImVec2 slot_size,
           const char* glyph, ImU32 color, ImFont* font) {
  if (!font)
    font = ImGui::GetFont();

  const ImVec2 center =
      ImVec2(slot_min.x + slot_size.x * 0.5f, slot_min.y + slot_size.y * 0.5f);

  // Center on the visible ink, not the advance box: icons often have
  // uneven side bearings and a vertical offset from the font merge
  unsigned int codepoint = 0;
  ImTextCharFromUtf8(&codepoint, glyph, nullptr);
  ImVec2 pos;
  if (const ImFontGlyph* g = font->FindGlyph(static_cast<ImWchar>(codepoint))) {
    pos = ImVec2(center.x - (g->X0 + g->X1) * 0.5f,
                 center.y - (g->Y0 + g->Y1) * 0.5f);
  } else {
    const ImVec2 size =
        font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, glyph);
    pos = ImVec2(center.x - size.x * 0.5f, center.y - size.y * 0.5f);
  }

  draw_list.AddText(font, font->FontSize,
                    ImVec2(std::floor(pos.x), std::floor(pos.y)), color, glyph);
}

bool GlyphButton(ImDrawList& draw_list, const char* id, const char* glyph,
                 ImVec2 pos, ImVec2 size, ImU32 color, const char* tooltip) {
  ImGui::SetCursorScreenPos(pos);
  const bool clicked = ImGui::InvisibleButton(id, size);
  if (ImGui::IsItemHovered()) {
    if (tooltip)
      Tooltip(tooltip);
    draw_list.AddRectFilled(pos, pos + size, EditorColor::hover_overlay,
                            EditorSizes::control_radius);
  }
  Glyph(draw_list, pos, size, glyph, color, EditorStyles::GetFonts().s);
  return clicked;
}

bool SearchField(ImDrawList& draw_list, const char* id, char* buffer,
                 size_t buffer_size, ImVec2 position, ImVec2 size,
                 const char* hint, float attached_width) {
  const float radius = EditorSizes::control_radius;
  const float icon_width = size.y;
  const ImVec2 p1 = position + size;
  const bool attached = attached_width > 0.0f;

  // Rounded field, magnifier inside on the left
  draw_list.AddRectFilled(
      position, p1, EditorColor::surface_1, radius,
      attached ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersAll);
  Glyph(draw_list, position, ImVec2(icon_width, size.y),
        ICON_FA_MAGNIFYING_GLASS, EditorColor::text_dim,
        EditorStyles::GetFonts().s);

  ImFont* font = EditorStyles::GetFonts().s;
  ImGui::SetCursorScreenPos(ImVec2(position.x + icon_width, position.y));
  ImGui::PushFont(font);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(0.0f, (size.y - font->FontSize) * 0.5f));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(
      ImGuiCol_TextDisabled,
      ImGui::ColorConvertU32ToFloat4(EditorColor::text_placeholder));
  ImGui::SetNextItemWidth(size.x - icon_width);
  const bool changed =
      ImGui::InputTextWithHint(id, hint, buffer, static_cast<int>(buffer_size));
  ImGui::PopStyleColor(4);
  ImGui::PopStyleVar(2);
  ImGui::PopFont();

  // One outline around the button and field. Same tone as the button fill,
  // so the button reads as part of the outline
  draw_list.AddRect(ImVec2(position.x - attached_width, position.y), p1,
                    EditorColor::line_subtle, radius, 0, 1.0f);
  return changed;
}

bool DropdownButton(ImDrawList& draw_list, const char* id, const char* icon,
                    ImVec2 position, float height, bool chevron,
                    float fixed_width, ImDrawFlags corners) {
  ImFont* small = EditorStyles::GetFonts().s;
  const float pad = 8.0f;
  const float icon_w = icon ? ImGui::CalcTextSize(icon).x : 0.0f;
  const float chevron_w = chevron
                              ? small
                                    ->CalcTextSizeA(small->FontSize, FLT_MAX,
                                                    0.0f, ICON_FA_CHEVRON_DOWN)
                                    .x
                              : 0.0f;
  const float gap = (icon && chevron) ? 6.0f : 0.0f;
  const float content_w = icon_w + gap + chevron_w;
  const float width = fixed_width > 0.0f  ? fixed_width
                      : (icon || chevron) ? pad * 2.0f + content_w
                                          : height;

  ImGui::SetCursorScreenPos(position);
  ImGui::InvisibleButton(id, ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();

  const ImVec2 p1 = position + ImVec2(width, height);
  draw_list.AddRectFilled(
      position, p1, hovered ? EditorColor::surface_5 : EditorColor::surface_4,
      EditorSizes::control_radius, corners);

  float x = position.x + std::floor((width - content_w) * 0.5f);
  if (icon) {
    Glyph(draw_list, ImVec2(x, position.y), ImVec2(icon_w, height), icon,
          EditorColor::text);
    x += icon_w + gap;
  }
  if (chevron)
    Glyph(draw_list, ImVec2(x, position.y), ImVec2(chevron_w, height),
          ICON_FA_CHEVRON_DOWN, EditorColor::text, small);
  return clicked;
}

bool IconDropdownButton(ImDrawList& draw_list, const char* id,
                        const char* icon_id, ImVec2 position, float height,
                        bool chevron) {
  ImFont* small = EditorStyles::GetFonts().s;
  const float pad = 8.0f;
  const float icon_size = height - 7.0f;  // 16px at 26px controls
  const float chevron_w = chevron
                              ? small
                                    ->CalcTextSizeA(small->FontSize, FLT_MAX,
                                                    0.0f, ICON_FA_CHEVRON_DOWN)
                                    .x
                              : 0.0f;
  const float gap = chevron ? 6.0f : 0.0f;
  const float width = pad * 2 + icon_size + gap + chevron_w;

  ImGui::SetCursorScreenPos(position);
  ImGui::InvisibleButton(id, ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();

  const ImVec2 p1 = position + ImVec2(width, height);
  draw_list.AddRectFilled(
      position, p1, hovered ? EditorColor::surface_5 : EditorColor::surface_4,
      EditorSizes::control_radius);

  // Draw outline
  draw_list.AddRect(position, p1, EditorColor::line_strong,
                    EditorSizes::control_radius, 0, 1.0f);

  const ImVec2 icon_min =
      ImVec2(position.x + pad, position.y + (height - icon_size) * 0.5f);
  draw_list.AddImage(IconLoader::ToImGuiTexture(icon_id), icon_min,
                     icon_min + ImVec2(icon_size, icon_size), ImVec2(0, 0),
                     ImVec2(1, 1), EditorColor::text);

  if (chevron)
    Glyph(draw_list, ImVec2(icon_min.x + icon_size + gap, position.y),
          ImVec2(chevron_w, height), ICON_FA_CHEVRON_DOWN, EditorColor::text,
          small);
  return clicked;
}

void SectionTitle(const char* title, float gap_before) {
  if (ImGui::GetCursorPosY() > ImGui::GetStyle().WindowPadding.y + 1.0f)
    ImGui::Dummy(ImVec2(0.0f, gap_before - ImGui::GetStyle().ItemSpacing.y));
  ImGui::PushFont(EditorStyles::GetFonts().p_bold);
  ImGui::TextUnformatted(title);
  ImGui::PopFont();
}

bool Foldout(const char* label, bool default_open) {
  ImGuiStorage* storage = ImGui::GetStateStorage();
  const ImGuiID id = ImGui::GetID(label);
  bool open = storage->GetBool(id, default_open);

  ImFont* font = EditorStyles::GetFonts().h4_bold;
  const float chevron = 12.0f;
  const float height = font->FontSize + 8.0f;
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const ImVec2 size(std::max(ImGui::GetContentRegionAvail().x, 1.0f), height);
  if (ImGui::InvisibleButton(label, size)) {
    open = !open;
    storage->SetBool(id, open);
  }

  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  if (ImGui::IsItemHovered())
    draw_list.AddRectFilled(pos, pos + size, EditorColor::hover_overlay,
                            EditorSizes::control_radius);
  Glyph(draw_list, pos, ImVec2(chevron, height),
        open ? ICON_FA_CHEVRON_DOWN : ICON_FA_CHEVRON_RIGHT,
        EditorColor::chevron, EditorStyles::GetFonts().s);
  draw_list.AddText(font, font->FontSize,
                    ImVec2(pos.x + chevron + 6.0f,
                           pos.y + (height - font->FontSize) * 0.5f),
                    EditorColor::text, label,
                    ImGui::FindRenderedTextEnd(label));
  return open;
}

bool Foldout(const char* label, bool* enabled, bool default_open) {
  ImGuiStorage* storage = ImGui::GetStateStorage();
  const ImGuiID id = ImGui::GetID(label);
  bool open = storage->GetBool(id, default_open);

  ImFont* font = EditorStyles::GetFonts().h4_bold;
  const float chevron = 12.0f;
  const float height = font->FontSize + 8.0f;
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const ImVec2 size(std::max(ImGui::GetContentRegionAvail().x, 1.0f), height);
  const bool row_hovered =
      ImGui::IsMouseHoveringRect(pos, pos + size) && ImGui::IsWindowHovered();
  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  if (row_hovered)
    draw_list.AddRectFilled(pos, pos + size, EditorColor::hover_overlay,
                            EditorSizes::control_radius);

  // The chevron and the label toggle it; the checkbox between them doesn't
  ImGui::PushID(label);
  bool toggled = ImGui::InvisibleButton("##chevron", ImVec2(chevron + 6.0f, height));
  ImGui::SameLine(0.0f, 0.0f);
  const float frame = ImGui::GetFrameHeight();
  ImGui::SetCursorScreenPos(
      ImVec2(ImGui::GetCursorScreenPos().x, pos.y + (height - frame) * 0.5f));
  Checkbox("##enabled", enabled);
  ImGui::SameLine(0.0f, 6.0f);
  const float text_x = ImGui::GetCursorScreenPos().x;
  ImGui::SetCursorScreenPos(ImVec2(text_x, pos.y));
  toggled |= ImGui::InvisibleButton(
      "##label", ImVec2(std::max(pos.x + size.x - text_x, 1.0f), height));
  ImGui::PopID();
  if (toggled) {
    open = !open;
    storage->SetBool(id, open);
  }

  Glyph(draw_list, pos, ImVec2(chevron, height),
        open ? ICON_FA_CHEVRON_DOWN : ICON_FA_CHEVRON_RIGHT,
        EditorColor::chevron, EditorStyles::GetFonts().s);
  draw_list.AddText(font, font->FontSize,
                    ImVec2(text_x, pos.y + (height - font->FontSize) * 0.5f),
                    *enabled ? EditorColor::text : EditorColor::text_disabled,
                    label, ImGui::FindRenderedTextEnd(label));
  return open;
}

void KeyValue(const char* key, const std::string& value, ImU32 value_color) {
  ImGui::TextUnformatted(key);
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::TextUnformatted(": ");
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_Text,
                        ImGui::ColorConvertU32ToFloat4(value_color));
  ImGui::TextUnformatted(value.c_str());
  ImGui::PopStyleColor();
}

//=============================================================================
// CHECKBOX
//=============================================================================
bool Checkbox(const char* label, bool* value) {
  ImGuiWindow* window = ImGui::GetCurrentWindow();
  if (window->SkipItems)
    return false;

  const ImGuiStyle& style = ImGui::GetStyle();
  const ImGuiID id = window->GetID(label);
  const ImVec2 label_size = ImGui::CalcTextSize(label, nullptr, true);
  const float frame = ImGui::GetFrameHeight();
  const float square = ImMin(EditorSizes::checkbox_size, frame);
  const ImVec2 pos = window->DC.CursorPos;

  const ImRect total_bb(
      pos, pos + ImVec2(square + (label_size.x > 0.0f
                                      ? style.ItemInnerSpacing.x + label_size.x
                                      : 0.0f),
                        frame));

  ImGui::ItemSize(total_bb, style.FramePadding.y);
  if (!ImGui::ItemAdd(total_bb, id))
    return false;

  bool hovered = false;
  bool held = false;
  const bool pressed = ImGui::ButtonBehavior(total_bb, id, &hovered, &held);
  if (pressed) {
    *value = !*value;
    ImGui::MarkItemEdited(id);
  }

  ImDrawList* draw_list = window->DrawList;
  const ImVec2 box_min =
      ImVec2(pos.x, std::floor(pos.y + (frame - square) * 0.5f));
  const ImVec2 box_max = box_min + ImVec2(square, square);
  const float rounding = EditorSizes::control_radius;

  if (*value) {
    // ON: accent fill, no border, white check
    draw_list->AddRectFilled(
        box_min, box_max,
        hovered ? EditorColor::accent_hover : EditorColor::accent, rounding);

    // Check size
    const float pad = ImMax(1.0f, std::floor(square * 0.28f));
    ImGui::RenderCheckMark(draw_list, box_min + ImVec2(pad, pad),
                           EditorColor::text_bright, square - pad * 2.0f);
  } else {
    // OFF: dark fill with a subtle border
    draw_list->AddRectFilled(
        box_min, box_max,
        hovered ? EditorColor::surface_4 : EditorColor::surface_1, rounding);
  }

  if (label_size.x > 0.0f)
    ImGui::RenderText(ImVec2(box_max.x + style.ItemInnerSpacing.x,
                             pos.y + style.FramePadding.y),
                      label);
  return pressed;
}

void BeginOverlay() {
  ImDrawList* draw_list = ImGui::GetWindowDrawList();
  draw_list->ChannelsSplit(2);
  draw_list->ChannelsSetCurrent(1);  // content in front
  ImGui::BeginGroup();
}

void EndOverlay(ImVec2 padding) {
  ImGui::EndGroup();
  ImDrawList* draw_list = ImGui::GetWindowDrawList();
  draw_list->ChannelsSetCurrent(0);  // background behind, sized to content
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  draw_list->AddRectFilled(ImVec2(min.x - padding.x, min.y - padding.y),
                           ImVec2(max.x + padding.x, max.y + padding.y),
                           EditorColor::overlay_bg,
                           EditorSizes::overlay_radius);
  draw_list->ChannelsMerge();
}

//=============================================================================
// COUNT BADGE
//=============================================================================
namespace {
void FormatCount(char* buffer, size_t size, uint32_t count) {
  if (count > 99)
    std::snprintf(buffer, size, "99+");
  else
    std::snprintf(buffer, size, "%u", count);
}
}  // namespace

ImVec2 CountBadgeSize(uint32_t count) {
  if (count == 0)
    return ImVec2(0.0f, 0.0f);
  char text[8];
  FormatCount(text, sizeof(text), count);
  ImFont* font = EditorStyles::GetFonts().s;
  const ImVec2 ts = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text);
  return ImVec2(std::floor(std::max(ts.x + 8.0f, 16.0f)), 16.0f);
}

void CountBadge(ImDrawList& draw_list, uint32_t count, ImVec2 pos) {
  if (count == 0)
    return;
  char text[8];
  FormatCount(text, sizeof(text), count);
  ImFont* font = EditorStyles::GetFonts().s;
  const ImVec2 size = CountBadgeSize(count);
  const ImVec2 min = ImVec2(std::floor(pos.x), std::floor(pos.y));

  draw_list.AddRectFilled(min, min + size, EditorColor::error, size.y * 0.5f);
  const ImVec2 ts = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text);
  draw_list.AddText(font, font->FontSize,
                    ImVec2(std::floor(min.x + (size.x - ts.x) * 0.5f),
                           std::floor(min.y + (size.y - ts.y) * 0.5f)),
                    EditorColor::text_bright, text);
}

//=============================================================================
// CENTERED
//=============================================================================
void BeginCentered(const char* id) {
  ImGui::PushID(id);
  const float width =
      ImGui::GetStateStorage()->GetFloat(ImGui::GetID("##width"), 0.0f);
  const float offset =
      std::max(0.0f, (ImGui::GetContentRegionAvail().x - width) * 0.5f);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::floor(offset));
  ImGui::BeginGroup();
}

void EndCentered() {
  ImGui::EndGroup();
  ImGui::GetStateStorage()->SetFloat(ImGui::GetID("##width"),
                                     ImGui::GetItemRectSize().x);
  ImGui::PopID();
}

//=============================================================================
// VERTICAL DIVIDER
//=============================================================================
void VerticalDivider(float height_ratio) {
  const float height = ImGui::GetFrameHeight();
  const ImVec2 pos = ImGui::GetCursorScreenPos();

  const float x = std::floor(pos.x) + 0.5f;  // No horizontal offset
  const float inset = std::floor(height * (1.0f - height_ratio) * 0.5f);

  ImGui::GetWindowDrawList()->AddLine(ImVec2(x, pos.y + inset),
                                      ImVec2(x, pos.y + height - inset),
                                      EditorColor::line_strong, 1.0f);

  ImGui::Dummy(ImVec2(0.0f, height));
}

//=============================================================================
// TOOL POPUPS
//=============================================================================
namespace {

// Tooltip for disabled roadmap rows (disabled items need AllowWhenDisabled)
void NotImplementedTooltip(bool enabled) {
  if (!enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    Tooltip("Not implemented yet");
}

}  // namespace

bool SplitToolButton(const char* icon, bool* toggle, const char* popup_id,
                     ImVec2 size, const char* tooltip) {
  const float row_h = ImGui::GetFrameHeight();
  bool changed = false;
  bool open_popup = false;

  ImGui::PushID(popup_id);

  // Icon: toggles, or opens the popup when there's nothing to toggle
  if (ToolButton(icon, toggle && *toggle, size)) {
    if (toggle) {
      *toggle = !*toggle;
      changed = true;
    } else {
      open_popup = true;
    }
  }
  if (tooltip)
    Tooltip(tooltip);

  // Chevron: always opens the popup
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::PushFont(EditorStyles::GetFonts().s);
  if (ToolButton(ICON_FA_CHEVRON_DOWN, false, ImVec2(16.0f, row_h),
                 EditorColor::chevron))
    open_popup = true;
  ImGui::PopFont();

  // Remember where the popup should appear (under the chevron's right edge)
  ImGuiStorage* storage = ImGui::GetStateStorage();
  storage->SetFloat(ImGui::GetID("##anchor_x"), ImGui::GetItemRectMax().x);
  storage->SetFloat(ImGui::GetID("##anchor_y"),
                    ImGui::GetItemRectMax().y + 6.0f);

  ImGui::PopID();

  // Outside the PushID, so the id matches the caller's BeginToolPopup
  if (open_popup)
    ImGui::OpenPopup(popup_id);
  return changed;
}

bool BeginToolPopup(const char* popup_id) {
  ImGui::PushID(popup_id);
  ImGuiStorage* storage = ImGui::GetStateStorage();
  const ImVec2 anchor = ImVec2(storage->GetFloat(ImGui::GetID("##anchor_x")),
                               storage->GetFloat(ImGui::GetID("##anchor_y")));
  ImGui::PopID();

  ImGui::SetNextWindowPos(anchor, ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(220.0f, 0.0f),
                                      ImVec2(FLT_MAX, FLT_MAX));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
  const bool open = ImGui::BeginPopup(popup_id);
  ImGui::PopStyleVar();  // read by BeginPopup

  if (open) {
    // Normal-sized controls inside, whatever the overlay pushed around us
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,
                        EditorSizes::control_radius);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 6.0f));
  }
  return open;
}

void EndToolPopup() {
  ImGui::PopStyleVar(3);
  ImGui::EndPopup();
}

void PopupSection(const char* title) {
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float right = start.x + ImGui::GetContentRegionAvail().x;

  ImGui::PushStyleColor(ImGuiCol_Text, EditorColor::text_dim);
  ImGui::TextUnformatted(title);
  ImGui::PopStyleColor();

  // Line from the end of the title to the right edge, centered on the text
  const ImVec2 text_min = ImGui::GetItemRectMin();
  const ImVec2 text_max = ImGui::GetItemRectMax();
  const float y = std::floor((text_min.y + text_max.y) * 0.5f) + 0.5f;
  ImGui::GetWindowDrawList()->AddLine(ImVec2(text_max.x + 8.0f, y),
                                      ImVec2(right, y),
                                      EditorColor::line_subtle, 1.0f);
}

bool PopupCheckbox(const char* label, bool* value, bool enabled) {
  ImGui::BeginDisabled(!enabled);
  const bool changed = Checkbox(label, value);
  ImGui::EndDisabled();
  NotImplementedTooltip(enabled);
  return changed;
}

bool PopupSlider(const char* label, float* value, float min, float max,
                 const char* format, bool enabled, ImGuiSliderFlags flags) {
  ImGui::BeginDisabled(!enabled);
  ImGui::SetNextItemWidth(std::floor(ImGui::GetContentRegionAvail().x * 0.55f));
  const bool changed =
      ImGui::SliderFloat(label, value, min, max, format, flags);
  ImGui::EndDisabled();
  NotImplementedTooltip(enabled);
  return changed;
}

bool PopupSlider(const char* label, int* value, int min, int max,
                 bool enabled) {
  ImGui::BeginDisabled(!enabled);
  ImGui::SetNextItemWidth(std::floor(ImGui::GetContentRegionAvail().x * 0.55f));
  const bool changed = ImGui::SliderInt(label, value, min, max);
  ImGui::EndDisabled();
  NotImplementedTooltip(enabled);
  return changed;
}

bool PopupOption(const char* icon, const char* label, bool selected,
                 bool enabled) {
  char text[128];
  std::snprintf(text, sizeof(text), "%s  %s", icon, label);

  // The global Header color is transparent; give selection a visible fill
  ImGui::PushStyleColor(ImGuiCol_Header, EditorColor::accent_deep);
  ImGui::BeginDisabled(!enabled);
  const bool clicked =
      ImGui::Selectable(text, selected, ImGuiSelectableFlags_NoAutoClosePopups);
  ImGui::EndDisabled();
  ImGui::PopStyleColor();

  NotImplementedTooltip(enabled);
  return clicked && enabled;
}

}  // namespace IMComponents