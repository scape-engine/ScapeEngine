#include "inspectable_components.h"

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <unordered_map>
#include <vector>

#include "editor/editor_ui.h"
#include "editor/events.h"
#include "editor/runtime/runtime.h"
#include "editor/gui/icons/asset_icons.h"
#include "editor/gui/styles/editor_styles.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"

#include "generator_properties.h"
#include "im_components.h"
#include "instance_edits.h"

#include "engine/core/item_id.h"
#include "engine/animation/animation.h"
#include "engine/ecs/components/instance_source_component.h"
#include "engine/ecs/components/instanced_mesh_component.h"
#include "engine/context/engine_context.h"  // ! should be removed?
#include "engine/pcg/generator_resource.h"  // ! should be removed?
#include "engine/pcg/points/spawner_generator.h"
#include "engine/pcg/stage.h"
#include "engine/renderer/primitives/shapes.h"
#include "engine/scene/model_entity_factory.h"
#include "engine/renderer/skybox/atmosphere.h"
#include "engine/time/time.h"
#include "engine/transform/motion.h"
#include "engine/transform/transform.h"
// TODO: #include "rendering/icons/icon_pool.h"

namespace InspectableComponents {

//=============================================================================
// INTERNAL STATE
//=============================================================================

// Store collapsed state for each component
std::unordered_map<uint32_t, bool> g_opened;

// Top-left of the component currently being drawn
ImVec2 g_component_top;
// Components open at once: a section inside one is a foldout, not a box
int g_component_depth = 0;
// Whether each open section is a foldout, innermost last
std::vector<bool> g_section_foldouts;

// Return pointer to opened state
bool* _IsOpened(uint32_t component_id) {
  return &g_opened[component_id];
}

// Remove ECS component from entity
template <typename T>
void _EcsRemove(Entity entity) {
  ECS::Main().Remove<T>(entity);
}

//=============================================================================
// COMPONENT HEADER DRAWING
//=============================================================================

/**
 *
 * Draw a component header, return true if expanded
 * - Set enabledPtr to nullptr if component can't be disabled
 * - Set removedPtr to nullptr if component can't be removed
 * - Set alwaysOpened to true for components that can't be collapsed
 *
 */
// Whether the entity drawn may lose components (AllowRemoving)
static bool g_allow_removing = true;

void AllowRemoving(bool allow) { g_allow_removing = allow; }

bool _BeginComponent(const std::string& identifier,
                     uint32_t icon,  // TODO: Use IconPool texture ID
                     bool* enabled_ptr = nullptr, bool* removed_ptr = nullptr,
                     bool always_opened = false) {
  if (!g_allow_removing)
    removed_ptr = nullptr;
  ImDrawList& draw_list = *ImGui::GetWindowDrawList();

  const float header_height = EditorSizes::header_bar_height;
  const float pad_x = 10.0f;
  const float radius = 6.0f;
  ImFont* small = EditorStyles::GetFonts().s;

  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 p1 =
      ImVec2(p0.x + ImGui::GetContentRegionAvail().x, p0.y + header_height);

  uint32_t component_id = entt::hashed_string::value(identifier.c_str());
  bool* opened_ptr = _IsOpened(component_id);
  const bool opened = always_opened || *opened_ptr;

  // HEADER BACKGROUND (only top corners rounded while open)
  draw_list.AddRectFilled(
      p0, p1, EditorColor::surface_3, radius,
      opened ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll);
  if (!opened)
    draw_list.AddRect(p0, p1, EditorColor::line_strong, radius, 0, 1.0f);

  // CHEVRON
  float x = p0.x + pad_x;
  if (!always_opened) {
    IMComponents::Glyph(draw_list, ImVec2(x, p0.y),
                        ImVec2(12.0f, header_height),
                        opened ? ICON_FA_CHEVRON_DOWN : ICON_FA_CHEVRON_RIGHT,
                        EditorColor::chevron, small);
    x += 12.0f + 8.0f;
  }

  // ENABLED CHECKBOX
  if (enabled_ptr) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f, 2.0f));
    const float box = ImGui::GetFrameHeight();
    const ImVec2 restore = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(x, p0.y + (header_height - box) * 0.5f));
    IMComponents::Checkbox(("##enabled_" + identifier).c_str(), enabled_ptr);
    const float checkbox_w = ImGui::GetItemRectSize().x;
    ImGui::SetCursorScreenPos(restore);
    ImGui::PopStyleVar();
    x += checkbox_w + 6.0f;
  }

  // TITLE
  ImFont* font = EditorStyles::GetFonts().p;
  draw_list.AddText(font, font->FontSize,
                    ImVec2(x, p0.y + (header_height - font->FontSize) * 0.5f),
                    EditorColor::text, identifier.c_str());

  // GRIP (2x4 dots, placeholder for drag-reordering)
  float right = p1.x - pad_x;
  const float dot = 1.0f;
  const float step = 4.0f;
  for (int col = 0; col < 4; ++col)
    for (int row = 0; row < 2; ++row)
      draw_list.AddCircleFilled(
          ImVec2(right - dot - col * step,
                 p0.y + header_height * 0.5f + (row - 0.5f) * step),
          dot, EditorColor::text_disabled);
  right -= 3.0f * step + 2.0f * dot + 8.0f;

  // REMOVE BUTTON
  bool remove_clicked = false;
  if (removed_ptr) {
    const ImVec2 x_min = ImVec2(right - 16.0f, p0.y);
    const bool x_hovered =
        ImGui::IsMouseHoveringRect(x_min, ImVec2(right, p1.y));
    IMComponents::Glyph(
        draw_list, x_min, ImVec2(16.0f, header_height), ICON_FA_XMARK,
        x_hovered ? EditorColor::error : EditorColor::text_disabled, small);
    if (x_hovered && ImGui::IsMouseClicked(0)) {
      *removed_ptr = true;
      remove_clicked = true;
    }
  }

  // TOGGLE (left click anywhere on the header except the controls)
  if (!always_opened && ImGui::IsMouseHoveringRect(p0, p1) &&
      ImGui::IsMouseClicked(0) && !remove_clicked && !ImGui::IsAnyItemHovered())
    *opened_ptr = !*opened_ptr;

  ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
  if (!opened) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f));  // gap to next component
    return false;
  }

  // BODY: auto-height child gives padding on both sides
  g_component_top = p0;
  ++g_component_depth;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad_x, 8.0f));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
  ImGui::BeginChild(
      ("##body_" + identifier).c_str(), ImVec2(0.0f, 0.0f),
      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);

  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  return true;
}

void _EndComponent() {
  ImGui::EndChild();
  --g_component_depth;

  // Drawn on the parent list, which renders before the child: ends up behind
  ImDrawList& draw_list = *ImGui::GetWindowDrawList();
  const float radius = 6.0f;
  const ImVec2 body_min = ImGui::GetItemRectMin();
  const ImVec2 body_max = ImGui::GetItemRectMax();

  draw_list.AddRectFilled(body_min, body_max, EditorColor::surface_2, radius,
                          ImDrawFlags_RoundCornersBottom);

  draw_list.AddRect(ImVec2(body_min.x, g_component_top.y), body_max,
                    EditorColor::line_strong, radius, 0, 1.0f);

  ImGui::Dummy(ImVec2(0.0f, 4.0f));  // gap to next component
}

//=============================================================================
// HELPER WIDGETS
//=============================================================================
void _Headline(const std::string& label) {
  IMComponents::Label(label, EditorStyles::GetFonts().h4_bold);
  ImGui::Dummy(ImVec2(0.0f, 1.0f));
}

void Headline(const std::string& label) {
  _Headline(label);
}

void _SpacingS() {
  ImGui::Dummy(ImVec2(0.0f, 3.0f));
}

void _SpacingM() {
  ImGui::Dummy(ImVec2(0.0f, 10.0f));
}

bool BeginSection(const std::string& title, bool always_opened) {
  const bool foldout = g_component_depth > 0;
  const bool opened =
      foldout ? always_opened || IMComponents::Foldout(title.c_str())
              : _BeginComponent(title, 0, nullptr, nullptr, always_opened);
  if (opened)
    g_section_foldouts.push_back(foldout);
  return opened;
}

void EndSection() {
  const bool foldout = g_section_foldouts.back();
  g_section_foldouts.pop_back();
  if (foldout)
    _SpacingS();
  else
    _EndComponent();
}

//=============================================================================
// COMPONENT INSPECTABLES
//=============================================================================
void DrawTransform(Entity entity, TransformComponent& transform) {
  // TODO: Use IconPool here, IconPool::get("transform")
  if (_BeginComponent("Transform", 0, nullptr, nullptr, true)) {
    _Headline("Properties");

    IMComponents::Input("Position", transform.position_);
    IMComponents::Input("Rotation", transform.euler_angles_);
    IMComponents::Input("Scale", transform.scale_);

    if (Transform::HasParent(transform)) {
      auto& parent = Transform::GetParent(transform);
      IMComponents::Label("Parent: " + parent.name_);
    }

    IMComponents::Label("ID: " + std::to_string(transform.id_));
    IMComponents::Label("Depth: " + std::to_string(transform.depth_));

    if (Transform::HasParent(transform)) {
      IMComponents::VectorLabel(
          "World Position", Transform::GetPosition(transform, Space::WORLD));
      IMComponents::VectorLabel("World Scale",
                                Transform::GetScale(transform, Space::WORLD));
    }

    // Apply changes
    Transform::SetPosition(transform, transform.position_);
    Transform::SetEulerAngles(transform, transform.euler_angles_);
    Transform::SetScale(transform, transform.scale_);

    _EndComponent();
  }
}

void DrawMeshRenderer(Entity entity, MeshRendererComponent& mesh_renderer) {
  bool removed = false;

  // TODO: Use IconPool here, IconPool::Get("mesh_renderer")
  if (_BeginComponent("Mesh Renderer", 0, &mesh_renderer.enabled_, &removed)) {
    _Headline("General");

    // TODO: meshRenderer.mesh->vao() instead of IndexCount
    if (mesh_renderer.mesh_) {
      IMComponents::Label("Index Count: " +
                          std::to_string(mesh_renderer.mesh_->IndexCount()));
    } else {
      ImGui::TextDisabled("No mesh assigned");
    }

    // A supershape's two curves, held while edited; its mesh made again once
    // no edit is under way
    static Entity held_entity{};
    static bool held_dirty = false;
    static Math::SuperFormula held[2];
    const std::string prefix = "primitive:";
    Math::SuperFormula parsed[2];
    if (mesh_renderer.source_.rfind(prefix, 0) == 0 &&
        Shapes::ParseSuperShape(mesh_renderer.source_.substr(prefix.size()),
                                parsed[0], parsed[1])) {
      if (held_entity != entity || !held_dirty) {
        held[0] = parsed[0];
        held[1] = parsed[1];
        held_entity = entity;
      }
      const char* kCurves[] = {"Longitude", "Latitude"};
      for (int k = 0; k < 2; ++k) {
        _Headline(kCurves[k]);
        ImGui::PushID(k);
        Math::SuperFormula& f = held[k];
        const auto slider = [&](const char* label, float& v, float lo,
                                float hi, const char* tip) {
          held_dirty |= IMComponents::Slider(label, v, lo, hi, "%.2f", tip);
        };
        slider("Symmetry (m)", f.m, 0.0f, 24.0f,
               "Lobes or corners round the curve; 0 a circle");
        slider("n1", f.n1, 0.05f, 20.0f, "How round (high) or pinched (low)");
        slider("n2", f.n2, 0.05f, 20.0f, "The cosine half's sharpness");
        slider("n3", f.n3, 0.05f, 20.0f, "The sine half's sharpness");
        slider("a", f.a, 0.05f, 4.0f, "Stretches the cosine half");
        slider("b", f.b, 0.05f, 4.0f, "Stretches the sine half");
        ImGui::PopID();
      }
      if (held_dirty && !ImGui::IsAnyItemActive()) {
        held_dirty = false;
        ModelEntityFactory::AttachPrimitive(
            ECS::Main(), entity, Shapes::SuperShapeName(held[0], held[1]));
      }
    }

    // TODO: Use Material display instead ?
    // if (renderer.material_) {
    //   _Label("Material ID: " + std::to_string(renderer.material_->GetId()));
    // }

    _EndComponent();
  }

  if (removed)
    _EcsRemove<MeshRendererComponent>(entity);
}

void DrawCamera(Entity entity, CameraComponent& camera) {
  bool removed = false;

  // TODO: Do IconPool::Get("camera")
  if (_BeginComponent("Camera", 0, &camera.enabled_, &removed)) {
    _Headline("General");

    IMComponents::Input("FOV", camera.fov_);
    IMComponents::Input("Near", camera.near_plane_);
    IMComponents::Input("Far", camera.far_plane_);

    _EndComponent();
  }

  if (removed)
    _EcsRemove<CameraComponent>(entity);
}

// A light's shadow settings, not editable yet: what the editor does (`cast`)
static void _ShadowPlaceholders(bool cast) {
  IMComponents::BeginDisabledIf(true, "Not editable yet");
  bool soft = cast;
  IMComponents::Input("Cast Shadows", cast);
  IMComponents::Input("Soft Shadows", soft);
  IMComponents::EndDisabledIf();
  IMComponents::HelpBox("In-editor shadows aren't dynamic yet, so these "
                        "can't be changed");
}

void MakeSkySun(Entity light) {
  auto& ecs = ECS::Main();
  Atmosphere::SetSun(ecs, light);
  Runtime::Project().MarkSceneDirty();
  // Spawners remake their lights from their components: the flag goes there
  // too, so a respawn keeps it
  const auto* instance = ecs.Reg().try_get<ProceduralInstanceComponent>(light);
  for (auto [volume_entity, volume] : ecs.View<VolumeComponent>().each()) {
    auto resource =
        EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
            volume.generator_id);
    if (!resource || !resource->Get() ||
        resource->GetGeneratorType() != PCG::GeneratorType::Spawner)
      continue;
    auto& spawner = static_cast<PCG::SpawnerGenerator&>(*resource->Get());
    if (!spawner.components.contains("directional_light"))
      continue;
    spawner.components["directional_light"]["atmosphere_sun_"] =
        instance && instance->source_ == volume_entity;
  }
}

// Where the scene view's camera is: whose sky the panels describe
static glm::vec3 _Viewpoint() {
  return std::get<0>(Runtime::GetSceneViewPipeline().GetGodCamera())
      .position_;
}

void DrawDirectionalLightComponent(
    Entity entity, DirectionalLightComponent& directional_light) {
  bool removed = false;

  // TODO: Use IconPool here, IconPool::Get("directional_light")
  if (_BeginComponent("Directional Light", 0, &directional_light.enabled_,
                      &removed)) {
    _Headline("Properties");

    IMComponents::Input("Intensity", directional_light.intensity_);
    IMComponents::ColorPicker("Color", directional_light.color_);
    IMComponents::Input(
        "Atmosphere Sun", directional_light.atmosphere_sun_,
        "The sky's sun: its disk and the sky's light follow this light, and "
        "the day cycle turns it. Without one, any directional light");
    IMComponents::Input("Sun Index", directional_light.sun_index_, 0.05f,
                        "Which sun of a star system this light is (-1: "
                        "none). A planet's atmosphere picks its sun by this "
                        "index; the system's other suns light nothing there");
    directional_light.sun_index_ = std::max(directional_light.sun_index_, -1);
    IMComponents::BeginDisabledIf(directional_light.sun_index_ < 0,
                                  "Not a star system's sun (Sun Index -1)");
    IMComponents::Drag("Reference Distance",
                       directional_light.reference_distance_, 1000.0f, 0.0f,
                       1e12f, "%.0f m",
                       "For planets lit by Position: its intensity is the "
                       "one at this distance, falling off with the square "
                       "of a planet's distance beyond (0: no falloff)");
    IMComponents::EndDisabledIf();
    IMComponents::Drag("Light Clamp", directional_light.light_clamp_, 0.5f,
                       0.0f, 180.0f, "%.1f deg",
                       "Near the ground, surfaces are lit from within this "
                       "angle of up, mirrored once the light sets (180: "
                       "lit from where it is). The sky still shows it");
    IMComponents::BeginDisabledIf(directional_light.light_clamp_ >= 180.0f,
                                  "Light Clamp is off (180 deg)");
    IMComponents::Drag("Clamp Fade Start", directional_light.clamp_fade_start_,
                       10.0f, 0.0f, 1e7f, "%.0f m",
                       "Height the clamp starts fading out at");
    IMComponents::Drag("Clamp Fade Length",
                       directional_light.clamp_fade_length_, 10.0f, 0.0f,
                       1e7f, "%.0f m", "Height over which it fades out");
    IMComponents::EndDisabledIf();

    // Another light is the sky's: this one only lights surfaces, or, one of
    // a system's suns, maybe nothing at the camera's planet
    const AtmosphereView sky = Atmosphere::Gather(ECS::Main(), _Viewpoint());
    const Entity sky_sun = sky.sun_light;
    const bool lights_here = sky_sun == entity || std::any_of(
        sky.suns.begin(), sky.suns.end(),
        [&](const AtmosphereView::Sun& sun) {
          return sun.light == entity && sun.lights;
        });
    if (directional_light.sun_index_ >= 0) {
      if (directional_light.enabled_ && !lights_here)
        IMComponents::HelpBox(
            "The camera's planet isn't lit by this sun: its atmosphere's Sun "
            "Index is another, and it lights by Direction or with All Suns "
            "off");
    } else if (directional_light.enabled_ && sky_sun != entt::null &&
               sky_sun != entity &&
               IMComponents::HelpBox(
            "The sky follows " +
                ECS::Main().Get<TransformComponent>(sky_sun).name_ +
                "; this light only lights surfaces",
            IMComponents::Message::Info, "Make This the Sky's Sun"))
      MakeSkySun(entity);

    _SpacingS();
    _Headline("Shadows");

    // TODO: Shadow settings
    _ShadowPlaceholders(true);

    _EndComponent();
  }

  if (removed)
    _EcsRemove<DirectionalLightComponent>(entity);
}

void DrawSkyAtmosphereComponent(Entity entity,
                                SkyAtmosphereComponent& atmosphere) {
  bool removed = false;

  if (_BeginComponent("Sky Atmosphere", 0, &atmosphere.enabled_, &removed)) {
    // A generated one is placed by its generator
    DrawSkyAtmosphereSettings(atmosphere,
                              FindOrigin(entity).volume == entt::null);
    _EndComponent();
  }

  if (removed)
    _EcsRemove<SkyAtmosphereComponent>(entity);
}

// A SkyGrade's colours, as fs_atmosphere_shell / fs_skybox grade them;
// `planet`: shown greyed, a planet sets them each frame
static void _DrawSkyGrade(SkyGrade& grade, bool planet) {
  if (!IMComponents::Foldout("Graded Colours"))
    return;
  IMComponents::BeginDisabledIf(planet, "Set each frame from the planet's "
                                        "sky colours (its Far Sky stage)");
  const auto vec4 = [](const char* label, glm::vec4& value,
                       const char* tooltip) {
    IMComponents::Row(
        label,
        [&] {
          ImGui::DragFloat4((std::string("##") + label).c_str(), &value.x,
                            0.001f);
          return ImGui::IsItemDeactivatedAfterEdit();
        },
        tooltip);
  };
  const auto colour = [](const char* label, glm::vec4& value,
                         const char* w_label, const char* tooltip) {
    glm::vec3 rgb(value);
    if (IMComponents::ColorPicker(label, rgb, tooltip))
      value = glm::vec4(rgb, value.w);
    IMComponents::Drag(w_label, value.w, 0.001f, -1e4f, 1e4f, "%.4f");
  };
  IMComponents::Drag("Air Depth", grade.air_depth, 0.001f, 0.001f, 1.0f,
                     "%.3f", "The air's top over the ground, a share of the "
                     "radius");
  IMComponents::Slider("March Steps", grade.march_steps, 1, 64,
                       "Steps the light is marched in through the air");
  colour("Sky", grade.sky_colour, "Sky Alpha",
         "Where the light is strong, the lower sky");
  colour("Sky Upper", grade.sky_upper_colour, "Solar Mie G",
         "Where it is weak, the upper sky");
  IMComponents::Drag("Upper Start", grade.sky_upper_start, 0.001f, 0.0f,
                     10.0f, "%.3f");
  colour("Sky Solar", grade.sky_solar_colour, "Solar Scale",
         "Round the sun");
  vec4("Gradient Speed", grade.sky_gradient_speed,
       "xyz: per channel speed, w: scale");
  colour("Horizon", grade.horizon_colour, "Horizon Alpha",
         "Where the light is brightest, low over the horizon");
  colour("Sun", grade.sun_colour, "Sun Mie G", "The sun's halo");
  vec4("Scattering", grade.scattering,
       "x: horizon, y: density, z: brightness, w: rayleigh weight");
  IMComponents::Drag("Sun Strength", grade.sun_strength, 0.1f, 0.0f, 1e4f,
                     "%.2f");
  IMComponents::Drag("Fog Fade Height", grade.fog_fade_height, 10.0f, 0.0f,
                     1e6f, "%.0f m",
                     "Over the ground, where these fade into the space "
                     "colours below");
  IMComponents::Drag("Fog Fade Length", grade.fog_fade_length, 10.0f, 1.0f,
                     1e6f, "%.0f m");
  vec4("Space Scattering", grade.space_scattering, "The same from space");
  IMComponents::Drag("Far Density", grade.space_far_density, 0.001f, 0.0f,
                     10.0f, "%.3f", "The density from 300 km up");
  colour("Space Sun", grade.space_sun_colour, "Space Sun Mie G",
         "The sun's halo from space");
  IMComponents::Drag("Space Sun Strength", grade.space_sun_strength, 0.1f,
                     0.0f, 1e4f, "%.2f");
  IMComponents::Drag("Sun 2 Mie G", grade.space_sun2_g, 0.0001f, -1.0f, 1.0f,
                     "%.5f");
  IMComponents::Drag("Sun 3 Mie G", grade.space_sun3_g, 0.0001f, -1.0f, 1.0f,
                     "%.5f");
  IMComponents::EndDisabledIf();
}

void DrawSkyAtmosphereSettings(SkyAtmosphereComponent& atmosphere,
                               bool placement) {
  _Headline("Planet");
  if (placement) {
    const char* modes[] = {"Planet Top at Entity", "Planet Center at Entity"};
    int mode = static_cast<int>(atmosphere.transform_mode_);
    if (IMComponents::Choice("Transform Mode", mode, modes,
                             IM_ARRAYSIZE(modes),
                             "Where the entity is: the ground under the sky "
                             "(flat scenes) or the planet's centre"))
      atmosphere.transform_mode_ = static_cast<AtmosphereTransformMode>(mode);
    IMComponents::Drag("Ground Radius", atmosphere.ground_radius_, 1000.0f,
                       1.0f, 1.0e9f, "%.0f m");
  }

  // The system's sun lighting it: the light with this Sun Index
  bool suns = false, found = false;
  for (auto [entity, light] :
       ECS::Main().View<DirectionalLightComponent>().each()) {
    suns |= light.sun_index_ >= 0;
    found |= light.sun_index_ == atmosphere.sun_index_;
  }
  IMComponents::BeginDisabledIf(!suns, "No light is a star system's sun "
                                       "(their Sun Index is -1)");
  const char* lightings[] = {"Position", "Direction"};
  int lighting = static_cast<int>(atmosphere.sun_lighting_);
  if (IMComponents::Choice("Sun Lighting", lighting, lightings,
                           IM_ARRAYSIZE(lightings),
                           "Position: each sun lights it from where it is, "
                           "so planets around a sun see it from different "
                           "sides; its day comes from a Spin turning its "
                           "lighting. Direction: along each sun light's own "
                           "direction, the same for every planet (the "
                           "reference game's one day per system)"))
    atmosphere.sun_lighting_ = static_cast<SunLighting>(lighting);
  IMComponents::Input("Sun Index", atmosphere.sun_index_, 0.05f,
                      "Its main sun, the one its sky draws and shadows "
                      "come from: the directional light with this Sun "
                      "Index. 0, the system's first, by default; another "
                      "gives it a sun of its own");
  atmosphere.sun_index_ = std::max(atmosphere.sun_index_, 0);
  IMComponents::BeginDisabledIf(
      atmosphere.sun_lighting_ != SunLighting::Position,
      "Lit by Direction: only the main sun lights it");
  IMComponents::Input("All Suns", atmosphere.all_suns_,
                      "Every sun of the system lights it (a planet of a "
                      "binary system lit by both); off: only the main one");
  IMComponents::EndDisabledIf();
  IMComponents::EndDisabledIf();
  if (suns && !found &&
      IMComponents::HelpBox("No light has Sun Index " +
                                std::to_string(atmosphere.sun_index_) +
                                ": the sky uses the Atmosphere Sun instead",
                            IMComponents::Message::Warning, "Use Sun Index 0"))
    atmosphere.sun_index_ = 0;
  IMComponents::Drag("Atmosphere Height", atmosphere.atmosphere_height_,
                     100.0f, 1.0f, 1.0e8f, "%.0f m",
                     "From the ground to the top of the air");
  IMComponents::Drag("Space Fade Start", atmosphere.space_fade_start_,
                     100.0f, 0.0f, 1.0e8f, "%.0f m",
                     "Above the ground, where the scattered sky starts "
                     "fading to space as the viewer climbs");
  IMComponents::Drag("Space Fade Length", atmosphere.space_fade_length_,
                     100.0f, 0.0f, 1.0e8f, "%.0f m",
                     "Over how many metres it fades; 0: never, the sky "
                     "shows from anywhere");
  IMComponents::Input("Space Through Air", atmosphere.space_through_air_,
                      "The space sky's colour shows through the air from "
                      "anywhere; off: only as the sky fades to space");
  IMComponents::ColorPicker("Ground Albedo", atmosphere.ground_albedo_);
  IMComponents::ColorPicker("Sun Tint", atmosphere.sun_tint_,
                            "Times its suns' light while this sky is shown: "
                            "the planet's own light colour");

  _SpacingS();
  _Headline("Graded");
  IMComponents::Slider("Graded", atmosphere.graded_, 0.0f, 1.0f, "%.2f",
                       "How much of the sky takes the graded colours below "
                       "(as the reference game's planet skies) in place of "
                       "the scattering: 0 scattered, 1 graded");
  _DrawSkyGrade(atmosphere.grade_, !placement);

  _SpacingS();
  _Headline("Rayleigh");
  IMComponents::ColorPicker("Scattering", atmosphere.rayleigh_scattering_);
  IMComponents::Drag("Scattering Scale",
                     atmosphere.rayleigh_scattering_scale_, 0.001f, 0.0f,
                     2.0f, "%.4f /km",
                     "Molecules: scatter blue most, the sky's colour");
  IMComponents::Drag("Scale Height", atmosphere.rayleigh_scale_height_,
                     10.0f, 1.0f, 1.0e6f, "%.0f m",
                     "The air thins by e every this many metres up");

  _SpacingS();
  _Headline("Mie");
  IMComponents::ColorPicker("Mie Scattering", atmosphere.mie_scattering_);
  IMComponents::Drag("Mie Scattering Scale",
                     atmosphere.mie_scattering_scale_, 0.0001f, 0.0f, 5.0f,
                     "%.5f /km", "Aerosols: the haze, brightest round the "
                     "sun");
  IMComponents::Drag("Absorption Scale", atmosphere.mie_absorption_scale_,
                     0.0001f, 0.0f, 5.0f, "%.5f /km");
  IMComponents::Slider("Anisotropy", atmosphere.mie_anisotropy_, 0.0f,
                       0.999f, "%.3f",
                       "How much more is scattered forwards, towards the "
                       "sun");
  IMComponents::Drag("Mie Scale Height", atmosphere.mie_scale_height_,
                     10.0f, 1.0f, 1.0e6f, "%.0f m");
}

void DrawVolumetricCloudComponent(Entity entity,
                                  VolumetricCloudComponent& clouds) {
  bool removed = false;

  if (_BeginComponent("Volumetric Cloud", 0, &clouds.enabled_, &removed)) {
    DrawVolumetricCloudSettings(clouds,
                                FindOrigin(entity).volume == entt::null);
    _EndComponent();
  }

  if (removed)
    _EcsRemove<VolumetricCloudComponent>(entity);
}

void DrawVolumetricCloudSettings(VolumetricCloudComponent& clouds,
                                 bool placement) {
  _Headline("Layer");
  IMComponents::Drag("Bottom Altitude", clouds.layer_bottom_altitude_,
                     50.0f, 0.0f, 1.0e7f, "%.0f m",
                     "From the ground to the bottom of the clouds");
  IMComponents::Drag("Layer Height", clouds.layer_height_, 50.0f, 1.0f,
                     1.0e7f, "%.0f m", "From the bottom to the top");
  IMComponents::DragRange("Bottom Fade", clouds.height_profile_.x,
                          clouds.height_profile_.y, 0.01f, 0.0f, 1.0f,
                          "%.2f",
                          "Where density rises, as fractions of the layer's "
                          "height: flat bottoms when short");
  IMComponents::DragRange("Top Fade", clouds.height_profile_.z,
                          clouds.height_profile_.w, 0.01f, 0.0f, 1.0f,
                          "%.2f",
                          "Where density falls: rounded tops when long, "
                          "thin sheets when both fades are near");
  if (placement)
    IMComponents::Drag("Planet Radius", clouds.planet_radius_, 1000.0f, 1.0f,
                       1.0e9f, "%.0f m",
                       "Without a Sky Atmosphere on this entity: the "
                       "ground's radius, the ground at the entity. With "
                       "one, its planet is used");

  _SpacingS();
  _Headline("Shape");
  IMComponents::Slider("Coverage", clouds.coverage_, 0.0f, 1.0f, "%.2f",
                       "How much of the sky is cloud");
  IMComponents::Drag("Density", clouds.density_, 0.001f, 0.0f, 10.0f,
                     "%.4f /m", "Extinction per metre inside a cloud");
  IMComponents::Drag("Shape Scale", clouds.shape_scale_, 100.0f, 1.0f,
                     1.0e7f, "%.0f m",
                     "Metres the cloud pattern repeats over");
  IMComponents::Drag("Detail Scale", clouds.detail_scale_, 10.0f, 1.0f,
                     1.0e6f, "%.0f m",
                     "Metres the edge detail repeats over");
  IMComponents::Slider("Detail Strength", clouds.detail_strength_, 0.0f,
                       1.0f, "%.2f", "How much the detail wears edges away");
  IMComponents::Input("Wind", clouds.wind_, 0.5f,
                      "Metres per second the clouds drift");

  _SpacingS();
  _Headline("Lighting");
  IMComponents::ColorPicker("Albedo", clouds.albedo_);
  IMComponents::Input("Fixed Ambient", clouds.fixed_ambient_,
                      "The light from the sky round the clouds is the "
                      "colour below; off: the air's sky light");
  IMComponents::BeginDisabledIf(!clouds.fixed_ambient_,
                                "Fixed Ambient is off: the air's sky light");
  IMComponents::ColorPicker("Ambient Colour", clouds.ambient_colour_,
                            "Per unit of the sun's light");
  IMComponents::Input("Ambient Tinted", clouds.ambient_tinted_,
                      "Per unit of the sun's light as the sky tints it "
                      "(Sun Tint, a planet's night light); off: the light's "
                      "own, the tint leaves it alone");
  IMComponents::EndDisabledIf();
  IMComponents::Slider("Phase G", clouds.phase_g_, -0.999f, 0.999f, "%.3f",
                       "Forward lobe: the silver lining towards the sun");
  IMComponents::Slider("Phase G2", clouds.phase_g2_, -0.999f, 0.999f,
                       "%.3f", "Back lobe");
  IMComponents::Slider("Phase Blend", clouds.phase_blend_, 0.0f, 1.0f,
                       "%.2f", "0: the forward lobe, 1: the back lobe");
  IMComponents::Slider("Multiscattering Contribution",
                       clouds.multi_scattering_contribution_, 0.0f, 1.0f,
                       "%.2f",
                       "Light of each further bounce, as UE's: brighter, "
                       "softer clouds");
  IMComponents::Slider("Multiscattering Occlusion",
                       clouds.multi_scattering_occlusion_, 0.0f, 1.0f,
                       "%.2f", "How much less each bounce is shadowed");
  IMComponents::Slider("Multiscattering Eccentricity",
                       clouds.multi_scattering_eccentricity_, 0.0f, 1.0f,
                       "%.2f", "How much less forward each bounce is");

  _SpacingS();
  _Headline("Tracing");
  IMComponents::Drag("Tracing Max Distance", clouds.tracing_max_distance_,
                     100.0f, 1.0f, 1.0e7f, "%.0f m",
                     "How far a view ray goes through the layer");
  IMComponents::Slider("View Sample Count Scale",
                       clouds.view_sample_count_scale_, 0.05f, 2.0f,
                       "%.2f", "Of 64 samples per view ray: quality "
                       "against cost");
  IMComponents::Drag("Fade Altitude", clouds.fade_altitude_, 10.0f, 0.0f,
                     1.0e7f, "%.0f m",
                     "Above the ground: the layer starts fading out as the "
                     "viewer rises past this");
  IMComponents::Drag("Fade Length", clouds.fade_length_, 10.0f, 0.0f, 1.0e7f,
                     "%.0f m", "Over which it fades out; 0: never");
}

// A colour about the sun: side on, facing it and facing from it
static void _Gradient(const std::string& prefix, DirectionalGradient& g) {
  IMComponents::ColorPicker(prefix + " Base", g.base_, "Side on to the sun");
  IMComponents::ColorPicker(prefix + " Toward", g.toward_, "Facing the sun");
  IMComponents::ColorPicker(prefix + " Away", g.away_, "Facing from it");
  IMComponents::Drag(prefix + " Power", g.power_, 0.01f, 0.0f, 64.0f, "%.2f",
                     "How sharply it turns: |cos|^power");
}

void DrawHeightFogComponent(Entity entity, HeightFogComponent& fog) {
  bool removed = false;

  if (_BeginComponent("Height Fog", 0, &fog.enabled_, &removed)) {
    DrawHeightFogSettings(fog, FindOrigin(entity).volume == entt::null);
    _EndComponent();
  }

  if (removed)
    _EcsRemove<HeightFogComponent>(entity);
}

void DrawHeightFogSettings(HeightFogComponent& fog, bool placement) {
  IMComponents::Input("In Space", fog.space_,
                      "No planet: only the layers draw, on the scene by its "
                      "distance, as seen from far above any ground (their "
                      "fade and far bands at their ends)");
  IMComponents::BeginDisabledIf(!fog.space_, "Only a fog in space");
  IMComponents::Input("Over Planets", fog.over_planets_,
                      "Seen over a planet's fog whose sphere the viewer is "
                      "outside of; off: only when no planet's fog is shown "
                      "(the reference game: the nearest planet's fog is seen "
                      "from anywhere)");
  IMComponents::EndDisabledIf();
  IMComponents::Input("Fog The Sky", fog.fog_sky_,
                      "Draws over the sky (the far plane) too; off: only on "
                      "the scene (the reference game)");
  IMComponents::BeginDisabledIf(fog.space_,
                                "In space only the layers draw");
  _Headline("Distance Fog");
  IMComponents::ColorPicker("Colour", fog.colour_);
  IMComponents::Drag("Density", fog.density_, 0.00001f, 0.0f, 1.0f,
                     "%.5f /m",
                     "Opacity 1 - exp(-(distance x density)^2) along the "
                     "view ray");
  IMComponents::Slider("Max Opacity", fog.max_opacity_, 0.0f, 1.0f, "%.2f");
  IMComponents::ColorPicker("Far Colour", fog.far_colour_,
                            "What the fog's colour turns toward far off");
  IMComponents::Drag("Far Density", fog.far_density_, 0.00001f, 0.0f, 1.0f,
                     "%.5f /m", "How soon it turns");
  IMComponents::Slider("Far Max", fog.far_max_, 0.0f, 1.0f, "%.2f",
                       "How far it turns");
  IMComponents::Drag("Sky Mip", fog.sky_mip_, 0.1f, 0.0f, 8.0f, "%.1f",
                     "The sky light's capture is read at this mip: blurred, "
                     "so its stars and horizon edge don't speck far ground");

  _SpacingS();
  _Headline("Height Fog");
  IMComponents::ColorPicker("Height Colour", fog.height_colour_);
  IMComponents::Drag("Height Density", fog.height_density_, 0.00001f, 0.0f,
                     1.0f, "%.5f /m");
  IMComponents::Drag("Height Offset", fog.height_offset_, 0.01f, -10.0f,
                     10.0f, "%.2f",
                     "Taken off the exponent: thicker near the viewer");
  IMComponents::Drag("Height Band", fog.height_band_, 1.0f, 0.0f, 1.0e6f,
                     "%.0f m",
                     "In full with the viewer at the ground (or the sea), "
                     "gone this far above or below it");
  IMComponents::Slider("Height Max", fog.height_max_, 0.0f, 1.0f, "%.2f");
  IMComponents::Drag("Height Fade Out", fog.height_fade_out_, 0.0001f, 0.0f,
                     1.0f, "%.4f /m", "How soon its colour shows");
  IMComponents::Drag("Sea Level", fog.sea_level_, 1.0f, -1.0e6f, 1.0e6f,
                     "%.0f m", "Over the ground radius");
  const auto band = [](const char* name, float& start, float& length,
                       const char* tooltip) {
    IMComponents::Drag(std::string(name) + " Start", start, 10.0f, 0.0f,
                       1.0e7f, "%.0f m", tooltip);
    IMComponents::Drag(std::string(name) + " Length", length, 10.0f, 0.0f,
                       1.0e7f, "%.0f m", "0: a step at the start");
  };
  band("Height Cap", fog.height_cap_start_, fog.height_cap_length_,
       "Viewer height over the ground: the height fog's opacity is capped "
       "away");
  IMComponents::Drag("Height Cap Power", fog.height_cap_power_, 0.01f, 0.0f,
                     16.0f, "%.2f", "The cap is (1 - share)^power");

  _SpacingS();
  _Headline("Planet");
  IMComponents::Drag("Shell Scale", fog.shell_scale_, 0.001f, 1.0f, 10.0f,
                     "%.3f", "Of the ground radius: no fog beyond it");
  if (placement)
    IMComponents::Drag("Planet Radius", fog.planet_radius_, 1000.0f, 1.0f,
                       1.0e9f, "%.0f m",
                       "Without a Sky Atmosphere on this entity: the "
                       "ground's radius, the ground at the entity. With "
                       "one, its planet is used");
  IMComponents::Drag("Ground Reach", fog.ground_reach_, 0.001f, 0.0f, 1.0f,
                     "%.3f",
                     "Of the ground radius: the scene this far above the "
                     "ground is the ground (layers' Ground Max Opacity; a "
                     "replacing layer draws only there)");
  IMComponents::EndDisabledIf();

  _SpacingS();
  _Headline("Layers");
  int enabled = 0;
  for (const FogLayer& layer : fog.layers_)
    enabled += layer.enabled_;
  if (enabled > HeightFogComponent::kMaxLayers &&
      IMComponents::HelpBox("Only the first " +
                                std::to_string(HeightFogComponent::kMaxLayers) +
                                " enabled layers draw",
                            IMComponents::Message::Warning, "Disable The Rest")) {
    int kept = 0;
    for (FogLayer& layer : fog.layers_)
      if (layer.enabled_ && ++kept > HeightFogComponent::kMaxLayers)
        layer.enabled_ = false;
  }
  const auto replacing = std::find_if(
      fog.layers_.begin(), fog.layers_.end(), [](const FogLayer& layer) {
        return layer.enabled_ && layer.blend_ == FogBlend::Replace;
      });
  size_t removed = fog.layers_.size();
  for (size_t i = 0; i < fog.layers_.size(); ++i) {
    FogLayer& layer = fog.layers_[i];
    ImGui::PushID(static_cast<int>(i));
    ImGui::SeparatorText(("Layer " + std::to_string(i + 1)).c_str());
    IMComponents::Input("Enabled", layer.enabled_);
    const char* blends[] = {"Over", "Replace"};
    int blend = static_cast<int>(layer.blend_);
    if (IMComponents::Choice("Blend", blend, blends, IM_ARRAYSIZE(blends),
                             "Over: drawn over the fog, on the scene. "
                             "Replace: the fog turns into it over its fade "
                             "band, on the ground only (the first such "
                             "layer; the rest draw over)"))
      layer.blend_ = static_cast<FogBlend>(blend);
    const bool replaces = layer.enabled_ && replacing != fog.layers_.end() &&
                          &*replacing == &layer;
    if (layer.blend_ == FogBlend::Replace && layer.enabled_ && !replaces)
      IMComponents::HelpBox("An earlier layer replaces the fog: this one "
                            "draws over it",
                            IMComponents::Message::Info);
    IMComponents::Input("Per Radius", layer.per_radius_,
                        "Densities per planet radius, not per metre");
    const char* per = layer.per_radius_ ? "%.3f /R" : "%.5f /m";
    const float step = layer.per_radius_ ? 0.01f : 0.00001f;
    const float most = layer.per_radius_ ? 1000.0f : 1.0f;
    IMComponents::Drag("Density", layer.density_, step, 0.0f, most, per,
                       "Opacity 1 - exp(-(distance x density)^2)");
    band("Far", layer.far_start_, layer.far_length_,
         "Viewer height: the density turns to the far one, the sunlight "
         "comes in; 0 length: none");
    IMComponents::BeginDisabledIf(layer.far_length_ <= 0.0f,
                                  "No far band: its length is 0");
    IMComponents::Drag("Far Density", layer.far_density_, step, 0.0f, most,
                       per);
    IMComponents::EndDisabledIf();
    IMComponents::Slider("Max Opacity", layer.max_opacity_, 0.0f, 1.0f,
                         "%.2f");
    IMComponents::Slider("Ground Max Opacity", layer.ground_max_opacity_,
                         0.0f, 1.0f, "%.2f",
                         "On the ground the fog's haze sits on");
    IMComponents::Drag("Min Height", layer.min_height_, 10.0f, 0.0f, 1.0e7f,
                       "%.0f m", "Drawn only with the viewer above it");
    band("Fade", layer.fade_start_, layer.fade_length_,
         layer.blend_ == FogBlend::Replace
             ? "Viewer height: the fog turns into this layer"
             : "Viewer height: the layer eases in");
    IMComponents::BeginDisabledIf(layer.blend_ == FogBlend::Replace,
                                  "A replacing layer leads the hand-over");
    IMComponents::BeginDisabledIf(
        replacing == fog.layers_.end(),
        "No enabled layer replaces the fog: its own bands are used");
    IMComponents::Input("Follow Replace", layer.follow_replace_,
                        "Faded in with the replacing layer's fade and far "
                        "bands, its density from the fog's");
    IMComponents::EndDisabledIf();
    IMComponents::EndDisabledIf();
    _Gradient("High", layer.gradient_);
    _Gradient("Low", layer.low_gradient_);
    IMComponents::Drag("Colour Start", layer.colour_start_, 10.0f, 0.0f,
                       1.0e7f, "%.0f m",
                       "Viewer height: from the low colours to the high ones");
    IMComponents::Drag("Colour Length", layer.colour_length_, 10.0f, 0.0f,
                       1.0e7f, "%.0f m", "0: a step at the start");
    IMComponents::Drag("Near Distance", layer.near_distance_, 1.0f, 0.0f,
                       1.0e7f, "%.0f m",
                       "Near the viewer the colour gives way to the near "
                       "colour, over this distance; 0: none");
    IMComponents::BeginDisabledIf(layer.near_distance_ <= 0.0f,
                                  "No near colour: its distance is 0");
    IMComponents::ColorPicker("Near Colour", layer.near_colour_);
    IMComponents::EndDisabledIf();
    IMComponents::Drag("Nearest Distance", layer.nearest_distance_, 1.0f,
                       0.0f, 1.0e7f, "%.0f m",
                       "Nearer still, to the nearest colour; 0: none");
    IMComponents::BeginDisabledIf(layer.nearest_distance_ <= 0.0f,
                                  "No nearest colour: its distance is 0");
    IMComponents::ColorPicker("Nearest Colour", layer.nearest_colour_);
    IMComponents::EndDisabledIf();
    IMComponents::Input("Sunlight", layer.sunlight_.enabled_,
                        "Lit by the sun where it meets the ground, over the "
                        "far band");
    IMComponents::BeginDisabledIf(!layer.sunlight_.enabled_,
                                  "Sunlight is off");
    IMComponents::Drag("Sun Thickness", layer.sunlight_.thickness_, 0.001f,
                       0.001f, 1.0f, "%.3f",
                       "Of the radius: the shell the sun's light scatters in");
    IMComponents::Drag("Sun Extinction", layer.sunlight_.extinction_, 0.01f,
                       0.0f, 100.0f, "%.2f");
    IMComponents::Drag("Sun Multiplier", layer.sunlight_.multiplier_, 0.01f,
                       0.0f, 100.0f, "%.2f");
    IMComponents::Drag("Sun Strength", layer.sunlight_.strength_, 0.1f, 0.0f,
                       1.0e4f, "%.1f");
    IMComponents::EndDisabledIf();
    if (ImGui::Button("Remove Layer"))
      removed = i;
    ImGui::PopID();
  }
  if (removed < fog.layers_.size())
    fog.layers_.erase(fog.layers_.begin() + removed);
  if (ImGui::Button("Add Layer"))
    fog.layers_.push_back({});
}

void DrawSkylightComponent(Entity entity, SkyLightComponent& skylight) {
  bool removed = false;

  if (_BeginComponent("Skylight", 0, &skylight.enabled_, &removed)) {
    // The scene uses its first enabled sky light
    auto& ecs = ECS::Main();
    Entity used = entt::null;
    for (auto [other, light] : ecs.View<SkyLightComponent>().each())
      if (light.enabled_ && used == entt::null)
        used = other;
    if (skylight.enabled_ && used != entity &&
        IMComponents::HelpBox(
            "Only one sky light is used: " +
                ecs.Get<TransformComponent>(used).name_ +
                "'s; this one is ignored",
            IMComponents::Message::Warning, "Use This One"))
      for (auto [other, light] : ecs.View<SkyLightComponent>().each())
        light.enabled_ = other == entity;

    _Headline("Properties");

    IMComponents::Input("Intensity", skylight.intensity_);
    IMComponents::ColorPicker("Color", skylight.color_);

    _SpacingS();
    _Headline("Source");

    // Every edit below needs a new capture
    bool source_changed = false;

    int source = static_cast<int>(skylight.source_type_);
    const char* sources[] = {"Captured Scene", "Specified Cubemap"};
    if (ImGui::Combo("Source Type", &source, sources, IM_ARRAYSIZE(sources))) {
      skylight.source_type_ = static_cast<SkyLightSource>(source);
      source_changed = true;
    }

    if (skylight.source_type_ == SkyLightSource::SourceCubemap) {
      // An equirect image, kept as an absolute path
      static const IMComponents::AssetKind image = {
          "Texture", ICON_FA_IMAGE,
          EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Texture)};
      const std::filesystem::path root = Runtime::Project().AbsolutePath("");
      std::string cubemap =
          skylight.cubemap_path_.empty()
              ? std::string()
              : std::filesystem::path(skylight.cubemap_path_)
                    .lexically_relative(root)
                    .generic_string();
      if (IMComponents::AssetField(
              "Cubemap", cubemap, image,
              [] { return Runtime::Project().Files(image.extensions); },
              "An equirectangular image of the sky")) {
        skylight.cubemap_path_ =
            cubemap.empty()
                ? std::string()
                : Runtime::Project().AbsolutePath(cubemap).string();
        source_changed = true;
      }

      if (ImGui::SliderFloat("Source Cubemap Angle",
                             &skylight.source_cubemap_angle_, 0.0f, 360.0f,
                             "%.0f deg")) {
        source_changed = true;
      }
    } else {
      IMComponents::Input("Real-time Capture", skylight.real_time_capture_);
      if (!skylight.real_time_capture_ &&
          IMComponents::ButtonBig("Recapture", "Capture the sky again")) {
        skylight.recapture_ = true;
      }
    }

    _SpacingS();
    _Headline("Lower Hemisphere");

    // Applied when captured, like the source
    bool solid = skylight.lower_hemisphere_is_solid_color_;
    glm::vec3 color = skylight.lower_hemisphere_color_;
    IMComponents::Input("Solid Color", skylight.lower_hemisphere_is_solid_color_);
    IMComponents::ColorPicker("Color", skylight.lower_hemisphere_color_);
    source_changed |= solid != skylight.lower_hemisphere_is_solid_color_ ||
                      color != skylight.lower_hemisphere_color_;

    if (source_changed) {
      skylight.recapture_ = true;
    }

    _EndComponent();
  }

  if (removed)
    _EcsRemove<SkyLightComponent>(entity);
}

void DrawAnimatorSettings(AnimatorSettings& settings) {
  IMComponents::Input("Plant Feet", settings.plant_feet);
  ImGui::DragFloat("Plant Distance", &settings.plant_distance, 1.0f, 0.0f,
                   1.0e4f, "%.0f m");
  ImGui::SliderFloat("Plant Reach", &settings.plant_reach, 0.0f, 1.0f);
  ImGui::TextDisabled("A foot moves at most this share of its leg");
  ImGui::DragFloat("Full Rate Distance", &settings.full_rate_distance, 1.0f,
                   1.0f, 1.0e4f, "%.0f m");
  ImGui::SliderInt("Max Step", &settings.max_step, 1, 32);
  ImGui::TextDisabled("Farther ones sample every few frames, up to this");
  ImGui::DragFloat("Sample Distance", &settings.sample_distance, 1.0f, 0.0f,
                   1.0e5f, "%.0f m");
  ImGui::TextDisabled("Farther ones don't sample; 0: no limit");
}

void DrawAnimatorComponent(Entity entity, AnimatorComponent& animator) {
  bool removed = false;

  if (_BeginComponent("Animator", 0, &animator.playing_, &removed)) {
    _Headline("Clip");

    if (animator.data_ && !animator.data_->clips.empty()) {
      const auto& clips = animator.data_->clips;
      const bool valid =
          animator.clip_ >= 0 && animator.clip_ < static_cast<int>(clips.size());
      if (ImGui::BeginCombo("Clip",
                            valid ? clips[animator.clip_].name.c_str()
                                  : "Bind pose")) {
        for (int i = 0; i < static_cast<int>(clips.size()); ++i)
          if (ImGui::Selectable(clips[i].name.c_str(), i == animator.clip_))
            Animation::Play(animator, i, animator.fade_length_);
        ImGui::EndCombo();
      }
      if (valid)
        ImGui::SliderFloat("Time", &animator.time_, 0.0f,
                           clips[animator.clip_].duration, "%.2f s");
    } else {
      ImGui::TextDisabled("The model has no clips");
    }
    IMComponents::Input("Speed", animator.speed_, 0.01f);
    IMComponents::Input("Loop", animator.loop_);

    // The seeded pose layers: where each sits in its clip, and how strongly
    if (!animator.poses_.empty()) {
      _SpacingS();
      _Headline("Poses");
      bool changed = false;
      for (size_t i = 0; i < animator.poses_.size(); ++i) {
        PoseSampler::Layer& layer = animator.poses_[i];
        ImGui::PushID(static_cast<int>(i));
        const std::string label = "Pose " + std::to_string(i + 1);
        changed |= ImGui::SliderFloat(label.c_str(), &layer.ratio, 0.0f, 1.0f);
        changed |= ImGui::SliderFloat("Weight", &layer.weight, 0.0f, 2.0f);
        ImGui::PopID();
      }
      if (changed)
        Animation::Resample(animator);
    }

    // The model's gaits, shared by all its instances: the clip each plays,
    // the ground it covers a second at scale 1, and its rates
    if (animator.gaits_ && animator.data_) {
      _SpacingS();
      _Headline("Gaits");
      GaitSet& set = *animator.gaits_;
      const auto& clips = animator.data_->clips;
      ImGui::DragFloat("Speed Scale", &set.speed_scale, 0.01f, 0.0f, 100.0f,
                       "%.2fx");
      ImGui::TextDisabled("Shared by every instance of the model");
      for (size_t i = 0; i < set.gaits.size(); ++i) {
        GaitSet::Gait& gait = set.gaits[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::SeparatorText(gait.name.empty() ? "Gait" : gait.name.c_str());
        const bool valid = gait.clip_index >= 0 &&
                           gait.clip_index < static_cast<int>(clips.size());
        if (ImGui::BeginCombo("Clip", valid ? clips[gait.clip_index].name.c_str()
                                            : "None")) {
          for (int c = 0; c < static_cast<int>(clips.size()); ++c)
            if (ImGui::Selectable(clips[c].name.c_str(), c == gait.clip_index)) {
              gait.clip_index = c;
              gait.clip = clips[c].name;
            }
          ImGui::EndCombo();
        }
        ImGui::DragFloat("Pace", &gait.pace, 0.01f, 0.0f, 100.0f, "%.2f m/s");
        ImGui::DragFloatRange2("Rates", &gait.min_rate, &gait.max_rate, 0.01f,
                               0.0f, 10.0f, "%.2fx");
        ImGui::PopID();
      }
    }

    _SpacingS();
    _Headline("Sampling");
    DrawAnimatorSettings(animator.settings_);

    _EndComponent();
  }

  if (removed)
    _EcsRemove<AnimatorComponent>(entity);
}

void DrawPointLightComponent(Entity entity, PointLightComponent& point_light) {
  bool removed = false;

  // TODO: Replace ICON_FA_LIGHTBULB with IconPool::Get("point_light")
  if (_BeginComponent("Point Light", 0, &point_light.enabled_, &removed)) {
    _Headline("Properties");

    IMComponents::Input("Intensity", point_light.intensity_);
    IMComponents::ColorPicker("Color", point_light.color_);
    IMComponents::Input("Range", point_light.range_);
    IMComponents::Input("Falloff", point_light.falloff_);

    _SpacingS();
    _Headline("Shadows");

    _ShadowPlaceholders(false);

    _EndComponent();
  }

  if (removed)
    _EcsRemove<PointLightComponent>(entity);
}

void DrawSpotlightComponent(Entity entity, SpotlightComponent& spotlight) {
  bool removed = false;

  // TODO: Use IconPool::Get("spotlight")
  if (_BeginComponent("Spotlight", 0, &spotlight.enabled_, &removed)) {
    _Headline("Properties");

    IMComponents::Input("Intensity", spotlight.intensity_);
    IMComponents::ColorPicker("Color", spotlight.color_);
    IMComponents::Input("Range", spotlight.range_);
    IMComponents::Input("Falloff", spotlight.falloff_);
    IMComponents::Input("Inner Angle", spotlight.inner_angle_);
    IMComponents::Input("Outer Angle", spotlight.outer_angle_);

    _SpacingS();
    _Headline("Shadows");

    _ShadowPlaceholders(true);

    _EndComponent();
  }

  if (removed)
    _EcsRemove<SpotlightComponent>(entity);
}

// The object an instance is part of: what made it; null: unrecorded
static const InstanceSourceComponent::Source* _SourceOf(Entity entity,
                                                       int instance) {
  auto& ecs = ECS::Main();
  const auto* sources = ecs.Reg().try_get<InstanceSourceComponent>(entity);
  const auto* set = ecs.Reg().try_get<InstancedMeshComponent>(entity);
  if (!sources)
    return nullptr;
  // An object made as an entity of its own
  if (!set)
    return sources->sources_.size() == 1 ? &sources->sources_.front()
                                         : nullptr;
  if (set->anchors_.size() != set->locals_.size())
    return nullptr;
  return sources->Find(set->anchors_[instance]);
}

std::string InstanceName(Entity entity, int instance) {
  const auto* source = _SourceOf(entity, instance);
  if (!source)
    return "Instance " + std::to_string(instance);
  // "procmodel:models/rock.json": rock
  const size_t colon = source->id.find(':');
  return std::filesystem::path(colon == std::string::npos
                                   ? source->id
                                   : source->id.substr(colon + 1))
      .stem()
      .string();
}

void DrawInstance(Entity entity, int instance,
                  const std::function<void()>& fields) {
  if (!_BeginComponent("Instance", 0))
    return;
  const auto text = [](const std::string& value) {
    return [value] {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(value.c_str());
      return false;
    };
  };
  const auto* source = _SourceOf(entity, instance);
  if (source)
    IMComponents::Row("Source", text(source->id),
                      "What it was made from, relative to the project");
  // Fields given in place of its details
  if (fields) {
    fields();
    _EndComponent();
    return;
  }
  if (source)
    IMComponents::Row("Seed", text(std::to_string(source->seed)));
  // Its object's origin in the world
  const auto* set = ECS::Main().Reg().try_get<InstancedMeshComponent>(entity);
  const glm::vec3 local = !set ? glm::vec3(0.0f)
                          : set->anchors_.size() == set->locals_.size()
                              ? set->anchors_[instance]
                              : glm::vec3(set->locals_[instance][3]);
  const glm::vec3 at = ECS::Main().Get<TransformComponent>(entity).model_ *
                       glm::vec4(local, 1.0f);
  char position[96];
  std::snprintf(position, sizeof(position), "%.2f, %.2f, %.2f", at.x, at.y,
                at.z);
  IMComponents::Row("Position", text(position));
  _EndComponent();
}

GeneratedOrigin FindOrigin(Entity entity) {
  // Up its sources to the volume, the first stage named on the way
  auto& ecs = ECS::Main();
  GeneratedOrigin origin;
  for (const auto* instance =
           ecs.Reg().try_get<ProceduralInstanceComponent>(entity);
       instance;) {
    if (origin.stage.empty())
      origin.stage = instance->stage_;
    const Entity source = instance->source_;
    if (!ecs.Reg().valid(source))
      break;
    if (ecs.Has<VolumeComponent>(source)) {
      origin.volume = source;
      break;
    }
    instance = ecs.Reg().try_get<ProceduralInstanceComponent>(source);
  }
  return origin;
}

PCG::Stage* FindStage(const GeneratedOrigin& origin) {
  if (origin.volume == entt::null || origin.stage.empty())
    return nullptr;
  const ResourceID id =
      ECS::Main().Get<VolumeComponent>(origin.volume).generator_id;
  auto resource =
      EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
          id);
  return resource && resource->Get() ? resource->Get()->GetStage(origin.stage)
                                    : nullptr;
}

// The settings of the stage that made it, titled by its type; edits apply
// to its generator (the path under the entity's name leads there)
void DrawProceduralInstanceComponent(Entity entity,
                                     ProceduralInstanceComponent&) {
  const GeneratedOrigin origin = FindOrigin(entity);
  PCG::Stage* stage = FindStage(origin);
  if (!stage)
    return;
  if (_BeginComponent(PCG::StageTypeName(stage->type), 0, &stage->enabled)) {
    // One whose components take overrides: its settings are theirs
    if (InstanceEdits::Settings(entity))
      InstanceEdits::DrawSettingsOverrides(entity);
    else
      GeneratorProperties::DrawStage(
          ECS::Main().Get<VolumeComponent>(origin.volume).generator_id,
          origin.stage);
    _EndComponent();
  }
}

void DrawViewerComponent(Entity entity, ViewerComponent&) {
  bool removed = false;

  if (_BeginComponent("Viewer", 0, nullptr, &removed)) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled(
        "The world loads, picks its detail and simulates around this "
        "entity, as around the editor's camera");
    ImGui::PopTextWrapPos();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<ViewerComponent>(entity);
}

void DrawActivationComponent(Entity entity, ActivationComponent& activation) {
  bool removed = false;

  if (_BeginComponent("Activation", 0, nullptr, &removed)) {
    // A spawned generator's are its spawner's
    const bool generated =
        ECS::Main().Has<ProceduralInstanceComponent>(entity);
    ImGui::BeginDisabled(generated);
    IMComponents::Drag("Distance", activation.distance, 10.0f, 0.0f, 1.0e7f,
                       "%.0f m",
                       "It works fully (a generator streams) only with a "
                       "viewer this near its extent; 0: always");
    int max_active = static_cast<int>(activation.max_active);
    if (IMComponents::Row(
            "Max Active",
            [&] { return ImGui::InputInt("##max_active", &max_active); },
            "At most this many of its parent's children are active at "
            "once, the nearest; 0: no cap"))
      activation.max_active = static_cast<uint32_t>(std::max(max_active, 0));
    ImGui::EndDisabled();
    char extent[32];
    std::snprintf(extent, sizeof(extent), "%.0f m", activation.extent);
    const std::string state = activation.active_ ? "Active" : "Inactive";
    IMComponents::Label(state + ", extent " + extent, EditorColor::text_dim);
    _EndComponent();
  }

  if (removed)
    _EcsRemove<ActivationComponent>(entity);
}

void DrawHlodComponent(Entity entity, HlodComponent& hlod) {
  bool removed = false;

  if (_BeginComponent("HLOD", 0, nullptr, &removed)) {
    // A spawned generator's are its spawner's
    ImGui::BeginDisabled(
        ECS::Main().Has<ProceduralInstanceComponent>(entity));
    static const IMComponents::AssetKind model = {
        "Sphere", ICON_FA_CUBE,
        EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Model)};
    IMComponents::AssetField(
        "Model", hlod.source_, model,
        [] { return Runtime::Project().Files(model.extensions); },
        "What stands in for the entity while it is inactive (its "
        "Activation): any model of the project; none: a sphere");
    IMComponents::Drag("Scale", hlod.scale_, 1.0f, 0.0f, 1.0e7f, "%.1f",
                       "0: the activation extent (a model of radius 1 then "
                       "covers a planet)");
    IMComponents::Checkbox("System Colour", &hlod.system_colour_);
    if (!hlod.system_colour_) {
      bool plain = hlod.colour_.a > 0.0f;
      if (IMComponents::Checkbox("Plain Colour", &plain))
        hlod.colour_.a = plain ? 1.0f : 0.0f;
      if (plain) {
        glm::vec3 colour(hlod.colour_);
        if (IMComponents::ColorPicker("Colour", colour,
                                      "One plain material, in place of the "
                                      "model's own"))
          hlod.colour_ = glm::vec4(colour, 1.0f);
      }
    }
    ImGui::EndDisabled();
    if (!ECS::Main().Has<ActivationComponent>(entity)) {
      IMComponents::Label("Shows only while inactive: add an Activation",
                          EditorColor::text_dim);
      if (ImGui::Button("Add Activation"))
        ECS::Main().Add<ActivationComponent>(entity);
    }
    _EndComponent();
  }

  if (removed)
    _EcsRemove<HlodComponent>(entity);
}

void DrawFadeComponent(Entity entity, FadeComponent& fade) {
  // A generated entity's fades are its generator's paging and its stage's
  // on/off
  if (FindOrigin(entity).volume != entt::null)
    return;
  bool removed = false;

  if (_BeginComponent("Fade", 0, nullptr, &removed)) {
    IMComponents::Slider("Visibility", fade.visibility_, 0.0f, 1.0f, "%.2f",
                         "Children fade with the entity");
    IMComponents::Slider("Target", fade.target_, 0.0f, 1.0f);
    IMComponents::Drag("Duration", fade.duration_, 0.01f, 0.0f, 60.0f,
                       "%.2f s",
                       "Visibility moves to the target over this long");
    IMComponents::Input("Destroy When Hidden", fade.destroy_when_hidden_);
    _EndComponent();
  }

  if (removed)
    _EcsRemove<FadeComponent>(entity);
}

// A Spin's or an Orbit's cycle fields
template <typename Cycle>
static void _DrawCycle(Cycle& cycle, const char* start_tooltip) {
  IMComponents::BeginDisabledIf(!cycle.enabled_, "Turned off (its checkbox)");
  IMComponents::Input("Axis", cycle.axis_, 0.01f,
                      "Turned about, in the parent's space");
  float period = static_cast<float>(cycle.period_);
  if (IMComponents::Drag("Period", period, 1.0f, 0.0f, 1e9f, "%.1f s",
                         "Seconds a turn takes (0: still)"))
    cycle.period_ = period;
  float fraction = static_cast<float>(Motion::Fraction(
      Time::World(), cycle.period_, cycle.offset_, cycle.phase_));
  IMComponents::BeginDisabledIf(cycle.period_ <= 0.0,
                                "Period is 0: the cycle doesn't turn");
  if (IMComponents::Slider("Time Of Cycle", fraction, 0.0f, 1.0f, "%.3f",
                           "How far round the cycle is now; moving it "
                           "shifts the offset"))
    cycle.offset_ = Motion::OffsetFor(Time::World(), cycle.period_,
                                      cycle.phase_, fraction);
  IMComponents::EndDisabledIf();
  IMComponents::Drag("Phase", cycle.phase_, 0.1f, -360.0f, 360.0f,
                     "%.1f deg", "Degrees added to the angle");
  IMComponents::Input("Paused", cycle.paused_,
                      "Holds the angle while the clock runs");
  if (ImGui::Button("Take Start From Entity"))
    cycle.started_ = false;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", start_tooltip);
  IMComponents::EndDisabledIf();
}

void DrawSpinComponent(Entity entity, SpinComponent& spin) {
  bool removed = false;

  if (_BeginComponent("Spin", 0, &spin.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!spin.enabled_, "Turned off (its checkbox)");
    const char* targets[] = {"Entity", "Its Lighting"};
    int target = static_cast<int>(spin.target_);
    if (IMComponents::Choice("Turns", target, targets, IM_ARRAYSIZE(targets),
                             "The entity, or the suns lighting it the other "
                             "way while its ground stays put: a planet's "
                             "own day"))
      spin.target_ = static_cast<SpinTarget>(target);
    IMComponents::EndDisabledIf();
    _DrawCycle(spin, "The entity's rotation now becomes its rotation at "
                     "angle 0");
    _EndComponent();
  }

  if (removed)
    _EcsRemove<SpinComponent>(entity);
}

void DrawOrbitComponent(Entity entity, OrbitComponent& orbit) {
  bool removed = false;

  if (_BeginComponent("Orbit", 0, &orbit.enabled_, &removed)) {
    _DrawCycle(orbit, "The entity's position now becomes its position at "
                      "angle 0");
    _EndComponent();
  }

  if (removed)
    _EcsRemove<OrbitComponent>(entity);
}

void DrawSpreadComponent(Entity entity, SpreadComponent& spread) {
  bool removed = false;

  if (_BeginComponent("Spread", 0, &spread.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!spread.enabled_,
                                  "Turned off (its checkbox)");
    IMComponents::Input("Index", spread.index_, 0.1f,
                        "Which of the entities sharing a direction this is; "
                        "0 stays on it");
    IMComponents::BeginDisabledIf(spread.index_ < 1, "Index 0 stays put");
    IMComponents::Drag("Spread", spread.spread_, 0.005f, 0.0f, 2.0f, "%.3f",
                       "How far off the direction it goes, sideways (as a "
                       "fraction of its distance)");
    IMComponents::EndDisabledIf();
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<SpreadComponent>(entity);
}

void DrawSkyDiskComponent(Entity entity, SkyDiskComponent& disk) {
  bool removed = false;

  if (_BeginComponent("Sky Disk", 0, &disk.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!disk.enabled_, "Turned off (its checkbox)");
    IMComponents::Drag("Angular Diameter", disk.angular_diameter_, 0.05f,
                       0.01f, 90.0f, "%.2f deg",
                       "How wide it looks in the sky (Earth's sun: 0.53)");
    static const IMComponents::AssetKind model = {
        "Sphere", ICON_FA_CUBE,
        EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Model)};
    std::string mesh =
        disk.mesh_ == "primitive:sphere" ? std::string() : disk.mesh_;
    if (IMComponents::AssetField(
            "Mesh", mesh, model,
            [] { return Runtime::Project().Files(model.extensions); },
            "What it draws, its bounds spanning the angular diameter; none: "
            "a sphere")) {
      disk.mesh_ = mesh.empty() ? "primitive:sphere" : mesh;
      Runtime::Project().MarkSceneDirty();
    }
    static const IMComponents::AssetKind material = {
        "Unlit White", ICON_FA_CIRCLE_HALF_STROKE, {".material", ".mat"}};
    if (IMComponents::AssetField(
            "Material", disk.material_, material,
            [] { return Runtime::Project().Files(material.extensions); },
            "What it draws with: unlit glows, lit is lit by the scene's "
            "suns; none: unlit white"))
      Runtime::Project().MarkSceneDirty();
    IMComponents::EndDisabledIf();

    if (disk.enabled_ && !ECS::Main().Has<DirectionalLightComponent>(entity) &&
        IMComponents::HelpBox("Shows nothing: it shows its entity's "
                              "directional light",
                              IMComponents::Message::Warning,
                              "Add Directional Light"))
      ECS::Main().Add<DirectionalLightComponent>(entity);
    _EndComponent();
  }

  if (removed)
    _EcsRemove<SkyDiskComponent>(entity);
}

void DrawSpaceSkyComponent(Entity entity, SpaceSkyComponent& space) {
  bool removed = false;

  if (_BeginComponent("Space Sky", 0, &space.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!space.enabled_,
                                  "Turned off (its checkbox)");
    _Gradient("Colour", space.gradient_);
    IMComponents::Drag("Intensity", space.intensity_, 0.01f, 0.0f, 100.0f,
                       "%.2f", "Times the colours");
    IMComponents::Drag("Stars", space.stars_, 0.01f, 0.0f, 10.0f, "%.2f",
                       "The stars' brightness; 0: none");
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<SpaceSkyComponent>(entity);
}

void DrawSunDarkeningComponent(Entity entity, SunDarkeningComponent& darkening) {
  bool removed = false;

  if (_BeginComponent("Sun Darkening", 0, &darkening.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!darkening.enabled_,
                                  "Turned off (its checkbox)");
    IMComponents::Drag("Distance", darkening.distance_, 1000.0f, 0.0f, 1e9f,
                       "%.0f m",
                       "The space sky is black with the viewer this near the "
                       "sun; 0: never darkens");
    IMComponents::BeginDisabledIf(darkening.distance_ <= 0.0f,
                                  "Distance 0: never darkens");
    IMComponents::Drag("Extent", darkening.extent_, 1000.0f, 0.0f, 1e9f,
                       "%.0f m",
                       "The system's farthest body's distance from its centre");
    IMComponents::Drag("Extent Scale", darkening.extent_scale_, 0.01f, 0.0f,
                       100.0f, "%.2f",
                       "Clear from the sun's distance to the centre less this "
                       "many extents");
    IMComponents::EndDisabledIf();
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<SunDarkeningComponent>(entity);
}

// A pick among the entities with a T, as a link; true when changed
template <typename T>
static bool _LinkPicker(const char* label, EntityLink& link,
                        const char* tooltip) {
  auto& ecs = ECS::Main();
  std::vector<Entity> entities = {entt::null};
  std::vector<std::string> labels = {"None"};
  for (auto [other, component] : ecs.View<T>().each()) {
    entities.push_back(other);
    labels.push_back(ecs.Get<TransformComponent>(other).name_);
  }
  std::vector<const char*> names;
  for (const std::string& name : labels)
    names.push_back(name.c_str());
  const Entity linked = Resolve(ecs, link);
  int pick = 0;
  for (size_t i = 1; i < entities.size(); ++i)
    if (entities[i] == linked)
      pick = static_cast<int>(i);
  if (!IMComponents::Choice(label, pick, names.data(),
                            static_cast<int>(names.size()), tooltip))
    return false;
  link = LinkTo(ecs, entities[pick]);
  return true;
}

void DrawEventScheduleComponent(Entity entity,
                                EventScheduleComponent& schedule) {
  bool removed = false;

  if (_BeginComponent("Event Schedule", 0, &schedule.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!schedule.enabled_,
                                  "Turned off (its checkbox)");
    int seed = static_cast<int>(schedule.seed_);
    IMComponents::Input("Seed", seed, 1.0f,
                        "Each event's draws come from streams of it");
    schedule.seed_ = static_cast<uint64_t>(std::max(seed, 0));
    IMComponents::Input("Interval", schedule.interval_, 1.0f,
                        "Seconds between periods' events: one event per "
                        "interval + max length");
    IMComponents::Input("Min Length", schedule.min_length_, 1.0f, "Seconds");
    IMComponents::Input("Max Length", schedule.max_length_, 1.0f, "Seconds");
    IMComponents::Slider("Jitter", schedule.jitter_, 0.0f, 1.0f, "%.2f",
                         "How far back in its period an event's start may "
                         "move, a share of it");
    int warning = static_cast<int>(schedule.warning_);
    IMComponents::Input("Warning", warning, 1.0f,
                        "Seconds it warns before it starts");
    schedule.warning_ = static_cast<uint32_t>(std::max(warning, 0));
    int transition = static_cast<int>(schedule.transition_);
    IMComponents::Input("Transition", transition, 1.0f,
                        "Seconds it rises to full strength, and falls to "
                        "its end");
    schedule.transition_ = static_cast<uint32_t>(std::max(transition, 0));

    _SpacingS();
    _Headline("Options");
    size_t gone = schedule.options_.size();
    for (size_t i = 0; i < schedule.options_.size(); ++i) {
      EventOption& option = schedule.options_[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::SeparatorText(("Option " + std::to_string(i + 1)).c_str());
      IMComponents::Drag("Weight", option.weight_, 0.01f, 0.0f, 1e4f, "%.2f",
                         "How often it is picked, against the others");
      IMComponents::DragRange("Intensity", option.intensity_min_,
                              option.intensity_max_, 0.01f, 0.0f, 100.0f,
                              "%.2f", "1 + a point drawn in this range");
      if (ImGui::Button("Remove Option"))
        gone = i;
      ImGui::PopID();
    }
    if (gone < schedule.options_.size())
      schedule.options_.erase(schedule.options_.begin() + gone);
    if (ImGui::Button("Add Option")) {
      std::vector<uint32_t> taken;
      for (const EventOption& option : schedule.options_)
        taken.push_back(option.id_);
      schedule.options_.push_back({.id_ = NewItemId(taken)});
    }
    IMComponents::Input("Usable", schedule.usable_, 0.1f,
                        "Options from this one on are never picked: a draw "
                        "landing on one takes option 1 instead; -1: all");

    if (const auto* state =
            ECS::Main().Reg().try_get<EventScheduleStateComponent>(entity)) {
      _SpacingS();
      _Headline("Now");
      static const char* stages[] = {"None", "Warning", "Rising", "Full",
                                     "Falling"};
      IMComponents::KeyValue("Stage",
                             stages[static_cast<int>(state->stage)]);
      IMComponents::KeyValue("Option", std::to_string(state->option + 1));
      IMComponents::KeyValue("Strength", std::to_string(state->strength));
      IMComponents::KeyValue(
          "Next Change",
          state->change < 0.0
              ? "None"
              : std::to_string(static_cast<int>(state->change)) + " s");
    }
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<EventScheduleComponent>(entity);
}

void DrawWeatherComponent(Entity entity, WeatherComponent& weather) {
  bool removed = false;
  auto& ecs = ECS::Main();

  if (_BeginComponent("Weather", 0, &weather.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!weather.enabled_,
                                  "Turned off (its checkbox)");
    _LinkPicker<EventScheduleComponent>(
        "Schedule", weather.schedule_,
        "An Event Schedule that sets the kind under way (the kind standing "
        "for its event's option) and the intensity (its strength); none: "
        "set them here");
    const Entity scheduled = Resolve(ecs, weather.schedule_);
    const auto* schedule =
        scheduled != entt::null
            ? ecs.Reg().try_get<EventScheduleComponent>(scheduled)
            : nullptr;

    std::vector<const char*> names = {"None"};
    int active = 0;
    for (size_t i = 0; i < weather.kinds_.size(); ++i) {
      const WeatherKind& kind = weather.kinds_[i];
      names.push_back(kind.name_.empty() ? "(unnamed)" : kind.name_.c_str());
      if (kind.id_ == weather.active_)
        active = static_cast<int>(i) + 1;
    }
    IMComponents::BeginDisabledIf(scheduled != entt::null,
                                  "Set by its schedule");
    if (IMComponents::Choice("Under Way", active, names.data(),
                             static_cast<int>(names.size()),
                             "The event kind under way"))
      weather.active_ = active == 0 ? 0 : weather.kinds_[active - 1].id_;
    IMComponents::BeginDisabledIf(weather.active_ == 0, "No event under way");
    IMComponents::Slider("Intensity", weather.intensity_, 0.0f, 1.0f, "%.2f",
                         "0 clear, 1 the kind at full strength");
    IMComponents::EndDisabledIf();
    IMComponents::EndDisabledIf();

    _SpacingS();
    _Headline("Kinds");
    // The linked schedule's options a kind can stand for
    std::vector<std::string> option_labels = {"None"};
    std::vector<uint32_t> option_ids = {0};
    if (schedule)
      for (size_t i = 0; i < schedule->options_.size(); ++i) {
        option_labels.push_back("Option " + std::to_string(i + 1));
        option_ids.push_back(schedule->options_[i].id_);
      }
    std::vector<const char*> option_names;
    for (const std::string& label : option_labels)
      option_names.push_back(label.c_str());
    size_t gone = weather.kinds_.size();
    for (size_t i = 0; i < weather.kinds_.size(); ++i) {
      WeatherKind& kind = weather.kinds_[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::SeparatorText(("Kind " + std::to_string(i + 1)).c_str());
      IMComponents::InputText("Name", kind.name_);
      IMComponents::BeginDisabledIf(!schedule, "No schedule linked");
      int option = 0;
      for (size_t o = 1; o < option_ids.size(); ++o)
        if (option_ids[o] == kind.option_)
          option = static_cast<int>(o);
      if (IMComponents::Choice("Option", option, option_names.data(),
                               static_cast<int>(option_names.size()),
                               "The schedule's option it stands for"))
        kind.option_ = option_ids[option];
      IMComponents::EndDisabledIf();
      if (ImGui::Button("Remove Kind"))
        gone = i;
      ImGui::PopID();
    }
    if (gone < weather.kinds_.size()) {
      if (weather.kinds_[gone].id_ == weather.active_)
        weather.active_ = 0;
      weather.kinds_.erase(weather.kinds_.begin() + gone);
    }
    if (ImGui::Button("Add Kind")) {
      std::vector<uint32_t> taken;
      for (const WeatherKind& kind : weather.kinds_)
        taken.push_back(kind.id_);
      weather.kinds_.push_back(
          {.id_ = NewItemId(taken),
           .name_ = "Kind " + std::to_string(weather.kinds_.size() + 1)});
    }
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<WeatherComponent>(entity);
}

// One grade per kind of the Weather `link` finds, by kind id; a kind
// without one gets `start` (the reacting component's own settings)
template <typename KindGrade, typename Grade, typename Draw>
static void _DrawKindGrades(EntityLink& link, std::vector<KindGrade>& grades,
                            const Grade& start, Draw draw) {
  auto& ecs = ECS::Main();
  const Entity linked = Resolve(ecs, link);
  const auto* weather =
      linked != entt::null ? ecs.Reg().try_get<WeatherComponent>(linked)
                           : nullptr;
  if (!weather) {
    ImGui::TextDisabled("Pick a Weather to set its kinds");
    return;
  }
  for (const WeatherKind& kind : weather->kinds_) {
    KindGrade* grade = nullptr;
    for (KindGrade& each : grades)
      if (each.kind_ == kind.id_)
        grade = &each;
    if (!grade) {
      grades.push_back({.kind_ = kind.id_, .grade_ = start});
      grade = &grades.back();
    }
    ImGui::PushID(static_cast<int>(kind.id_));
    ImGui::SeparatorText(kind.name_.empty() ? "(unnamed)"
                                            : kind.name_.c_str());
    draw(grade->grade_);
    ImGui::PopID();
  }
}

void DrawSkyWeatherComponent(Entity entity, SkyWeatherComponent& sky) {
  bool removed = false;
  auto& ecs = ECS::Main();

  if (_BeginComponent("Sky Weather", 0, &sky.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!sky.enabled_, "Turned off (its checkbox)");
    if (!ecs.Has<SkyAtmosphereComponent>(entity))
      ImGui::TextWrapped("No Sky Atmosphere on this entity: nothing to "
                         "colour");
    _LinkPicker<WeatherComponent>("Weather", sky.weather_,
                                  "The entity whose Weather this sky follows");
    const Entity linked = Resolve(ecs, sky.weather_);

    const auto* own = ecs.Reg().try_get<SkyAtmosphereComponent>(entity);
    _DrawKindGrades(sky.weather_, sky.grades_,
                    own ? own->grade_ : SkyGrade{},
                    [](SkyGrade& grade) { _DrawSkyGrade(grade, false); });
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<SkyWeatherComponent>(entity);
}

void DrawFogWeatherComponent(Entity entity, FogWeatherComponent& fog) {
  bool removed = false;
  auto& ecs = ECS::Main();

  if (_BeginComponent("Fog Weather", 0, &fog.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!fog.enabled_, "Turned off (its checkbox)");
    const auto* own = ecs.Reg().try_get<HeightFogComponent>(entity);
    if (!own)
      ImGui::TextWrapped("No Height Fog on this entity: nothing to change");
    _LinkPicker<WeatherComponent>("Weather", fog.weather_,
                                  "The entity whose Weather this fog follows");
    _DrawKindGrades(fog.weather_, fog.grades_,
                    own ? GradeOf(*own) : FogGrade{}, [](FogGrade& grade) {
                      IMComponents::ColorPicker("Colour", grade.colour_);
                      IMComponents::Drag("Density", grade.density_, 0.00001f,
                                         0.0f, 1.0f, "%.5f /m");
                      IMComponents::Slider("Max Opacity", grade.max_opacity_,
                                           0.0f, 1.0f, "%.2f");
                      IMComponents::ColorPicker("Height Colour",
                                                grade.height_colour_);
                      IMComponents::Drag("Height Density",
                                         grade.height_density_, 0.00001f,
                                         0.0f, 1.0f, "%.5f /m");
                      IMComponents::Slider("Height Max", grade.height_max_,
                                           0.0f, 1.0f, "%.2f");
                    });
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<FogWeatherComponent>(entity);
}

void DrawCloudWeatherComponent(Entity entity, CloudWeatherComponent& clouds) {
  bool removed = false;
  auto& ecs = ECS::Main();

  if (_BeginComponent("Cloud Weather", 0, &clouds.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!clouds.enabled_,
                                  "Turned off (its checkbox)");
    const auto* own = ecs.Reg().try_get<VolumetricCloudComponent>(entity);
    if (!own)
      ImGui::TextWrapped(
          "No Volumetric Cloud on this entity: nothing to change");
    _LinkPicker<WeatherComponent>(
        "Weather", clouds.weather_,
        "The entity whose Weather these clouds follow");
    _DrawKindGrades(clouds.weather_, clouds.grades_,
                    own ? GradeOf(*own) : CloudGrade{}, [](CloudGrade& grade) {
                      IMComponents::Slider("Coverage", grade.coverage_, 0.0f,
                                           1.0f, "%.2f");
                      IMComponents::Drag("Density", grade.density_, 0.001f,
                                         0.0f, 10.0f, "%.4f /m");
                      IMComponents::Slider("Detail Strength",
                                           grade.detail_strength_, 0.0f, 1.0f,
                                           "%.2f");
                      IMComponents::ColorPicker("Albedo", grade.albedo_);
                    });
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<CloudWeatherComponent>(entity);
}

void DrawLookAtComponent(Entity entity, LookAtComponent& look) {
  bool removed = false;

  if (_BeginComponent("Look At", 0, &look.enabled_, &removed)) {
    IMComponents::BeginDisabledIf(!look.enabled_, "Turned off (its checkbox)");
    IMComponents::Input("Target", look.target_, 0.1f,
                        "Point the forward axis (+Z) turns to, in the "
                        "parent's space");
    IMComponents::EndDisabledIf();
    _EndComponent();
  }

  if (removed)
    _EcsRemove<LookAtComponent>(entity);
}

void DrawPCGWorldComponent(Entity entity, PCGWorldComponent&) {
  bool removed = false;

  if (_BeginComponent("PCG World", 0, nullptr, &removed)) {
    auto& ecs = ECS::Main();
    _Headline("Generators");
    bool any = false;
    for (const Entity child : ecs.Get<TransformComponent>(entity).children_) {
      if (!ecs.Has<VolumeComponent>(child))
        continue;
      any = true;
      auto generator =
          EngineContext::resourceManager()
              .GetResourceAs<PCG::GeneratorResource>(
                  ecs.Get<VolumeComponent>(child).generator_id);
      const std::string label =
          ecs.Get<TransformComponent>(child).name_ + "  (" +
          (generator ? PCG::GetGeneratorTypeName(generator->GetGeneratorType())
                     : "no generator") +
          ")##" + std::to_string(static_cast<uint32_t>(child));
      if (ImGui::Selectable(label.c_str()))
        Runtime::State().SelectEntity(child);
    }
    if (!any)
      ImGui::TextDisabled("No generators yet");

    _SpacingS();
    _Headline("Add Generator");
    for (const auto type :
         {PCG::GeneratorType::Planet, PCG::GeneratorType::Region,
            PCG::GeneratorType::Spawner, PCG::GeneratorType::Graph}) {
      // On the row while it fits, else on the next
      const char* name = PCG::GetGeneratorTypeName(type);
      const ImGuiStyle& style = ImGui::GetStyle();
      const float width =
          ImGui::CalcTextSize(name).x + style.FramePadding.x * 2.0f;
      if (type != PCG::GeneratorType::Planet &&
          ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <=
              ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x)
        ImGui::SameLine();
      if (ImGui::Button(name)) {
        GeneratorProperties::AddGenerator(entity, type);
        Runtime::Project().MarkSceneDirty();
      }
    }
    _EndComponent();
  }

  if (removed)
    _EcsRemove<PCGWorldComponent>(entity);
}

void DrawVolumeComponent(Entity entity, VolumeComponent& volume) {
  bool removed = false;

  if (_BeginComponent("Volume", 0, nullptr, &removed)) {
    _Headline("Properties");

    int32_t res = static_cast<int32_t>(volume.resolution);
    IMComponents::Input("Resolution", res, 1.0f);
    if (res != static_cast<int32_t>(volume.resolution)) {
      volume.resolution = static_cast<uint16_t>(glm::clamp(res, 64, 4096));
      volume.dirty = true;
    }

    int32_t lod = static_cast<int32_t>(volume.lod_level);
    IMComponents::Input("LOD Level", lod, 0.05f);
    if (lod != static_cast<int32_t>(volume.lod_level)) {
      volume.lod_level = static_cast<uint8_t>(glm::clamp(lod, 0, 8));
      volume.dirty = true;
    }

    _SpacingS();
    _Headline("Generator");

    auto generator =
        EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
            volume.generator_id);
    if (generator) {
      IMComponents::Label(
          std::string(PCG::GetGeneratorTypeName(generator->GetGeneratorType())) +
          " (ID " + std::to_string(volume.generator_id) + ")");

      GeneratorProperties::Draw(volume.generator_id);
    } else {
      ImGui::TextDisabled("No generator selected");
      for (const auto type :
           {PCG::GeneratorType::Planet, PCG::GeneratorType::Region,
            PCG::GeneratorType::Spawner, PCG::GeneratorType::Graph}) {
        if (ImGui::Button(PCG::GetGeneratorTypeName(type)))
          GeneratorProperties::Create(entity, type);
        ImGui::SameLine();
      }
      ImGui::NewLine();
    }

    _EndComponent();
  }

  if (removed)
    _EcsRemove<VolumeComponent>(entity);
}

// TODO: component inspectables
// void DrawVelocityBlur(Entity entity, VelocityBlurComponent& velocity);
// void DrawBoxCollider(Entity entity, BoxColliderComponent& collider);
// void DrawSphereCollider(Entity entity, SphereColliderComponent&
// collider); void DrawRigidbody(Entity entity, RigidbodyComponent&
// rigidbody); void DrawAudioListener(Entity entity, AudioListenerComponent&
// listener); void DrawAudioSource(Entity entity, AudioSourceComponent&
// source);
// some PCG component? (generator, instancing, etc)

// TODO: Post-processing inspectables
// void DrawColor(PostProcessing::Color& color);
// void DrawMotionBlur(PostProcessing::MotionBlur& motionBlur);
// void DrawBloom(PostProcessing::Bloom& bloom);
// void DrawChromaticAberration(PostProcessing::ChromaticAberration& ca);
// void DrawVignette(PostProcessing::Vignette& vignette);
// void DrawAmbientOcclusion(PostProcessing::AmbientOcclusion& ao);

}  // namespace InspectableComponents