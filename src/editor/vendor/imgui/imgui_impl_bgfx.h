// Derived from this Gist by Richard Gale:
//     https://gist.github.com/RichardGale/6e2b74bc42b3005e08397236e4be0fd0

// ImGui BGFX binding

// You can copy and use unmodified imgui_impl_* files in your project. See
// main.cpp for an example of using this. If you use this binding you'll need to
// call 4 functions: ImGui_ImplXXXX_Init(), ImGui_ImplXXXX_NewFrame(),
// ImGui::Render() and ImGui_ImplXXXX_Shutdown(). If you are new to ImGui, see
// examples/README.txt and documentation at the top of imgui.cpp.
// https://github.com/ocornut/imgui

#include <cstdint>

void ImGui_Implbgfx_Init(int view);
void ImGui_Implbgfx_Shutdown();
void ImGui_Implbgfx_NewFrame();
void ImGui_Implbgfx_RenderDrawLists(struct ImDrawData* draw_data);

// Windows dragged out of the main one (io.ConfigFlags ViewportsEnable): each
// draws into a view from [first_view, first_view + view_count), cleared to
// clear_rgba, through the native handle native_window gives for it. False
// when bgfx can't draw to more than one window. Render them after the main
// window with ImGui::UpdatePlatformWindows + RenderPlatformWindowsDefault
bool ImGui_Implbgfx_InitViewports(int first_view, int view_count,
                                  uint32_t clear_rgba,
                                  void* (*native_window)(struct ImGuiViewport*));

// Use if you want to reset your rendering device without losing ImGui state.
void ImGui_Implbgfx_InvalidateDeviceObjects();
bool ImGui_Implbgfx_CreateDeviceObjects();