#ifndef PLANET_GENERATOR_H
#define PLANET_GENERATOR_H

#include <cstdint>
#include <string>
#include <vector>

#include "engine/ecs/components/height_fog_component.h"
#include "engine/ecs/components/sky_atmosphere_component.h"
#include "engine/ecs/components/volumetric_cloud_component.h"
#include "engine/ecs/components/event_schedule_component.h"
#include "engine/ecs/components/sky_weather_component.h"
#include "engine/ecs/components/weather_component.h"
#include "engine/pcg/generator_base.h"
#include "engine/pcg/stage.h"
#include "engine/pcg/procworld/herd_movement.h"
#include "engine/pcg/procworld/region_stamps.h"
#include "engine/pcg/procworld/terrain_look.h"
#include "engine/pcg/water/water_subsystem.h"
#include "engine/renderer/material/far_terrain_material.h"
#include "engine/renderer/material/sky_shell_material.h"
#include "engine/renderer/model/mesh_pool.h"
#include "world/planet_clouds.h"
#include "world/planet_sky.h"
#include "world/planet_weather_events.h"

namespace ProcWorld {

// The planet's grid: level L's cells are 32 << L metres wide

// The terrain's regions, out to the generation radius, from `grid` (the
// finest level) to coarsest_level, picked by `selection`
struct TerrainStage : PCG::Stage {
  enum class Selection {
    // A quadtree: a region splits into four finer ones when the viewer is
    // closer than split_distance times its width; each spot has one level
    Split,
    // Each streamed level loads the cells within its ladder reach; finer
    // ones hide the coarser cells they cover (the band set's cover share
    // and the masks' replaces-parent)
    Rings,
  };
  Selection selection = Selection::Split;
  int coarsest_level = 5;
  float split_distance = 2.0f;
  // A .levelladder asset (Rings' reach per level) and a .levelbands asset
  // (which levels stream by the viewer's altitude or distance), both
  // project-relative. No bands: every level from grid to coarsest_level
  // streams
  std::string ladder;
  std::string bands;
  // Rings: the walk for the wanted regions starts from the finest level with
  // at most this many cells across a face, so it passes over the planet
  // beyond the rings in a few large cells
  int walk_root_cells = 4;
  // How far a cell's ground may lie from its centre, in its grid widths,
  // where the grid's width undercounts it on the sphere (cells coarser than
  // the streamed ones, a square reach's corner cells): too small, regions
  // at the reach's edge are missed; larger, the walk visits more cells
  float cell_margin = 1.5f;
  // The regions' meshes share the renderer's buffers, in pages this big
  MeshPool::Settings buffers;
};

// Shapes added to or carved from the terrain's voxels where its scatter puts
// them (boulders, arches, pits), on each region of `grid` or finer (those
// big enough for its voxels, StampScatter::min_voxels); the region's mesh,
// navmesh, creatures and objects are made from the stamped voxels. Regions
// coarser than the grid show the plain ground
struct StampStage : PCG::Stage {
  StampScatter scatter;
};

// Object kinds (.object assets, project-relative) placed after the region
// content's own, each by the cells of its placement size and as far as it
// draws (its fade end), within the generation radius
struct ObjectStage : PCG::Stage {
  std::vector<std::string> assets;
};

// The herds: an entity per creature, from the cells of `grid` over the
// terrain regions that fine or finer
struct HerdStage : PCG::Stage {
  // How the creatures roam and animate; edits apply from the next frame
  HerdSettings creatures;
};

// The sea's surface (planets whose terrain has a sea level), at the radius
// plus the sea level; its waves come from the planet content
struct SeaStage : PCG::Stage {
  Water::SurfaceSettings water;
  // Texels across each cube face of the ground grid its tiles are culled by
  // (the planet's ground heights, made on a worker when the sea is)
  int ground_grid = 256;
};

// The planet whole from far (FarTerrainMaterial), on a sphere of `segments`
// round its equator. The reference game draws a cap facing the viewer of
// 10100 vertices; 128 gives a whole sphere about as fine on the side seen
struct FarTerrainStage : PCG::Stage {
  int segments = 128;
  // Texture assets, project-relative: the far tile's normal map (RG slope,
  // A roughness) and a noise map (RG slope, A off the roughness), the
  // game's VALUENOISE2D.NORMAL. None: left out
  std::string normal_map;
  std::string noise_map;
  // How it shades; the planet sets its radius, liquid level and colour,
  // height scale and land roughness (its terrain look's)
  FarTerrainMaterialData look;
};

// The planet's sky from far, as the reference game draws it from space: a
// shell of clouds (CloudShellMaterial) and one of scattered light
// (AtmosphereShellMaterial) on spheres of `segments`, drawn at any distance
// and shown as the viewer rises. The planet sets their radius and, from its
// content's clouds, the cloud layers and cover, stepped on the world clock
// as the game steps them; the rest is these settings
struct FarSkyStage : PCG::Stage {
  int segments = 128;
  bool clouds = true;
  bool atmosphere = true;
  // The shells count their heights from the planet's radius (the game's)
  // or, on, from its sea level: for planets whose sea stands high over their
  // radius (small ones), where the shells would sit under the land
  bool shells_from_sea = false;
  // How much the volumetric cloud layer's cover is the cloud map's, read as
  // the shell reads it, so the layer's clouds stand where the shell's are:
  // 0 the layer's own weather noise (the game's), 1 the map's alone
  float layer_weather = 0.0f;
  // Texture assets: the cloud map (red) and its normal map (red and green)
  std::string cloud_map;
  std::string cloud_normal_map;
  // The game's: covers up to 0.8, smoothed over 10 s (cover), 4 s (ratio)
  // and 0.8 s (event)
  Worldgen::CloudCoverRules cover_rules{0.8f, 0.8f, 10.0f, 4.0f, 0.8f};
  CloudShellMaterialData cloud;
  AtmosphereShellMaterialData air;
  // Each shell's fade band the Sky stage's transition band; off, its own
  bool cloud_follows_transition = true;
  bool air_follows_transition = true;
  // The planet content's haze fade band, when it has one, as the air's fog
  // fade height and length (the reference game's: its size class's sky
  // height and blend length)
  bool content_fog_fade = true;
  // The sky's colours over the day, as the reference game blends them: day
  // toward dusk and night by how low the sun stands for the viewer, back to
  // day with height (from 10 km up, day). When on, they and `shading` set
  // the atmosphere shell's sky, horizon and sun colours and its scattering;
  // off, `air`'s are used as they are. The defaults are the game's generic
  // sets (sRGB)
  bool sky_colours = true;
  // The planet content's sky colour sets as its sky pick chose them, where
  // the content lists them, in place of day, dusk and night
  bool content_sky_sets = true;
  Worldgen::SkyColours day{
      {0.274f, 0.426f, 0.582f, 1}, {0.248f, 0.501f, 0.7f, 1},
      {0.365f, 0.455f, 0.604f, 1}, {0.925f, 0.965f, 0.973f, 1},
      {0.772f, 0.892f, 0.953f, 1}, {1.0f, 1.0f, 0.904f, 1},
      {1, 1, 1, 1},                {0.576f, 0.812f, 0.996f, 1},
      {0.745f, 0.863f, 0.925f, 1}, {0.408f, 0.655f, 0.918f, 1},
      {0.996f, 1.0f, 0.83f, 1}};
  Worldgen::SkyColours dusk{
      {0.062f, 0.219f, 0.396f, 1}, {0.029f, 0.243f, 0.483f, 1},
      {0.35f, 0.322f, 0.191f, 1},  {0.987f, 0.767f, 0.681f, 1},
      {1.0f, 0.726f, 0.627f, 1},   {0.943f, 0.579f, 0.452f, 1},
      {1, 1, 1, 1},                {0.682f, 0.583f, 0.538f, 1},
      {1.0f, 0.639f, 0.44f, 1},    {0.612f, 0.78f, 0.977f, 1},
      {0.995f, 0.191f, 0.038f, 1}, {2, 1, 1}};
  Worldgen::SkyColours night{
      {0.02f, 0.031f, 0.133f, 1},  {0.114f, 0.157f, 0.29f, 1},
      {0.016f, 0.063f, 0.102f, 1}, {0.207f, 0.207f, 0.207f, 1},
      {0.019f, 0.024f, 0.147f, 1}, {0.275f, 0.537f, 1.0f, 1},
      {1, 1, 1, 1},                {0.059f, 0.129f, 0.176f, 0.1f},
      {0.059f, 0.129f, 0.176f, 1}, {0.133f, 0.426f, 0.77f, 1},
      {0, 0, 0, 1}};
  Worldgen::SkyShading shading{0.3191f, 0.0f, 1.0f,   1.2f,  1.5549f, 1.0f,
                               0.25f,   0.2258f, 10.0f, 12.0f, 0.1f,  4.0f};
  // A weather type with its own shading replaces `shading`, as the reference
  // game's do
  bool weather_shading = true;
  // The planet content's weather colours: in extreme weather its weather
  // type's, and a weather event's kind's in by the event's strength, as the
  // reference game's do
  bool weather_colours = true;
  Worldgen::SkyBlendRules blend;
  // The night varied per planet and viewer, as the reference game does:
  // toward `dark` near local midnight and by the seed's draw, both times
  // darkness_variation (the biome's: 0.2 to 1 in the game), and the upper sky
  // toward the hue of the content's first palette colour (`night_hue`
  // without content). The defaults are the game's
  bool night_variation = true;
  Worldgen::SkyColours dark{
      {0.009854f, 0.01875f, 0.1013f, 1}, {0.0473f, 0.08495f, 0.2014f, 1},
      {0.03752f, 0.094f, 0.1409f, 1},    {0.207f, 0.207f, 0.207f, 1},
      {0.019f, 0.024f, 0.147f, 1},       {0.03892f, 0.1212f, 0.2666f, 1},
      {1, 1, 1, 1},                      {0.03244f, 0.1098f, 0.1618f, 0.1f},
      {0.059f, 0.129f, 0.176f, 1},       {0.0368f, 0.1543f, 0.2922f, 1},
      {0, 0, 0, 1}};
  float darkness_variation = 1.0f;
  Worldgen::Colour night_hue{0.133f, 0.426f, 0.77f, 1};
  Worldgen::NightVariationRules night_rules;
  // Seen from high up (the blend's height fade), the sky colour toward the
  // day sky's hue at the rules' saturation and value and the light toward
  // `system_light`, as the reference game does. The defaults are the game's
  bool height_fade = true;
  Worldgen::HeightFadeRules height_fade_rules;
  Worldgen::Colour system_light{1, 1, 1, 1};
};

// The planet's weather: a Weather entity following an event schedule
// beside it (EventScheduleComponent, its options the Weather's kinds), from
// the planet's seed. Off: both turned off
struct WeatherStage : PCG::Stage {
  // The planet content's schedule and kinds (their weights and intensities),
  // where it has them (none: no events); off, `schedule`
  bool content_schedule = true;
  // Its seed is the planet's
  EventScheduleComponent schedule;
  // The kinds' names by id (the content's kinds: 1 to n; `schedule`'s: its
  // options' ids); none: "Kind n"
  std::vector<WeatherKind> kinds;
};

// The planet's sky: a Sky Atmosphere and a Volumetric Cloud layer round its
// centre, on an entity of their own. The planet sets their ground radius and,
// when its content has any and content_cover is on, the cloud cover (and
// with content_cloud_layer, the cloud layer's heights; with
// content_space_fog_heights, its fog layers' that follow the replacing one;
// with content_space_fade, the atmosphere's space fade from its haze's fade
// band);
// the rest is these settings, applied as they are edited
struct SkyStage : PCG::Stage {
  bool content_cover = true;
  bool content_cloud_layer = true;
  bool content_space_fog_heights = true;
  bool content_space_fade = true;
  // Earth's air (UE's defaults) 20 times thinner, scattering 20 times
  // stronger: Earth's sky from the ground, over a small planet; coloured by
  // the planet's graded colours (the reference game's)
  SkyAtmosphereComponent atmosphere = [] {
    SkyAtmosphereComponent air;
    air.graded_ = 1.0f;
    air.atmosphere_height_ = 3000.0f;
    air.rayleigh_scale_height_ = 400.0f;
    air.mie_scale_height_ = 60.0f;
    air.rayleigh_scattering_scale_ *= 20.0f;
    air.mie_scattering_scale_ *= 20.0f;
    air.mie_absorption_scale_ *= 20.0f;
    return air;
  }();
  // The reference game's layer (set by its renderer, the same on any
  // planet): 600 m up, 676 m thick, noise tiles of 1275 m and 127.5 m, a
  // representative height profile and tracing distance. Its extinction
  // peaks at 0.5 per metre; a little lower here for softer clouds. Its
  // light keeps exp(-0.1 * depth) through the cloud: the occlusion of the
  // multiple scattering octaves
  // TODO: above the terrain's highest point once the terrain settings give
  // it; its 16 height profiles picked by the weather
  VolumetricCloudComponent clouds = [] {
    VolumetricCloudComponent layer;
    layer.height_profile_ = glm::vec4(0.03f, 0.35f, 0.4f, 0.6f);
    layer.phase_g_ = 0.9f;
    layer.phase_g2_ = -0.3f;
    layer.multi_scattering_occlusion_ = 0.1f;
    layer.layer_bottom_altitude_ = 600.0f;
    layer.layer_height_ = 676.0f;
    layer.shape_scale_ = 1275.0f;
    layer.detail_scale_ = 127.5f;
    layer.density_ = 0.3f;
    layer.tracing_max_distance_ = 11165.0f;
    layer.wind_ = glm::vec3(1.0f, 0.0f, 0.3f);
    // Gone from 3500 m up (its own band, used when it doesn't follow the
    // transition)
    layer.fade_altitude_ = 2000.0f;
    layer.fade_length_ = 1500.0f;
    return layer;
  }();
  // The planet radius the clouds' lengths are given for: each planet scales
  // them by its radius over this, so a small planet gets the same layer in
  // proportion (the fog and the far shells' heights too). 0: as given on any planet (the reference game's, whose
  // smallest planets are 64512 m)
  float cloud_reference_radius = 0.0f;
  // The least gap between the ground and a scaled layer's bottom (m); the
  // layer is scaled up to keep it, so it never sits on the terrain
  float cloud_min_gap = 150.0f;
  // The band the sky hands over from near to far over as the viewer rises
  // (m over the ground, scaled with the clouds): the volumetric layer fades
  // out over it, and the Far Sky stage's cloud shell fades in and its
  // atmosphere shell narrows over it (the reference game's one transition
  // distance for all three, 2000 m + 1500 m). Each follows it unless
  // unhooked, then takes its own band. 0 length: the layer never fades,
  // the shells never show
  float transition_altitude = 2000.0f;
  float transition_length = 1500.0f;
  bool layer_follows_transition = true;

  // From the far sky's blended colours (its sky_colours on), as the
  // reference game lights its planets: the layer's ambient from the cloud
  // colours (CloudAmbient) times cloud_ambient_scale (the game's layer
  // takes half its cloud colour against a light of 7), blended between them
  // by the planet's cloud cover with cloud_ambient_from_cover (the game's,
  // 0x1402ad9d0 from planet +0xd910c), else by cloud_ambient_factor (1: the
  // first cloud colour)
  bool cloud_colours = true;
  Worldgen::CloudAmbientRules cloud_ambient;
  float cloud_ambient_scale = 0.5f / 7.0f;
  bool cloud_ambient_from_cover = true;
  float cloud_ambient_factor = 1.0f;
  // The blended light colour as the sky's sun tint (linear, as the game's)
  bool light_colour = true;
  // A fog round the planet (HeightFogComponent). With fog_colours and the
  // far sky's blended colours, its colours and densities are the game's:
  // the weather type's fogs (the content's; none: `fog`'s own) toward the
  // storm's by a weather event's strength, colours from the blend and the
  // far colour the sky's horizon (only the colours without the content's
  // fogs). Its sea level is the planet's. With a cloud_reference_radius
  // it scales as the clouds do (ScaledFog); its sphere stays a share of the
  // radius; seen from space it turns into its replacing layer (added when
  // missing), the content's haze for the planet's size class (none: the
  // layer's own) in its horizon colour
  bool fog = true;
  bool fog_colours = true;
  HeightFogComponent fog_settings;
  // The sky follows the planet's Weather (a Weather entity its weather
  // event schedule drives, on planets with one; its kinds the content's, by
  // index): a Sky Weather component on the sky, its colours per kind
  // sky_weather_settings's (its link is set to the planet's Weather)
  bool sky_weather = true;
  SkyWeatherComponent sky_weather_settings;
};

// The index among the content's `count` kinds of the planet's weather
// option with id `option` (the content's kinds take ids 1 to n); -1: an
// option of the planet's or stage's own
int ContentKindIndex(uint32_t option, size_t count);

// What ScaledClouds scales `clouds` by on a planet of `radius`: radius /
// reference, or up to keep min_gap under the bottom; 1 for reference 0
float CloudScale(const VolumetricCloudComponent& clouds, float radius,
                 float reference, float min_gap);

// `clouds` for a planet of `radius`: altitudes, thickness, fade, noise
// scales, wind and tracing distance scaled by CloudScale, the density by the
// inverse, so the layer's optical depth stays. Unchanged for reference 0
VolumetricCloudComponent ScaledClouds(const VolumetricCloudComponent& clouds,
                                      float radius, float reference,
                                      float min_gap);

// A far shell's fade band (x: altitude, y: length) from a band scaled by
// `scale` (CloudScale); a 0 length, a layer that never fades, never shows
// the shell
glm::vec2 ShellBand(float altitude, float length, float scale);

// `fog` scaled as the clouds are (`scale`: CloudScale): its height band
// and fade heights times it, its densities over it, so it thickens over the
// same share of the scaled layer
HeightFogComponent ScaledFog(const HeightFogComponent& fog, float scale);

// A worldgen fog layer as the fog's
FogLayer ToFogLayer(const Worldgen::FogLayer& from);

// A volume's worldgen planet: regions of its content (JSON, project-relative)
// load around the viewers, finer the closer they are, and its stages make
// them into terrain, buildings, objects, herds, a sea and a sky. The
// planet's centre is the volume entity
class PlanetGenerator : public PCG::Generator {
public:
  PCG::GeneratorType GetType() const override {
    return PCG::GeneratorType::Planet;
  }
  std::string GetDisplayName() const override { return "Planet"; }
  std::unique_ptr<PCG::Generator> Clone() const override {
    return std::make_unique<PlanetGenerator>(*this);
  }
  PCG::Stage* GetStage(const std::string& name) override {
    if (name == "terrain")
      return &terrain;
    if (name == "buildings")
      return &buildings;
    if (name == "objects")
      return &objects;
    if (name == "stamps")
      return &stamps;
    if (name == "herds")
      return &herds;
    if (name == "sea")
      return &sea;
    if (name == "weather")
      return &weather;
    if (name == "sky")
      return &sky;
    if (name == "far_terrain")
      return &far_terrain;
    if (name == "far_sky")
      return &far_sky;
    return nullptr;
  }

  std::string content_path;
  // Its stages. The names are the user's; grids and radii as each says
  TerrainStage terrain{{PCG::StageType::Surface, "Terrain", true, 0, 8192.0f}};
  // Buildings, on the terrain's regions of `grid` or finer
  PCG::Stage buildings{PCG::StageType::InstanceSpawner, "Buildings", true, 9,
                       0.0f};
  ObjectStage objects{{PCG::StageType::InstanceSpawner, "Objects"}};
  // Off until asked for: it changes the ground
  StampStage stamps{{PCG::StageType::Surface, "Stamps", false, 5}};
  // The game's herd level: 1
  HerdStage herds{{PCG::StageType::EntitySpawner, "Creatures", true, 1}};
  SeaStage sea{{PCG::StageType::Surface, "Sea"}};
  WeatherStage weather{{PCG::StageType::EntitySpawner, "Weather"}};
  SkyStage sky{{PCG::StageType::EntitySpawner, "Sky"}};
  // The planet whole, as the reference game draws it from space: a sphere
  // 1 m under its radius (FarTerrainMaterial: tile 1 and the height cube's
  // sea), drawn at any distance, under the regions near the viewer. With
  // it on, the planet needs no HLOD stand-in
  FarTerrainStage far_terrain{{PCG::StageType::EntitySpawner, "Far Terrain"}};
  FarSkyStage far_sky{{PCG::StageType::EntitySpawner, "Far Sky"}};
  // Regions building at once on worker threads, nearest first; 0: one per
  // core but one
  int worker_jobs = 0;
  // Regions' meshes made on the worker threads with the rest of the region;
  // off, on the main thread as each region is made
  bool worker_meshing = true;
  // Seconds its regions' terrain, buildings, objects and creatures take to
  // fade in as they load and out as they unload (FadeComponent); 0: at once
  float fade_time = 0.5f;
  // The terrain's tile colours and material settings
  TerrainMaterialData look = DefaultTerrainLook();
  // The planet itself, optional: worldgen planet content (JSON,
  // project-relative) built from the seed, as the given biome and subtype.
  // Its terrain settings (when it has terrain types) replace the region
  // content's, its radius (when it has a size table) the content's radius,
  // and the tile colours it gives replace the look's
  std::string planet_path;
  uint64_t seed = 1;
  int biome = 0;
  int subtype = 0;
  int size = 0;  // the size class
  // The planet content's atmosphere variant it takes (fogs and haze; the
  // reference game's prime planets); -1: the content's own
  int atmosphere_variant = -1;
  // The planet content's terrain rules variant it takes (the reference
  // game's prime and special-system planets); -1: the content's own
  int terrain_variant = -1;
  // Testing: the water acts as though a weather event is under way
  bool force_weather_event = false;

  // State, written by ProcWorld::Subsystem
  std::string error;
  size_t loaded_regions = 0;
  // Edits in the loaded object cells whose objects the rules no longer place
  // there (see PCG::ApplyEdits)
  size_t orphan_edits = 0;
  size_t queued_regions = 0;
  size_t building_regions = 0;
  int planet_tile_colours = 0;  // tiles coloured by the planet
  bool planet_terrain = false;  // the terrain is the planet's
  float planet_radius = 0.0f;   // from the size class; 0: the content's
  // The weather event at the world clock, from the planet's schedule
  // TODO: the renderer draws the event from these (fog, particles, sky,
  // sound), within a frame budget
  bool weather_events = false;         // the planet has a schedule
  bool weather_event = false;          // one is under way: warning to end
  bool weather_event_warning = false;  // between its warning and its start
  int weather_event_kind = -1;         // -1: none under way, or no kinds
  uint32_t weather_event_option = 0;   // its option's id; 0: none
  float weather_event_intensity = 0.0f;
  // 0 clear to 1 full: rising from its start, falling from its fade
  float weather_event_strength = 0.0f;
  // Seconds to the event's next stage, else to the next event; -1: none
  double weather_event_change = -1.0;
  // The water's state (an index into the planet content's water states) at
  // the world clock, and the one it blends from; -1: the planet content has
  // none
  int water_state = -1;
  int water_state_from = -1;
  float water_blend = 1.0f;  // 0: all `water_state_from`, 1: all `water_state`
};

}  // namespace ProcWorld

#endif  // PLANET_GENERATOR_H
