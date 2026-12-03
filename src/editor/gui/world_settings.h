#ifndef WORLD_SETTINGS_H
#define WORLD_SETTINGS_H

#include <imgui.h>
#include "editor/gui/components/inspectable_components.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/renderer/skybox/skybox.h"
#include "engine/renderer/skybox/time_of_day.h"
#include "engine/time/time.h"

namespace Panels {

inline void WorldSettings() {
  ImGui::BeginChild("WorldSettings", ImVec2(0, 0), false);

  // The world clock that time-driven systems (day cycles, weather events,
  // water) read
  if (ImGui::CollapsingHeader("World Clock", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Indent();
    ImGui::Text("%.0f s", Time::World());
    float scale = static_cast<float>(Time::GetTimeScale());
    if (ImGui::SliderFloat("Time Scale", &scale, 0.0f, 100.0f, "%.2f",
                           ImGuiSliderFlags_Logarithmic))
      Time::SetTimeScale(scale);
    ImGui::Text("Skip:");
    for (const auto& [label, seconds] :
         {std::pair{"1 min", 60.0}, std::pair{"10 min", 600.0},
          std::pair{"1 h", 3600.0}}) {
      ImGui::SameLine();
      if (ImGui::SmallButton(label))
        Time::SetWorld(Time::World() + seconds);
    }
    ImGui::Unindent();
  }

  Skybox* skybox = Runtime::BuildGlobalResources().skybox;
  if (!skybox) {
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() * 0.4f);
    ImGui::TextDisabled("No skybox available");
    ImGui::EndChild();
    return;
  }

  // ═══════════════════════════════════════════════════════════
  //  SKY & ATMOSPHERE
  // ═══════════════════════════════════════════════════════════
  // The sky follows the scene's Sky Atmosphere and its sun light; the day
  // cycle only turns that light
  if (ImGui::CollapsingHeader("Sky & Atmosphere",
                              ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Indent();
    ECS& world = ECS::Main();

    // A view of the chosen entity's Spin or Orbit; by default the day where
    // the camera is (the planet's own, or its sun's cycle)
    ImGui::SeparatorText("Time of Day");
    const glm::vec3 viewpoint =
        std::get<0>(Runtime::GetSceneViewPipeline().GetGodCamera())
            .position_;
    static Entity picked = entt::null;
    if (picked != entt::null && !TimeOfDay::HasCycle(world, picked))
      picked = entt::null;
    const Entity chosen = TimeOfDay::Find(world, picked, viewpoint);
    const auto name_of = [&](Entity entity) {
      return world.Get<TransformComponent>(entity).name_;
    };
    const std::string shown =
        chosen == entt::null ? "None"
        : picked == entt::null
            ? "Viewer's Day (" + name_of(chosen) + ")"
            : name_of(chosen);
    if (ImGui::BeginCombo("Cycle", shown.c_str())) {
      if (ImGui::Selectable("Viewer's Day", picked == entt::null))
        picked = entt::null;
      for (auto [entity, transform] : world.View<TransformComponent>().each())
        if (TimeOfDay::HasCycle(world, entity)) {
          ImGui::PushID(static_cast<int>(entity));
          if (ImGui::Selectable(transform.name_.c_str(), entity == picked))
            picked = entity;
          ImGui::PopID();
        }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The entity whose Spin or Orbit is the day; by "
                        "default the day where the camera is: its planet's "
                        "own (a Spin turning its lighting), else its sun's");

    if (chosen == entt::null) {
      const Entity sun = Atmosphere::Gather(world, viewpoint).sun_light;
      if (sun == entt::null) {
        IMComponents::HelpBox("No directional light to make a day with: add "
                              "one, then a Spin or an Orbit");
      } else if (ImGui::Button("Add Day Cycle")) {
        TimeOfDay::AddDay(world, sun, 1200.0, 0.5);
      } else if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Gives the sun light a Spin: a 20 minute day "
                          "that rises in +x, now at noon");
      }
    } else {
      // The day turns this light, but the sky follows another
      const Entity sky_sun = Atmosphere::Gather(world, viewpoint).sun_light;
      const bool system_sun =
          world.Has<DirectionalLightComponent>(chosen) &&
          world.Get<DirectionalLightComponent>(chosen).sun_index_ >= 0;
      if (!system_sun && world.Has<DirectionalLightComponent>(chosen) &&
          sky_sun != entt::null && sky_sun != chosen &&
          IMComponents::HelpBox("The sky follows " + name_of(sky_sun) +
                                    ", not " + name_of(chosen),
                                IMComponents::Message::Warning,
                                ("Make " + name_of(chosen) +
                                 " the Sky's Sun")
                                    .c_str()))
        InspectableComponents::MakeSkySun(chosen);

      // One day per system (the reference game's), or this sun's own for
      // the planets that pick it
      static bool whole_system = true;
      const bool shared = TimeOfDay::System(world, chosen).size() > 1;
      if (shared) {
        IMComponents::Checkbox("Whole System", &whole_system);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Changes every sun of %s's system alike, so they "
                            "keep together; off: only %s, for the planets "
                            "whose atmosphere picks it (their own day)",
                            name_of(chosen).c_str(), name_of(chosen).c_str());
      }
      const bool system = shared && whole_system;

      const bool still = TimeOfDay::Period(world, chosen) <= 0.0;
      if (still)
        IMComponents::HelpBox(name_of(chosen) +
                                  "'s cycle has no length: set its Day "
                                  "Length below",
                              IMComponents::Message::Warning);
      IMComponents::BeginDisabledIf(still, "The cycle has no length");
      const float fraction =
          static_cast<float>(TimeOfDay::Get(world, chosen));
      ImGui::Text("Cycle Time: %s", TimeOfDay::Text(fraction).c_str());
      float hours = fraction * 24.0f;
      if (ImGui::SliderFloat("##TimeSlider", &hours, 0.0f, 24.0f, "%.1f h"))
        TimeOfDay::Set(world, chosen, hours / 24.0f, system);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Where the cycle is, as hours of a day (0: its "
                          "angle 0); sets its offset");

      bool paused = TimeOfDay::Paused(world, chosen);
      if (IMComponents::Checkbox("Pause Cycle", &paused))
        TimeOfDay::SetPaused(world, chosen, paused, system);
      IMComponents::EndDisabledIf();
      float minutes =
          static_cast<float>(TimeOfDay::Period(world, chosen) / 60.0);
      if (ImGui::DragFloat("Day Length", &minutes, 0.1f, 0.0f, 1440.0f,
                           "%.1f min"))
        TimeOfDay::SetPeriod(world, chosen, minutes * 60.0, system);

      IMComponents::BeginDisabledIf(still, "The cycle has no length");
      ImGui::Text("Presets:");
      for (const auto& [label, time] :
           {std::pair{"00:00", 0.0f}, std::pair{"06:00", 0.25f},
            std::pair{"12:00", 0.5f}, std::pair{"18:00", 0.75f}}) {
        ImGui::SameLine();
        if (ImGui::SmallButton(label))
          TimeOfDay::Set(world, chosen, time, system);
      }
      IMComponents::EndDisabledIf();
    }

    ImGui::Separator();

    if (ImGui::TreeNode("Advanced Sky Parameters")) {
      SkyboxParams params = skybox->GetParams();
      bool changed = false;
      changed |= ImGui::SliderFloat("Sun Angular Radius",
                                    &params.sun_angular_radius, 0.001f, 0.05f,
                                    "%.4f");
      changed |= ImGui::SliderFloat("Bloom", &params.bloom, 0.0f, 5.0f);
      changed |= ImGui::SliderFloat("Exposure", &params.exposure, 0.01f, 2.0f);
      if (changed)
        skybox->SetParams(params);

      if (ImGui::Button(ICON_FA_ROTATE_LEFT " Reset Defaults"))
        skybox->SetParams(SkyboxParams());

      ImGui::TreePop();
    }

    ImGui::Unindent();
  }

  // ═══════════════════════════════════════════════════════════
  //  LIGHTING
  // ═══════════════════════════════════════════════════════════
  if (ImGui::CollapsingHeader(ICON_FA_LIGHTBULB " Lighting")) {
    ImGui::Indent();
    const AtmosphereView& sky = skybox->GetView();
    if (sky.sun_light == entt::null) {
      ImGui::TextDisabled("No sun: add a directional light");
    } else {
      ImGui::Text("Sun Direction: (%.2f, %.2f, %.2f)", sky.sun_direction.x,
                  sky.sun_direction.y, sky.sun_direction.z);
      glm::vec3 radiance = sky.sun_radiance;
      ImGui::ColorEdit3("Sun Color", &radiance.x,
                        ImGuiColorEditFlags_DisplayRGB |
                            ImGuiColorEditFlags_NoInputs |
                            ImGuiColorEditFlags_HDR);
      ImGui::TextDisabled("(From the atmosphere sun light)");
    }
    ImGui::Unindent();
  }

  // ═══════════════════════════════════════════════════════════
  //  RENDERING
  // ═══════════════════════════════════════════════════════════
  if (ImGui::CollapsingHeader(ICON_FA_DESKTOP " Rendering")) {
    ImGui::Indent();
    auto& pipeline = Runtime::GetSceneViewPipeline();
    IMComponents::Checkbox("Wireframe Mode", &pipeline.wireframe_);
    IMComponents::Checkbox("Show Skybox", &pipeline.show_skybox_);
    IMComponents::Checkbox("Show Gizmos", &pipeline.show_gizmos_);
    ImGui::Unindent();
  }

  // ═══════════════════════════════════════════════════════════
  //  POST-PROCESSING
  // ═══════════════════════════════════════════════════════════
  if (ImGui::CollapsingHeader(ICON_FA_WAND_MAGIC_SPARKLES " Post-Processing")) {
    ImGui::Indent();

    // Darkens the sky light only, direct lights are unaffected
    // TODO: move to a post-process volume/profile (UE: Post Process Volume)
    ImGui::SeparatorText("Ambient Occlusion");
    auto& ao = Runtime::GetSceneViewPipeline().GetAmbientOcclusionSettings();
    IMComponents::Checkbox("Enabled##ambient_occlusion", &ao.enabled);
    ImGui::SliderInt("Samples", &ao.samples, 1, 64);
    ImGui::SliderFloat("Radius", &ao.radius, 0.05f, 5.0f, "%.2f");
    ImGui::SliderFloat("Bias", &ao.bias, 0.0f, 0.2f, "%.3f");
    ImGui::SliderFloat("Power", &ao.power, 0.1f, 4.0f, "%.2f");

    ImGui::Unindent();
  }

  ImGui::EndChild();
}

}  // namespace Panels

#endif  // WORLD_SETTINGS_H