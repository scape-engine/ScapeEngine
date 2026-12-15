#ifndef SCENE_VIEW_PIPELINE_H
#define SCENE_VIEW_PIPELINE_H

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include <optional>

#include "engine/core/view_ids.h"
#include "engine/ecs/components/draw_ranges_component.h"
#include "engine/ecs/ecs_collection.h"
#include "engine/renderer/draw_list.h"
#include "engine/renderer/clouds/volumetric_cloud_pass.h"
#include "engine/renderer/fog/height_fog_pass.h"
#include "engine/renderer/frame_graph.h"
#include "engine/renderer/passes/hdr_layer_pass.h"
#include "engine/renderer/passes/pick_pass.h"
#include "engine/renderer/passes/pre_pass.h"
#include "engine/renderer/passes/selection_outline_pass.h"
#include "engine/renderer/passes/ssao_pass.h"
#include "engine/renderer/skybox/atmosphere.h"
#include "engine/transform/transform_system.h"

// Reference grid appearance (world units)
struct GridParams {
  float cell_size = 1.0f;
  int major_every = 10;
  float fade_start = 200.0f;
  float fade_end = 500.0f;
  float opacity = 1.0f;
  bool axis_lines = true;
  glm::vec3 line_color = glm::vec3(0.3f);
  glm::vec3 axis_x_color = glm::vec3(1.0f, 0.3f, 0.3f);
  glm::vec3 axis_z_color = glm::vec3(0.3f, 0.3f, 1.0f);
};

// Scene view icon appearance (world units)
struct BillboardParams {
  float opacity = 0.75f;
  float size = 0.5f;
  bool depth_aware = false;
};

class SceneViewPipeline {
public:
  SceneViewPipeline();

  void Create();
  void Destroy();
  void Render();

  // void RealRender();  // PLACEHOLDER: Remove this once pipeline is done

  Camera& GetGodCamera();

  // Get latest view matrix used
  const glm::mat4& GetView() const;

  // Get latest projection matrix used
  const glm::mat4& GetProjection() const;

  // TODO: void CreateFrameGraph();

  // Entity selection in game canvas
  // Children are selected with their parent, so selecting a model's root
  // outlines all of its meshes
  void SetSelectedEntities(const std::vector<Entity>& entities);
  // Of the selected entity's InstancedMeshComponent, the object of this
  // instance is selected instead; -1: none
  void SetSelectedInstance(int instance) { selected_instance_ = instance; }
  // Finds what shows at `pixel` of the canvas (from its top left) over the
  // next frames: TakePick gives it once found
  void Pick(const glm::vec2& pixel) { pick_pixel_ = pixel; }
  std::optional<PickPass::Hit> TakePick() { return pick_pass_.Take(); }
  void SetGridParams(const GridParams& params) { grid_params_ = params; }
  void SetBillboardParams(const BillboardParams& params) {
    billboard_params_ = params;
  }

  // Pipeline settings
  void SetWireframe(bool enabled) { wireframe_ = enabled; }
  void SetShowSkybox(bool enabled) { show_skybox_ = enabled; }
  void SetShowGizmos(bool enabled) { show_gizmos_ = enabled; }
  void SetShowGrid(bool enabled) { show_grid_ = enabled; }
  void SetShowSelectionOutline(bool enabled) {
    show_selection_outline_ = enabled;
  }
  void SetUnlit(bool enabled) { unlit_ = enabled; }

  // TODO: move to a post-process volume/profile (UE: Post Process Volume)
  AmbientOcclusionSettings& GetAmbientOcclusionSettings() {
    return ambient_occlusion_;
  }

  // Settings
  bool wireframe_;
  bool show_skybox_;
  bool show_terrain_;
  bool show_water_;
  bool show_gizmos_;
  bool render_shadows_;
  bool show_grid_;
  bool show_selection_outline_;
  bool unlit_ = false;  // matcap placeholder shading instead of lighting

  uint32_t msaa_samples_;

private:
  // Creates all passes
  void CreatePasses();

  // Destroys all passes
  void DestroyPasses();

  // Forward pass for scene view
  // SceneViewForwardPass scene_view_forward_pass_;

  // Register nodes with FrameGraph
  void RegisterNodes();

  void RenderReflectionNode(const Node::Context& context);
  void RenderPrePassNode(const Node::Context& context);
  void RenderSSAONode(const Node::Context& context);
  void RenderForwardNode(const Node::Context& context);
  void RenderCloudsNode(const Node::Context& context);
  void RenderFogNode(const Node::Context& context);
  void RenderWaterNode(const Node::Context& context);
  void RenderSelectionOutlineNode(const Node::Context& context);
  void RenderGizmosNode(const Node::Context& context);
  void RenderShadowNode(const Node::Context& context);
  void RenderGridNode(const Node::Context& context);

  // Mesh helpers
  void RenderMesh(TransformComponent& transform,
                  MeshRendererComponent& renderer,
                  bgfx::ViewId view = ViewID::SCENE_FORWARD,
                  const DrawRangesComponent::Range* range = nullptr);
  // One lit draw: of `model`, or of the instances bound beforehand (`batch`,
  // already bound by DrawList::Bind, when they are a batch's)
  // `pose`: a skinned mesh's, of `pose_count` nodes (DrawList::SetBones)
  // The gathered draws, opaque or blended, into `view`; blended ones by
  // their materials' order, lowest first, HDR layer materials' into the
  // layer (composited into `view` after the first order drawing into it)
  void SubmitDraws(bool blended, bgfx::ViewId view);
  // Whether any went into the HDR layer
  bool SubmitDraws(bool blended, bgfx::ViewId view, int order);
  void SubmitLit(const Mesh& mesh, MaterialHandle material,
                 const glm::mat4* model, const glm::mat4* pose = nullptr,
                 uint32_t pose_count = 0, bool mirrored = false,
                 bgfx::ViewId view = ViewID::SCENE_FORWARD,
                 const DrawList::Batch* batch = nullptr,
                 const DrawRangesComponent::Range* range = nullptr);
  void RenderSelectedEntity(EntityContainer* entity);
  // The selected entity's silhouette into the outline's mask, drawn by its
  // own material (so where its shaders place it)
  void RenderSelectedEntityMask(EntityContainer* entity);
  // The selected instance's object (its parts as they are) into the mask
  void RenderSelectedInstanceMask();
  // The mesh's silhouette into the outline's mask, as the mesh is
  void SubmitMask(const Mesh& mesh, const glm::mat4& model);

  void BuildReferenceGrid(const glm::mat4& view_projection);

  // The shadow map's light view and projection, from the directional light
  void UpdateLightMatrices();
  // The direction a directional light reaches surfaces in at the viewpoint:
  // against `toward` (towards it: a sun as the planet sees it, else its
  // forward axis reversed), held by its light clamp
  glm::vec3 LitDirection(const DirectionalLightComponent& light,
                         const glm::vec3& toward) const;

  // Camera
  TransformComponent god_camera_transform_;
  CameraComponent god_camera_root_;
  Camera god_camera_;

  // Transform system
  TransformSystem transform_system_;

  // Matrix cache
  glm::mat4 view_;
  glm::mat4 projection_;
  glm::mat4 light_view_;
  glm::mat4 light_projection_;

  // Entity selection
  std::vector<Entity> selected_entities_;
  int selected_instance_ = -1;

  // TODO: replace with actual implementation of selection material
  // bgfx::ProgramHandle selection_material_ BGFX_INVALID_HANDLE;  //
  // placeholder

  // bool frame_initialized_;

  // Shader handles (loaded once)
  bgfx::ProgramHandle default_program_;
  bgfx::ProgramHandle selection_program_;
  bgfx::ProgramHandle debug_program_;
  bgfx::ProgramHandle shadow_program_;
  bgfx::ProgramHandle shadow_instanced_program_;
  bgfx::ProgramHandle shadow_skinned_program_ = BGFX_INVALID_HANDLE;

  // The frame's meshes, grouped for instanced draws: what the camera sees,
  // and what the shadow map sees
  DrawList draws_;
  DrawList shadow_draws_;

  // Grid resources
  const Mesh* grid_mesh_;
  Geometry::MeshData grid_data_;
  GridParams grid_params_;

  // Scene icon settings
  BillboardParams billboard_params_;

  // Screen space ambient occlusion of the sky light
  PrePass pre_pass_;
  PickPass pick_pass_;
  // Blended draws whose light adds up in float before it is tone mapped
  HdrLayerPass hdr_layer_pass_;
  SelectionOutlinePass outline_pass_;
  std::optional<glm::vec2> pick_pixel_;
  SSAOPass ssao_pass_;
  AmbientOcclusionSettings ambient_occlusion_;

  // The sky the sky light last captured; a new capture once it changes
  std::optional<AtmosphereView> captured_sky_;
  glm::vec3 captured_viewpoint_ = glm::vec3(0.0f);

  // This frame's sky and cloud layer (gathered in the pre-pass and forward
  // nodes), drawn by the clouds node
  AtmosphereView sky_;
  glm::vec3 viewpoint_ = glm::vec3(0.0f);
  // This frame's sky disks (SkyDiskComponent), drawn with the scene
  struct SkyDisk {
    const Mesh* mesh;
    MaterialHandle material;
    glm::mat4 model;
  };
  std::vector<SkyDisk> sky_disks_;
  void GatherSkyDisks(ECS& world, const glm::vec3& viewpoint, float far);
  CloudLayerView clouds_;
  VolumetricCloudPass cloud_pass_;
  HeightFogView fog_;
  HeightFogPass fog_pass_;
  // The sky's atmosphere for lit surfaces (their sun's light per pixel)
  Atmosphere::Uniforms atmosphere_;
};

#endif  // SCENE_VIEW_PIPELINE_H