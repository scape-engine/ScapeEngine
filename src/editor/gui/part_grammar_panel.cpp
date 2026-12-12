#include "part_grammar_panel.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "editor/events.h"
#include "editor/gui/icons/asset_icons.h"
#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
#include "engine/ecs/components/volume_component.h"
#include "engine/ecs/world.h"
#include "engine/pcg/generator_resource.h"
#include "engine/pcg/points/spawner_generator.h"

namespace {

constexpr const char* kLimitKinds[] = {"No More Than", "At Least",
                                       "At Least If Possible"};

ImU32 _PartColour(int part) {
  float r, g, b;
  ImGui::ColorConvertHSVtoRGB(std::fmod(part * 0.618034f, 1.0f), 0.45f, 0.85f,
                              r, g, b);
  return ImGui::GetColorU32(ImVec4(r, g, b, 1.0f));
}

}  // namespace

PartGrammarPanel::PartGrammarPanel() {
  opened_ = EditorEvents::open_part_grammar.connect(
      [this](const std::string& path) { Open(path); });
}

void PartGrammarPanel::Open(const std::string& path) {
  if (path == path_)
    return;
  if (IsOpen() && Dirty()) {
    next_ = path;
    close_asked_ = true;
    return;
  }
  PCG::PartGrammarFile file;
  std::string error;
  if (!PCG::LoadPartGrammar(Runtime::Project().AbsolutePath(path), file,
                            error)) {
    Logger::getInstance().Log(LogLevel::Error, "[PartGrammar] " + error);
    return;
  }
  path_ = path;
  file_ = std::move(file);
  saved_ = PCG::WritePartGrammar(file_);
  error_.clear();
  model_locators_.clear();
  preview_stale_ = true;
}

void PartGrammarPanel::Close() {
  if (Dirty()) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  file_ = {};
  error_.clear();
}

bool PartGrammarPanel::Save() {
  if (!PCG::SavePartGrammar(Runtime::Project().AbsolutePath(path_), file_,
                            error_))
    return false;
  error_.clear();
  saved_ = PCG::WritePartGrammar(file_);
  // The spawners growing it make their points again
  for (auto [entity, volume] : ECS::Main().View<VolumeComponent>().each()) {
    auto resource =
        EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
            volume.generator_id);
    auto* spawner =
        resource ? dynamic_cast<PCG::SpawnerGenerator*>(resource->Get())
                 : nullptr;
    auto* source = spawner ? dynamic_cast<PCG::PartGrammarSource*>(
                                 spawner->source.get())
                           : nullptr;
    if (source && source->grammar == path_)
      volume.dirty = true;
  }
  return true;
}

const std::vector<Math::PartLocator>& PartGrammarPanel::ModelLocators(
    const std::string& model) {
  const std::string key = file_.locator_prefix + "|" + model;
  auto it = model_locators_.find(key);
  if (it == model_locators_.end()) {
    PCG::PartGrammarFile one;
    one.grammar.parts.emplace_back();
    one.models = {model};
    one.locator_prefix = file_.locator_prefix;
    PCG::AddModelLocators(one, Runtime::Project().AbsolutePath(""));
    it = model_locators_.emplace(key, std::move(one.grammar.parts[0].locators))
             .first;
  }
  return it->second;
}

std::vector<std::string> PartGrammarPanel::LocatorTypes(size_t index) {
  std::vector<std::string> types;
  const auto add = [&](const Math::PartLocator& l) {
    if (!l.type.empty() &&
        std::find(types.begin(), types.end(), l.type) == types.end())
      types.push_back(l.type);
  };
  for (const Math::PartLocator& l : file_.grammar.parts[index].locators)
    add(l);
  for (const Math::PartLocator& l : ModelLocators(file_.models[index]))
    add(l);
  std::sort(types.begin(), types.end());
  return types;
}

std::vector<std::string> PartGrammarPanel::PartNames() const {
  std::vector<std::string> names;
  for (const Math::GrammarPart& part : file_.grammar.parts)
    names.push_back(part.name);
  return names;
}

bool PartGrammarPanel::PickPart(const char* label, int& part,
                                const char* none, const char* tooltip) {
  const auto& parts = file_.grammar.parts;
  std::string name = part >= 0 && part < static_cast<int>(parts.size())
                         ? parts[part].name
                         : std::string();
  if (!IMComponents::Pick(label, name, [this] { return PartNames(); }, "",
                          tooltip, none))
    return false;
  part = -1;
  for (size_t i = 0; i < parts.size(); ++i)
    if (parts[i].name == name)
      part = static_cast<int>(i);
  return true;
}

void PartGrammarPanel::RemovePart(size_t index) {
  Math::PartGrammar& g = file_.grammar;
  const int removed = static_cast<int>(index);
  g.parts.erase(g.parts.begin() + index);
  file_.models.erase(file_.models.begin() + index);
  // What named it goes; what came after moves down one
  for (Math::GrammarPart& part : g.parts)
    for (Math::PartRule& rule : part.rules) {
      std::erase_if(rule.options, [&](const Math::PartOption& o) {
        return o.part == removed;
      });
      for (Math::PartOption& option : rule.options)
        option.part -= option.part > removed;
    }
  std::erase_if(g.limits,
                [&](const Math::PartLimit& l) { return l.part == removed; });
  for (Math::PartLimit& limit : g.limits)
    limit.part -= limit.part > removed;
  g.base = g.base == removed ? 0 : g.base - (g.base > removed);
}

// True when an edit was made; a removed part is gone on return
bool PartGrammarPanel::DrawPart(size_t index) {
  static const IMComponents::AssetKind kModel = {
      "None", ICON_FA_CUBE,
      EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Model)};
  Math::GrammarPart& part = file_.grammar.parts[index];
  bool edited = false;
  ImGui::PushID(static_cast<int>(index));
  const std::string title =
      (part.name.empty() ? std::string("(unnamed)") : part.name) +
      (static_cast<int>(index) == file_.grammar.base ? "  (base)" : "") +
      "###part";
  ImGui::PushStyleColor(ImGuiCol_Header, _PartColour(static_cast<int>(index)) &
                                             IM_COL32(255, 255, 255, 90));
  const bool open = ImGui::CollapsingHeader(title.c_str());
  ImGui::PopStyleColor();
  if (!open) {
    ImGui::PopID();
    return false;
  }
  edited |= IMComponents::InputText(
      "Name", part.name, "",
      "Rules and counts name it; its points carry it (attribute \"part\")");
  edited |= IMComponents::AssetField(
      "Model", file_.models[index], kModel,
      [] { return Runtime::Project().Files(kModel.extensions); },
      "What a spawner places for it: a model file, a procmodel or a "
      "primitive; none: nothing, though its locators still grow others. A "
      "model's nodes named with the locator prefix are its locators");

  // Locators: its model's, then its own
  const std::vector<Math::PartLocator>& from_model =
      ModelLocators(file_.models[index]);
  if (!from_model.empty()) {
    std::string listed;
    for (const Math::PartLocator& l : from_model)
      listed += (listed.empty() ? "" : ", ") + l.type;
    IMComponents::KeyValue("Model Locators", listed);
  }
  IMComponents::SectionTitle("Own Locators", 6.0f);
  for (size_t l = 0; l < part.locators.size(); ++l) {
    ImGui::PushID(static_cast<int>(l));
    Math::PartLocator& locator = part.locators[l];
    edited |= IMComponents::InputText("Type", locator.type, "",
                                      "Rules for this type attach here");
    glm::vec3 position(locator.transform[3]);
    glm::vec3 rotation = PCG::LocatorAngles(locator.transform);
    const bool moved = IMComponents::Row(
        "Position",
        [&] {
          return ImGui::InputFloat3("##position", &position.x, "%.2f",
                                    ImGuiInputTextFlags_EnterReturnsTrue);
        },
        "Where an attached part's origin goes, in this part's space");
    const bool turned = IMComponents::Row(
        "Rotation",
        [&] {
          return ImGui::InputFloat3("##rotation", &rotation.x, "%.1f",
                                    ImGuiInputTextFlags_EnterReturnsTrue);
        },
        "How an attached part turns: degrees about x, y and z");
    // A move keeps the turn as it is, not as the angles show it
    if (moved) {
      locator.transform[3] = glm::vec4(position, 1.0f);
      edited = true;
    }
    if (turned) {
      locator.transform =
          glm::translate(glm::mat4(1.0f), position) *
          glm::mat4_cast(glm::quat(glm::radians(rotation)));
      edited = true;
    }
    if (ImGui::SmallButton(ICON_FA_TRASH " Remove Locator")) {
      part.locators.erase(part.locators.begin() + l);
      edited = true;
      ImGui::PopID();
      break;
    }
    ImGui::Separator();
    ImGui::PopID();
  }
  if (ImGui::SmallButton(ICON_FA_PLUS " Add Locator")) {
    part.locators.push_back({"attach"});
    edited = true;
  }

  // Rules, one per locator type
  IMComponents::SectionTitle("Rules", 6.0f);
  if (part.rules.empty())
    IMComponents::Label("No rules: nothing grows from it",
                        EditorColor::text_dim);
  for (size_t r = 0; r < part.rules.size(); ++r) {
    ImGui::PushID(static_cast<int>(r) + 1000);
    Math::PartRule& rule = part.rules[r];
    edited |= IMComponents::Pick(
        "At Locator", rule.locator_type,
        [this, index] { return LocatorTypes(index); }, "type",
        "The locators of this type on this part take its options", nullptr,
        "The part has no locators: add one, or give its model nodes named "
        "with the locator prefix");
    for (size_t o = 0; o < rule.options.size(); ++o) {
      ImGui::PushID(static_cast<int>(o));
      Math::PartOption& option = rule.options[o];
      ImGui::Indent();
      edited |= PickPart("Part", option.part, "Nothing",
                         "What attaches; nothing leaves the locator empty");
      edited |= IMComponents::Drag("Weight", option.weight, 0.05f, 0.0f,
                                   1000.0f, "%.2f",
                                   "How often it's picked against the rule's "
                                   "other options");
      IMComponents::BeginDisabledIf(option.part < 0, "Part: one, not nothing");
      int cap = option.max_per_parent;
      if (IMComponents::Row(
              "Max Per Parent",
              [&] {
                return ImGui::InputInt("##cap", &cap, 1, 1,
                                       ImGuiInputTextFlags_EnterReturnsTrue);
              },
              "At most this many of it on one parent by this rule; 0: no "
              "cap")) {
        option.max_per_parent = std::max(0, cap);
        edited = true;
      }
      IMComponents::EndDisabledIf();
      const bool remove = ImGui::SmallButton(ICON_FA_TRASH " Remove Option");
      ImGui::Unindent();
      ImGui::PopID();
      if (remove) {
        rule.options.erase(rule.options.begin() + o);
        edited = true;
        break;
      }
    }
    if (ImGui::SmallButton(ICON_FA_PLUS " Add Option")) {
      rule.options.push_back({});
      edited = true;
    }
    ImGui::SameLine();
    const bool remove = ImGui::SmallButton(ICON_FA_TRASH " Remove Rule");
    ImGui::Separator();
    ImGui::PopID();
    if (remove) {
      part.rules.erase(part.rules.begin() + r);
      edited = true;
      break;
    }
  }
  if (ImGui::SmallButton(ICON_FA_PLUS " Add Rule")) {
    const std::vector<std::string> types = LocatorTypes(index);
    part.rules.push_back({types.empty() ? std::string() : types.front(), {}});
    edited = true;
  }

  if (ImGui::Button(ICON_FA_TRASH " Remove Part")) {
    ImGui::PopID();
    RemovePart(index);
    return true;
  }
  ImGui::PopID();
  return edited;
}

bool PartGrammarPanel::DrawLimits() {
  bool edited = false;
  IMComponents::SectionTitle("Counts");
  IMComponents::Label("How many of a part the whole build has",
                      EditorColor::text_dim);
  auto& limits = file_.grammar.limits;
  for (size_t i = 0; i < limits.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    Math::PartLimit& limit = limits[i];
    edited |= PickPart("Part", limit.part, nullptr, "");
    int kind = static_cast<int>(limit.kind);
    if (IMComponents::Choice("Kind", kind, kLimitKinds, 3,
                             "At Least: a build without them is grown again "
                             "from another seed; If Possible: favoured, not "
                             "required")) {
      limit.kind = static_cast<Math::PartLimitKind>(kind);
      edited = true;
    }
    int amount = limit.amount;
    if (IMComponents::Row("Amount", [&] {
          return ImGui::InputInt("##amount", &amount, 1, 1,
                                 ImGuiInputTextFlags_EnterReturnsTrue);
        })) {
      limit.amount = std::max(0, amount);
      edited = true;
    }
    const bool remove = ImGui::SmallButton(ICON_FA_TRASH " Remove Count");
    ImGui::Separator();
    ImGui::PopID();
    if (remove) {
      limits.erase(limits.begin() + i);
      edited = true;
      break;
    }
  }
  if (ImGui::Button(ICON_FA_PLUS " Add Count")) {
    limits.push_back({});
    edited = true;
  }
  return edited;
}

void PartGrammarPanel::DrawPreview() {
  IMComponents::SectionTitle("Preview");
  bool changed = IMComponents::Row(
      "Seed",
      [&] {
        ImGui::InputScalar("##preview_seed", ImGuiDataType_U64, &preview_seed_);
        return ImGui::IsItemDeactivatedAfterEdit();
      },
      "The preview's seed; a spawner's source has its own");
  ImGui::SameLine();
  if (ImGui::SmallButton(ICON_FA_DICE " Next")) {
    ++preview_seed_;
    changed = true;
  }
  if (changed || preview_stale_) {
    preview_stale_ = false;
    PCG::PartGrammarFile grown = file_;
    for (size_t i = 0; i < grown.grammar.parts.size(); ++i)
      for (const Math::PartLocator& l : ModelLocators(file_.models[i]))
        grown.grammar.parts[i].locators.push_back(l);
    preview_error_.clear();
    if (!Math::GrowParts(grown.grammar, preview_seed_, preview_,
                         preview_error_))
      preview_.clear();
  }
  if (!preview_error_.empty()) {
    IMComponents::HelpBox(preview_error_, IMComponents::Message::Warning);
    return;
  }
  // Counts by part
  std::vector<int> count(file_.grammar.parts.size(), 0);
  for (const Math::PartPlacement& p : preview_)
    ++count[p.part];
  for (size_t i = 0; i < count.size(); ++i)
    if (count[i] > 0)
      IMComponents::KeyValue(file_.grammar.parts[i].name.c_str(),
                             std::to_string(count[i]));
  if (static_cast<int>(preview_.size()) >= file_.grammar.max_parts)
    IMComponents::HelpBox("It stopped at Max Parts with locators still open",
                          IMComponents::Message::Info);

  // From above: x to the right, z down, each part joined to its parent
  glm::vec2 lo(0.0f), hi(0.0f);
  for (const Math::PartPlacement& p : preview_) {
    const glm::vec2 at(p.transform[3].x, p.transform[3].z);
    lo = glm::min(lo, at);
    hi = glm::max(hi, at);
  }
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = std::min(width, 260.0f);
  const glm::vec2 extent = glm::max(hi - lo, glm::vec2(1e-3f));
  const float scale =
      0.9f * std::min(width / extent.x, height / extent.y);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const glm::vec2 centre = 0.5f * (lo + hi);
  const auto screen = [&](const glm::mat4& m) {
    return ImVec2(origin.x + width * 0.5f + (m[3].x - centre.x) * scale,
                  origin.y + height * 0.5f + (m[3].z - centre.y) * scale);
  };
  ImDrawList& draw = *ImGui::GetWindowDrawList();
  draw.AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height),
                     IM_COL32(30, 30, 30, 255));
  for (const Math::PartPlacement& p : preview_)
    if (p.parent >= 0)
      draw.AddLine(screen(preview_[p.parent].transform), screen(p.transform),
                   IM_COL32(120, 120, 120, 255));
  for (const Math::PartPlacement& p : preview_)
    draw.AddCircleFilled(screen(p.transform), 4.0f, _PartColour(p.part));
  ImGui::Dummy(ImVec2(width, height));
}

void PartGrammarPanel::Render() {
  const bool visible = ImGui::Begin("Part Grammar", nullptr);
  if (!visible || !IsOpen()) {
    if (visible)
      IMComponents::Label("Open a .partgrammar from the asset browser",
                          EditorColor::text_dim);
    DrawClosePrompt();
    ImGui::End();
    return;
  }
  IMComponents::SectionTitle(
      (std::filesystem::path(path_).stem().string() + (Dirty() ? " *" : ""))
          .c_str());
  ImGui::BeginDisabled(!Dirty());
  if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save"))
    Save();
  ImGui::EndDisabled();
  IMComponents::Tooltip("Write the grammar; spawners growing it rebuild");
  if (!error_.empty())
    IMComponents::HelpBox(error_, IMComponents::Message::Error);

  bool edited = false;
  Math::PartGrammar& g = file_.grammar;
  edited |= PickPart("Base Part", g.base, nullptr,
                     "The part every build starts from, at the origin");
  g.base = std::max(g.base, 0);
  int max_parts = g.max_parts;
  if (IMComponents::Row(
          "Max Parts",
          [&] {
            return ImGui::InputInt("##max_parts", &max_parts, 10, 100,
                                   ImGuiInputTextFlags_EnterReturnsTrue);
          },
          "A build stops growing at this many parts")) {
    g.max_parts = std::clamp(max_parts, 1, 100000);
    edited = true;
  }
  if (IMComponents::InputText("Locator Prefix", file_.locator_prefix, "",
                              "Model nodes named this plus a type are "
                              "locators of that type")) {
    model_locators_.clear();
    edited = true;
  }
  // Rules and counts name parts: two of one name are one to them
  {
    std::vector<std::string> names = PartNames();
    std::sort(names.begin(), names.end());
    if (std::adjacent_find(names.begin(), names.end()) != names.end())
      IMComponents::HelpBox("Two parts share a name; rules and counts can "
                            "only name the first",
                            IMComponents::Message::Warning);
  }

  IMComponents::SectionTitle("Parts");
  for (size_t i = 0; i < g.parts.size(); ++i)
    edited |= DrawPart(i);
  if (ImGui::Button(ICON_FA_PLUS " Add Part")) {
    g.parts.push_back({"Part " + std::to_string(g.parts.size() + 1)});
    file_.models.emplace_back();
    edited = true;
  }
  edited |= DrawLimits();

  if (edited)
    preview_stale_ = true;
  if (!g.parts.empty())
    DrawPreview();
  DrawClosePrompt();
  ImGui::End();
}

void PartGrammarPanel::DrawClosePrompt() {
  if (std::exchange(close_asked_, false))
    ImGui::OpenPopup("Unsaved Part Grammar");
  if (!ImGui::BeginPopupModal("Unsaved Part Grammar", nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::TextUnformatted(("Save the changes to " + path_ + "?").c_str());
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
    saved_ = PCG::WritePartGrammar(file_);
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
