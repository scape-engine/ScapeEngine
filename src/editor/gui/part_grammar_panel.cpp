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
#include "engine/scene/model_entity_factory.h"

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
  model_data_.clear();
  preview_stale_ = true;
  view_.Reset();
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

const PCG::PartGrammarFile& PartGrammarPanel::ModelData(
    const std::string& model) {
  const std::string key = file_.locator_prefix + "|" + model;
  auto it = model_data_.find(key);
  if (it == model_data_.end()) {
    PCG::PartGrammarFile one;
    one.grammar.parts.emplace_back();
    one.models = {model};
    one.locator_prefix = file_.locator_prefix;
    PCG::AddModelLocators(one, Runtime::Project().AbsolutePath(""));
    it = model_data_.emplace(key, std::move(one)).first;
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

  edited |= IMComponents::Pick(
      "Attach By", part.attach_locator,
      [this, index] { return LocatorTypes(index); }, "",
      "Which of its own locators meets the parent's; none: its origin does",
      "Its Origin", "The part has no locators");
  bool own_box = part.HasBounds();
  if (IMComponents::Input("Own Box", own_box,
                          "Its box for overlap checks, set here; off: its "
                          "model's (primitives: -1..1)")) {
    if (own_box) {
      const Math::GrammarPart& from =
          ModelData(file_.models[index]).grammar.parts[0];
      part.bounds_min = from.HasBounds() ? from.bounds_min : glm::vec3(-1.0f);
      part.bounds_max = from.HasBounds() ? from.bounds_max : glm::vec3(1.0f);
    } else {
      part.bounds_min = part.bounds_max = glm::vec3(0.0f);
    }
    edited = true;
  }
  if (own_box) {
    for (auto [label, value] : {std::pair{"Box Min", &part.bounds_min},
                                std::pair{"Box Max", &part.bounds_max}})
      edited |= IMComponents::Row(label, [&, value = value] {
        return ImGui::InputFloat3((std::string("##") + label).c_str(),
                                  &value->x, "%.2f",
                                  ImGuiInputTextFlags_EnterReturnsTrue);
      });
    if (!part.HasBounds())
      IMComponents::HelpBox("Min must be below max on every axis",
                            IMComponents::Message::Warning);
  }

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

PCG::PartGrammarFile PartGrammarPanel::Grown() {
  PCG::PartGrammarFile grown = file_;
  for (size_t i = 0; i < grown.grammar.parts.size(); ++i) {
    const Math::GrammarPart& from = ModelData(file_.models[i]).grammar.parts[0];
    Math::GrammarPart& part = grown.grammar.parts[i];
    part.locators.insert(part.locators.end(), from.locators.begin(),
                         from.locators.end());
    if (!part.HasBounds()) {
      part.bounds_min = from.bounds_min;
      part.bounds_max = from.bounds_max;
    }
  }
  return grown;
}

void PartGrammarPanel::Regrow() {
  preview_stale_ = false;
  reloads_ = ModelEntityFactory::Reloads();
  preview_error_.clear();
  item_.meshes.clear();
  item_.lines.clear();
  const PCG::PartGrammarFile grown = Grown();
  if (!Math::GrowParts(grown.grammar, preview_seed_, preview_,
                       preview_error_)) {
    preview_.clear();
    return;
  }
  const std::filesystem::path root = Runtime::Project().AbsolutePath("");
  // Locator axes a quarter of the parts' mean box, or half a metre
  float sizes = 0.0f;
  int boxes = 0;
  for (const Math::GrammarPart& part : grown.grammar.parts)
    if (part.HasBounds()) {
      sizes += glm::length(part.bounds_max - part.bounds_min);
      ++boxes;
    }
  const float axis = boxes > 0 ? 0.25f * sizes / boxes : 0.5f;
  for (const Math::PartPlacement& p : preview_) {
    const std::string& model = file_.models[p.part];
    if (!model.empty())
      for (const auto& [mesh, material] :
           ModelEntityFactory::Meshes(model, root))
        item_.meshes.push_back({mesh, p.transform, glm::vec4(1.0f),
                                BGFX_INVALID_HANDLE, material});
    const Math::GrammarPart& part = grown.grammar.parts[p.part];
    if (part.HasBounds())
      item_.AddBox(part.bounds_min, part.bounds_max, p.transform,
                   _PartColour(p.part));
    for (const Math::PartLocator& locator : part.locators)
      item_.AddAxes(p.transform * locator.transform, axis);
  }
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
  if (changed || preview_stale_ ||
      reloads_ != ModelEntityFactory::Reloads())
    Regrow();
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
  if (item_.meshes.empty()) {
    IMComponents::HelpBox("Nothing to draw: the parts placed have no models",
                          IMComponents::Message::Info);
    return;
  }
  const float width = ImGui::GetContentRegionAvail().x;
  view_.RenderView(item_, ImVec2(width, std::min(width, 420.0f)));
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
    model_data_.clear();
    edited = true;
  }
  edited |= IMComponents::Input(
      "Avoid Overlap", g.avoid_overlap,
      "A pick whose box would overlap a placed part (its parent aside) is "
      "passed over for the rule's other options");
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
