#include "l_system_panel.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "editor/events.h"
#include "editor/gui/icons/asset_icons.h"
#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
#include "engine/ecs/components/volume_component.h"
#include "engine/ecs/world.h"
#include "engine/pcg/generator_resource.h"
#include "engine/pcg/points/spawner_generator.h"
#include "engine/renderer/material/material_library.h"
#include "engine/renderer/primitives/shapes.h"
#include "engine/scene/model_entity_factory.h"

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
  view_.Reset();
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
      "': shorter; mark symbols: a mark. A module may carry values, "
      "A(1, 2): F(x) moves x, a turn turns x degrees, !(x) sets the radius, "
      "'(x) the step, a mark's is its size");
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
    edited |= IMComponents::InputText(
        "Parameters", rule.parameters, "l, w",
        "Names for the module's values (A(l, w)); it then rewrites only "
        "modules with that many. Empty: any module of the symbol");
    edited |= IMComponents::InputText(
        "After", rule.left, "A B(x)",
        "Context: the modules that must come before it, as the turtle "
        "reaches them (side branches skipped, Ignore's symbols passed over); "
        "names in brackets bind their values. Empty: any");
    edited |= IMComponents::InputText(
        "Before", rule.right, "C",
        "Context: the modules that must come after it, past side branches "
        "and Ignore's symbols. Where a rule with context applies, rules "
        "without it don't");
    edited |= IMComponents::InputText(
        "Condition", rule.condition, "l > 1",
        "It applies only where this holds, from the parameters and "
        "constants: + - * / ^ %, < <= > >= == !=, && ||, sin cos tan "
        "(degrees) asin acos atan atan2 sqrt abs floor ceil round exp log "
        "min max clamp pow random. Empty: always");
    edited |= IMComponents::InputText("Becomes", rule.successor, "F[+F]F",
                                      "What each of the symbol turns into "
                                      "every iteration; values are "
                                      "expressions, F(l*0.5)");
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
  edited |= IMComponents::InputText(
      "Ignore", file_.system.ignore, "+-&^/",
      "Symbols rule contexts pass over, as turns are usually");

  IMComponents::SectionTitle("Constants");
  auto& constants = file_.system.constants;
  for (size_t i = 0; i < constants.size(); ++i) {
    ImGui::PushID(static_cast<int>(1000 + i));
    edited |= IMComponents::InputText(
        "Name", constants[i].name, "r",
        "Expressions anywhere (axiom, rules, conditions) may use it");
    edited |= IMComponents::Drag("Value", constants[i].value, 0.01f, -1e6f,
                                 1e6f, "%.3f", "Its value");
    const bool remove = ImGui::SmallButton(ICON_FA_TRASH " Remove Constant");
    ImGui::Separator();
    ImGui::PopID();
    if (remove) {
      constants.erase(constants.begin() + i);
      edited = true;
      break;
    }
  }
  if (ImGui::Button(ICON_FA_PLUS " Add Constant")) {
    constants.push_back({"c", 1.0f});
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
  edited |= IMComponents::Drag("Taper", s.taper, 0.005f, 0.0f, 2.0f, "%.3f",
                               "Each F narrows to this times its radius by "
                               "its end, and the next starts there");
  edited |= IMComponents::Drag(
      "Tropism", s.tropism_strength, 0.005f, -2.0f, 2.0f, "%.3f",
      "How hard each move bends toward the direction below (gravity, "
      "light); negative bends away; 0: none");
  IMComponents::BeginDisabledIf(s.tropism_strength == 0.0f, "Tropism");
  edited |= IMComponents::Row(
      "Toward",
      [&] {
        return ImGui::InputFloat3("##toward", &s.tropism.x, "%.2f",
                                  ImGuiInputTextFlags_EnterReturnsTrue);
      },
      "The direction branches bend toward");
  IMComponents::EndDisabledIf();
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
  static const IMComponents::AssetKind kMaterial = {
      "Default", ICON_FA_CIRCLE_HALF_STROKE, {".material"}};
  edited |= IMComponents::AssetField(
      "Branch Material", file_.material, kMaterial,
      [] { return Runtime::Project().Files(kMaterial.extensions); },
      "What the branches are drawn with; none: the default material");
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

void LSystemPanel::Regrow() {
  preview_stale_ = false;
  reloads_ = ModelEntityFactory::Reloads();
  preview_error_.clear();
  item_.meshes.clear();
  item_.lines.clear();
  item_.lines_tooltip = "Show the marks' frames";
  tubes_.reset();
  if (!Math::GrowLSystem(file_.system, file_.seed, preview_, preview_error_)) {
    preview_ = {};
    return;
  }
  const std::filesystem::path root = Runtime::Project().AbsolutePath("");
  const Geometry::MeshData tubes =
      Shapes::TubesData(preview_.segments, static_cast<uint32_t>(file_.sides));
  if (!tubes.indices.empty()) {
    tubes_ = std::make_unique<Mesh>(tubes);
    const MaterialHandle material =
        file_.material.empty()
            ? INVALID_MATERIAL
            : MaterialLibrary::Instance().Get(root, file_.material);
    item_.meshes.push_back({tubes_.get(), glm::mat4(1.0f), glm::vec4(1.0f),
                            BGFX_INVALID_HANDLE, material});
  }
  for (const Math::TurtleMark& mark : preview_.marks) {
    // As an L-System source places it: scaled by its size
    const glm::mat4 placed =
        glm::scale(mark.transform, glm::vec3(mark.size));
    for (const auto& [symbol, model] : file_.mark_models)
      if (symbol == mark.symbol && !model.empty())
        for (const auto& [mesh, material] :
             ModelEntityFactory::Meshes(model, root))
          item_.meshes.push_back({mesh, placed, glm::vec4(1.0f),
                                  BGFX_INVALID_HANDLE, material});
    item_.AddAxes(mark.transform,
                  std::max(0.3f * file_.system.step, 0.05f) * mark.size);
  }
}

void LSystemPanel::DrawPreview() {
  IMComponents::SectionTitle("Preview");
  if (preview_stale_ ||
      reloads_ != ModelEntityFactory::Reloads())
    Regrow();
  if (!preview_error_.empty()) {
    IMComponents::HelpBox(preview_error_, IMComponents::Message::Warning);
    return;
  }
  IMComponents::KeyValue("Symbols", std::to_string(preview_.symbols.size()));
  IMComponents::KeyValue("Branches", std::to_string(preview_.segments.size()));
  IMComponents::KeyValue("Marks", std::to_string(preview_.marks.size()));
  if (item_.meshes.empty()) {
    IMComponents::HelpBox("Nothing to draw: no F with a radius, and no "
                          "marks with a model",
                          IMComponents::Message::Info);
    return;
  }
  const float width = ImGui::GetContentRegionAvail().x;
  view_.RenderView(item_, ImVec2(width, std::min(width * 1.2f, 420.0f)));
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
