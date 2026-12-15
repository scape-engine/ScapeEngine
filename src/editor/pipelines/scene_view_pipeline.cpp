#include "scene_view_pipeline.h"

#include <algorithm>

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "bgfx/defines.h"
#include "editor/camera/camera_view.h"
#include "editor/editor_ui.h"
#include "editor/gizmos/component_gizmos.h"
#include "editor/runtime/runtime.h"  // TODO: Remove this once pipeline is done
#include "engine/diagnostics/frame_stats.h"
#include "engine/animation/animation.h"
#include "engine/core/engine_globals.h"
#include "engine/core/logger.h"
#include "engine/core/view_ids.h"
#include "engine/ecs/components/instanced_mesh_component.h"
#include "engine/ecs/components/water_surface_tag.h"
#include "engine/ecs/world.h"
#include "engine/fade/fade_system.h"
#include "engine/math/transformation.h"
#include "engine/scene/model_entity_factory.h"
#include "engine/renderer/compute/compute_system.h"
#include "engine/renderer/lighting/light.h"
#include "engine/renderer/lighting/sky_light.h"
#include "engine/renderer/material/material_library.h"
#include "engine/renderer/material/material_registry.h"
#include "engine/renderer/model/mesh.h"
#include "engine/renderer/shadows/shadow_map.h"
#include "engine/transform/transform.h"

// Guards against a 0-height canvas on the first frames
static float CanvasAspect() {
  return canvasViewportH ? float(canvasViewportW) / float(canvasViewportH)
                         : 1.0f;
}

SceneViewPipeline::SceneViewPipeline()
    : wireframe_(false),
      show_skybox_(true),
      msaa_samples_(4),
      view_(glm::mat4(1.0f)),
      projection_(glm::mat4(1.0f)),
      show_terrain_(true),
      show_water_(true),
      show_gizmos_(true),
      god_camera_transform_(),
      god_camera_root_(),
      god_camera_(god_camera_transform_, god_camera_root_),
      // ponytail: shadows off, the active gltf shader doesn't sample
      // s_shadowMap; re-enable when the lit shader works
      render_shadows_(false),
      default_program_(BGFX_INVALID_HANDLE),
      transform_system_(),
      selected_entities_(),
      show_grid_(true),
      selection_program_(BGFX_INVALID_HANDLE),
      shadow_program_(BGFX_INVALID_HANDLE),
      shadow_instanced_program_(BGFX_INVALID_HANDLE),
      grid_mesh_(nullptr),
      pre_pass_(),
      ssao_pass_(),
      ambient_occlusion_() {
  // TODO: Initialize other members e.g. profile, viewport, passes, etc.
  // Check reference project for details
}

void SceneViewPipeline::Create() {
  // TODO: Initialize default profile (exposure, contrast, gamma, etc)?

  // Set up fly camera for scene view
  std::get<1>(god_camera_).fov_ = 90.0f;

  // Load shared shaders
  // Lit programs come from the materials (MaterialRegistry)
  // ! GLTF shaders are placeholders, kept for the unlit view mode
  default_program_ =
      Runtime::Shader()->LoadProgram("gltf", "vs_gltf.bin", "fs_gltf.bin");
  selection_program_ = Runtime::Shader()->LoadProgram(
      "selection", "vs_selection.bin", "fs_selection.bin");
  debug_program_ = Runtime::Shader()->LoadProgram("debug", "vs_grid_plane.bin",
                                                  "fs_grid_plane.bin");
  shadow_program_ = Runtime::Shader()->LoadProgram("shadow", "vs_shadow.bin",
                                                   "fs_shadow.bin");
  shadow_instanced_program_ = Runtime::Shader()->LoadProgram(
      "shadow", "vs_shadow_instanced.bin", "fs_shadow.bin");
  shadow_skinned_program_ = Runtime::Shader()->LoadProgram(
      "shadow", "vs_shadow_skinned.bin", "fs_shadow.bin");

  BuildReferenceGrid(glm::mat4(1.0f));
  CreatePasses();
  RegisterNodes();

  Logger::getInstance().Log(LogLevel::Info,
                            "SceneViewPipeline: Frame graph created");
}

void SceneViewPipeline::RegisterNodes() {
  auto& frame_graph = Runtime::GetFrameGraph();

  // Clear existing graph
  frame_graph.Clear();

  // --- ATTACHMENTS ---
  // TODO: GraphicsRenderer should create these
  frame_graph.AddAttachment(
      AttachmentDesc{.name = "shadow_map", .width = 4096, .height = 4096});
  frame_graph.AddAttachment(
      AttachmentDesc{.name = "scene_color", .width = 0, .height = 0});
  frame_graph.AddAttachment(
      AttachmentDesc{.name = "scene_depth", .width = 0, .height = 0});
  frame_graph.AddAttachment(
      AttachmentDesc{.name = "reflection", .width = 0, .height = 0});
  frame_graph.AddAttachment(
      AttachmentDesc{.name = "scene_normals", .width = 0, .height = 0});
  frame_graph.AddAttachment(
      AttachmentDesc{.name = "scene_linear_depth", .width = 0, .height = 0});
  frame_graph.AddAttachment(
      AttachmentDesc{.name = "ambient_occlusion", .width = 0, .height = 0});

  // --- NODES ---
  // Node 0: Shadows
  frame_graph.AddNode(Node{
      .name = "shadows",
      .reads = {},
      .writes = {"shadow_map"},
      .execute = [this](const Node::Context& ctx) { RenderShadowNode(ctx); }});

  // Node 1: Reflection rendering (for water)
  // Disabled: nothing reads "reflection" until water is back, and it re-ran
  // the full-res procedural sky every frame. RenderReflectionNode is also
  // broken: reflect[5] must be -1.0f (it's identity now), and
  // Skybox::Submit needs inverse view/proj, not the raw matrices.

  // Node 2: Pre-pass, geometry for screen space effects and clouds
  frame_graph.AddNode(Node{
      .name = "pre_pass",
      .reads = {},
      .writes = {"scene_normals", "scene_linear_depth"},
      .execute = [this](const Node::Context& context) {
        clouds_ = VolumetricClouds::Gather(
            ECS::Main(), std::get<0>(god_camera_).position_);
        fog_ = HeightFog::Gather(ECS::Main(),
                                 std::get<0>(god_camera_).position_);
        if (ambient_occlusion_.enabled || clouds_.enabled || fog_.enabled) {
          RenderPrePassNode(context);
        }
      }});

  // Node 3: Screen space ambient occlusion
  frame_graph.AddNode(Node{.name = "ssao",
                           .reads = {"scene_normals", "scene_linear_depth"},
                           .writes = {"ambient_occlusion"},
                           .execute = [this](const Node::Context& context) {
                             if (ambient_occlusion_.enabled) {
                               RenderSSAONode(context);
                             }
                           }});

  // Node 4: Compute jobs, before anything samples what they write
  frame_graph.AddNode(Node{.name = "compute",
                           .reads = {},
                           .writes = {},
                           .execute = [](const Node::Context&) {
                             ComputeSystem::Dispatch(ECS::Main());
                           }});

  // Node 5: Forward opaque rendering
  frame_graph.AddNode(Node{.name = "forward_opaque",
                           .reads = {"shadow_map", "ambient_occlusion"},
                           .writes = {"scene_color", "scene_depth"},
                           .execute = [this](const Node::Context& context) {
                             RenderForwardNode(context);
                           }});

  // Node 5a: A planet's fog, over the opaque scene and the sky (its own
  // view, before the clouds')
  frame_graph.AddNode(Node{.name = "height_fog",
                           .reads = {"scene_linear_depth"},
                           .writes = {"scene_color"},
                           .execute = [this](const Node::Context& context) {
                             if (show_skybox_ && fog_.enabled) {
                               RenderFogNode(context);
                             }
                           }});

  // Node 5b: Clouds, over the opaque scene and the sky
  frame_graph.AddNode(Node{.name = "volumetric_clouds",
                           .reads = {"scene_linear_depth"},
                           .writes = {"scene_color"},
                           .execute = [this](const Node::Context& context) {
                             if (show_skybox_ && clouds_.enabled) {
                               RenderCloudsNode(context);
                             }
                           }});

  // Node 6: Water, after the opaque scene
  frame_graph.AddNode(Node{.name = "water",
                           .reads = {"scene_depth"},
                           .writes = {"scene_color"},
                           .execute = [this](const Node::Context& context) {
                             if (show_water_) {
                               RenderWaterNode(context);
                             }
                           }});

  // Node 6b: Blended surfaces, over the opaque scene and the water: in the
  // water's view, after its meshes (the view draws in submit order)
  frame_graph.AddNode(Node{.name = "forward_blended",
                           .reads = {"scene_depth"},
                           .writes = {"scene_color"},
                           .execute = [this](const Node::Context&) {
                             SubmitDraws(true, ViewID::WATER_PASS);
                           }});

  // Node 7: Selected entities and their outline
  frame_graph.AddNode(Node{.name = "selection_outline",
                           .reads = {"scene_depth"},
                           .writes = {"scene_color"},
                           .execute = [this](const Node::Context& context) {
                             if (!selected_entities_.empty()) {
                               RenderSelectionOutlineNode(context);
                             }
                           }});

  // Node 8: Reference grid (transparent, after all opaque geometry)
  frame_graph.AddNode(Node{.name = "grid",
                           .reads = {"scene_depth"},
                           .writes = {"scene_color"},
                           .execute = [this](const Node::Context& context) {
                             if (show_grid_) {
                               RenderGridNode(context);
                             }
                           }});

  // Node 9: Gizmos (transform handles, etc.)
  frame_graph.AddNode(Node{.name = "gizmos",
                           .reads = {"scene_depth"},
                           .writes = {"scene_color"},
                           .execute = [this](const Node::Context& context) {
                             if (show_gizmos_) {
                               RenderGizmosNode(context);
                             }
                           }});

  // Bake the graph
  frame_graph.Bake();

  Logger::getInstance().Log(LogLevel::Info,
                            "SceneViewPipeline: Registered nodes");
}

// TODO: implement into a larger standalone render pass (?)
// TODO: we already use SceneCamera& camera in ForwardPass, maybe we should
// delete it here
void SceneViewPipeline::RenderReflectionNode(const Node::Context& context) {
  // Get the GraphicsRenderer
  auto* renderer = static_cast<GraphicsRenderer*>(Runtime::Renderer());
  if (!renderer) {
    Logger::getInstance().Log(
        LogLevel::Error,
        "RenderReflectionPass: Failed to get GraphicsRenderer");
    return;
  }

  // Get reflection framebuffer from GraphicsRenderer
  bgfx::FrameBufferHandle reflection_fb = renderer->GetReflectionFramebuffer();

  // Bind reflection target
  uint16_t fbw = renderer->GetFramebufferWidth();
  uint16_t fbh = renderer->GetFramebufferHeight();

  // Set up BGFX view for reflection
  bgfx::setViewRect(ViewID::REFLECTION_PASS, 0, 0, fbw, fbh);
  bgfx::setViewFrameBuffer(ViewID::REFLECTION_PASS, reflection_fb);
  bgfx::setViewClear(ViewID::REFLECTION_PASS,
                     BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x303030ff, 0.0f, 0);

  // Get camera matrices
  TransformComponent& camera_transform = std::get<0>(god_camera_);
  CameraComponent& camera_component = std::get<1>(god_camera_);

  float viewMatrix[16];
  float projMatrix[16];
  CameraView::GetViewMatrix(camera_transform, viewMatrix);
  CameraView::GetProjectionMatrix(camera_component, projMatrix, CanvasAspect());

  // Build reflected view (Y-plane mirror)
  float reflect[16];
  bx::mtxIdentity(reflect);
  reflect[5] = 1.0f;

  float reflectedView[16];
  bx::mtxMul(reflectedView, viewMatrix, reflect);

  bgfx::setViewTransform(ViewID::REFLECTION_PASS, reflectedView, projMatrix);

  // Render skybox in reflection (rotation-only)
  if (show_skybox_ && context.globals.skybox) {
    float rotation_only[16];
    memcpy(rotation_only, reflectedView, sizeof(rotation_only));
    rotation_only[12] = rotation_only[13] = rotation_only[14] =
        0.0f;  // Remove translation

    context.globals.skybox->Submit(ViewID::REFLECTION_PASS, rotation_only,
                                   projMatrix,
                                   /*useInverseViewProj=*/false);
  }

  // TODO: Render scene geometry for reflection
}

void SceneViewPipeline::RenderPrePassNode(const Node::Context& context) {
  auto* renderer = static_cast<GraphicsRenderer*>(Runtime::Renderer());

  // Targets follow the scene framebuffer, which must exist first
  if (!bgfx::isValid(renderer->GetSceneFramebuffer()))
    return;

  pre_pass_.Render(draws_, view_, projection_, canvasViewportW, canvasViewportH,
                   renderer->GetFramebufferWidth(),
                   renderer->GetFramebufferHeight());
}

void SceneViewPipeline::RenderSSAONode(const Node::Context& context) {
  auto* renderer = static_cast<GraphicsRenderer*>(Runtime::Renderer());

  if (!bgfx::isValid(renderer->GetSceneFramebuffer()))
    return;

  ssao_pass_.Render(
      ambient_occlusion_, projection_, pre_pass_.GetNormalOutput(),
      pre_pass_.GetDepthOutput(), canvasViewportW, canvasViewportH,
      renderer->GetFramebufferWidth(), renderer->GetFramebufferHeight());
}

void SceneViewPipeline::RenderForwardNode(const Node::Context& context) {

  // TODO: In this function, we should:
  // Setup view
  // Update transforms
  // Render all scene meshes
  // Draw gizmos

  auto* renderer = static_cast<GraphicsRenderer*>(Runtime::Renderer());
  auto& world = ECS::Main();

  // Get Camera
  TransformComponent& camera_transform = std::get<0>(god_camera_);
  CameraComponent& camera_component = std::get<1>(god_camera_);

  float viewMatrix[16];
  float projMatrix[16];
  CameraView::GetViewMatrix(camera_transform, viewMatrix);
  CameraView::GetProjectionMatrix(camera_component, projMatrix, CanvasAspect());

  /* Logger::getInstance().Log(
      LogLevel::Debug, "BGFX view[0]: " + std::to_string(viewMatrix[0]) + ", " +
                           std::to_string(viewMatrix[1]) + ", " +
                           std::to_string(viewMatrix[2]));*/

  // Setup BGFX view
  bgfx::setViewTransform(ViewID::SCENE_FORWARD, viewMatrix, projMatrix);
  bgfx::setViewRect(ViewID::SCENE_FORWARD, 0, 0, canvasViewportW,
                    canvasViewportH);

  // Get scene FBO from GraphicsRenderer
  bgfx::setViewFrameBuffer(ViewID::SCENE_FORWARD,
                           renderer->GetSceneFramebuffer());

  bgfx::setViewClear(ViewID::SCENE_FORWARD,
                     BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL,
                     wireframe_ ? 0xffffffff : 0x303030ff, 0.0f, 0);

  // Submission order matters: the selection stencil write must precede the
  // outline draw (default sort mode orders by program, not submit order)
  bgfx::setViewMode(ViewID::SCENE_FORWARD, bgfx::ViewMode::Sequential);

  // Views drawn on top of this one, into the same framebuffer without a clear
  for (bgfx::ViewId view : {ViewID::WATER_PASS, ViewID::SCENE_OVERLAY}) {
    bgfx::setViewTransform(view, viewMatrix, projMatrix);
    bgfx::setViewRect(view, 0, 0, canvasViewportW, canvasViewportH);
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
  }

  // Get shadows
  auto& shadow_map = Runtime::MainShadowMap();

  // Transforms were evaluated in Render(), before any node

  // Camera position for specular lighting
  const glm::vec4 view_pos(camera_transform.position_, 0.0f);
  bgfx::setUniform(renderer->GetViewPosUniform(), glm::value_ptr(view_pos));

  // Ambient occlusion of the sky light, from the SSAO node (same size as
  // the scene framebuffer)
  const float ambient_occlusion[4] = {
      ambient_occlusion_.enabled ? 1.0f : 0.0f,
      1.0f / float(renderer->GetFramebufferWidth()),
      1.0f / float(renderer->GetFramebufferHeight()), 0.0f};
  bgfx::setUniform(renderer->GetAmbientOcclusionUniform(), ambient_occlusion);

  // Sky light: only the first enabled one is used, as in UE
  SkyLightComponent* sky_light = nullptr;
  int ignored_sky_lights = 0;
  auto sky_light_view = world.View<SkyLightComponent>();
  for (auto [e, light] : sky_light_view.each()) {
    if (!light.enabled_)
      continue;

    if (sky_light) {
      ignored_sky_lights++;
    } else {
      sky_light = &light;
    }
  }

  // Warn once each time extra sky lights appear, not every frame
  static bool warned_sky_lights = false;
  if (ignored_sky_lights > 0 && !warned_sky_lights) {
    Logger::getInstance().Log(
        LogLevel::Warning, "Only one sky light is used per scene, ignoring " +
                               std::to_string(ignored_sky_lights));
  }
  warned_sky_lights = ignored_sky_lights > 0;

  // The sky: the atmosphere nearest the camera, lit by its sun light
  const glm::vec3 viewpoint = camera_transform.position_;
  const AtmosphereView sky = Atmosphere::Gather(world, viewpoint);
  sky_ = sky;
  viewpoint_ = viewpoint;
  if (context.globals.skybox)
    context.globals.skybox->SetView(sky, viewpoint);
  GatherSkyDisks(world, viewpoint, camera_component.far_plane_);
  if (context.globals.skybox) {
    const auto* disk = world.Reg().try_get<SkyDiskComponent>(sky.sun_light);
    context.globals.skybox->SetSunDisk(!disk || !disk->enabled_);
  }

  // A changed sky is captured again, as UE recaptures on atmosphere edits:
  // its settings, its space sky, its sun, or the camera's height in it
  const auto height = [](const AtmosphereView& view, glm::vec3 point) {
    return glm::length(point - view.centre) - view.settings.ground_radius_;
  };
  const bool sky_changed =
      !captured_sky_ || captured_sky_->settings != sky.settings ||
      captured_sky_->space != sky.space ||
      captured_sky_->centre != sky.centre ||
      captured_sky_->sun_radiance != sky.sun_radiance ||
      glm::dot(captured_sky_->sun_direction, sky.sun_direction) < 0.99999f ||
      std::abs(height(sky, viewpoint) -
               height(*captured_sky_, captured_viewpoint_)) >
          10.0f + 0.01f * std::abs(height(sky, viewpoint));
  if (sky_changed && sky_light) {
    sky_light->recapture_ = true;
    captured_sky_ = sky;
    captured_viewpoint_ = viewpoint;
  }

  if (sky_light && context.globals.skybox) {
    SkyLight::Update(*context.globals.skybox, *sky_light);
  } else {
    SkyLight::Disable();
  }

  // Collect directional lights
  int dir_count = 0;
  int sun_index = -1;
  auto dir_view = world.View<DirectionalLightComponent, TransformComponent>();
  for (auto [e, light, transform] : dir_view.each()) {
    if (!light.enabled_)
      continue;
    // A star system's suns light as the planet sees them (the sky's view);
    // those not lighting it only show in its sky
    glm::vec3 toward =
        -glm::normalize(Transform::Forward(transform, Space::WORLD));
    glm::vec3 radiance = light.color_ * light.intensity_;
    if (e == sky.sun_light) {
      toward = sky.sun_direction;
      radiance = sky.sun_radiance;
    } else if (light.sun_index_ >= 0) {
      const auto sun = std::find_if(
          sky.suns.begin(), sky.suns.end(),
          [&](const AtmosphereView::Sun& each) { return each.light == e; });
      if (sun == sky.suns.end() || !sun->lights)
        continue;
      toward = sun->direction;
      radiance = sun->radiance;
    }

    glm::vec3 dir = LitDirection(light, toward);
    glm::vec3 amb = radiance * 0.1f;
    glm::vec3 diff = radiance;
    // White highlights as bright as the light reaching here
    glm::vec3 spec = glm::vec3(glm::length(radiance) /
                               std::max(glm::length(light.color_), 1e-6f));
    // The sky's sun reaches each surface through the air (lit.sh)
    if (e == sky.sun_light)
      sun_index = dir_count;

    Light::SetDirectionalLight(dir_count++, dir, amb, diff, spec);
  }

  // Collect point lights
  int point_count = 0;
  auto point_view = world.View<PointLightComponent, TransformComponent>();
  for (auto [e, light, transform] : point_view.each()) {
    if (!light.enabled_)
      continue;

    glm::vec3 amb = light.color_ * 0.1f;
    glm::vec3 diff = light.color_ * light.intensity_;
    glm::vec3 spec = glm::vec3(1.0f) * light.intensity_;
    float constant = 1.0f;
    float linear = 4.5f / light.range_;
    float quadratic = 75.0f / (light.range_ * light.range_);

    Light::SetPointLight(point_count++, transform.position_, amb, diff, spec,
                         constant, linear, quadratic);
  }

  // Collect spot lights
  int spot_count = 0;
  auto spot_view = world.View<SpotlightComponent, TransformComponent>();
  for (auto [e, light, transform] : spot_view.each()) {
    if (!light.enabled_)
      continue;

    glm::vec3 dir = glm::normalize(Transform::Forward(transform, Space::WORLD));
    glm::vec3 amb = light.color_ * 0.1f;
    glm::vec3 diff = light.color_ * light.intensity_;
    glm::vec3 spec = glm::vec3(1.0f) * light.intensity_;
    float inner = glm::cos(glm::radians(light.inner_angle_));
    float outer = glm::cos(glm::radians(light.outer_angle_));
    float constant = 1.0f;
    float linear = 4.5f / light.range_;
    float quadratic = 75.0f / (light.range_ * light.range_);

    Light::SetSpotLight(spot_count++, transform.position_, dir, amb, diff, spec,
                        inner, outer, constant, linear, quadratic);
  }

  Light::SetLightCounts(dir_count, point_count, spot_count);
  if (sun_index >= 0) {
    Light::SetAtmosphereLight(sun_index);
    atmosphere_.Set(sky, viewpoint);
  }
  Light::ApplyUniforms();

  // Shadow uniform is frame-constant, set once
  if (render_shadows_) {
    glm::mat4 light_space = shadow_map.GetLightSpaceMatrix();
    bgfx::setUniform(shadow_map.GetLightMatrixUniform(),
                     glm::value_ptr(light_space));
  }

  // Render each entity except selected ones (rendered with outline in the
  // selection node): the opaque ones, then the sky; the blended ones go over
  // them and the water (SubmitDraws(true) in the blended node)
  SubmitDraws(false, ViewID::SCENE_FORWARD);

  // Render skybox (after opaque meshes so depth test rejects covered pixels)
  if (show_skybox_ && context.globals.skybox) {
    context.globals.skybox->Submit(ViewID::SCENE_FORWARD, viewMatrix,
                                   projMatrix,
                                   /*useInverseViewProj=*/true);
  }

  // Terrain
  /* if (context.globals.terrain) {
    context.globals.terrain->Submit(ViewID::SCENE_FORWARD, viewMatrix,
  projMatrix, camPos);
  }*/

  // TODO: make sure it uses reflection
  // TODO: comment out code after adding water element
  /* if (show_water_) {
    auto* game = static_cast<GameTest*>(Runtime::Game());
    game->RenderWater(viewMatrix, projMatrix, camPos);
    // future: context.globals.water->SetReflectionTexture(... from
    // context.tex("reflection") ...);
    //         context.globals.water->Submit(ViewID::SCENE_FORWARD,
  viewMatrix,
    //         projMatrix, camPos);
  }*/
}

void SceneViewPipeline::SubmitDraws(bool blended, bgfx::ViewId view) {
  const auto order_of = [](MaterialHandle material) {
    const Material* found = MaterialRegistry::Instance().Get(material);
    return found ? found->order : 0;
  };
  const auto is_blended = [](MaterialHandle material) {
    return DrawList::BlendOf(material) != Content::MaterialBlend::Opaque &&
           DrawList::BlendOf(material) != Content::MaterialBlend::Mask;
  };
  // The orders drawn, lowest first (opaque draws: one pass)
  std::vector<int> orders = {0};
  if (blended) {
    orders.clear();
    const auto add = [&](MaterialHandle material) {
      if (is_blended(material))
        orders.push_back(order_of(material));
    };
    for (const DrawList::Batch& batch : draws_.batches)
      add(batch.material);
    for (const DrawList::Single& single : draws_.singles)
      add(single.material);
    for (const SkyDisk& disk : sky_disks_)
      add(disk.material);
    std::sort(orders.begin(), orders.end());
    orders.erase(std::unique(orders.begin(), orders.end()), orders.end());
  }
  // The HDR layer's draws go offscreen; the layer goes over the scene once,
  // after the draws of the lowest order drawing into it
  bool layered = false;
  if (blended) {
    auto* renderer = static_cast<GraphicsRenderer*>(Runtime::Renderer());
    hdr_layer_pass_.Begin(canvasViewportW, canvasViewportH,
                          renderer->GetFramebufferWidth(),
                          renderer->GetFramebufferHeight(),
                          renderer->GetSceneDepthTexture(),
                          glm::value_ptr(view_), glm::value_ptr(projection_));
  }
  for (const int order : orders) {
    if (SubmitDraws(blended, view, order) && !layered) {
      hdr_layer_pass_.Composite(view);
      layered = true;
    }
  }
}

bool SceneViewPipeline::SubmitDraws(bool blended, bgfx::ViewId view,
                                    int order) {
  const auto wanted = [&](MaterialHandle material) {
    const Content::MaterialBlend blend = DrawList::BlendOf(material);
    if (blended != (blend != Content::MaterialBlend::Opaque &&
                    blend != Content::MaterialBlend::Mask))
      return false;
    if (!blended)
      return true;
    const Material* found = MaterialRegistry::Instance().Get(material);
    return (found ? found->order : 0) == order;
  };
  // Blended draws of HDR layer materials into the layer's view
  bool layered = false;
  const auto view_of = [&](MaterialHandle material) -> bgfx::ViewId {
    const Material* found = MaterialRegistry::Instance().Get(material);
    if (!blended || !found || !found->hdr_layer)
      return view;
    layered = true;
    return ViewID::HDR_LAYER;
  };
  for (const DrawList::Batch& batch : draws_.batches) {
    if (!wanted(batch.material))
      continue;
    DrawList::Bind(batch);
    SubmitLit(*batch.mesh, batch.material, nullptr, nullptr, 0,
              batch.mirrored, view_of(batch.material), &batch);
  }
  for (const DrawList::Single& single : draws_.singles) {
    if (!wanted(single.material) ||
        std::find(selected_entities_.begin(), selected_entities_.end(),
                  single.entity) != selected_entities_.end())
      continue;
    DrawList::SetFade(single.fade);
    SubmitLit(*single.mesh, single.material, single.model, single.pose,
              single.pose_count, false, view_of(single.material));
  }
  for (const SkyDisk& disk : sky_disks_) {
    if (!wanted(disk.material))
      continue;
    DrawList::SetFade({});
    SubmitLit(*disk.mesh, disk.material, &disk.model, nullptr, 0, false,
              view_of(disk.material));
  }
  return layered;
}

void SceneViewPipeline::GatherSkyDisks(ECS& world, const glm::vec3& viewpoint,
                                       float far) {
  sky_disks_.clear();
  // Just inside the far plane: whatever the camera sees is in front
  const float distance = far * 0.99f;
  const std::filesystem::path root = Runtime::Project().AbsolutePath("");
  // Registered again after the registry is cleared (its handles reused)
  static MaterialHandle unlit = INVALID_MATERIAL;
  const Material* registered = MaterialRegistry::Instance().Get(unlit);
  if (!registered || registered->name != "Sky Disk") {
    Content::MaterialData white;
    white.name = "Sky Disk";
    white.unlit = true;
    unlit = MaterialRegistry::Instance().Register(white);
  }
  for (auto [e, disk, light, transform] :
       world.View<SkyDiskComponent, DirectionalLightComponent,
                  TransformComponent>()
           .each()) {
    if (!disk.enabled_ || !light.enabled_)
      continue;
    // Where the sky shows it: a system's sun as the planet sees it, else
    // against its light's direction
    glm::vec3 toward =
        -glm::normalize(Transform::Forward(transform, Space::WORLD));
    if (e == sky_.sun_light) {
      toward = sky_.sun_direction;
    } else if (light.sun_index_ >= 0) {
      const auto sun = std::find_if(
          sky_.suns.begin(), sky_.suns.end(),
          [&](const AtmosphereView::Sun& each) { return each.light == e; });
      if (sun == sky_.suns.end())
        continue;
      toward = sun->direction;
    }
    const MaterialHandle material =
        disk.material_.empty()
            ? unlit
            : MaterialLibrary::Instance().Get(root, disk.material_);
    const glm::vec3 at = viewpoint + toward * distance;
    const glm::mat4 facing = glm::translate(glm::mat4(1.0f), at) *
                             glm::mat4_cast(Transform::LookAt(at, viewpoint));
    const float half =
        distance * std::tan(glm::radians(disk.angular_diameter_) * 0.5f);
    for (const auto& [mesh, own] :
         ModelEntityFactory::Meshes(disk.mesh_, root)) {
      if (!mesh || mesh->BoundsRadius() <= 0.0f)
        continue;
      const float scale = half / mesh->BoundsRadius();
      sky_disks_.push_back(
          {mesh, material,
           facing * glm::scale(glm::mat4(1.0f), glm::vec3(scale)) *
               glm::translate(glm::mat4(1.0f), -mesh->BoundsCenter())});
    }
  }
}

void SceneViewPipeline::RenderCloudsNode(const Node::Context& context) {
  auto* renderer = static_cast<GraphicsRenderer*>(Runtime::Renderer());
  if (!context.globals.skybox)
    return;

  // TODO: blended meshes draw before the clouds (same view as the opaque
  // ones), so clouds show over them
  cloud_pass_.Render(clouds_, sky_,
                     context.globals.skybox->GetParams().exposure, view_,
                     projection_, pre_pass_.GetDepthOutput(), canvasViewportW,
                     canvasViewportH, renderer->GetFramebufferWidth(),
                     renderer->GetFramebufferHeight(),
                     renderer->GetSceneFramebuffer());
}

void SceneViewPipeline::RenderFogNode(const Node::Context&) {
  auto* renderer = static_cast<GraphicsRenderer*>(Runtime::Renderer());
  fog_pass_.Render(fog_, sky_, view_, projection_, pre_pass_.GetDepthOutput(),
                   canvasViewportW, canvasViewportH,
                   renderer->GetFramebufferWidth(),
                   renderer->GetFramebufferHeight(),
                   renderer->GetSceneFramebuffer());
}

void SceneViewPipeline::RenderWaterNode(const Node::Context& context) {
  auto& world = ECS::Main();
  for (auto [entity, transform, renderer] :
       world.View<TransformComponent, MeshRendererComponent, WaterSurfaceTag>()
           .each()) {
    // Faded out: hidden (it draws opaque, so no partial fade)
    if (!renderer.enabled_ || !renderer.mesh_ ||
        FadeSystem::Visibility(world, entity) <= 0.0f)
      continue;
    // Only its runs of indices left after culling, where it has them
    const auto* ranges = world.Reg().try_get<DrawRangesComponent>(entity);
    if (!ranges) {
      ComputeSystem::BindForDraw(world, entity);
      RenderMesh(transform, renderer, ViewID::WATER_PASS);
      continue;
    }
    for (const DrawRangesComponent::Range& range : ranges->ranges) {
      ComputeSystem::BindForDraw(world, entity);
      RenderMesh(transform, renderer, ViewID::WATER_PASS, &range);
    }
  }
}

void SceneViewPipeline::RenderSelectionOutlineNode(
    const Node::Context& context) {
  // Get Camera
  TransformComponent& camera_transform = std::get<0>(god_camera_);
  CameraComponent& camera_component = std::get<1>(god_camera_);

  float viewMatrix[16];
  float projMatrix[16];
  CameraView::GetViewMatrix(camera_transform, viewMatrix);
  CameraView::GetProjectionMatrix(camera_component, projMatrix, CanvasAspect());

  const bool outline = !wireframe_ && show_selection_outline_;
  if (outline)
    outline_pass_.Begin(canvasViewportW, canvasViewportH, viewMatrix,
                        projMatrix);

  if (selected_instance_ >= 0) {
    if (outline)
      RenderSelectedInstanceMask();
  } else {
    // The selected entities (left out of the scene's draws). Hidden ones
    // draw nothing
    auto& world = ECS::Main();
    std::vector<Entity> shown;
    for (auto selection : selected_entities_)
      if (FadeSystem::Visibility(world, selection) > 0.0f)
        shown.push_back(selection);
    for (auto selection : shown) {
      EntityContainer container(selection);
      RenderSelectedEntity(&container);
      if (outline)
        RenderSelectedEntityMask(&container);
    }
  }

  // One outline round the whole selection, never over a selected mesh
  if (outline)
    outline_pass_.Draw(ViewID::SCENE_OVERLAY, 3.0f,
                       glm::vec4(0.95f, 0.6f, 0.0f, 1.0f));
}

glm::vec3 SceneViewPipeline::LitDirection(
    const DirectionalLightComponent& light, const glm::vec3& toward) const {
  // Up and height over the nearest atmosphere's ground (the sky's view)
  const glm::vec3 out = viewpoint_ - sky_.centre;
  if (glm::length(out) <= 0.0f)
    return -toward;
  const float height = glm::length(out) - sky_.settings.ground_radius_;
  return -Light::Held(toward, glm::normalize(out), height,
                      light.light_clamp_, light.clamp_fade_start_,
                      light.clamp_fade_length_);
}

void SceneViewPipeline::UpdateLightMatrices() {
  auto& world = ECS::Main();

  // Get directional light
  glm::vec3 light_dir(0.0f, -1.0f, 0.0f);

  // The sky's sun casts them, as the planet sees it, else the first light
  auto light_view = world.View<DirectionalLightComponent, TransformComponent>();
  for (auto [e, light, transform] : light_view.each()) {
    if (!light.enabled_ ||
        (sky_.sun_light != entt::null && e != sky_.sun_light))
      continue;
    light_dir = LitDirection(
        light, e == sky_.sun_light
                   ? sky_.sun_direction
                   : -glm::normalize(Transform::Forward(transform,
                                                        Space::WORLD)));
    break;
  }

  // Calculate light space matrix
  glm::vec3 light_pos = -light_dir * 100.0f;
  glm::vec3 light_target(0.0f);

  float ortho_size = 50.0f;

  float light_view_arr[16];
  float light_proj_arr[16];

  bx::mtxLookAt(light_view_arr, bx::Vec3(light_pos.x, light_pos.y, light_pos.z),
                bx::Vec3(light_target.x, light_target.y, light_target.z),
                bx::Vec3(0.0f, 1.0f, 0.0f), bx::Handedness::Left);

  bx::mtxOrtho(light_proj_arr, -ortho_size, ortho_size,  // left, right
               -ortho_size, ortho_size,                  // bottom, top
               0.1f, 200.0f,                             // near, far
               0.0f,                                     // offset
               bgfx::getCaps()->homogeneousDepth, bx::Handedness::Left);

  light_view_ = glm::make_mat4(light_view_arr);
  light_projection_ = glm::make_mat4(light_proj_arr);
  Runtime::MainShadowMap().SetLightSpaceMatrix(light_projection_ *
                                              light_view_);
}

void SceneViewPipeline::RenderShadowNode(const Node::Context& context) {
  if (!render_shadows_)
    return;

  auto& shadow_map = Runtime::MainShadowMap();

  // Setup BGFX view
  uint16_t resolution = shadow_map.GetResolution();
  bgfx::setViewRect(ViewID::SHADOW_PASS, 0, 0, resolution, resolution);
  bgfx::setViewFrameBuffer(ViewID::SHADOW_PASS, shadow_map.GetFramebuffer());
  bgfx::setViewClear(ViewID::SHADOW_PASS, BGFX_CLEAR_DEPTH, 0, 1.0f, 0);
  bgfx::setViewTransform(ViewID::SHADOW_PASS, glm::value_ptr(light_view_),
                         glm::value_ptr(light_projection_));

  // Load shadow shader
  if (!bgfx::isValid(shadow_program_)) {
    Logger::getInstance().Log(LogLevel::Error, "Shadow shader failed to load");
    return;
  }

  // Render all meshes to shadow map: write depth, cull back faces
  const uint64_t state = BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS;
  for (const DrawList::Batch& batch : shadow_draws_.batches) {
    bgfx::ProgramHandle own;
    if (!DrawList::DepthProgram(batch.material, true,
                                DrawList::DepthDraw::Instanced, own))
      continue;
    DrawList::Bind(batch);
    bgfx::setState(state | DrawList::Cull(batch.material, batch.mirrored));
    if (bgfx::isValid(own)) {
      MaterialRegistry::Instance().Bind(batch.material, true);
      DrawList::Submit(ViewID::SHADOW_PASS, own, &batch);
      continue;
    }
    DrawList::Submit(ViewID::SHADOW_PASS, shadow_instanced_program_, &batch);
  }
  for (const DrawList::Single& single : shadow_draws_.singles) {
    const bool skinned = bgfx::isValid(shadow_skinned_program_) &&
                         DrawList::SetBones(*single.mesh, single.pose,
                                              single.pose_count);
    bgfx::ProgramHandle own;
    if (!DrawList::DepthProgram(single.material, true,
                                skinned ? DrawList::DepthDraw::Skinned
                                        : DrawList::DepthDraw::Plain,
                                own))
      continue;
    bgfx::setTransform(glm::value_ptr(*single.model));
    DrawList::SetFade(single.fade);
    single.mesh->Bind();
    bgfx::setState(state | DrawList::Cull(single.material,
                                          DrawList::Mirrored(*single.model)));
    if (bgfx::isValid(own)) {
      MaterialRegistry::Instance().Bind(single.material, false, skinned);
      bgfx::submit(ViewID::SHADOW_PASS, own);
      continue;
    }
    bgfx::submit(ViewID::SHADOW_PASS,
                 skinned ? shadow_skinned_program_ : shadow_program_);
  }
}

void SceneViewPipeline::RenderSelectedEntity(EntityContainer* entity) {
  // Render selected entity gizmos if needed
  // TODO: if (gizmos) ComponentGizmos::drawEntityGizmos(*gizmos, *entity);

  // Make sure selected entity is renderable
  if (!entity || !entity->Has<MeshRendererComponent>())
    return;

  RenderMesh(entity->Transform(), entity->Get<MeshRendererComponent>(),
             ViewID::SCENE_OVERLAY);
}

void SceneViewPipeline::RenderSelectedEntityMask(EntityContainer* entity) {
  if (!entity || !entity->Has<MeshRendererComponent>())
    return;
  MeshRendererComponent& renderer = entity->Get<MeshRendererComponent>();
  // (RenderMesh draws nothing for these, which would leave the stencil set
  // for the next draw)
  if (!renderer.enabled_ || !renderer.mesh_)
    return;
  bgfx::setStencil(SelectionOutlinePass::MaskStencil());
  RenderMesh(entity->Transform(), renderer, ViewID::SELECTION_MASK);
}

void SceneViewPipeline::RenderSelectedInstanceMask() {
  auto& world = ECS::Main();
  const auto* set =
      selected_entities_.empty()
          ? nullptr
          : world.Reg().try_get<InstancedMeshComponent>(selected_entities_[0]);
  if (!set || selected_instance_ >= static_cast<int>(set->worlds_.size()) ||
      FadeSystem::Visibility(world, selected_entities_[0]) <= 0.0f)
    return;
  for (const auto& draw : set->ObjectOf(selected_instance_))
    SubmitMask(*draw.part->mesh, set->worlds_[draw.instance]);
}

void SceneViewPipeline::SubmitMask(const Mesh& mesh, const glm::mat4& model) {
  bgfx::setTransform(glm::value_ptr(model));
  mesh.Bind();
  bgfx::setStencil(SelectionOutlinePass::MaskStencil());
  bgfx::setState(DrawList::Mirrored(model) ? BGFX_STATE_CULL_CCW
                                           : BGFX_STATE_CULL_CW);
  bgfx::submit(ViewID::SELECTION_MASK, selection_program_);
}

void SceneViewPipeline::RenderMesh(TransformComponent& transform,
                                   MeshRendererComponent& renderer,
                                   bgfx::ViewId view,
                                   const DrawRangesComponent::Range* range) {
  // Transform model must have been evaluated beforehand

  // Renderer must be enabled
  if (!renderer.enabled_)
    return;

  // Make sure mesh is available
  if (!renderer.mesh_)
    return;

  uint32_t pose_count = 0;
  const glm::mat4* pose =
      Animation::Pose(ECS::Main(), renderer.animator_, pose_count);
  // Drawn whole (the selection outline, the water)
  DrawList::SetFade({});
  SubmitLit(*renderer.mesh_, renderer.material_, &transform.model_, pose,
            pose_count, false, view, nullptr, range);
}

void SceneViewPipeline::SubmitLit(const Mesh& mesh, MaterialHandle material,
                                  const glm::mat4* model,
                                  const glm::mat4* pose,
                                  uint32_t pose_count, bool mirrored,
                                  bgfx::ViewId view,
                                  const DrawList::Batch* batch,
                                  const DrawRangesComponent::Range* range) {
  auto* graphics = static_cast<GraphicsRenderer*>(Runtime::Renderer());

  // Textures are per-draw in bgfx
  if (render_shadows_) {
    auto& shadow_map = Runtime::MainShadowMap();
    bgfx::setTexture(GraphicsRenderer::SHADOW_MAP_STAGE,
                     shadow_map.GetSamplerUniform(), shadow_map.GetTexture());
  }

  // Material params and textures, and the program to draw with
  const bool skinned = DrawList::SetBones(mesh, pose, pose_count);
  const bgfx::ProgramHandle material_program =
      MaterialRegistry::Instance().Bind(material, model == nullptr, skinned);

  // Scene textures read by the lit shaders
  SkyLight::BindTextures();

  // White (unoccluded) while ambient occlusion is off
  bgfx::TextureHandle ambient_occlusion = ssao_pass_.GetOutput();
  if (!ambient_occlusion_.enabled || !bgfx::isValid(ambient_occlusion)) {
    ambient_occlusion = graphics->GetWhiteTexture();
  }
  bgfx::setTexture(GraphicsRenderer::AMBIENT_OCCLUSION_STAGE,
                   graphics->GetAmbientOcclusionSamplerUniform(),
                   ambient_occlusion);

  // Bind mesh
  if (model)
    bgfx::setTransform(glm::value_ptr(*model));
  if (range)
    mesh.Bind(range->first, range->count);
  else if (!batch)
    mesh.Bind();

  // Set culling/state; blended surfaces test depth without writing it
  uint64_t render_state =
      (BGFX_STATE_DEFAULT &
       ~(BGFX_STATE_CULL_MASK | BGFX_STATE_DEPTH_TEST_MASK)) |
      BGFX_STATE_DEPTH_TEST_GREATER |
      DrawList::Cull(material, model ? DrawList::Mirrored(*model) : mirrored);
  switch (DrawList::BlendOf(material)) {
    case Content::MaterialBlend::Blend:
      render_state = (render_state & ~BGFX_STATE_WRITE_Z) | BGFX_STATE_BLEND_ALPHA;
      break;
    case Content::MaterialBlend::Additive:
      render_state = (render_state & ~BGFX_STATE_WRITE_Z) | BGFX_STATE_BLEND_ADD;
      break;
    case Content::MaterialBlend::AlphaAdditive:
      render_state = (render_state & ~BGFX_STATE_WRITE_Z) |
                     BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA,
                                           BGFX_STATE_BLEND_ONE);
      break;
    default:
      break;
  }

  // Enable wireframe
  if (wireframe_) {
    render_state |= BGFX_STATE_PT_LINES;
  }

  // Render mesh, the unlit view mode overrides the material's program
  bgfx::setState(render_state);
  DrawList::Submit(view, unlit_ ? default_program_ : material_program, batch);
}

void SceneViewPipeline::BuildReferenceGrid(const glm::mat4& view_projection) {
  float size = 10000.0f;

  grid_data_.vertices = {
      {{-size, 0.0f, -size}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {}, {}},
      {{size, 0.0f, -size}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f}, {}, {}},
      {{size, 0.0f, size}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f}, {}, {}},
      {{-size, 0.0f, size}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}, {}, {}},
  };

  grid_data_.indices = {0, 1, 2, 0, 2, 3};

  grid_mesh_ = new Mesh(grid_data_);
}

// TODO: should be used for IMGizmo rendering
void SceneViewPipeline::RenderGizmosNode(const Node::Context& context) {
  if (!show_gizmos_)
    return;

  IMGizmo& gizmos = Runtime::SceneGizmos();

  // Get Camera
  TransformComponent& camera_transform = std::get<0>(god_camera_);
  CameraComponent& camera_component = std::get<1>(god_camera_);

  float viewMatrix[16];
  float projMatrix[16];
  CameraView::GetViewMatrix(camera_transform, viewMatrix);
  CameraView::GetProjectionMatrix(camera_component, projMatrix, CanvasAspect());

  // Build view-projection for gizmo rendering
  glm::mat4 view = glm::make_mat4(viewMatrix);
  glm::mat4 projection = glm::make_mat4(projMatrix);
  glm::mat4 view_projection = projection * view;

  // TODO: Draw transform gizmo for selected entity
  /* Entity selected_entity = EditorUI::Get()->GetSelectedEntity();
  if (selected_entity != entt::null) {
    ComponentGizmos::DrawTransformGizmo(selected_entity, viewMatrix,
                                        projMatrix);
  }*/

  gizmos.RenderAll(view_projection);
}

void SceneViewPipeline::RenderGridNode(const Node::Context& context) {
  if (!bgfx::isValid(debug_program_) || !grid_mesh_)
    return;

  auto* renderer = static_cast<GraphicsRenderer*>(Runtime::Renderer());
  TransformComponent& camera_transform = std::get<0>(god_camera_);

  // Snap grid to camera XZ position (infinite grid effect)
  glm::vec3 cam_pos = camera_transform.position_;
  glm::vec3 grid_origin =
      glm::vec3(floor(cam_pos.x / 10.0f) * 10.0f,  // Snap to 10-unit grid
                0.0f, floor(cam_pos.z / 10.0f) * 10.0f);

  // Set grid origin transform
  glm::mat4 grid_transform = glm::translate(glm::mat4(1.0f), grid_origin);
  bgfx::setTransform(glm::value_ptr(grid_transform));

  // Pass camera position to shader for fog/fade
  glm::vec4 cam_pos_uniform(cam_pos.x, cam_pos.y, cam_pos.z, 0.0f);
  bgfx::setUniform(renderer->GetViewPosUniform(), &cam_pos_uniform);

  // Grid appearance
  const GridParams& p = grid_params_;
  const glm::vec4 params(p.cell_size, static_cast<float>(p.major_every),
                         p.fade_start, p.fade_end);
  const glm::vec4 style(p.opacity, p.axis_lines ? 1.0f : 0.0f, 0.0f, 0.0f);
  const glm::vec4 line_color(p.line_color, 1.0f);
  const glm::vec4 axis_x(p.axis_x_color, 1.0f);
  const glm::vec4 axis_z(p.axis_z_color, 1.0f);

  bgfx::setUniform(renderer->GetGridParamsUniform(), glm::value_ptr(params));
  bgfx::setUniform(renderer->GetGridStyleUniform(), glm::value_ptr(style));
  bgfx::setUniform(renderer->GetGridColorUniform(), glm::value_ptr(line_color));
  bgfx::setUniform(renderer->GetAxisColorXUniform(), glm::value_ptr(axis_x));
  bgfx::setUniform(renderer->GetAxisColorZUniform(), glm::value_ptr(axis_z));

  grid_mesh_->Bind();
  bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
                 BGFX_STATE_DEPTH_TEST_GREATER | BGFX_STATE_BLEND_ALPHA);
  bgfx::submit(ViewID::SCENE_OVERLAY, debug_program_);
}

// PLACEHOLDER: Remove this once pipeline is done
void SceneViewPipeline::Render() {
  // TODO: add missing inits and calls noted in RealRender?

  // Get camera bindings
  TransformComponent& camera_transform = std::get<0>(god_camera_);
  CameraComponent& camera_component = std::get<1>(god_camera_);

  // Get transformation matrices
  view_ = Transformation::View(camera_transform.position_,
                               camera_transform.rotation_);
  projection_ = Transformation::Projection(
      camera_component.fov_, CanvasAspect(), camera_component.near_plane_,
      camera_component.far_plane_);
  glm::mat4 view_projection = projection_ * view_;

  //
  // TRANSFORM PASS
  // Evaluate and update transforms, before any node renders meshes
  //
  {
    Diagnostics::ScopedSection section("Transforms");
    transform_system_.Perform(view_projection);
  }
  // The camera's and the shadow map's draws, in one pass over the scene. The
  // unlit program has no instanced version
  if (render_shadows_) {
    UpdateLightMatrices();
    DrawList::Build({{&draws_, view_projection},
                     {&shadow_draws_, light_projection_ * light_view_}},
                    camera_transform.position_, selected_entities_, !unlit_);
  } else {
    DrawList::Build({{&draws_, view_projection}}, camera_transform.position_,
                    selected_entities_, !unlit_);
  }
  // A pick asked for since the last frame, with this frame's transforms
  if (pick_pixel_) {
    pick_pass_.Request(*pick_pixel_, canvasViewportW, canvasViewportH, view_,
                       projection_, camera_transform.position_);
    pick_pixel_.reset();
  }

  // Start gizmos frame
  IMGizmo& gizmos = Runtime::SceneGizmos();
  gizmos.NewFrame(ViewID::SCENE_OVERLAY);

  // Icons capture the gizmo state when queued
  gizmos.opacity = billboard_params_.opacity;
  gizmos.icon_scale = billboard_params_.size;
  gizmos.foreground = !billboard_params_.depth_aware;
  ComponentGizmos::DrawSceneViewIcons(gizmos, std::get<0>(god_camera_));

  // Execute frame graph
  Runtime::GetFrameGraph().Render();
}

void SceneViewPipeline::Destroy() {
  DestroyPasses();

  delete grid_mesh_;
  grid_mesh_ = nullptr;

  Logger::getInstance().Log(LogLevel::Debug,
                            "[Render] SceneViewPipeline: Destroyed");
}

// TODO: rename to Render() once placeholder is removed
/* void SceneViewPipeline::RealRender() {
// debug
Logger::getInstance().Log(LogLevel::Debug,
                          "[Render] SceneViewPipeline::Render called");

// Set default view and matrices
bgfx::ViewId view = ViewID::SCENE_FORWARD;
glm::mat4 view_mtx = glm::mat4(1.0f);
glm::mat4 proj_mtx = glm::mat4(1.0f);

// TODO: Start profiler ("scene_view")

// TODO: Pick camera and get camera bindings
// TODO: Select profile (default or game profile)
// TODO: Compute view/projection matrices

// TODO: start new gizmo frame

// TRANSFORM PASS
// TODO: Evaluate and update transforms

// PRE PASS
// TODO: Geometry/depth pass before forward pass

// SSAO PASS
// TODO: calculate screen space ambient occlusion if enabled

// VELOCITY BUFFER PASS
// TODO: Set velocity buffer to none

// FORWARD PASS
// TODO: Prepare material, lighting, shadow data
// TODO: Set wireframe, skybox, gizmo flags here
// TODO: Link skybox

// TODO: remove this once all todos are implemented
auto& world = ECS::Main();
TransformSystem::Perform(viewProjection);
const auto& render_queue = world.GetRenderQueue();

Logger::getInstance().Log(
    LogLevel::Debug,
    "[Render] Render queue size: " + std::to_string(render_queue.size()));

bgfx::setViewTransform(view, glm::value_ptr(view_mtx),
                       glm::value_ptr(proj_mtx));

for (const auto& item : render_queue) {

  const auto& transform = std::get<1>(item);
  const auto& renderer = std::get<2>(item);

  Logger::getInstance().Log(
      LogLevel::Debug,
      "[Render] Entity: " +
          std::to_string(static_cast<uint32_t>(std::get<0>(item))) +
          " enabled: " + std::to_string(renderer.enabled_) + " mesh: " +
          std::to_string(reinterpret_cast<uintptr_t>(renderer.mesh_)));

  if (!renderer.enabled_ || !renderer.mesh_)
    continue;

  bgfx::setTransform(glm::value_ptr(transform.model_));
  renderer.mesh_->Bind();
  Logger::getInstance().Log(LogLevel::Debug,
                            "[Render] Mesh bound and submitted");
  bgfx::setState(BGFX_STATE_DEFAULT | BGFX_STATE_CULL_CW);
  bgfx::submit(view, program_);
}*/

// POST PROCESSING PASS
// TODO: Render post-processing effects here
// use forward pass output as input

// TODO: Stop profiler ("scene_view")
// }

void SceneViewPipeline::CreatePasses() {
  pre_pass_.Create();
  ssao_pass_.Create();
  cloud_pass_.Create();
  fog_pass_.Create();
  atmosphere_.Create();
  pick_pass_.Create();
  outline_pass_.Create();
  hdr_layer_pass_.Create();
}

void SceneViewPipeline::DestroyPasses() {
  pre_pass_.Destroy();
  ssao_pass_.Destroy();
  cloud_pass_.Destroy();
  fog_pass_.Destroy();
  atmosphere_.Destroy();
  pick_pass_.Destroy();
  outline_pass_.Destroy();
  hdr_layer_pass_.Destroy();
}

void SceneViewPipeline::SetSelectedEntities(
    const std::vector<Entity>& entities) {
  auto& world = ECS::Main();
  selected_entities_.clear();

  // Collect selected entities and all of their descendants
  std::vector<Entity> stack = entities;
  while (!stack.empty()) {
    Entity entity = stack.back();
    stack.pop_back();

    if (entity == entt::null || !world.Reg().valid(entity))
      continue;

    // Water is drawn by its own pass, displaced by its waves: the selection
    // passes would draw its flat grid
    // TODO: an outline for meshes their shaders displace
    if (!world.Has<WaterSurfaceTag>(entity))
      selected_entities_.push_back(entity);

    if (world.Has<TransformComponent>(entity)) {
      for (Entity child : world.Get<TransformComponent>(entity).children_)
        stack.push_back(child);
    }
  }
}

Camera& SceneViewPipeline::GetGodCamera() {
  return god_camera_;
}

const glm::mat4& SceneViewPipeline::GetView() const {
  return view_;
}

const glm::mat4& SceneViewPipeline::GetProjection() const {
  return projection_;
}
