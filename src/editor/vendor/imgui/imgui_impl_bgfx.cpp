// Derived from this Gist by Richard Gale:
//     https://gist.github.com/RichardGale/6e2b74bc42b3005e08397236e4be0fd0

// ImGui BFFX binding
// In this binding, ImTextureID is used to store an OpenGL 'GLuint' texture
// identifier. Read the FAQ about ImTextureID in imgui.cpp.

// You can copy and use unmodified imgui_impl_* files in your project. See
// main.cpp for an example of using this. If you use this binding you'll need to
// call 4 functions: ImGui_ImplXXXX_Init(), ImGui_ImplXXXX_NewFrame(),
// ImGui::Render() and ImGui_ImplXXXX_Shutdown(). If you are new to ImGui, see
// examples/README.txt and documentation at the top of imgui.cpp.
// https://github.com/ocornut/imgui

#include "imgui_impl_bgfx.h"
#include "imgui.h"

// BGFX/BX
#include "bgfx/bgfx.h"
#include "bgfx/embedded_shader.h"
#include "bx/math.h"
#include "bx/timer.h"

#include <string>
#include <vector>

#include "engine/core/logger.h"

// Data
static uint8_t g_View = 255;
static bgfx::TextureHandle g_FontTexture = BGFX_INVALID_HANDLE;
static bgfx::ProgramHandle g_ShaderHandle = BGFX_INVALID_HANDLE;
static bgfx::UniformHandle g_AttribLocationTex = BGFX_INVALID_HANDLE;
static bgfx::VertexLayout g_VertexLayout;

// EXTERNAL FUNCTION
extern "C" void ImGui_Implbgfx_SetCustomShader(bgfx::ProgramHandle handle) {
  g_ShaderHandle = handle;
}

// This is the main rendering function that you have to implement and call after
// ImGui::Render(). Pass ImGui::GetDrawData() to this function.
// Note: If text or lines are blurry when integrating ImGui into your engine,
// in your Render function, try translating your projection matrix by
// (0.5f,0.5f) or (0.375f,0.375f)
// Draws one window's draw data into a view. Its coordinates start at
// DisplayPos: the window's place on the desktop once viewports are enabled
static void _RenderDrawData(ImDrawData* draw_data, bgfx::ViewId view) {
  // Avoid rendering when minimized, scale coordinates for retina displays
  // (screen coordinates != framebuffer coordinates)
  const ImVec2 pos = draw_data->DisplayPos;
  const ImVec2 size = draw_data->DisplaySize;
  const ImVec2 scale = draw_data->FramebufferScale;
  int fb_width = (int)(size.x * scale.x);
  int fb_height = (int)(size.y * scale.y);
  if (fb_width <= 0 || fb_height <= 0) {
    return;
  }

  // Setup render state: alpha-blending enabled, no face culling,
  // no depth testing, scissor enabled
  uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA |
                   BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA,
                                         BGFX_STATE_BLEND_INV_SRC_ALPHA);

  const bgfx::Caps* caps = bgfx::getCaps();

  // Setup viewport, orthographic projection matrix
  float ortho[16];
  bx::mtxOrtho(ortho, pos.x, pos.x + size.x, pos.y + size.y, pos.y, 0.0f,
               1000.0f, 0.0f, caps->homogeneousDepth);
  bgfx::setViewTransform(view, NULL, ortho);
  bgfx::setViewRect(view, 0, 0, (uint16_t)fb_width, (uint16_t)fb_height);
  // Draw in submission order (imgui's lists overlap by design)
  bgfx::setViewMode(view, bgfx::ViewMode::Sequential);

  // Render command lists
  for (int n = 0; n < draw_data->CmdListsCount; n++) {
    const ImDrawList* cmd_list = draw_data->CmdLists[n];

    bgfx::TransientVertexBuffer tvb;
    bgfx::TransientIndexBuffer tib;

    uint32_t numVertices = (uint32_t)cmd_list->VtxBuffer.size();
    uint32_t numIndices = (uint32_t)cmd_list->IdxBuffer.size();

    if ((numVertices !=
         bgfx::getAvailTransientVertexBuffer(numVertices, g_VertexLayout)) ||
        (numIndices != bgfx::getAvailTransientIndexBuffer(numIndices))) {
      // not enough space in transient buffer, quit drawing the rest...
      break;
    }

    bgfx::allocTransientVertexBuffer(&tvb, numVertices, g_VertexLayout);
    bgfx::allocTransientIndexBuffer(&tib, numIndices);

    ImDrawVert* verts = (ImDrawVert*)tvb.data;
    memcpy(verts, cmd_list->VtxBuffer.begin(),
           numVertices * sizeof(ImDrawVert));

    ImDrawIdx* indices = (ImDrawIdx*)tib.data;
    memcpy(indices, cmd_list->IdxBuffer.begin(),
           numIndices * sizeof(ImDrawIdx));

    for (int cmd_i = 0; cmd_i < cmd_list->CmdBuffer.Size; cmd_i++) {
      const ImDrawCmd* pcmd = &cmd_list->CmdBuffer[cmd_i];

      if (pcmd->UserCallback) {
        pcmd->UserCallback(cmd_list, pcmd);
      } else {
        // The clip rect in this window's pixels
        const float x0 = bx::max((pcmd->ClipRect.x - pos.x) * scale.x, 0.0f);
        const float y0 = bx::max((pcmd->ClipRect.y - pos.y) * scale.y, 0.0f);
        const float x1 = bx::min((pcmd->ClipRect.z - pos.x) * scale.x,
                                 (float)fb_width);
        const float y1 = bx::min((pcmd->ClipRect.w - pos.y) * scale.y,
                                 (float)fb_height);
        if (x1 <= x0 || y1 <= y0)
          continue;
        bgfx::setScissor((uint16_t)x0, (uint16_t)y0, (uint16_t)(x1 - x0),
                         (uint16_t)(y1 - y0));

        bgfx::setState(state);
        bgfx::TextureHandle texture = {
            (uint16_t)((intptr_t)pcmd->TextureId & 0xffff)};
        bgfx::setTexture(0, g_AttribLocationTex, texture);
        bgfx::setVertexBuffer(0, &tvb, 0, numVertices);
        bgfx::setIndexBuffer(&tib, pcmd->IdxOffset, pcmd->ElemCount);
        bgfx::submit(view, g_ShaderHandle);
      }
    }
  }
}

void ImGui_Implbgfx_RenderDrawLists(ImDrawData* draw_data) {
  _RenderDrawData(draw_data, g_View);
}

bool ImGui_Implbgfx_CreateFontsTexture() {
  // Build texture atlas
  ImGuiIO& io = ImGui::GetIO();
  unsigned char* pixels;
  int width, height;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

  // Upload texture to graphics system
  g_FontTexture = bgfx::createTexture2D((uint16_t)width, (uint16_t)height,
                                        false, 1, bgfx::TextureFormat::BGRA8, 0,
                                        bgfx::copy(pixels, width * height * 4));

  // Store our identifier
  io.Fonts->TexID = static_cast<ImTextureID>(
      g_FontTexture.idx);  // fix: avoid casting through void*

  return true;
}

bool ImGui_Implbgfx_CreateDeviceObjects() {
  bgfx::RendererType::Enum type = bgfx::getRendererType();

  g_VertexLayout.begin()
      .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
      .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
      .end();

  g_AttribLocationTex =
      bgfx::createUniform("g_AttribLocationTex", bgfx::UniformType::Sampler);

  ImGui_Implbgfx_CreateFontsTexture();

  return true;
}

void ImGui_Implbgfx_InvalidateDeviceObjects() {
  bgfx::destroy(g_AttribLocationTex);
  bgfx::destroy(g_ShaderHandle);

  if (isValid(g_FontTexture)) {
    bgfx::destroy(g_FontTexture);
    ImGui::GetIO().Fonts->TexID = 0;
    g_FontTexture.idx = bgfx::kInvalidHandle;
  }
}

// Windows dragged out of the main one (multi-viewport): each has its own
// swap chain, drawn into a view of the range the app sets aside
struct ViewportData {
  bgfx::FrameBufferHandle framebuffer = BGFX_INVALID_HANDLE;
  int slot = -1;  // its view: g_ViewportViews.first + slot
};
static struct {
  bgfx::ViewId first = 0;
  std::vector<bool> used;
  // bgfx creates a frame's resources before it destroys that frame's old
  // ones, and a window (or a reused window handle) takes one swap chain:
  // new ones wait for the frame after any destroy
  int destroyed_frame = -1;
  uint32_t clear = 0;
  void* (*native_window)(ImGuiViewport*) = nullptr;
  // bgfx's render thread runs a frame behind: a window closed at once can
  // be gone before it makes (or presents) the window's swap chain. Closed
  // windows wait out of sight, and the platform backend closes them later
  struct Closing {
    void* platform_data;
    int frame;
  };
  std::vector<Closing> closing;
  void (*platform_destroy)(ImGuiViewport*) = nullptr;
} g_ViewportViews;

static void _DestroyPlatformWindow(ImGuiViewport* viewport) {
  ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
  if (viewport != ImGui::GetMainViewport() && platform_io.Platform_SetWindowPos)
    platform_io.Platform_SetWindowPos(viewport, ImVec2(-32000.0f, -32000.0f));
  g_ViewportViews.closing.push_back(
      {viewport->PlatformUserData, ImGui::GetFrameCount()});
  viewport->PlatformUserData = nullptr;
  viewport->PlatformHandle = nullptr;
  viewport->PlatformHandleRaw = nullptr;
}

// Closes the windows bgfx is done with (two frames on), or all of them
static void _CloseWindows(bool all) {
  std::vector<decltype(g_ViewportViews)::Closing>& closing =
      g_ViewportViews.closing;
  for (size_t i = 0; i < closing.size();) {
    if (!all && ImGui::GetFrameCount() < closing[i].frame + 3) {
      ++i;
      continue;
    }
    ImGuiViewport stand_in;  // the backend only reads its platform data
    stand_in.PlatformUserData = closing[i].platform_data;
    g_ViewportViews.platform_destroy(&stand_in);
    closing.erase(closing.begin() + i);
  }
}

static void _CreateFramebuffer(ImGuiViewport* viewport, ViewportData& data) {
  void* handle = g_ViewportViews.native_window(viewport);
  const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
  // No bigger than a texture can be: a swap chain past it fails, and a
  // window that large is off the desktop anyway
  const float most = (float)bgfx::getCaps()->limits.maxTextureSize;
  const uint16_t width =
      (uint16_t)bx::clamp(viewport->Size.x * scale.x, 1.0f, most);
  const uint16_t height =
      (uint16_t)bx::clamp(viewport->Size.y * scale.y, 1.0f, most);
  // An odd window is logged as an error, which flushes before any crash
  if (!handle || viewport->Size.x * scale.x > most ||
      viewport->Size.y * scale.y > most)
    Logger::getInstance().Log(
        LogLevel::Error,
        "ImGui window swap chain: " + std::to_string(viewport->Size.x) + "x" +
            std::to_string(viewport->Size.y) + " at " +
            std::to_string(viewport->Pos.x) + "," +
            std::to_string(viewport->Pos.y) + ", window " +
            std::to_string((uintptr_t)handle));
  if (handle)
    data.framebuffer = bgfx::createFrameBuffer(handle, width, height);
}

static void _DestroyFramebuffer(ViewportData& data) {
  if (bgfx::isValid(data.framebuffer)) {
    bgfx::destroy(data.framebuffer);
    g_ViewportViews.destroyed_frame = ImGui::GetFrameCount();
  }
  data.framebuffer = BGFX_INVALID_HANDLE;
}

static void _CreateWindow(ImGuiViewport* viewport) {
  ViewportData* data = IM_NEW(ViewportData)();
  viewport->RendererUserData = data;
  // A free view, else the window stays blank
  std::vector<bool>& used = g_ViewportViews.used;
  for (size_t i = 0; i < used.size() && data->slot < 0; ++i)
    if (!used[i]) {
      used[i] = true;
      data->slot = (int)i;
    }
}

static void _DestroyWindow(ImGuiViewport* viewport) {
  // The main window has none: the app draws it
  ViewportData* data = (ViewportData*)viewport->RendererUserData;
  if (!data)
    return;
  _DestroyFramebuffer(*data);
  if (data->slot >= 0)
    g_ViewportViews.used[data->slot] = false;
  IM_DELETE(data);
  viewport->RendererUserData = nullptr;
}

static void _SetWindowSize(ImGuiViewport* viewport, ImVec2) {
  // A window's swap chain can't resize: drawing makes it again
  ViewportData* data = (ViewportData*)viewport->RendererUserData;
  if (data)
    _DestroyFramebuffer(*data);
}

static void _RenderWindow(ImGuiViewport* viewport, void*) {
  ViewportData* data = (ViewportData*)viewport->RendererUserData;
  if (!data || data->slot < 0)
    return;
  // Made here, at the window's current size, once the old one is gone
  if (!bgfx::isValid(data->framebuffer) &&
      ImGui::GetFrameCount() > g_ViewportViews.destroyed_frame)
    _CreateFramebuffer(viewport, *data);
  if (!bgfx::isValid(data->framebuffer))
    return;
  const bgfx::ViewId view = g_ViewportViews.first + (bgfx::ViewId)data->slot;
  bgfx::setViewFrameBuffer(view, data->framebuffer);
  bgfx::setViewClear(view, BGFX_CLEAR_COLOR, g_ViewportViews.clear);
  bgfx::touch(view);
  _RenderDrawData(viewport->DrawData, view);
}

bool ImGui_Implbgfx_InitViewports(int first_view, int view_count,
                                  uint32_t clear_rgba,
                                  void* (*native_window)(ImGuiViewport*)) {
  // Every window is its own swap chain
  if (!(bgfx::getCaps()->supported & BGFX_CAPS_SWAP_CHAIN))
    return false;
  g_ViewportViews.first = (bgfx::ViewId)first_view;
  g_ViewportViews.used.assign((size_t)view_count, false);
  g_ViewportViews.clear = clear_rgba;
  g_ViewportViews.native_window = native_window;

  ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasViewports;
  ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
  platform_io.Renderer_CreateWindow = _CreateWindow;
  platform_io.Renderer_DestroyWindow = _DestroyWindow;
  platform_io.Renderer_SetWindowSize = _SetWindowSize;
  platform_io.Renderer_RenderWindow = _RenderWindow;
  return true;
}

void ImGui_Implbgfx_Init(int view) {
  g_View = (uint8_t)(view & 0xff);
}

void ImGui_Implbgfx_Shutdown() {
  ImGui::DestroyPlatformWindows();
  if (g_ViewportViews.platform_destroy) {
    _CloseWindows(true);
    ImGui::GetPlatformIO().Platform_DestroyWindow =
        g_ViewportViews.platform_destroy;
    g_ViewportViews.platform_destroy = nullptr;
  }
  ImGui_Implbgfx_InvalidateDeviceObjects();
}

void ImGui_Implbgfx_NewFrame() {
  // Once the platform backend has set up its windows: they close late
  ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
  if (!g_ViewportViews.platform_destroy &&
      (ImGui::GetIO().BackendFlags & ImGuiBackendFlags_RendererHasViewports) &&
      platform_io.Platform_DestroyWindow) {
    g_ViewportViews.platform_destroy = platform_io.Platform_DestroyWindow;
    platform_io.Platform_DestroyWindow = _DestroyPlatformWindow;
  }
  if (g_ViewportViews.platform_destroy)
    _CloseWindows(false);

  if (!isValid(g_FontTexture)) {
    ImGui_Implbgfx_CreateDeviceObjects();
  }
}