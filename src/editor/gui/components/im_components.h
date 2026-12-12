#ifndef IM_COMPONENTS_H
#define IM_COMPONENTS_H

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <functional>
#include <glm/glm.hpp>
#include <string>
#include <vector>

#include "editor/gui/styles/editor_styles.h"

namespace IMComponents {

void Headline(std::string title, const char* icon = "", bool separator = true);

void Tooltip(std::string tooltip);

void ToggleButton(ImDrawList& draw_list, std::string text, bool& value,
                  std::string tooltip, ImVec2 position);

// Icon-only toolbar button
bool ToolButton(const char* icon, bool selected, ImVec2 size, ImU32 color = 0);

// Button with an icon and a label
bool IconLabelButton(const char* icon, const char* label,
                     ImVec2 size = ImVec2(0.0f, 0.0f));

bool ButtonBig(std::string label, std::string tooltip = "");
bool ButtonBig(std::string label, ImU32 color, std::string tooltip = "");

void Label(std::string text);
void Label(std::string text, ImU32 color);
void Label(std::string text, ImFont* font);
void Label(std::string text, ImFont* font, ImU32 color);

void FlagLabel(std::string text, bool flag, bool bold = false);
void VectorLabel(std::string text, const glm::vec3& vector, bool bold = false);

void TryIcon(const char* icon, float y_padding = 2.5f);
void TryIcon(const char* icon, ImU32 color, float y_padding = 2.5f);

// A property row: its label on the left, its field on the right. A
// `tooltip` shows on hovering either: say there what the field means rather
// than in text under it
// True when it changes
bool Input(std::string label, bool& value, const char* tooltip = "");
void Input(std::string label, int32_t& value, float speed = 0.1f,
           const char* tooltip = "");
void Input(std::string label, float& value, float speed = 0.1f,
           const char* tooltip = "");
void Input(std::string label, glm::vec3& value, float speed = 0.1f,
           const char* tooltip = "");
// True when the value changed
bool Slider(std::string label, float& value, float min, float max,
            const char* format = "%.2f", const char* tooltip = "");
bool Choice(std::string label, int& index, const char* const* names,
            int count, const char* tooltip = "");
// True once an edit is finished (released or typed in), so callers rebuild
// once per edit
bool Slider(std::string label, int& value, int min, int max,
            const char* tooltip = "");
bool Drag(std::string label, float& value, float speed, float min, float max,
          const char* format = "%.2f", const char* tooltip = "");
bool DragRange(std::string label, float& low, float& high, float speed,
               float min, float max, const char* format = "%.2f",
               const char* tooltip = "");
// Applied when the field is left, so half-typed text (e.g. a path) is never
// used; true then
bool InputText(std::string label, std::string& value, const char* hint = "",
               const char* tooltip = "");
// Text over several lines (JSON, notes), full width under its label and
// `height` tall; applied when left, true then
bool TextArea(std::string label, std::string& value, float height,
              const char* tooltip = "");
// A kind of asset an AssetField takes: its name ("None (<name>)" when
// empty), its icon before an asset's name, and its files' extensions
struct AssetKind {
  const char* name;
  const char* icon;
  std::vector<std::string> extensions;
};
// An asset reference, as Unity's object field: the asset's name (its path
// on hover) and a picker listing `list()`'s paths (called when the picker
// opens) with a search; takes a file of its kind dropped on it (AssetDrag).
// Paths are project-relative; true once one is chosen
// TODO: clicking it highlights the asset in the asset browser (Unity's
// ping), and an asset shows its thumbnail, not its kind's icon
bool AssetField(std::string label, std::string& path, const AssetKind& kind,
                const std::function<std::vector<std::string>()>& list,
                const char* tooltip = "");
// A value picked from `list()` (called when it opens), as UE's searchable
// dropdowns: a search that narrows the list, and Enter takes what is typed
// when it isn't listed. `none`, when given, is a choice that empties it;
// `empty` says why the list can be empty. True once one is chosen
bool Pick(std::string label, std::string& value,
          const std::function<std::vector<std::string>()>& list,
          const char* hint = "", const char* tooltip = "",
          const char* none = nullptr, const char* empty = nullptr);
// Any other field (`field` draws it, full width, and says whether to act)
bool Row(std::string label, const std::function<bool()>& field,
         const char* tooltip = "");

// A message across the Inspector, as Unity's HelpBox: its kind's icon and
// the wrapped text on a tinted panel; with `action`, a button under the text
// that fixes what it says. True when that button is pressed
enum class Message { Info, Warning, Error };
bool HelpBox(const std::string& text, Message kind = Message::Info,
             const char* action = nullptr);

// The fields drawn between these are greyed out while `disabled`, as UE's
// edit conditions; hovering them says why (`reason`: what they wait for).
// They nest: inside a disabled group everything stays disabled
void BeginDisabledIf(bool disabled, const char* reason);
void EndDisabledIf();

// The next property row holds an override (of a prefab's, a generator's
// value), as Unity marks one: its label bold with an accent bar, and
// right-clicking the label offers Revert
void MarkOverride(bool overridden);
// Whether Revert was chosen on the last property row
bool RevertChosen();

void IndicatorLabel(std::string label, std::string value,
                    std::string additional = "");
void IndicatorLabel(std::string label, int32_t value,
                    std::string additional = "");
void IndicatorLabel(std::string label, uint32_t value,
                    std::string additional = "");
void IndicatorLabel(std::string label, float value,
                    std::string additional = "");
void IndicatorLabel(std::string label, double value,
                    std::string additional = "");

bool ExtendableSettings(std::string label, bool& value, const char* icon = "");

bool Header(std::string label);

// True when a colour is applied
bool ColorPicker(std::string label, glm::vec3& value, const char* tooltip = "");
// With alpha: a swatch opening ImGui's picker, its alpha bar too; true
// while it changes. `linear`: the value is linear light (a texture graph's),
// shown and picked as sRGB, as Blender's colour fields
bool ColorPicker(std::string label, glm::vec4& value, const char* tooltip = "",
                 bool linear = false);
void SparklineGraph(const char* id, const float* values, int32_t count,
                    float min_v, float max_v, int32_t offset,
                    const ImVec4& color, const ImVec2& size);

// Begin a child and push fitting clip rect
void BeginClippedChild(const char* id, ImVec2 size,
                       ImVec2 position = ImGui::GetCursorScreenPos());

// End child and pop clip rect
void EndClippedChild();

// Draw clickable expansion caret at given cursor screen position
// return true if clicked
bool Caret(bool& opened, ImDrawList& draw_list, ImVec2 position, ImVec2 offset,
           ImU32 color, ImU32 hovered_color);

// Draw clickable icon button at given cursor screen position
// return true if clicked
bool IconButton(const char* icon, ImDrawList& draw_list, ImVec2 position,
                ImVec2 offset = ImVec2(-1.0f, 2.0f),
                ImU32 color = IM_COL32(0, 0, 0, 0),
                ImU32 hovered_color = IM_COL32(65, 65, 80, 120));

// Icon centered in a slot: IconLoader PNG if icon_id is set, else font glyph
void Icon(ImDrawList& draw_list, const char* icon_id, const char* glyph,
          ImVec2 slot_min, ImVec2 slot_size, ImU32 color);

// Compact control button: optional icon + optional chevron. Returns clicked.
// Width is derived from content; pass icon = nullptr for a chevron-only button.
bool DropdownButton(ImDrawList& draw_list, const char* id, const char* icon,
                    ImVec2 position, float height, bool chevron = true,
                    float fixed_width = 0.0f,
                    ImDrawFlags corners = ImDrawFlags_RoundCornersAll);

// Control button with a bitmap icon (IconLoader id) + optional chevron.
bool IconDropdownButton(ImDrawList& draw_list, const char* id,
                        const char* icon_id, ImVec2 position, float height,
                        bool chevron = true);

// Draw loading buffer at current cursor position
void LoadingBuffer(ImDrawList& draw_list, ImVec2 position, float radius,
                   int thickness, const ImU32& color);

// Draw glyph centered inside a slot
void Glyph(ImDrawList& draw_list, ImVec2 slot_min, ImVec2 slot_size,
           const char* glyph, ImU32 color, ImFont* font = nullptr);

// Square button showing a font glyph, with hover background and optional
// tooltip; returns true when clicked
bool GlyphButton(ImDrawList& draw_list, const char* id, const char* glyph,
                 ImVec2 pos, ImVec2 size, ImU32 color,
                 const char* tooltip = nullptr);

// Outlined search field [ (q) hint ]. Returns true when text changed.
// attached_width: a button already drawn flush to the field's left (square
// right corners); the field outlines both as one control [ + v (q) hint ]
bool SearchField(ImDrawList& draw_list, const char* id, char* buffer,
                 size_t buffer_size, ImVec2 position, ImVec2 size,
                 const char* hint = "Search...", float attached_width = 0.0f);

void SectionTitle(const char* title, float gap_before = 14.0f);

// A collapsible group inside a component or section: chevron and bold label
// on a full-width row, no frame of its own. Returns true while open; the
// label's ID ("##"/"###" as in ImGui) keeps the state
bool Foldout(const char* label, bool default_open = false);
// With a checkbox for `enabled` before its label, dim while off
bool Foldout(const char* label, bool* enabled, bool default_open = false);

void KeyValue(const char* key, const std::string& value,
              ImU32 value_color = EditorColor::text);

// Accent fill + white check when on, subtle bordered box when off
bool Checkbox(const char* label, bool* value);

// Viewport overlays: widgets drawn over a translucent rounded background
void BeginOverlay();
void EndOverlay(ImVec2 padding = ImVec2(0.0f, 0.0f));

// Centers whatever is submitted between these calls within the available
// width, using its measured width from the previous frame
void BeginCentered(const char* id);
void EndCentered();

// Count pill ("3", "99+"). Measure first to reserve space, then draw.
// A count of 0 has zero size and draws nothing.
ImVec2 CountBadgeSize(uint32_t count);
void CountBadge(ImDrawList& draw_list, uint32_t count, ImVec2 pos);

// Thin vertical line for separating groups in a horizontal row of widgets.
// Use with SameLine() before and after.
void VerticalDivider(float height_ratio = 0.6f);

// Toolbar split button: the icon toggles *toggle (or opens the popup when
// toggle is null), the chevron always opens the popup. Pair with
// BeginToolPopup(popup_id). Returns true when *toggle changed
bool SplitToolButton(const char* icon, bool* toggle, const char* popup_id,
                     ImVec2 size, const char* tooltip = nullptr);

// Popup opened by SplitToolButton, right-aligned under its chevron.
// Call EndToolPopup() only when this returns true
bool BeginToolPopup(const char* popup_id);
void EndToolPopup();

// "Title ——————" section header inside a popup
void PopupSection(const char* title);

// Popup rows. enabled = false shows the row greyed out with a
// ! "Not implemented yet" tooltip
bool PopupCheckbox(const char* label, bool* value, bool enabled = true);
bool PopupSlider(const char* label, float* value, float min, float max,
                 const char* format = "%.2f", bool enabled = true,
                 ImGuiSliderFlags flags = 0);
bool PopupSlider(const char* label, int* value, int min, int max,
                 bool enabled = true);

// Popup row for a choice of one (radio-style): icon + label, highlighted when
// selected. Doesn't close the popup. Returns true when clicked
bool PopupOption(const char* icon, const char* label, bool selected,
                 bool enabled = true);

}  // namespace IMComponents

#endif  // IM_COMPONENTS_H