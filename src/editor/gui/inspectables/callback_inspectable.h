#ifndef CALLBACK_INSPECTABLE_H
#define CALLBACK_INSPECTABLE_H

#include <functional>
#include <string>
#include <utility>

#include "editor/gui/components/im_components.h"
#include "editor/gui/styles/editor_styles.h"
#include "inspectable_base.h"

// A panel's item in the Inspector (EditorEvents::inspect_item): a title, a
// subtitle under it, and what `content` draws, which the panel owns (a
// graph's node, edited through the graph's own edits and undo)
class CallbackInspectable : public InspectableBase {
public:
  CallbackInspectable(std::string title, std::string subtitle,
                      std::function<void()> content)
      : title_(std::move(title)),
        subtitle_(std::move(subtitle)),
        content_(std::move(content)) {}

  void RenderStaticContent(ImDrawList& draw_list) override {
    IMComponents::Label(title_, EditorStyles::GetFonts().h3_bold);
    IMComponents::Label(subtitle_, EditorStyles::GetFonts().h4,
                        EditorColor::text_dim);
    ImGui::Dummy(ImVec2(0.0f, 3.0f));
  }
  void RenderDynamicContent(ImDrawList& draw_list) override { content_(); }

private:
  std::string title_;
  std::string subtitle_;
  std::function<void()> content_;
};

#endif  // CALLBACK_INSPECTABLE_H
