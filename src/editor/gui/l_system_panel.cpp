#include "l_system_panel.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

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

ImU32 _MarkColour(char symbol) {
  float r, g, b;
  ImGui::ColorConvertHSVtoRGB(std::fmod(symbol * 0.618034f, 1.0f), 0.6f, 0.95f,
                              r, g, b);
  return ImGui::GetColorU32(ImVec4(r, g, b, 1.0f));
}

}  // namespace

LSystemPanel::LSystemPanel() {
  opened_ = EditorEvents::open_l_system.connect(
      [this](const std::string& path) { Open(path); });
}

void LSystemPanel::Open(const std::string& path) {
  if (path == path_)
    return;
  if (IsOpen() && Dirty()) {
    next_ = path;
    close_asked_ = true;
    return;
  }
  PCG::LSystemFile file;
  std::string error;
  if (!PCG::LoadLSystem(Runtime::Project().AbsolutePath(path), file, error)) {
    Logger::getInstance().Log(LogLevel::Error, "[LSystem] " + error);
    return;
  }
  path_ = path;
  file_ = std::move(file);
  saved_ = PCG::WriteLSystem(file_);
  error_.clear();
  preview_stale_ = true;
}

void LSystemPanel::Close() {
  if (Dirty()) {
    close_asked_ = true;
    return;
  }
  path_.clear();
  file_ = {};
  error_.clear();
}

bool LSystemPanel::Save() {
  const std::filesystem::path root = Runtime::Project().AbsolutePath("");
  if (!PCG::SaveLSystem(root / path_, file_, error_))
    return false;
  error_.clear();
  saved_ = PCG::WriteLSystem(file_);
  // Its branches where they're drawn, and the spawners placing it
  ModelEntityFactory::ReloadModel(ECS::Main(), path_, root);
  for (auto [entity, volume] : ECS::Main().View<VolumeComponent>().each()) {
    auto resource =
        EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
            volume.generator_id);
    auto* spawner =
        resource ? dynamic_cast<PCG::SpawnerGenerator*>(resource->Get())
                 : nullptr;
    if (!spawner)
      continue;
    auto* source = dynamic_cast<PCG::LSystemSource*>(spawner->source.get());
    if ((source && source->system == path_) || spawner->model == path_)
      volume.dirty = true;
  }
  return true;
}

bool LSystemPanel::DrawRules() {
  bool edited = false;
  edited |= IMComponents::InputText(
      "Axiom", file_.system.axiom, "F",
      "The string it starts from. F: a branch; f: a gap; + -: turn; & ^: "
      "pitch; \\ /: roll; |: turn round; [ ]: a side branch; !: thinner; "
      "': shorter; mark symbols: a mark");
  IMComponents::SectionTitle("Rules");
  if (file_.system.rules.empty())
    IMComponents::Label("No rules: the axiom is drawn as it is",
                        EditorColor::text_dim);
  auto& rules = file_.system.rules;
  for (size_t i = 0; i < rules.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    Math::LSystemRule& rule = rules[i];
    std::string symbol(1, rule.symbol);
    if (IMComponents::InputText("Symbol", symbol, "F",
                                "The symbol it rewrites, one character") &&
        !symbol.empty()) {
      rule.symbol = symbol[0];
      edited = true;
    }
    edited |= IMComponents::InputText("Becomes", rule.successor, "F[+F]F",
                                      "What each of the symbol turns into "
                                      "every iteration");
    edited |= IMComponents::Drag("Weight", rule.weight, 0.05f, 0.0f, 1000.0f,
                                 "%.2f",
                                 "With several rules for one symbol, how "
                                 "often this one is picked");
    const bool remove = ImGui::SmallButton(ICON_FA_TRASH " Remove Rule");
    ImGui::Separator();
    ImGui::PopID();
    if (remove) {
      rules.erase(rules.begin() + i);
      edited = true;
      break;
    }
  }
  if (ImGui::Button(ICON_FA_PLUS " Add Rule")) {
    rules.push_back({'F', "F"});
    edited = true;
  }
  return edited;
}

bool LSystemPanel::DrawTurtle() {
  Math::LSystem& s = file_.system;
  bool edited = false;
  IMComponents::SectionTitle("Growth");
  edited |= IMComponents::Slider("Iterations", s.iterations, 0, 12,
                                 "Times every symbol is rewritten");
  edited |= IMComponents::Drag("Angle", s.angle, 0.1f, 0.0f, 180.0f,
                               "%.1f", "Degrees each turn, pitch or roll");
  edited |= IMComponents::Drag("Angle Jitter", s.angle_jitter, 0.1f, 0.0f,
                               90.0f, "%.1f",
                               "Each turn's angle give or take up to this");
  edited |= IMComponents::Drag("Step", s.step, 0.01f, 0.0f, 100.0f, "%.2f",
                               "Metres each F or f moves");
  edited |= IMComponents::Drag("Step Scale", s.step_scale, 0.01f, 0.0f, 2.0f,
                               "%.2f", "Each ' scales the step by this");
  edited |= IMComponents::Drag("Radius", s.radius, 0.005f, 0.0f, 10.0f,
                               "%.3f", "The branches' radius at the start");
  edited |= IMComponents::Drag("Radius Scale", s.radius_scale, 0.01f, 0.0f,
                               2.0f, "%.2f", "Each ! scales the radius by this");
  int sides = file_.sides;
  if (IMComponents::Slider("Sides", sides, 3, 32,
                           "Faces round each branch's tube")) {
    file_.sides = sides;
    edited = true;
  }
  int max_symbols = s.max_symbols;
  if (IMComponents::Row(
          "Max Symbols",
          [&] {
            return ImGui::InputInt("##max_symbols", &max_symbols, 1000, 10000,
                                   ImGuiInputTextFlags_EnterReturnsTrue);
          },
          "Growth stops with an error past this many symbols")) {
    s.max_symbols = std::clamp(max_symbols, 1, 10000000);
    edited = true;
  }
  if (IMComponents::Row(
          "Seed",
          [&] {
            ImGui::InputScalar("##seed", ImGuiDataType_U64, &file_.seed);
            return ImGui::IsItemDeactivatedAfterEdit();
          },
          "Picks among rules of one symbol, and the angle jitter")) {
    edited = true;
  }
  ImGui::SameLine();
  if (ImGui::SmallButton(ICON_FA_DICE " Next")) {
    ++file_.seed;
    edited = true;
  }
  return edited;
}

bool LSystemPanel::DrawMarks() {
  static const IMComponents::AssetKind kModel = {
      "None", ICON_FA_CUBE,
      EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Model)};
  bool edited = false;
  IMComponents::SectionTitle("Marks");
  edited |= IMComponents::InputText(
      "Symbols", file_.system.marks, "L",
      "Symbols that leave a mark where the turtle is: a leaf, flower or "
      "fruit an L-System source places");
  auto& models = file_.mark_models;
  std::erase_if(models, [&](const auto& entry) {
    return file_.system.marks.find(entry.first) == std::string::npos;
  });
  const std::string& marks = file_.system.marks;
  for (size_t i = 0; i < marks.size(); ++i) {
    const char symbol = marks[i];
    if (marks.find(symbol) != i)
      continue;  // listed twice
    auto it = std::find_if(models.begin(), models.end(),
                           [&](const auto& e) { return e.first == symbol; });
    std::string model = it == models.end() ? std::string() : it->second;
    ImGui::PushID(symbol);
    if (IMComponents::AssetField(
            std::string("Model for ") + symbol, model, kModel,
            [] { return Runtime::Project().Files(kModel.extensions); },
            "What an L-System source places at each of these marks; none: "
            "nothing")) {
      if (it == models.end())
        models.emplace_back(symbol, model);
      else
        it->second = model;
      edited = true;
    }
    ImGui::PopID();
  }
  return edited;
}

void LSystemPanel::DrawPreview() {
  IMComponents::SectionTitle("Preview");
  if (preview_stale_) {
    preview_stale_ = false;
    preview_error_.clear();
    if (!Math::GrowLSystem(file_.system, file_.seed, preview_,
                           preview_error_))
      preview_ = {};
  }
  if (!preview_error_.empty()) {
    IMComponents::HelpBox(preview_error_, IMComponents::Message::Warning);
    return;
  }
  IMComponents::KeyValue("Symbols", std::to_string(preview_.symbols.size()));
  IMComponents::KeyValue("Branches", std::to_string(preview_.segments.size()));
  IMComponents::KeyValue("Marks", std::to_string(preview_.marks.size()));
  if (preview_.segments.empty() && preview_.marks.empty()) {
    IMComponents::HelpBox("Nothing to draw: the string has no F or marks",
                          IMComponents::Message::Info);
    return;
  }
  IMComponents::Slider("View Turn", view_turn_, -180.0f, 180.0f, "%.0f",
                       "Turns the preview about y (degrees)");

  // From the side: turned x to the right, y up
  const float c = std::cos(glm::radians(view_turn_)),
              s = std::sin(glm::radians(view_turn_));
  const auto flat = [&](const glm::vec3& p) {
    return glm::vec2(c * p.x + s * p.z, p.y);
  };
  glm::vec2 lo(1e30f), hi(-1e30f);
  const auto grow = [&](const glm::vec3& p) {
    lo = glm::min(lo, flat(p));
    hi = glm::max(hi, flat(p));
  };
  for (const Math::TurtleSegment& seg : preview_.segments) {
    grow(seg.start);
    grow(seg.end);
  }
  for (const Math::TurtleMark& mark : preview_.marks)
    grow(glm::vec3(mark.transform[3]));
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = std::min(width * 1.2f, 360.0f);
  const glm::vec2 extent = glm::max(hi - lo, glm::vec2(1e-3f));
  const float scale = 0.9f * std::min(width / extent.x, height / extent.y);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const glm::vec2 centre = 0.5f * (lo + hi);
  const auto screen = [&](const glm::vec3& p) {
    const glm::vec2 q = flat(p);
    return ImVec2(origin.x + width * 0.5f + (q.x - centre.x) * scale,
                  origin.y + height * 0.5f - (q.y - centre.y) * scale);
  };
  ImDrawList& draw = *ImGui::GetWindowDrawList();
  draw.AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height),
                     IM_COL32(30, 30, 30, 255));
  for (const Math::TurtleSegment& seg : preview_.segments)
    draw.AddLine(screen(seg.start), screen(seg.end),
                 IM_COL32(170, 130, 90, 255),
                 std::max(1.0f, 2.0f * seg.radius * scale));
  for (const Math::TurtleMark& mark : preview_.marks)
    draw.AddCircleFilled(screen(glm::vec3(mark.transform[3])), 3.0f,
                         _MarkColour(mark.symbol));
  ImGui::Dummy(ImVec2(width, height));
}

void LSystemPanel::Render() {
  const bool visible = ImGui::Begin("L-System", nullptr);
  if (!visible || !IsOpen()) {
    if (visible)
      IMComponents::Label("Open a .lsystem from the asset browser",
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
  IMComponents::Tooltip("Write the L-system; where it's drawn shows it again");
  if (!error_.empty())
    IMComponents::HelpBox(error_, IMComponents::Message::Error);

  bool edited = DrawRules();
  edited |= DrawTurtle();
  edited |= DrawMarks();
  if (edited)
    preview_stale_ = true;
  DrawPreview();
  DrawClosePrompt();
  ImGui::End();
}

void LSystemPanel::DrawClosePrompt() {
  if (std::exchange(close_asked_, false))
    ImGui::OpenPopup("Unsaved L-System");
  if (!ImGui::BeginPopupModal("Unsaved L-System", nullptr,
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
    saved_ = PCG::WriteLSystem(file_);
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
