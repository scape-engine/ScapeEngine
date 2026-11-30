#include "json_fields.h"

#include <algorithm>
#include <cfloat>

#include "editor/gui/components/im_components.h"
#include "editor/gui/styles/editor_styles.h"

namespace IMComponents {
namespace {

using Json = nlohmann::ordered_json;

// 2 to 4 numbers: one field, as a vector's
bool _Vector(const Json& value) {
  return value.is_array() && value.size() >= 2 && value.size() <= 4 &&
         std::all_of(value.begin(), value.end(),
                     [](const Json& v) { return v.is_number(); });
}

// An element's label: its id or name when it has one, else its index
std::string _ElementLabel(const Json& element, size_t index) {
  for (const char* key : {"id", "group_id", "name"})
    if (element.is_object() && element.contains(key) &&
        element[key].is_string())
      return element[key].get<std::string>();
  return "[" + std::to_string(index) + "]";
}

bool _Field(const std::string& label, Json& value) {
  switch (value.type()) {
    case Json::value_t::boolean: {
      bool v = value.get<bool>();
      if (!Input(label, v))
        return false;
      value = v;
      return true;
    }
    case Json::value_t::number_integer:
    case Json::value_t::number_unsigned: {
      int v = value.get<int>();
      if (!Row(label, [&] {
            ImGui::SetNextItemWidth(-FLT_MIN);
            return ImGui::DragInt("##value", &v);
          }))
        return false;
      value = v;
      return true;
    }
    case Json::value_t::number_float: {
      float v = value.get<float>();
      if (!Row(label, [&] {
            ImGui::SetNextItemWidth(-FLT_MIN);
            return ImGui::DragFloat("##value", &v, 0.01f, 0.0f, 0.0f, "%.3f");
          }))
        return false;
      value = v;
      return true;
    }
    case Json::value_t::string: {
      std::string v = value.get<std::string>();
      if (!InputText(label, v))
        return false;
      value = v;
      return true;
    }
    case Json::value_t::array:
      if (_Vector(value)) {
        float v[4];
        const int n = static_cast<int>(value.size());
        for (int i = 0; i < n; ++i)
          v[i] = value[i].get<float>();
        if (!Row(label, [&] {
              ImGui::SetNextItemWidth(-FLT_MIN);
              return ImGui::DragScalarN("##value", ImGuiDataType_Float, v, n,
                                        0.01f, nullptr, nullptr, "%.3f");
            }))
          return false;
        for (int i = 0; i < n; ++i)
          value[i] = v[i];
        return true;
      }
      [[fallthrough]];
    case Json::value_t::object: {
      const std::string title =
          label + (value.is_array()
                       ? " (" + std::to_string(value.size()) + ")"
                       : "");
      if (!Foldout((title + "###" + label).c_str()))
        return false;
      bool changed = false;
      ImGui::Indent();
      if (value.is_array()) {
        for (size_t i = 0; i < value.size(); ++i) {
          ImGui::PushID(static_cast<int>(i));
          changed |= _Field(_ElementLabel(value[i], i), value[i]);
          ImGui::PopID();
        }
      } else {
        for (auto& [key, item] : value.items()) {
          ImGui::PushID(key.c_str());
          changed |= _Field(key, item);
          ImGui::PopID();
        }
      }
      ImGui::Unindent();
      return changed;
    }
    default:
      KeyValue(label.c_str(), value.dump(), EditorColor::text_dim);
      return false;
  }
}

}  // namespace

bool JsonFields(nlohmann::ordered_json& object,
                const std::vector<std::string>& skip) {
  if (!object.is_object())
    return false;
  bool changed = false;
  for (auto& [key, value] : object.items()) {
    if (std::find(skip.begin(), skip.end(), key) != skip.end())
      continue;
    ImGui::PushID(key.c_str());
    changed |= _Field(key, value);
    ImGui::PopID();
  }
  return changed;
}

}  // namespace IMComponents
