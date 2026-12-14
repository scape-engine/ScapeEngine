#include "editor/editor_ui.h"

#include "editor/events.h"
#include "editor/gui/styles/editor_styles.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/imgui/imgui_impl_bgfx.h"

#include "editor/gui/components/instance_edits.h"
#include "editor/gui/viewport/viewport_settings.h"
#include "gui/asset_browser.h"
#include "gui/asset_browser_window.h"
#include "gui/asset_graph_panel.h"
#include "gui/console_panel.h"
#include "gui/console_window.h"
#include "gui/file_explorer.h"
#include "gui/game_canvas.h"
#include "gui/hierarchy_panel.h"
#include "gui/info_panel.h"
#include "gui/inspector_panel.h"
#include "gui/menu_bar.h"
#include "gui/modals/scene_modals.h"
#include "gui/pcg_graph_panel.h"
#include "gui/texture_editor_panel.h"
#include "gui/l_system_panel.h"
#include "gui/part_grammar_panel.h"
#include "gui/texture_array_panel.h"
#include "gui/tile_set_panel.h"
#include "gui/profiler_window.h"
#include "gui/scene_panel.h"
#include "gui/search/search_popup.h"
#include "gui/status_bar.h"
#include "gui/tab_container.h"
#include "gui/terrain_editor_panel.h"
#include "gui/title_bar.h"
#include "gui/viewport/action_overlay.h"
#include "gui/viewport/toolbar.h"

#include "engine/diagnostics/frame_stats.h"
#include "engine/scene/scene_serializer.h"
#include "platform/paths.h"
#include "platform/window_manager.h"

#include "resources/decorators/drop_shadows.h"

#include "engine/context/engine_context.h"
#include "engine/core/engine_globals.h"
#include "engine/core/logger.h"
#include "engine/core/version.h"
#include "engine/core/view_ids.h"
#include "engine/ecs/world.h"
#include "engine/paging/viewers.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_utils.h"

#include <SDL.h>
#include <backends/imgui_impl_sdl2.h>
#include <stb/stb_image.h>  // remove after viewport refactoring
#include <algorithm>

// Window base class
std::vector<std::unique_ptr<WindowBase>> g_windows_;

EditorUI* EditorUI::s_instance_ = nullptr;

EditorUI::EditorUI(RendererBase* renderer) : renderer_(renderer) {
  s_instance_ = this;

  // The god camera is saved with the scene. Connected here, not in
  // Initialize: the startup scene opens before the editor runs
  EditorEvents::scene_saving.connect([this](nlohmann::json& scene) {
    SceneSerializer::WriteEditorCamera(
        scene, std::get<0>(Runtime::GetSceneViewPipeline().GetGodCamera()),
        god_state_.move_speed);
  });
  EditorEvents::scene_loaded.connect([this](const nlohmann::json& scene) {
    auto& camera = std::get<0>(Runtime::GetSceneViewPipeline().GetGodCamera());
    if (SceneSerializer::ReadEditorCamera(scene, camera, god_state_.move_speed))
      god_state_.snapping = false;
  });
}

EditorUI::~EditorUI() {
  s_instance_ = nullptr;  // clear on destroy
}

EditorUI* EditorUI::Get() {
  return s_instance_;
}

void EditorUI::Initialize() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();

  // Restore per-user viewport settings
  viewport_settings_ = Runtime::Settings().viewport;

  // Bump stale ini file
  static constexpr const char* layout_ini = "editor_v4.ini";
  ImGui::GetIO().IniFilename = layout_ini;

  // Set up window title
  ImVec4 bar = ImGui::ColorConvertU32ToFloat4(EditorColor::surface_2);
  Platform::StyleTitleBar(WindowManager::GetWindow(), bar.x, bar.y, bar.z);
  if (Platform::DrawsWindowButtons())
    Platform::EnableCustomTitleBar(WindowManager::GetWindow());

  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2((float)WindowManager::GetWidth(),
                          (float)WindowManager::GetHeight());

  // Window / taskbar / Dock icon
  {
    int w = 0, h = 0, channels = 0;
    unsigned char* pixels =
        stbi_load(Platform::ResolvePath("resources/app/scape_256.png").c_str(),
                  &w, &h, &channels, 4);  // force RGBA
    if (pixels) {
      Platform::SetWindowIcon(WindowManager::GetWindow(), pixels, w, h);
      stbi_image_free(pixels);
    }
  }

  const float fb_scale =
      Platform::GetFramebufferScale(WindowManager::GetWindow());
  io.DisplayFramebufferScale = ImVec2(fb_scale, fb_scale);
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

  EditorStyles::Initialize();
  LoadIcons();

  // handle docking behavior
  // ImGui::GetStyle().WindowMenuButtonPosition = ImGuiDir_None;

  // backends
  ImGui_Implbgfx_Init(ViewID::UI);
  ApplyImGuiShaders();
  // A window dragged out of the editor becomes one of its own (imgui
  // viewports). Before the SDL backend starts, which reads the flag
  if (ImGui_Implbgfx_InitViewports(
          ViewID::UI_WINDOW_BASE,
          ViewID::UI_WINDOW_MAX - ViewID::UI_WINDOW_BASE + 1, 0x1e1e1eff,
          [](ImGuiViewport* viewport) {
            // The SDL backend keeps a window's SDL id as its handle
            return Platform::NativeWindowHandle(SDL_GetWindowFromID(
                (Uint32)(intptr_t)viewport->PlatformHandle));
          }))
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
  Platform::InitSDLForImGui(WindowManager::GetWindow());

  // keep rendering during the drag
  SDL_AddEventWatch(
      [](void* user, SDL_Event* e) -> int {
        if (e->type == SDL_WINDOWEVENT &&
            e->window.event == SDL_WINDOWEVENT_EXPOSED) {
          auto* self = static_cast<EditorUI*>(user);
          // self->RenderFrame();  // extracted loop body
        }
        return 1;
      },
      this);

  // ADD DEFAULT EDITOR WINDOWS
  std::vector<TabEntry> property_tabs;
  property_tabs.push_back({ICON_FA_CIRCLE_INFO, "Project Info", "Project Info",
                           std::make_unique<InfoPanel>(), 0, "info"});
  property_tabs.push_back({ICON_FA_EARTH_AMERICAS, "Scene", "Scene",
                           std::make_unique<ScenePanel>(), 1, "world"});
  property_tabs.push_back({ICON_FA_CUBE, "Inspector", "Inspector",
                           std::make_unique<InspectorPanel>(), 2, "inspector"});
  property_tabs.push_back({ICON_FA_MOUNTAIN, "Terrain Editor", "Terrain Editor",
                           std::make_unique<TerrainEditorPanel>(), 2,
                           "editor"});
  // Textures: their shelf here; the one open in its own window
  // (TextureEditorWindow), as Blender's shading workspace
  auto textures = std::make_shared<TextureEditor>();
  property_tabs.push_back({ICON_FA_PALETTE, "Texture", "Texture",
                           std::make_unique<TexturePanel>(textures), 2});

  // Only while a texture array is open (the asset browser)
  auto texture_array = std::make_unique<TextureArrayPanel>();
  TextureArrayPanel* texture_array_ptr = texture_array.get();
  property_tabs.push_back(
      {ICON_FA_LAYER_GROUP, "Texture Array", "Texture Array",
       std::move(texture_array), 2, nullptr, nullptr,
       [texture_array_ptr] { return texture_array_ptr->IsOpen(); },
       [texture_array_ptr] { texture_array_ptr->Close(); }});

  // Only while a tile set is open (the asset browser, a Tile Solver source)
  auto tile_set = std::make_unique<TileSetPanel>();
  TileSetPanel* tile_set_ptr = tile_set.get();
  property_tabs.push_back({ICON_FA_TABLE_CELLS, "Tile Set", "Tile Set",
                           std::move(tile_set), 2, nullptr, nullptr,
                           [tile_set_ptr] { return tile_set_ptr->IsOpen(); },
                           [tile_set_ptr] { tile_set_ptr->Close(); }});

  // Only while a part grammar is open (the asset browser, its source)
  auto part_grammar = std::make_unique<PartGrammarPanel>();
  PartGrammarPanel* part_grammar_ptr = part_grammar.get();
  property_tabs.push_back(
      {ICON_FA_SITEMAP, "Part Grammar", "Part Grammar",
       std::move(part_grammar), 2, nullptr, nullptr,
       [part_grammar_ptr] { return part_grammar_ptr->IsOpen(); },
       [part_grammar_ptr] { part_grammar_ptr->Close(); }});

  // Only while an L-system is open (the asset browser, its source)
  auto l_system = std::make_unique<LSystemPanel>();
  LSystemPanel* l_system_ptr = l_system.get();
  property_tabs.push_back({ICON_FA_TREE, "L-System", "L-System",
                           std::move(l_system), 2, nullptr, nullptr,
                           [l_system_ptr] { return l_system_ptr->IsOpen(); },
                           [l_system_ptr] { l_system_ptr->Close(); }});

  TabContainer* properties = _AddWindow<TabContainer>(
      "Properties", std::move(property_tabs), ImGuiDir_Right, true);

  auto console = std::make_unique<ConsoleWindow>();
  ConsoleWindow* console_ptr = console.get();

  // Bottom panels
  std::vector<TabEntry> bottom_tabs;
  bottom_tabs.push_back(
      {ICON_FA_TERMINAL, "Console", "Console", std::move(console), 0, nullptr,
       [console_ptr] { return console_ptr->UnseenErrors(); }});
  bottom_tabs.push_back({ICON_FA_FOLDER_OPEN, "Asset Browser", "Asset Browser",
                         std::make_unique<AssetBrowserWindow>(), 0});
  bottom_tabs.push_back({ICON_FA_CHART_LINE, "Profiler", "Profiler",
                         std::make_unique<ProfilerWindow>(), 0});
  // Only while a graph asset is open (a Graph generator's Inspector, the
  // asset browser), so a project without PCG never sees it
  auto pcg = std::make_unique<PCGGraphPanel>();
  PCGGraphPanel* pcg_ptr = pcg.get();
  bottom_tabs.push_back({ICON_FA_DIAGRAM_PROJECT, "PCG Graph", "PCG Graph",
                         std::move(pcg), 0, nullptr, nullptr,
                         [pcg_ptr] { return pcg_ptr->IsOpen(); },
                         [pcg_ptr] { pcg_ptr->Close(); }});
  // Only while a model's descriptor is open (its preview's graph button)
  auto asset_graph = std::make_unique<AssetGraphPanel>();
  AssetGraphPanel* graph_ptr = asset_graph.get();
  bottom_tabs.push_back({ICON_FA_SITEMAP, "Asset Graph", "Asset Graph",
                         std::move(asset_graph), 0, nullptr, nullptr,
                         [graph_ptr] { return graph_ptr->IsOpen(); },
                         [graph_ptr] { graph_ptr->Close(); }});

  TabContainer* bottom = _AddWindow<TabContainer>(
      "Bottom Panels", std::move(bottom_tabs), ImGuiDir_Down, false);

  _AddWindow<HierarchyPanel>();
  _AddWindow<TextureEditorWindow>(textures);
  // _AddWindow<InfoPanel>();
  // _AddWindow<ScenePanel>();
  // _AddWindow<InspectorPanel>();

  // events
  EditorEvents::entity_selected.connect(
      [properties](Entity) { properties->Select("Inspector"); });
  EditorEvents::asset_selected.connect(
      [properties](AssetSID) { properties->Select("Inspector"); });
  EditorEvents::open_pcg_graph.connect(
      [bottom](const std::string&) { bottom->Select("PCG Graph"); });
  EditorEvents::open_asset_graph.connect(
      [bottom](const std::string&) { bottom->Select("Asset Graph"); });
  EditorEvents::open_l_system.connect(
      [properties](const std::string&) { properties->Select("L-System"); });
  EditorEvents::open_part_grammar.connect([properties](const std::string&) {
    properties->Select("Part Grammar");
  });
  EditorEvents::open_texture_array.connect([properties](const std::string&) {
    properties->Select("Texture Array");
  });
  EditorEvents::open_tile_set.connect(
      [properties](const std::string&) { properties->Select("Tile Set"); });
  EditorEvents::open_texture.connect(
      [properties](const std::string&) { properties->Select("Texture"); });

  EditorEvents::focus_entity.connect([this](Entity entity) {
    auto& world = ECS::Main();
    if (!world.Reg().valid(entity) || !world.Has<TransformComponent>(entity))
      return;

    auto& target = world.Get<TransformComponent>(entity);
    const glm::vec3 scale = Transform::GetScale(target, Space::WORLD);
    auto& camera = std::get<0>(Runtime::GetSceneViewPipeline().GetGodCamera());

    const float distance = 5.0f + std::max({scale.x, scale.y, scale.z});
    SetCameraTarget(god_state_, camera,
                    Transform::GetPosition(target, Space::WORLD), distance);
  });
}

// TODO: refactor loop, should be split into EditorUI::NewFrame() /
// EditorUI::Render() Renamed to NextFrame()??
// Also create a window_viewport for SDL stuff in the loop
void EditorUI::Run() {
  Logger::getInstance().Log(LogLevel::Info, "EditorUI main loop start");

  Initialize();

  SDL_Event event;
  while (!quit_) {

    // TODO: move this out of the loop later
    EngineContext::NextFrame();

    // ── 0. SDL EVENTS ───────────────────────────────────────────
    while (SDL_PollEvent(&event)) {
      ImGui_ImplSDL2_ProcessEvent(&event);

      if (event.type == SDL_KEYDOWN) {
        Key key = sdl_key_to_key(event);
        if (key != Key::NONE)
          HandleInput(key);
      }

      // ── WINDOW EVENTS ────────────────────────
      // The main window's only: imgui's own windows are the backend's
      if (event.type == SDL_WINDOWEVENT &&
          event.window.windowID ==
              SDL_GetWindowID(WindowManager::GetWindow())) {
        switch (event.window.event) {
          // SDL only quits once every window is closed
          case SDL_WINDOWEVENT_CLOSE:
            RequestQuit();
            break;

          case SDL_WINDOWEVENT_SIZE_CHANGED:
            if (!WindowManager::IsFullscreen() && !WindowManager::minimized) {
              WindowManager::OnWindowResize(event.window.data1,
                                            event.window.data2);
              ImGui::GetIO().DisplaySize =
                  ImVec2((float)event.window.data1, (float)event.window.data2);
            }
            break;

          case SDL_WINDOWEVENT_MINIMIZED:
            WindowManager::minimized = true;
            break;

          case SDL_WINDOWEVENT_RESTORED: {
            // RESTORED carries no size (data1/data2 are 0), query it
            WindowManager::minimized = false;
            int w, h;
            SDL_GetWindowSize(WindowManager::GetWindow(), &w, &h);
            WindowManager::OnWindowResize(w, h);
            break;
          }

          default:
            break;
        }
      }

      // toggle biorderless fullscreen with F11
      if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_F11)
        WindowManager::ToggleFullscreen();

      if (event.type == SDL_QUIT)
        RequestQuit();
    }  // end PollEvent loop

    // Skip while window is minimised
    if (WindowManager::minimized) {
      SDL_Delay(16);  // ~60 FPS idle
      continue;
    }

    // Process system events
    Runtime::Project().PollEvents();

    /* 1 - Clear background and initialize frame */
    bgfx::setViewClear(ViewID::UI_BACKGROUND, BGFX_CLEAR_COLOR, 0x1e1e1eff,
                       1.0f, 0);
    bgfx::touch(ViewID::UI_BACKGROUND);  // process background

    /* 2 - Build ImGui UI structure */
    BeginImGuiFrame(WindowManager::GetWindow());

    /* 3 - Prepare rendering target */
    auto* graphics = static_cast<GraphicsRenderer*>(renderer_);
    graphics->PrepareFrame();  // set up scene framebuffer view

    // Update global resources and set them in frame graph
    // TODO: check if this should be called here
    Runtime::UpdateGlobalResources();

    Runtime::GetFrameGraph().SetGlobalResources(
        Runtime::BuildGlobalResources());

    // The canvas only displays the scene while the game runs, skip the
    // shadow/forward passes otherwise
    if (is_game_started_) {
      Diagnostics::ScopedSection section("Scene");
      Runtime::GetSceneViewPipeline().Render();
    }

    {
      Diagnostics::ScopedSection section("Editor UI");
      RenderUI();

      /* 4 - Finalize ImGui frame definition */
      ImGui::Render();  // prepare imgui draw data (no rendering yet)
    }

    /* 5 - Render game content to framebuffer */
    if (is_game_started_) {
      Diagnostics::ScopedSection section("Game");
      Runtime::Game()->Render();  // Render 3D scene
    }

    /* 6 - Render ImGui elements */
    ImGui_Implbgfx_RenderDrawLists(ImGui::GetDrawData());  // main window UI
    // Windows dragged out of the main one
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
      ImGui::UpdatePlatformWindows();
      ImGui::RenderPlatformWindowsDefault();
    }

    /* 7 - Submit frame to display */
    renderer_->Render();  // finalize rendering
    // Waits for the render thread (and with it the GPU) to take the frame
    Diagnostics::ScopedSection section("Submit");
    EngineContext::SubmitFrame();  // submit to GPU and swap buffers
  }
  Logger::getInstance().Log(LogLevel::Info, "EditorUI loop exited");
}

void EditorUI::RequestUpdate() {}

void EditorUI::RequestQuit() {
  SceneModals::RunAfterSaveCheck([this] {
    if (is_game_started_) {
      is_game_started_ = false;
      EditorEvents::game_end_pressed();
    }
    quit_ = true;
    WindowManager::Quit();
    EditorEvents::editor_exit_pressed();
  });
}

void EditorUI::Destroy() {
  Logger::getInstance().Log(LogLevel::Info, "Shutting down EditorUI");

  // Persist per-user settings
  Runtime::Settings().viewport = viewport_settings_;
  Runtime::Settings().Save();

  // Window destructors release bgfx/ImGui resources: run them while both live
  g_windows_.clear();
  ImGui_Implbgfx_Shutdown();
  ImGui_ImplSDL2_Shutdown();
  ImGui::DestroyContext();
}

void EditorUI::HandleInput(Key key) {
  if (ImGui::GetIO().WantCaptureKeyboard && !game_canvas_hovered_)
    return;

  switch (key) {
    case Key::DIGIT_0:
      RequestQuit();
      return;
    case Key::DIGIT_1:
      if (!is_game_started_) {
        is_game_started_ = true;
        EditorEvents::game_start_pressed();
      }
      return;
    case Key::DIGIT_2:
      if (is_game_started_) {
        is_game_started_ = false;
        EditorEvents::game_end_pressed();
      }
      return;
    default:
      break;
  }

  if (!is_game_started_)
    return;

  InputEvent input_event(key);
  if (auto* gm = Runtime::Game()) {
    input_event.pressed_frame_ = gm->GetFrameCount();
  }
  Runtime::InputDevice()->ForwardInputEvent(input_event,
                                            input_event.pressed_frame_);
}

void EditorUI::DockSpace() {
  static constexpr const char* root_dock = "##MainDockHost";

  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(vp->WorkSize);
  ImGui::SetNextWindowViewport(vp->ID);

  host_flags_ = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBackground |
                ImGuiWindowFlags_NoBringToFrontOnFocus |
                ImGuiWindowFlags_NoFocusOnAppearing |
                ImGuiWindowFlags_NoScrollbar |
                ImGuiWindowFlags_NoScrollWithMouse;

  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(
      ImGuiStyleVar_WindowPadding,
      ImVec2(EditorSizes::panel_margin, EditorSizes::panel_margin));
  ImGui::Begin(root_dock, nullptr, host_flags_);

  dock_flags_ = ImGuiDockNodeFlags_NoUndocking;
  dock_id_ = ImGui::GetID(root_dock);

  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float inner = EditorSizes::panel_margin - EditorSizes::panel_gap;
  ImGui::DockSpace(dock_id_, ImVec2(avail.x + inner, avail.y + inner),
                   fullscreen_ ? dock_flags_ | ImGuiDockNodeFlags_KeepAliveOnly
                               : dock_flags_);

  ImGui::End();
  ImGui::PopStyleVar(3);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg,
                        ImGui::ColorConvertU32ToFloat4(EditorColor::surface_2));
  ImGui::PushStyleColor(ImGuiCol_MenuBarBg,
                        ImGui::ColorConvertU32ToFloat4(EditorColor::surface_2));
  // Menu dropdown outline (the bars themselves have no border)
  ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(
                                             EditorColor::line_subtle));

  // Taskbar, Alt+Tab and the macOS native bar show the OS title
  const std::string title = WindowTitle();
  if (title != os_window_title_) {
    os_window_title_ = title;
    SDL_SetWindowTitle(WindowManager::GetWindow(), title.c_str());
  }

  Panels::TitleBar(title);
  Panels::MenuBar(
      [this]() { RequestQuit(); },
      debug_highlight_ids_, debug_show_metrics_, debug_show_log_,
      debug_activate_picker_, debug_show_style_editor_);

  Panels::StatusBar();
  ImGui::PopStyleColor(3);
  ImGui::PopStyleVar(2);
}

std::string EditorUI::WindowTitle() const {
  const bool unsaved = Runtime::Project().IsSceneDirty();
  return Runtime::Project().ProjectName() + " - " +
         Runtime::Project().SceneName() + (unsaved ? "*" : "") +
         " - Scape Engine " + engine_version;
}

void EditorUI::DrawPanelCards(ImGuiDockNode* node) {
  if (!node || !node->IsVisible)
    return;
  if (!node->IsLeafNode()) {
    DrawPanelCards(node->ChildNodes[0]);
    DrawPanelCards(node->ChildNodes[1]);
    return;
  }
  if (node->IsEmpty())
    return;

  ImDrawList* dl = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());
  const ImVec2 mn = node->Pos;
  const ImVec2 mx =
      ImVec2(node->Pos.x + node->Size.x, node->Pos.y + node->Size.y);

  // Same corners on every card, tabs or not. The first tab is drawn over
  // the top-left corner, so that corner shows the tab's own rounding
  dl->AddRectFilled(mn, mx, EditorColor::surface_2, EditorSizes::panel_radius);

  if (node->TabBar && !node->IsHiddenTabBar() && !node->IsNoTabBar()) {
    const float y = node->TabBar->BarRect.Max.y;
    dl->AddLine(ImVec2(mn.x, y), ImVec2(mx.x, y), EditorColor::line_subtle,
                EditorSizes::hairline);
  }
}

void EditorUI::RenderUI() {
  ImGuiIO& io = ImGui::GetIO();

  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::GetBackgroundDrawList(vp)->AddRectFilled(
      vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
      EditorColor::surface_0);

  DockSpace();

  // ——— Build layout ———
  if (!built_layout_) {
    if (ImGui::DockBuilderGetNode(dock_id_) == nullptr ||
        ImGui::DockBuilderGetNode(dock_id_)->IsEmpty()) {

      ImGui::DockBuilderRemoveNode(dock_id_);
      ImGui::DockBuilderAddNode(dock_id_, ImGuiDockNodeFlags_None);
      ImGui::DockBuilderSetNodeSize(dock_id_, ImGui::GetIO().DisplaySize);

      ImGuiID center = dock_id_;

      // splits:
      ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.20f,
                                                 nullptr, &center);
      ImGuiID top = ImGui::DockBuilderSplitNode(center, ImGuiDir_Up, 0.15f,
                                                nullptr, &center);

      // docked Panels
      ImGui::DockBuilderDockWindow("Hierarchy", left);
      ImGui::DockBuilderDockWindow("Viewport", center);
      ImGui::DockBuilderDockWindow("Model View", center);
      ImGui::DockBuilderDockWindow("Toolbar", center);

      ImGui::DockBuilderFinish(dock_id_);
    }
    built_layout_ = true;
  }

  //--------------------------- TOP TOOLBAR ----------------------------------
  Viewport::ToolbarCallbacks cb;

  cb.onStart = [this]() {
    if (!is_game_started_) {
      is_game_started_ = true;
      EditorEvents::game_start_pressed();
    }
  };

  cb.onStop = [this]() {
    if (is_game_started_) {
      is_game_started_ = false;
      EditorEvents::game_end_pressed();
    }
  };

  cb.onQuit = [this]() { RequestQuit(); };

  cb.fullscreen = fullscreen_;
  cb.onSetFullscreen = [this]() {
    SetFullscreen();
  };

  auto& world = ECS::Main();

  // -------- MIDDLE : SCENE --------
  // Shift+Space over the viewport toggles fullscreen; Esc exits it
  if (!io.WantTextInput) {
    if (game_canvas_hovered_ &&
        ImGui::IsKeyChordPressed(ImGuiMod_Shift | ImGuiKey_Space))
      SetFullscreen();
    else if (fullscreen_ && ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
             !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
      SetFullscreen();
  }

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  if (fullscreen_) {
    // Borderless window over the work area (between menu and status bar)
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("##ViewportFullscreen", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
                     ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings);
  } else {
    ImGui::Begin("Viewport", nullptr);
  }
  ImGui::PopStyleVar();
  Panels::GameCanvas(is_game_started_, game_canvas_hovered_,
                     game_canvas_focused_, cb, god_state_, viewport_settings_);
  UpdateMovement();
  ImGui::End();
  //------------------------- SEARCH POPUP --------------------------
  SearchPopup::Render();

  //------------------------- IMGUI DEBUG ---------------------------
  if (debug_show_metrics_) {
    ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
    ImGui::ShowMetricsWindow(&debug_show_metrics_);
  }
  if (debug_show_log_) {
    ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
    ImGui::ShowDebugLogWindow(&debug_show_log_);
  }
  if (debug_show_style_editor_) {
    ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
    ImGui::Begin("Style Editor", &debug_show_style_editor_);
    ImGui::ShowStyleEditor();
    ImGui::End();
  }
  if (debug_activate_picker_) {
    ImGui::DebugStartItemPicker();
    debug_activate_picker_ = false;
  }

  InstanceEdits::Update();

  // Push current state to pipeline for rendering
  {
    auto& state = Runtime::State();
    std::vector<Entity> state_list;
    if (state.selected_entity != entt::null &&
        world.Reg().valid(state.selected_entity)) {
      state_list.push_back(state.selected_entity);
    }
    Runtime::GetSceneViewPipeline().SetSelectedEntities(state_list);
    Runtime::GetSceneViewPipeline().SetSelectedInstance(
        state_list.empty() ? -1 : state.selected_instance);
  }

  // -------- Card corners over all docked leaves --------
  // Fullscreen: show only viewport
  if (!fullscreen_) {
    for (auto& window : g_windows_) {
      window->Render();  // render all registered WindowBase panels
    }
    DrawPanelCards(ImGui::DockBuilderGetNode(dock_id_));
  }
}

void EditorUI::LoadIcons() {
  tab_icons_.insert({"Hierarchy", ICON_FA_SITEMAP});
  tab_icons_.insert({"Toolbar", ICON_FA_TOOLBOX});
  tab_icons_.insert({"Viewport", ICON_FA_GAMEPAD});
  tab_icons_.insert({"Inspector", ICON_FA_LIST});
  tab_icons_.insert({"Console", ICON_FA_TERMINAL});
  tab_icons_.insert({"Assets", ICON_FA_FOLDER_OPEN});
  tab_icons_.insert({"World", ICON_FA_GLOBE});
}

void EditorUI::BeginImGuiFrame(SDL_Window* window) {
  // Reset ID counter for new frame
  g_id_counter_ = 0;

  ImGui_ImplSDL2_NewFrame();  // platform backend
  ImGui_Implbgfx_NewFrame();  // renderer backend
  ImGui::NewFrame();          // ImGui begins
  ImGuizmo::BeginFrame();     // ImGuizmo begins
  // ---- decorators start here ----
  // drop shadow effect
  // static bool shadowOn = true;
  // ui::shadow::BeginFrame(shadowOn);
}

// TODO: W is also the translate-tool shortcut (TransformGizmoState::
// HandleKeyboardShortcuts). Gate WASD flight behind RMB, like Unity and
// Unreal, so tool shortcuts don't fire while flying
void EditorUI::UpdateMovement() {
  // Build per-frame input
  GodCameraFrameInput input{};
  input.scene_hovered = game_canvas_hovered_;

  // Enable/disable text input only on change (each call hits Cocoa IME)
  if (input.scene_hovered != text_input_off_) {
    text_input_off_ = input.scene_hovered;
    text_input_off_ ? Platform::DisableTextInput()
                    : Platform::EnableTextInput();
  }

  input.right_mouse =
      input.scene_hovered && ImGui::IsMouseDown(ImGuiMouseButton_Right);
  input.middle_mouse =
      input.scene_hovered && ImGui::IsMouseDown(ImGuiMouseButton_Middle);

  ImGuiIO& io = ImGui::GetIO();
  input.mouse_delta = (input.right_mouse || input.middle_mouse)
                          ? glm::vec2(io.MouseDelta.x, io.MouseDelta.y)
                          : glm::vec2(0.0f);
  input.mouse_wheel = io.MouseWheel;

  // WASD axis
  if (input.scene_hovered) {
    const float fwd = (ImGui::IsKeyDown(ImGuiKey_W) ? 1.0f : 0.0f) -
                      (ImGui::IsKeyDown(ImGuiKey_S) ? 1.0f : 0.0f);
    const float sid = (ImGui::IsKeyDown(ImGuiKey_D) ? 1.0f : 0.0f) -
                      (ImGui::IsKeyDown(ImGuiKey_A) ? 1.0f : 0.0f);
    input.move_axis = glm::vec2(fwd, sid);

    // Arrow keys for camera rotation
    const float look_y = (ImGui::IsKeyDown(ImGuiKey_UpArrow) ? 1.0f : 0.0f) -
                         (ImGui::IsKeyDown(ImGuiKey_DownArrow) ? 1.0f : 0.0f);
    const float look_x = (ImGui::IsKeyDown(ImGuiKey_RightArrow) ? 1.0f : 0.0f) -
                         (ImGui::IsKeyDown(ImGuiKey_LeftArrow) ? 1.0f : 0.0f);
    input.look_axis = glm::vec2(look_x, look_y);

    // Speed boost with SHIFT
    input.hold_shift = ImGui::IsKeyDown(ImGuiKey_LeftShift) ||
                       ImGui::IsKeyDown(ImGuiKey_RightShift);
  } else {
    input.move_axis = glm::vec2(0.0f);
    input.look_axis = glm::vec2(0.0f);
    input.hold_shift = false;
  }

  // Get the ECS transform
  auto& pipeline = Runtime::GetSceneViewPipeline();
  TransformComponent& CameraTransform = std::get<0>(pipeline.GetGodCamera());

  // Run update
  CameraUpdateMovement(god_state_, CameraTransform, input);

  // Rebuild model matrix
  Transform::Evaluate(CameraTransform);

  // The world loads and simulates around the scene view camera, and around
  // the scene's own viewers
  Viewers::SetHost(CameraTransform.position_);
}

ImGuiID EditorUI::GenerateId() {
  return ++g_id_counter_;
}

std::string EditorUI::GenerateIdString() {
  return "##" + std::to_string(++g_id_counter_);
}

void EditorUI::SetFullscreen() {
  fullscreen_ = !fullscreen_;
  Viewport::PostAction(fullscreen_ ? "Fullscreen viewport" : "Exit fullscreen",
                       "Shift+Space");
}

template <typename T, typename... Args>
T* EditorUI::_AddWindow(Args&&... args) {
  static_assert(std::is_base_of<WindowBase, T>::value,
                "Only classes deriving from WindowBase can be added!");
  auto window = std::make_unique<T>(std::forward<Args>(args)...);
  T* raw = window.get();
  g_windows_.emplace_back(std::move(window));
  return raw;
}