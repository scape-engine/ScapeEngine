#pragma once
#include <array>
#include <cstdint>

namespace ViewID {
// view IDs must be unique per frame
constexpr uint8_t REFLECTION_PASS = 0;  // for reflection texture
constexpr uint8_t UI_BACKGROUND = 1;    // back-buffer UI

// scene FBO (colour+depth)
constexpr uint8_t SCENE_TERRAIN = 2;
constexpr uint8_t SCENE_CLEAR = 3;  // clears the stencil of the whole scene FBO
// Imposter atlases (offscreen), one a frame, before any view draws them
constexpr uint8_t IMPOSTER_BAKE = 4;
constexpr uint8_t DEBUG_PASS = 5;

// The draw lists' indirect draw arguments (compute), before any view draws
// with them
constexpr uint8_t DRAW_ARGS = 6;

// shadow map (separate FBO)
constexpr uint8_t SHADOW_PASS = 7;

// Sky light capture (offscreen), before the scene is lit with it
constexpr uint8_t SKY_CAPTURE_BASE = 8;     // 6 cube faces
constexpr uint8_t SKY_SH = 14;              // diffuse SH projection
constexpr uint8_t SKY_PREFILTER_BASE = 15;  // 6 faces per roughness mip

// Ambient occlusion (offscreen), before the scene is lit with it
constexpr uint8_t PRE_PASS = 45;  // normals + linear depth
constexpr uint8_t SSAO = 46;
constexpr uint8_t SSAO_BLUR = 47;

// For individual glTF game objects
constexpr uint8_t SCENE_FORWARD = 48;
constexpr uint8_t SCENE_SKYBOX = 49;

// Compute dispatches, before any view that samples what they write
constexpr uint8_t COMPUTE = 50;

// For preview thumbnails
constexpr uint8_t PREVIEW_PASS_BASE = 51;
constexpr uint8_t PREVIEW_PASS_MAX = 145;

// The selection's silhouettes (offscreen), for its outline over the scene
constexpr uint8_t SELECTION_MASK = 146;

// Blended draws whose materials draw into the HDR layer (HdrLayerPass):
// offscreen, against the opaque scene's depth, before the blended draws
// that the layer is composited among
constexpr uint8_t HDR_LAYER = 147;

// After the opaque scene: water reads its depth and colour
constexpr uint8_t WATER_PASS = 148;
// A planet's fog over the scene, before its clouds
constexpr uint8_t FOG = 149;

// Clouds: ray-marched and accumulated over frames (offscreen), then
// blended over the scene and its water
constexpr uint8_t CLOUDS = 150;
constexpr uint8_t CLOUD_TEMPORAL = 151;
constexpr uint8_t CLOUD_COMPOSITE = 152;
// Editor selection, grid and gizmos, on top of everything in the scene
constexpr uint8_t SCENE_OVERLAY = 153;

// What shows at a pixel (PickPass): its draws, then the copy read back (a
// view's blits run before its draws)
constexpr uint8_t PICK = 154;
constexpr uint8_t PICK_READ = 155;

// Editor windows dragged out of the main one, each its own swap chain
constexpr uint8_t UI_WINDOW_BASE = 156;
constexpr uint8_t UI_WINDOW_MAX = 253;

// miscellaneous
constexpr uint8_t UI = 254;
constexpr uint8_t COUNT = 255;

/// every pass that is rendered into scene_framebuffer_
inline constexpr std::array<uint8_t, 8> kSceneViews = {
    SCENE_SKYBOX,  SCENE_TERRAIN, WATER_PASS,      DEBUG_PASS,
    SCENE_FORWARD, FOG,           CLOUD_COMPOSITE, SCENE_OVERLAY};

}  // namespace ViewID