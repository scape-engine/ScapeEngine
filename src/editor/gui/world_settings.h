#ifndef WORLD_SETTINGS_H
#define WORLD_SETTINGS_H

#include <imgui.h>
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/renderer/skybox/skybox.h"
#include "engine/renderer/skybox/time_of_day.h"
#include "engine/time/time.h"

namespace Panels {

inline void WorldSettings() {
  ImGui::BeginChild("WorldSettings", ImVec2(0, 0), false);

  // The world clock that time-driven systems (weather events, water) read
  // TODO: the day cycle (TimeOfDay) reads its time from it too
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

    ImGui::SeparatorText("Time of Day");
    ImGui::Text("Current Time: %s",
                TimeOfDay::Text(TimeOfDay::Get()).c_str());

    float hours = TimeOfDay::Get() * 24.0f;
    if (ImGui::SliderFloat("##TimeSlider", &hours, 0.0f, 24.0f, "%.1f h"))
      TimeOfDay::Set(world, hours / 24.0f);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Turns the atmosphere sun light");

    ImGui::Spacing();

    bool paused = TimeOfDay::Paused();
    if (IMComponents::Checkbox("Pause Cycle", &paused))
      TimeOfDay::SetPaused(paused);

    if (!paused) {
      float speed = TimeOfDay::Speed();
      if (ImGui::SliderFloat("Cycle Speed", &speed, 0.0f, 1.0f, "%.3f"))
        TimeOfDay::SetSpeed(speed);
      ImGui::SameLine();
      if (ImGui::Button(ICON_FA_ROTATE_LEFT "##Speed"))
        TimeOfDay::SetSpeed(0.05f);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Reset Speed");
    }

    ImGui::Spacing();
    ImGui::Text("Presets:");
    for (const auto& [label, time] :
         {std::pair{"Dawn", 0.25f}, std::pair{"Noon", 0.5f},
          std::pair{"Dusk", 0.75f}, std::pair{"Midnight", 0.0f}}) {
      ImGui::SameLine();
      if (ImGui::SmallButton(label))
        TimeOfDay::Set(world, time);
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