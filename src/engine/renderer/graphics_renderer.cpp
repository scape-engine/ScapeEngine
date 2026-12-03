#include "graphics_renderer.h"

#include <SDL.h>
#include <SDL2/SDL_ttf.h>

#include <backends/imgui_impl_sdl2.h>
#include <imgui.h>

#include <bx/math.h>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>

#include "engine/core/engine_globals.h"
#include "engine/core/logger.h"
#include "engine/core/view_ids.h"

#include "engine/renderer/shaders/shader_manager.h"
#include "engine/resources/shader_utils.h"

#include "platform/platform_utils.h"

GraphicsRenderer::GraphicsRenderer() {
  // Initialize SDL_ttf (SDL itself is initialized by window manager)
  if (TTF_Init() == -1) {
    Logger::getInstance().Log(
        LogLevel::Error, "TTF_Init failed: " + std::string(TTF_GetError()));
    std::exit(1);
  }

  // Get SDL window from WindowManager instead of creating one
  window_ = WindowManager::GetWindow();
  if (!window_) {
    Logger::getInstance().Log(LogLevel::Error,
                              "Failed to get window from WindowManager");
    std::exit(1);
  }

  // Set initial size from WindowManager
  // SetSize(WindowManager::GetWidth(), WindowManager::GetHeight());

  // Register for window resize notifications
  WindowManager::RegisterResizeCallback(
      [this](int width, int height) { OnResize(width, height); });

  Logger::getInstance().Log(
      LogLevel::Info, "GraphicsRenderer initialized successfully with BGFX.");
}

GraphicsRenderer::~GraphicsRenderer() {
  TTF_Quit();
}

// Initialize BGFX with platform data
bool GraphicsRenderer::InitBgfx() {
  bgfx::Init init;
  Platform::SetupBGFXPlatformData(init, window_);

  init.type = bgfx::RendererType::Count;  // Auto-select backend
  // Instance data comes from the transient vertex buffer too, every pass's
  // (shadow cascades included): bgfx's 6 MB holds ~78k instances a frame,
  // which a planet's objects pass
  init.limits.maxTransientVbSize = 64 << 20;
  // debug/profile default to BGFX_CONFIG_DEBUG, don't force them in release

  if (!bgfx::init(init)) {
    Logger::getInstance().Log(LogLevel::Error, "Failed to initialize BGFX!");
    return false;
  }

  // bgfx::setDebug(BGFX_DEBUG_TEXT | BGFX_DEBUG_STATS);  // debug

  // Create uniforms
  u_viewPos = bgfx::createUniform("u_viewPos", bgfx::UniformType::Vec4);
  u_meshColor = bgfx::createUniform("u_meshColor", bgfx::UniformType::Vec4);
  u_outlineParams =
      bgfx::createUniform("u_outlineParams", bgfx::UniformType::Vec4);
  // Every sampler a shader declares must have a texture bound: Metal and
  // Vulkan reject unbound samplers, D3D11 reads zeros and GL is undefined.
  // Unset texture slots bind these neutral defaults instead
  s_albedo = bgfx::createUniform("s_albedo", bgfx::UniformType::Sampler);
  const uint32_t white = 0xffffffff;
  white_texture_ =
      bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0,
                            bgfx::copy(&white, sizeof(white)));
  const uint32_t flat_normal = 0xffff8080;  // ABGR: (128, 128, 255, 255)
  flat_normal_texture_ =
      bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0,
                            bgfx::copy(&flat_normal, sizeof(flat_normal)));

  // Reference grid
  grid_params_uniform_ =
      bgfx::createUniform("u_gridParams", bgfx::UniformType::Vec4);
  grid_style_uniform_ =
      bgfx::createUniform("u_gridStyle", bgfx::UniformType::Vec4);
  grid_color_uniform_ =
      bgfx::createUniform("u_gridColor", bgfx::UniformType::Vec4);
  axis_x_color_uniform_ =
      bgfx::createUniform("u_axisColorX", bgfx::UniformType::Vec4);
  axis_z_color_uniform_ =
      bgfx::createUniform("u_axisColorZ", bgfx::UniformType::Vec4);

  // Skybox: x = tonemap for display, y = draw sun disk (fs_skybox.sc)
  sky_output_uniform_ =
      bgfx::createUniform("u_skyOutput", bgfx::UniformType::Vec4);

  // Sky light (sky_light.sh, sky_light_capture.sh, fs_lit.sc)
  sky_light_uniform_ =
      bgfx::createUniform("u_skyLight", bgfx::UniformType::Vec4);
  sky_light_params_uniform_ =
      bgfx::createUniform("u_skyLightParams", bgfx::UniformType::Vec4);
  sky_light_capture_uniform_ =
      bgfx::createUniform("u_skyLightCapture", bgfx::UniformType::Vec4);
  sky_light_source_uniform_ =
      bgfx::createUniform("u_skyLightSource", bgfx::UniformType::Vec4);
  lower_hemisphere_uniform_ =
      bgfx::createUniform("u_lowerHemisphere", bgfx::UniformType::Vec4);
  sky_capture_sampler_ =
      bgfx::createUniform("s_skyCapture", bgfx::UniformType::Sampler);
  sky_equirect_sampler_ =
      bgfx::createUniform("s_skyEquirect", bgfx::UniformType::Sampler);
  sky_sh_sampler_ = bgfx::createUniform("s_skySH", bgfx::UniformType::Sampler);
  sky_prefilter_sampler_ =
      bgfx::createUniform("s_skyPrefilter", bgfx::UniformType::Sampler);

  // Ambient occlusion (fs_ssao.sc, fs_ssao_blur.sc, fs_lit.sc)
  ssao_kernel_uniform_ = bgfx::createUniform(
      "u_ssaoKernel", bgfx::UniformType::Vec4, kSSAOKernelSize);
  ssao_params_uniform_ =
      bgfx::createUniform("u_ssaoParams", bgfx::UniformType::Vec4);
  ssao_projection_uniform_ =
      bgfx::createUniform("u_ssaoProjection", bgfx::UniformType::Vec4);
  ssao_screen_uniform_ =
      bgfx::createUniform("u_ssaoScreen", bgfx::UniformType::Vec4);
  ssao_normals_sampler_ =
      bgfx::createUniform("s_ssaoNormals", bgfx::UniformType::Sampler);
  ssao_depth_sampler_ =
      bgfx::createUniform("s_ssaoDepth", bgfx::UniformType::Sampler);
  ssao_noise_sampler_ =
      bgfx::createUniform("s_ssaoNoise", bgfx::UniformType::Sampler);
  ssao_input_sampler_ =
      bgfx::createUniform("s_ssaoInput", bgfx::UniformType::Sampler);
  ambient_occlusion_uniform_ =
      bgfx::createUniform("u_ambientOcclusion", bgfx::UniformType::Vec4);
  ambient_occlusion_sampler_ =
      bgfx::createUniform("s_ambientOcclusion", bgfx::UniformType::Sampler);

  ConfigureViews();

  auto backend = bgfx::getRendererType();
  Logger::getInstance().Log(
      LogLevel::Info, "BGFX initialized successfully! Selected backend: " +
                          std::to_string(static_cast<int>(backend)) + " (" +
                          bgfx::getRendererName(backend) + ")");
  return true;
}

std::string GraphicsRenderer::GetCurrentGameContent() {
  std::lock_guard<std::mutex> lock(canvas_mutex_);
  return current_game_content_;
}

// Handle view setup and framebuffer creation
void GraphicsRenderer::ConfigureViews() {
  // 1. Called once on init and in WindowManager::OnWindowResize()
  int fbw, fbh;
  Platform::GetDrawableSize(window_, &fbw, &fbh);

  // Create/resize off-screen FBO only
  if (fbw != last_framebuffer_width_ || fbh != last_framebuffer_height_)
    CreateFramebuffers(fbw, fbh);

  // UI background view lives in back-buffer, full window size
  bgfx::setViewClear(ViewID::UI_BACKGROUND, BGFX_CLEAR_COLOR, 0x1e1e1eff, 1.0f,
                     0);
  bgfx::setViewRect(ViewID::UI_BACKGROUND, 0, 0, fbw, fbh);
}

void GraphicsRenderer::OnResize(uint16_t w, uint16_t h) {
  last_framebuffer_width_ = 0;  // force rebuild on next PrepareFrame()
  last_framebuffer_height_ = 0;
  ConfigureViews();  // rebuild views for new window
}

// Set up per-frame and clear operations
void GraphicsRenderer::PrepareFrame() {
  const uint16_t fbw = canvasViewportW ? canvasViewportW : 1;
  const uint16_t fbh = canvasViewportH ? canvasViewportH : 1;

  // Grow-only allocation, rounded up, so drag-resizing rarely reallocates.
  // Views render into the top-left fbw x fbh sub-rect.
  constexpr int kFramebufferGranularity = 256;
  auto round_up = [](int v) {
    return ((v + kFramebufferGranularity - 1) / kFramebufferGranularity) *
           kFramebufferGranularity;
  };
  const bool too_small =
      fbw > last_framebuffer_width_ || fbh > last_framebuffer_height_;
  const bool too_big =
      fbw * 2 < last_framebuffer_width_ && fbh * 2 < last_framebuffer_height_;
  if (fbw > 1 && fbh > 1 && (too_small || too_big))
    CreateFramebuffers(static_cast<uint16_t>(round_up(fbw)),
                       static_cast<uint16_t>(round_up(fbh)));

  // ! bgfx (Metal) only clears via the render pass when the view rect covers
  // the whole framebuffer. Scene views use a sub-rect, so their clear quad
  // leaves the stencil untouched and selection stencil piles up across frames.
  if (bgfx::isValid(scene_framebuffer_)) {
    bgfx::setViewRect(ViewID::SCENE_CLEAR, 0, 0,
                      static_cast<uint16_t>(last_framebuffer_width_),
                      static_cast<uint16_t>(last_framebuffer_height_));
    bgfx::setViewFrameBuffer(ViewID::SCENE_CLEAR, scene_framebuffer_);
    bgfx::setViewClear(ViewID::SCENE_CLEAR, BGFX_CLEAR_STENCIL, 0, 1.0f, 0);
    bgfx::touch(ViewID::SCENE_CLEAR);
  }

  // No clear here: SCENE_FORWARD clears the scene framebuffer itself.
  // (A clear on SCENE_SKYBOX would run *after* SCENE_FORWARD and wipe it.)
  for (uint8_t vid : ViewID::kSceneViews) {
    bgfx::setViewRect(vid, 0, 0, fbw, fbh);
    bgfx::setViewFrameBuffer(vid, scene_framebuffer_);
  }

  // UI and backbuffer views must use drawable size
  // TODO: avoid global inline state and keep viewport sizes
  // in a single owner (e.g. GraphicsRenderer or WindowManager) with accessors
  int win_w, win_h;
  Platform::GetDrawableSize(window_, &win_w, &win_h);

  bgfx::setViewClear(ViewID::UI_BACKGROUND, BGFX_CLEAR_COLOR, 0x1e1e1eff, 1.0f,
                     0);
  bgfx::setViewRect(ViewID::UI_BACKGROUND, 0, 0, static_cast<uint16_t>(win_w),
                    static_cast<uint16_t>(win_h));
  bgfx::setViewFrameBuffer(ViewID::UI_BACKGROUND, BGFX_INVALID_HANDLE);

  // Separate reflection pass framebuffer
  if (bgfx::isValid(reflection_fb_)) {
    bgfx::setViewRect(ViewID::REFLECTION_PASS, 0, 0, fbw, fbh);
    bgfx::setViewFrameBuffer(ViewID::REFLECTION_PASS, reflection_fb_);

    // Optional: clear reflection buffer
    bgfx::setViewClear(ViewID::REFLECTION_PASS,
                       BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x000000ff, 0.0f,
                       0);
  }

  if (!bgfx::isValid(scene_framebuffer_)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "Scene framebuffer invalid in PrepareFrame!");
  }
}

// Framebuffer initialization and handling
// Logic includes double buffering
void GraphicsRenderer::CreateFramebuffers(uint16_t w, uint16_t h) {
  if (w == 0 || h == 0) {
    Logger::getInstance().Log(
        LogLevel::Error,
        "CreateFramebuffers called with zero dimensions, skipping.");
    return;
  }

  char log_buffer[512];  // Shared buffer for log messages

  snprintf(log_buffer, sizeof(log_buffer),
           "CreateFramebuffers: Attempting with w=%u, h=%u",
           static_cast<unsigned int>(w), static_cast<unsigned int>(h));
  Logger::getInstance().Log(LogLevel::Debug, log_buffer);

  // Create new textures
  bgfx::TextureHandle new_color_th = bgfx::createTexture2D(
      w, h, false, 1, bgfx::TextureFormat::BGRA8,
      BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
  snprintf(
      log_buffer, sizeof(log_buffer),
      "CreateFramebuffers: new_color_th created, handle: %s",
      (bgfx::isValid(new_color_th) ? std::to_string(new_color_th.idx).c_str()
                                   : "INVALID"));
  Logger::getInstance().Log(LogLevel::Debug, log_buffer);

  // TODO: fall back to D24S8 where the GPU can't render to D32FS8 (check
  // bgfx::getCaps()->formats); no scene framebuffer is made there now
  bgfx::TextureHandle new_depth_th =
      bgfx::createTexture2D(w, h, false, 1, bgfx::TextureFormat::D32FS8,
                            BGFX_TEXTURE_RT | BGFX_TEXTURE_RT_WRITE_ONLY);
  snprintf(
      log_buffer, sizeof(log_buffer),
      "CreateFramebuffers: new_depth_th created, handle: %s",
      (bgfx::isValid(new_depth_th) ? std::to_string(new_depth_th.idx).c_str()
                                   : "INVALID"));
  Logger::getInstance().Log(LogLevel::Debug, log_buffer);

  // Reflection framebuffer
  if (bgfx::isValid(reflection_fb_)) {
    bgfx::destroy(reflection_fb_);
    reflection_fb_ = BGFX_INVALID_HANDLE;
  }
  reflection_color_tex_ = BGFX_INVALID_HANDLE;

  // Create a color-only reflection texture
  reflection_color_tex_ = bgfx::createTexture2D(
      w, h, false, 1, bgfx::TextureFormat::BGRA8,
      BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);

  reflection_fb_ = bgfx::createFrameBuffer(1, &reflection_color_tex_, true);

  if (!bgfx::isValid(new_color_th) || !bgfx::isValid(new_depth_th)) {
    snprintf(log_buffer, sizeof(log_buffer),
             "CreateFramebuffers: Texture creation failed. new_color valid: "
             "%s, new_depth valid: %s",
             bgfx::isValid(new_color_th) ? "true" : "false",
             bgfx::isValid(new_depth_th) ? "true" : "false");
    Logger::getInstance().Log(LogLevel::Error, log_buffer);

    if (bgfx::isValid(new_color_th))
      bgfx::destroy(new_color_th);
    if (bgfx::isValid(new_depth_th))
      bgfx::destroy(new_depth_th);
    return;
  }

  const bgfx::TextureHandle attachments[2] = {new_color_th, new_depth_th};
  // Create FBO, and tell it to destroy these new textures if the FBO itself is
  // destroyed.
  bgfx::FrameBufferHandle new_fbh =
      bgfx::createFrameBuffer(BX_COUNTOF(attachments), attachments,
                              true);  // true = destroy attachments with FBO

  // Handle 0 is a valid bgfx framebuffer (the backbuffer is
  // BGFX_INVALID_HANDLE), so only validity is checked
  if (bgfx::isValid(new_fbh)) {
    snprintf(log_buffer, sizeof(log_buffer),
             "SUCCESS: Created new_framebuffer. Handle: %u, ColorTex: %u, "
             "DepthTex: %u",
             static_cast<unsigned int>(new_fbh.idx),
             static_cast<unsigned int>(new_color_th.idx),
             static_cast<unsigned int>(new_depth_th.idx));
    Logger::getInstance().Log(LogLevel::Info, log_buffer);

    if (bgfx::isValid(scene_framebuffer_)) {
      snprintf(
          log_buffer, sizeof(log_buffer),
          "Destroying old scene_framebuffer_ (handle %u) and its textures.",
          scene_framebuffer_.idx == bgfx::kInvalidHandle
              ? 9999
              : static_cast<unsigned int>(scene_framebuffer_.idx));
      Logger::getInstance().Log(LogLevel::Debug, log_buffer);
      bgfx::destroy(scene_framebuffer_);  // This will also destroy its
                                          // attachments if created with 'true'
    }

    scene_framebuffer_ = new_fbh;
    scene_color_texture_ = new_color_th;
    scene_depth_texture_ = new_depth_th;
    scene_tex_id_ = (ImTextureID)(uintptr_t)scene_color_texture_.idx;

    last_framebuffer_width_ = w;
    last_framebuffer_height_ = h;
  } else {
    snprintf(log_buffer, sizeof(log_buffer),
             "FAILURE: bgfx::createFrameBuffer FAILED or returned handle 0. "
             "New FBH idx: %u",
             new_fbh.idx == bgfx::kInvalidHandle
                 ? 9999
                 : static_cast<unsigned int>(new_fbh.idx));
    Logger::getInstance().Log(LogLevel::Error, log_buffer);

    // If FBO creation failed, destroy the textures we just made for it, as they
    // are not attached to a valid new FBO.
    if (bgfx::isValid(new_color_th))
      bgfx::destroy(new_color_th);
    if (bgfx::isValid(new_depth_th))
      bgfx::destroy(new_depth_th);
  }
}

void GraphicsRenderer::Render() {

  bgfx::touch(ViewID::UI_BACKGROUND);  // dummy background view
  // bgfx::touch(ViewID::UI);             // ImGui rendering into UI view
  // bgfx::touch(ViewID::SCENE);

  redrawn();
  frame_count_++;
}

void GraphicsRenderer::Destroy() {
  Logger::getInstance().Log(LogLevel::Info, "Shutting down GraphicsRenderer");

  // Destroy the framebuffer
  if (bgfx::isValid(scene_framebuffer_)) {
    Logger::getInstance().Log(LogLevel::Debug,
                              "Destroying old scene_framebuffer_ (handle " +
                                  std::to_string(scene_framebuffer_.idx) +
                                  ") and its textures.");
    bgfx::destroy(scene_framebuffer_);
    Logger::getInstance().Log(LogLevel::Debug,
                              "Old framebuffer destroyed successfully.");

    scene_framebuffer_ = BGFX_INVALID_HANDLE;
  }
  scene_color_texture_ = BGFX_INVALID_HANDLE;
  scene_depth_texture_ = BGFX_INVALID_HANDLE;

  // Destroy reflection framebuffer and its textures
  if (bgfx::isValid(reflection_fb_)) {
    bgfx::destroy(reflection_fb_);
    reflection_fb_ = BGFX_INVALID_HANDLE;
  }
  reflection_color_tex_ = BGFX_INVALID_HANDLE;

  // Destroy uniforms
  if (bgfx::isValid(u_viewPos))
    bgfx::destroy(u_viewPos);

  if (bgfx::isValid(u_meshColor))
    bgfx::destroy(u_meshColor);

  if (bgfx::isValid(u_outlineParams))
    bgfx::destroy(u_outlineParams);

  if (bgfx::isValid(s_albedo))
    bgfx::destroy(s_albedo);

  // Reference grid
  if (bgfx::isValid(grid_params_uniform_))
    bgfx::destroy(grid_params_uniform_);

  if (bgfx::isValid(grid_style_uniform_))
    bgfx::destroy(grid_style_uniform_);

  if (bgfx::isValid(grid_color_uniform_))
    bgfx::destroy(grid_color_uniform_);

  if (bgfx::isValid(axis_x_color_uniform_))
    bgfx::destroy(axis_x_color_uniform_);

  if (bgfx::isValid(axis_z_color_uniform_))
    bgfx::destroy(axis_z_color_uniform_);

  // Skybox, sky light and ambient occlusion
  for (bgfx::UniformHandle handle :
       {sky_output_uniform_, sky_light_uniform_, sky_light_params_uniform_,
        sky_light_capture_uniform_, sky_light_source_uniform_,
        lower_hemisphere_uniform_, sky_capture_sampler_, sky_equirect_sampler_,
        sky_sh_sampler_, sky_prefilter_sampler_, ssao_kernel_uniform_,
        ssao_params_uniform_, ssao_projection_uniform_, ssao_screen_uniform_,
        ssao_normals_sampler_, ssao_depth_sampler_, ssao_noise_sampler_,
        ssao_input_sampler_, ambient_occlusion_uniform_,
        ambient_occlusion_sampler_}) {
    if (bgfx::isValid(handle))
      bgfx::destroy(handle);
  }

  // Uniforms created by name
  for (const auto& [name, handle] : uniform_registry_) {
    if (bgfx::isValid(handle))
      bgfx::destroy(handle);
  }
  uniform_registry_.clear();

  if (bgfx::isValid(white_texture_))
    bgfx::destroy(white_texture_);

  if (bgfx::isValid(flat_normal_texture_))
    bgfx::destroy(flat_normal_texture_);

  // 3. Clear ImGui texture ID before shutdown
  scene_tex_id_ = 0;

  // 4. Final frame flush (optional but safe)
  bgfx::frame();

  // 5. Shutdown BGFX: deferred, see EngineContext::Destroy()

  Logger::getInstance().Log(LogLevel::Info,
                            "GraphicsRenderer shutddown complete");
}

void GraphicsRenderer::BeginImGuiFrame() {}

void GraphicsRenderer::EndImGuiFrame() {}

// Getters for the SDL window and renderer.
SDL_Window* GraphicsRenderer::GetWindow() const {
  return window_;
}

// UNIFORM METHODS
bgfx::UniformHandle GraphicsRenderer::CreateUniform(
    const std::string& name, bgfx::UniformType::Enum type, uint16_t num) {

  // Already created: every user of a name shares one handle
  auto it = uniform_registry_.find(name);
  if (it != uniform_registry_.end())
    return it->second;

  // bgfx ref counts uniforms by name, so a name also created elsewhere (e.g.
  // s_albedo) returns that handle; each create is matched by one destroy
  bgfx::UniformHandle handle = bgfx::createUniform(name.c_str(), type, num);

  // Track uniform
  if (bgfx::isValid(handle)) {
    uniform_registry_[name] = handle;
    Logger::getInstance().Log(
        LogLevel::Debug, "Created uniform: " + name +
                             " (handle: " + std::to_string(handle.idx) + ")");
  } else {
    Logger::getInstance().Log(LogLevel::Error,
                              "Failed to create uniform: " + name);
  }

  return handle;
}

void GraphicsRenderer::DestroyUniform(bgfx::UniformHandle handle) {
  if (!bgfx::isValid(handle)) {
    Logger::getInstance().Log(LogLevel::Warning,
                              "Attempted to destroy invalid uniform handle");
    return;
  }

  // Remove from registry
  for (auto it = uniform_registry_.begin(); it != uniform_registry_.end();
       ++it) {
    if (it->second.idx == handle.idx) {
      Logger::getInstance().Log(LogLevel::Debug,
                                "Destroying uniform: " + it->first);
      uniform_registry_.erase(it);
      break;
    }
  }

  // Destroy via BGFX
  bgfx::destroy(handle);
}

void GraphicsRenderer::ValidateUniforms() {
  Logger::getInstance().Log(LogLevel::Info, "-- Uniform Validation --");
  Logger::getInstance().Log(
      LogLevel::Info,
      "Total tracked uniforms: " + std::to_string(uniform_registry_.size()));

  // Check for invalid handles
  int invalid_count = 0;
  for (const auto& [name, handle] : uniform_registry_) {
    if (!bgfx::isValid(handle)) {
      Logger::getInstance().Log(LogLevel::Warning, "Invalid uniform: " + name);
      invalid_count++;
    }
  }

  if (invalid_count > 0) {
    Logger::getInstance().Log(
        LogLevel::Warning,
        "Found " + std::to_string(invalid_count) + " invalid uniforms!");
  } else {
    Logger::getInstance().Log(LogLevel::Info, "All uniforms valid");
  }

  Logger::getInstance().Log(LogLevel::Info, "-------------------------");
}
