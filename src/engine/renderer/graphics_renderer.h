#ifndef GRAPHICS_RENDERER_H
#define GRAPHICS_RENDERER_H

#include <SDL.h>
#include <imgui.h>

#include <mutex>
#include <string>
#include <vector>

#include "renderer_base.h"

#include "platform/platform_utils.h"
#include "platform/window_manager.h"

class GraphicsRenderer : public RendererBase {
public:
  // The constructor takes a mutex reference
  GraphicsRenderer();
  virtual ~GraphicsRenderer();  // Virtual destructor

  // Initializes BGFX
  bool InitBgfx();

  void RenderGameContent();
  void ConfigureViews();
  void PrepareFrame();
  void BeginImGuiFrame();
  void EndImGuiFrame();
  void CreateFramebuffers(uint16_t w, uint16_t h);
  void OnResize(uint16_t w, uint16_t h);

  // Called after drawing to present the frame.
  void Render() override;

  void Destroy() override;

  // Called when window resizes to update BGFX viewport
  void onResize(uint32_t width, uint32_t height);

  // Uniforms by name, for materials and custom shaders: created on first
  // request, returned as is afterwards, destroyed with the renderer
  bgfx::UniformHandle CreateUniform(const std::string& name,
                                    bgfx::UniformType::Enum type,
                                    uint16_t num = 1);
  void DestroyUniform(bgfx::UniformHandle handle);
  void ValidateUniforms();

  // Getters
  SDL_Window* GetWindow() const;
  SDL_Texture* GetGameTexture();
  std::string GetCurrentGameContent();

  // Framebuffer accessors
  bgfx::FrameBufferHandle GetSceneFramebuffer() const {
    return scene_framebuffer_;
  }

  bgfx::FrameBufferHandle GetReflectionFramebuffer() const {
    return reflection_fb_;
  }

  bgfx::TextureHandle GetReflectionColorTex() const {
    return reflection_color_tex_;
  }

  bgfx::TextureHandle GetSceneColorTexture() const {
    return scene_color_texture_;
  }

  // Write only: for other framebuffers to test against, not to sample
  bgfx::TextureHandle GetSceneDepthTexture() const {
    return scene_depth_texture_;
  }

  uint16_t GetFramebufferWidth() const { return last_framebuffer_width_; }
  uint16_t GetFramebufferHeight() const { return last_framebuffer_height_; }

  ImTextureID GetSceneTexId() const { return scene_tex_id_; }

  bgfx::UniformHandle GetSunDirectionUniform() const { return sunDirUniform_; }
  bgfx::UniformHandle GetSunLuminanceUniform() const { return sunLumUniform_; }
  bgfx::UniformHandle GetViewPosUniform() const { return u_viewPos; }
  bgfx::UniformHandle GetMeshColorUniform() const { return u_meshColor; }
  bgfx::UniformHandle GetAlbedoSamplerUniform() const { return s_albedo; }
  bgfx::TextureHandle GetWhiteTexture() const { return white_texture_; }

  // Tangent space (0, 0, 1): a normal map that keeps the surface normal
  bgfx::TextureHandle GetFlatNormalTexture() const {
    return flat_normal_texture_;
  }

  // Texture stages shared by the scene shaders. Stages below
  // MATERIAL_STAGE_COUNT belong to the bound material, so any material can
  // use them freely; the rest are bound by the pipeline (must match the
  // SAMPLER2D/SAMPLERCUBE stages in the shaders)
  enum TextureStage : uint8_t {
    MATERIAL_STAGE_COUNT = 5,  // TODO: more stages for custom materials

    SKY_SH_STAGE = 5,
    SKY_PREFILTER_STAGE = 6,
    AMBIENT_OCCLUSION_STAGE = 7,
    SHADOW_MAP_STAGE = 8,
    // An entity's RenderTextureComponent textures, in order (ComputeSystem)
    ENTITY_TEXTURE_STAGE = 9,
  };

  // Reference grid (scene view)
  bgfx::UniformHandle GetGridParamsUniform() const {
    return grid_params_uniform_;
  }
  bgfx::UniformHandle GetGridStyleUniform() const {
    return grid_style_uniform_;
  }
  bgfx::UniformHandle GetGridColorUniform() const {
    return grid_color_uniform_;
  }
  bgfx::UniformHandle GetAxisColorXUniform() const {
    return axis_x_color_uniform_;
  }
  bgfx::UniformHandle GetAxisColorZUniform() const {
    return axis_z_color_uniform_;
  }

  // Skybox
  bgfx::UniformHandle GetSkyOutputUniform() const {
    return sky_output_uniform_;
  }

  // Sky light
  bgfx::UniformHandle GetSkyLightUniform() const { return sky_light_uniform_; }
  bgfx::UniformHandle GetSkyLightParamsUniform() const {
    return sky_light_params_uniform_;
  }
  bgfx::UniformHandle GetSkyLightCaptureUniform() const {
    return sky_light_capture_uniform_;
  }
  bgfx::UniformHandle GetSkyLightSourceUniform() const {
    return sky_light_source_uniform_;
  }
  bgfx::UniformHandle GetLowerHemisphereUniform() const {
    return lower_hemisphere_uniform_;
  }
  bgfx::UniformHandle GetSkyCaptureSamplerUniform() const {
    return sky_capture_sampler_;
  }
  bgfx::UniformHandle GetSkyEquirectSamplerUniform() const {
    return sky_equirect_sampler_;
  }
  bgfx::UniformHandle GetSkySHSamplerUniform() const {
    return sky_sh_sampler_;
  }
  bgfx::UniformHandle GetSkyPrefilterSamplerUniform() const {
    return sky_prefilter_sampler_;
  }

  // Ambient occlusion (must match fs_ssao.sc)
  static constexpr uint16_t kSSAOKernelSize = 64;
  bgfx::UniformHandle GetSSAOKernelUniform() const {
    return ssao_kernel_uniform_;
  }
  bgfx::UniformHandle GetSSAOParamsUniform() const {
    return ssao_params_uniform_;
  }
  bgfx::UniformHandle GetSSAOProjectionUniform() const {
    return ssao_projection_uniform_;
  }
  bgfx::UniformHandle GetSSAOScreenUniform() const {
    return ssao_screen_uniform_;
  }
  bgfx::UniformHandle GetSSAONormalsSamplerUniform() const {
    return ssao_normals_sampler_;
  }
  bgfx::UniformHandle GetSSAODepthSamplerUniform() const {
    return ssao_depth_sampler_;
  }
  bgfx::UniformHandle GetSSAONoiseSamplerUniform() const {
    return ssao_noise_sampler_;
  }
  bgfx::UniformHandle GetSSAOInputSamplerUniform() const {
    return ssao_input_sampler_;
  }
  bgfx::UniformHandle GetAmbientOcclusionUniform() const {
    return ambient_occlusion_uniform_;
  }
  bgfx::UniformHandle GetAmbientOcclusionSamplerUniform() const {
    return ambient_occlusion_sampler_;
  }

private:
  SDL_Window* window_;
  mutable std::mutex canvas_mutex_;
  SDL_Texture* game_texture_;  // Texture for the game canvas

  // BGFX framebuffer handles
  // bgfx::FrameBufferHandle scene_framebuffer_ = BGFX_INVALID_HANDLE;
  // bgfx::TextureHandle scene_color_texture_;
  int last_framebuffer_width_ = -1;
  int last_framebuffer_height_ = -1;

  // game FBO
  bgfx::FrameBufferHandle scene_framebuffer_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle scene_color_texture_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle scene_depth_texture_ = BGFX_INVALID_HANDLE;

  // Reflection FBO
  bgfx::FrameBufferHandle reflection_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle reflection_color_tex_ = BGFX_INVALID_HANDLE;

  // Uniform handles
  bgfx::UniformHandle sunDirUniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sunLumUniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_viewPos = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_meshColor = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_albedo = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle white_texture_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle flat_normal_texture_ = BGFX_INVALID_HANDLE;

  // Uniforms created by name (CreateUniform)
  std::unordered_map<std::string, bgfx::UniformHandle> uniform_registry_;

  bgfx::UniformHandle grid_params_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle grid_style_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle grid_color_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle axis_x_color_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle axis_z_color_uniform_ = BGFX_INVALID_HANDLE;

  // Skybox
  bgfx::UniformHandle sky_output_uniform_ = BGFX_INVALID_HANDLE;

  // Sky light
  bgfx::UniformHandle sky_light_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sky_light_params_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sky_light_capture_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sky_light_source_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle lower_hemisphere_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sky_capture_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sky_equirect_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sky_sh_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle sky_prefilter_sampler_ = BGFX_INVALID_HANDLE;

  // Ambient occlusion
  bgfx::UniformHandle ssao_kernel_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ssao_params_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ssao_projection_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ssao_screen_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ssao_normals_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ssao_depth_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ssao_noise_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ssao_input_sampler_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ambient_occlusion_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle ambient_occlusion_sampler_ = BGFX_INVALID_HANDLE;

  ImTextureID scene_tex_id_{0};

  std::string current_game_content_;

  // Default position for rendering
  int pos_x_ = 0;
  int pos_y_ = 0;

  // Frame counter
  uint32_t frame_count_ = 0;
};

#endif  // graphics_renderer_H
