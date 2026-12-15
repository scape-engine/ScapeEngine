#ifndef PROCWORLD_H
#define PROCWORLD_H

#include <deque>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <glm/glm.hpp>
#include <memory>
#include <optional>
#include <unordered_map>

#include "engine/content/image_data.h"
#include "engine/ecs/world.h"
#include "engine/math/cube_height_grid.h"
#include "engine/paging/cell_jobs.h"
#include "engine/paging/level_bands.h"
#include "engine/pcg/edit_layer.h"
#include "engine/renderer/material/far_terrain_material.h"
#include "engine/renderer/material/sky_shell_material.h"
#include "engine/renderer/material/material_registry.h"
#include "engine/renderer/material/terrain_material.h"
#include "engine/renderer/model/mesh.h"

#include "api/procedural_texture.h"
#include "water/water_waves.h"
#include "world/planet_clouds.h"
#include "world/planet_sky.h"
#include "world/planet_water.h"
#include "world/planet_weather_events.h"
#include "api/region.h"
#include "engine/pcg/procworld/instancing/building_library.h"
#include "engine/pcg/procworld/instancing/region_instancer.h"

namespace ProcWorld {

class RegionGenerator;
class PlanetGenerator;
struct TerrainStage;

// Builds worldgen terrain for the volumes whose generator is a
// RegionGenerator (one region) or a PlanetGenerator (regions around the
// viewer): terrain and objects become child entities of the volume entity
class Subsystem {
public:
  Subsystem() = default;
  ~Subsystem() = default;

  void Init();
  void Shutdown();

  // Rebuilds the dirty volumes and loads planet regions around the viewer.
  // Called from PCGEngine::ProcessQueued()
  void Update();

  // Content paths and object sources are relative to it
  void SetRoot(const std::filesystem::path& root) { root_ = root; }
  const std::filesystem::path& Root() const { return root_; }

  // Where a hand-placed object goes in a planet volume's edits (an
  // InstanceAddition): the stage and cell its placement size places it in,
  // and its matrix relative to that cell's region, upright on the planet
  struct CellPoint {
    std::string stage;
    uint64_t cell = 0;
    PCG::PointMatrix matrix{};
  };
  // `object`: an .object asset, relative to Root(); `point`: in the world.
  // nullopt: the volume isn't a loaded planet, or the object can't load or
  // has no placement size of a level
  std::optional<CellPoint> Placement(Entity volume, const std::string& object,
                                     const glm::vec3& point) const;

private:
  struct LoadedRegion {
    Entity entity = entt::null;
    std::unique_ptr<Mesh> terrain_mesh;
    // Its buildings as placed, when it has them (by its level and reach),
    // the entities made of them and the edits whose building isn't there
    bool has_buildings = false;
    std::vector<Worldgen::RegionBuilding> buildings;
    glm::vec3 origin{0.0f};
    std::vector<Entity> building_entities;
    size_t orphan_edits = 0;
    // Hidden under finer regions that cover it (Rings selection)
    bool covered = false;
  };
  // A region built on a worker, with its buildings' pieces
  struct RegionBuild {
    Worldgen::Region region;
    RegionInstancer::BuildingPieces pieces;
    // Its procmodel objects' (and creatures') instances, generated on the
    // worker so the main thread only makes their entities
    RegionInstancer::ObjectModels objects;
    // Its objects' seeds and keys, for an object cell; empty:
    // RegionInstancer::Tags'
    RegionInstancer::ObjectTags tags;
    // Its terrain meshed on the worker (planet regions)
    std::optional<RegionMeshData> mesh;
    // The edits it was built with, and those whose objects the rules no
    // longer place there
    std::optional<PCG::CellEdits> edits;
    size_t orphan_edits = 0;
    // Whether it gathered buildings, and the edit layer they were gathered
    // with
    bool has_buildings = false;
    std::shared_ptr<const PCG::EditLayer> layer;
  };
  struct PlanetState {
    // Shared with the jobs building from it, so a reload leaves them intact
    std::shared_ptr<const Worldgen::RegionContent> content;
    std::unordered_map<uint64_t, LoadedRegion> regions;  // by cell key
    // Unloaded regions fading out: kept until their entity is gone, as it
    // draws their terrain mesh
    std::vector<LoadedRegion> leaving;
    Paging::CellJobs<RegionBuild> building;
    // Herds come from regions of the herd level and objects from regions of
    // their placement sizes, apart from the terrain (whose level changes
    // under them): the herds' content has no objects, the objects' no herds
    // and the terrain's neither
    std::shared_ptr<const Worldgen::RegionContent> herd_content;
    // A herd cell's entity and the edits whose creature isn't there
    struct HerdCell {
      Entity entity = entt::null;
      size_t orphan_edits = 0;
    };
    std::unordered_map<uint64_t, HerdCell> herds;  // by cell key
    // Cells made again for their edits, each kept until its new one is made
    std::unordered_map<uint64_t, Entity> old_herds;
    Paging::CellJobs<RegionBuild> herd_building;
    std::shared_ptr<const Worldgen::RegionContent> object_content;
    // The levels some object kind's size is, and how far from the viewer its
    // kinds draw (their farthest fade end; infinite: one has no limit)
    struct ObjectLevel {
      int level;
      float reach;
    };
    std::vector<ObjectLevel> object_levels;
    // An object cell's entity and the sphere round its objects' origins
    // (radius < 0: it has none)
    struct ObjectCell {
      Entity entity = entt::null;
      glm::vec3 centre{0.0f};
      float radius = -1.0f;
      size_t orphan_edits = 0;
    };
    std::unordered_map<uint64_t, ObjectCell> placements;  // by cell key
    // Cells made from older draw settings (ProcModel's DrawVersion), each
    // kept until its cell is made again
    std::unordered_map<uint64_t, ObjectCell> old_placements;
    uint64_t draw_version = 0;
    Paging::CellJobs<RegionBuild> placing;
    // Hand edits on the cells' objects (the "objects" stage's), as loaded
    std::shared_ptr<const PCG::EditLayer> edits;
    // The objects' content with the objects the edits name after its own:
    // the cells' objects are made from it. The edits' objects by name, as
    // indices into it
    std::shared_ptr<const Worldgen::RegionContent> instance_content;
    std::shared_ptr<const std::unordered_map<std::string, int>> edit_objects;
    // The procmodels of its objects and creatures, loaded with the content
    RegionInstancer::Archetypes archetypes;
    // Those the object cells generate instances of: a kind with an imposter
    // places only its variants
    RegionInstancer::Archetypes object_archetypes;
    // Loaded regions whose objects are still being made, a few per frame
    struct ObjectWork {
      Entity region = entt::null;
      std::shared_ptr<PointInstancer::Build> objects;
    };
    std::deque<ObjectWork> making;
    // Herd cells whose creatures are still being made; one replacing an old
    // cell stays hidden until it is done
    struct HerdWork {
      uint64_t key = 0;
      Entity entity = entt::null;
      std::shared_ptr<RegionInstancer::HerdBuild> herds;
      bool replacing = false;
    };
    std::deque<HerdWork> herd_making;
    // Regions whose buildings are still being made; those they replace
    // (LoadedRegion::building_entities) show until they are done
    struct BuildingWork {
      uint64_t key = 0;
      Entity region = entt::null;
      std::shared_ptr<PointInstancer::Build> build;
      std::vector<Entity> made;
      size_t orphan_edits = 0;
    };
    std::deque<BuildingWork> building_making;
    // The planet's tile colours (sRGB); alpha 0: the look's colour
    std::array<glm::vec4, TerrainMaterialData::tile_count> tile_colours{};
    // The planet's seed and palettes, for the models' procedural textures
    Worldgen::TextureInput textures;
    // Its building styles and structures; null: no buildings
    std::shared_ptr<BuildingLibrary> buildings;
    // How its water's state changes; null: no water states
    std::shared_ptr<const Worldgen::WaterStateRules> water_states;
    // Its sea (a Water::Subsystem surface) and the waves of its states; null
    // entity: no sea
    std::shared_ptr<const Worldgen::WaterWaveSettings> water_waves;
    Entity sea = entt::null;
    // The ground grid its sea culls its tiles by (GroundGrid), made on a
    // worker, then the volume's HeightGridComponent
    std::future<std::shared_ptr<Math::CubeHeightGrid>> ground_job;
    // Its sky (SkyStage), on the sphere of sky_radius; the content's cloud
    // cover, < 0: none. Null entity: no sky
    Entity sky = entt::null;
    // Its weather (WeatherComponent), following the event schedule on the
    // same entity (WeatherStage); null: no content loaded
    Entity weather = entt::null;
    float sky_radius = 0.0f;
    float sky_cover = -1.0f;
    // Its look from far, for its HLOD: its height cube (HeightCube), made on
    // a worker, then a registry cube texture, and the far terrain material
    // made from it and the terrain look it was made with
    std::future<Content::ImageData> height_cube_job;
    TextureId height_cube = INVALID_TEXTURE;
    FarTerrainMaterialData far_data;
    MaterialHandle far_material = INVALID_MATERIAL;
    MaterialHandle far_look = INVALID_MATERIAL;
    // The settings it was made with, and its normal and noise maps (and the
    // paths they were loaded from)
    FarTerrainMaterialData far_applied;
    TextureId far_normal_map = INVALID_TEXTURE;
    TextureId far_noise_map = INVALID_TEXTURE;
    std::string far_normal_map_path;
    std::string far_noise_map_path;
    // Its Far Terrain stage's sphere; null: not made yet
    Entity far_terrain = entt::null;
    // Its sky from far (the Far Sky stage): its content's clouds (none: no
    // cloud shell) and air, the cloud cover stepped each frame, the shells
    // and the materials, textures and data they were last made with
    std::optional<Worldgen::Clouds> clouds;
    bool atmosphere = false;
    // The hue the night's upper sky takes: the content's first palette
    // colour (none: the stage's)
    std::optional<Worldgen::Colour> night_hue;
    // Its weather type's own sky shading (none: the stage's)
    std::optional<Worldgen::SkyShading> weather_shading;
    // Its weather type's colours in extreme weather (none: not extreme, or
    // none given)
    std::optional<Worldgen::SkyColourModifiers> extreme_colours;
    // The cloud colours a weather event moves toward
    Worldgen::StormCloudColours storm_clouds;
    // Its weather type's fogs (none: none given) and whether its weather is
    // extreme
    std::optional<Worldgen::FogSets> fog_sets;
    bool extreme_weather = false;
    // Its size class's fog-to-haze hand-over (none: the fog settings' own)
    std::optional<Worldgen::HazeHandOver> haze;
    // Its picked sky colour sets (none: the far sky's own)
    std::optional<Worldgen::SkyColours> sky_day, sky_dusk, sky_night;
    // Its atmosphere's cloud layer heights (none: the sky's own)
    std::optional<Worldgen::CloudLayerHeights> cloud_layer;
    std::optional<Worldgen::FogLayerHeights> space_fog_heights;
    Worldgen::CloudCoverState cloud_cover;
    Entity cloud_shell = entt::null;
    Entity cloud_shade = entt::null;
    Entity atmosphere_shell = entt::null;
    MaterialHandle cloud_material = INVALID_MATERIAL;
    MaterialHandle shade_material = INVALID_MATERIAL;
    MaterialHandle atmosphere_material = INVALID_MATERIAL;
    CloudShellMaterialData cloud_data;
    AtmosphereShellMaterialData atmosphere_data;
    std::string cloud_map_path, cloud_normal_map_path;
    TextureId cloud_map = INVALID_TEXTURE;
    TextureId cloud_normal_map = INVALID_TEXTURE;
    // Its content's weather events: the schedule and kinds it was built
    // with (its Weather's event schedule takes them, by the Weather stage)
    Worldgen::WeatherEventSchedule weather_events = {.never = true};
    Worldgen::WeatherEventRules::KindList weather_event_kinds;
    uint64_t weather_seed = 0;
    // Whether it streams (its ActivationComponent's, true without one);
    // inactive, it keeps its content and its HLOD shows
    bool active = true;
    // Its regions have all been in since it activated: from then on old
    // regions stay until their new ones are made, so it has no gaps
    bool loaded = false;
    // Its level streaming: the Terrain stage's ladder and band set and the
    // bands' masks (by path), read again when their paths or
    // LevelBands::Revision change; the band that holds (-1: none), and how
    // many regions of each level were wanted last update (for the gates)
    LevelBands::Ladder ladder;
    LevelBands::BandSet bands;
    std::unordered_map<std::string, LevelBands::Mask> masks;
    std::string read_ladder, read_bands;
    uint64_t level_revision = UINT64_MAX;
    int band = -1;
    std::vector<int> wanted_per_level;
  };

  void Build(Entity volume, RegionGenerator& generator);
  // `edits`: hand edits on what it places; null: none
  void Stream(Entity volume, PlanetGenerator& generator, PlanetState& state,
              bool reload, std::shared_ptr<const PCG::EditLayer> edits);
  // The weather event at `now` (seconds on the world clock), from its
  // Weather's event schedule
  void Weather(PlanetGenerator& generator, PlanetState& state, double now);
  // Its HLOD's colour, when it takes the system's: its tile colours' mean
  void HlodColour(Entity volume, const PlanetState& state);
  // The water's state at `now`, blending into a new one; the sea's waves
  // move towards it
  void Water(PlanetGenerator& generator, const PlanetState& state, double now);
  // The mask of the band that holds for a viewer `nearest` from the
  // planet's centre (LevelBands), reading the stage's ladder, band set and
  // masks again when they changed; null: the stage has no band set. A set
  // with no band holding gives a mask that streams nothing
  const LevelBands::Mask* LevelMask(
      const TerrainStage& terrain, PlanetState& state, float nearest,
      float sea_level,
      const std::function<bool(const LevelBands::Gate&)>& holds) const;
  // Destroys the entities made from the volume but `keep`, and their meshes
  void Clear(Entity volume, const std::vector<Entity>& keep = {});
  // A planet turned on or off without loading it again: its content holds
  // either way, so only the sea and the streamed entities come and go, its
  // far terrain, sky and shells staying
  void SwitchActive(Entity volume, const PlanetGenerator& generator,
                    PlanetState& state);
  // Its sea, while it is active and has one (no-op when made); the ground
  // grid its tiles cull by made on a worker unless the volume has one
  void MakeSea(Entity volume, const PlanetGenerator& generator,
               PlanetState& state, const Worldgen::RegionContent& content);

  // A volume's terrain material, rebuilt when its look changes (the
  // volume's terrain then switches to the new one)
  struct TerrainLook {
    TerrainMaterialData data;
    MaterialHandle material = INVALID_MATERIAL;
    bgfx::TextureHandle tile_constants = BGFX_INVALID_HANDLE;
    TerrainTileImages images;  // reloaded only when the image paths change
    // or an image file does (TextureRegistry::Reloads)
    uint64_t reloads = 0;
  };
  MaterialHandle Look(Entity volume, const TerrainMaterialData& data);
  static void Release(TerrainLook& look);
  // Drops a planet's look from far: its material and height cube
  static void ReleaseFar(PlanetState& state);
  // Drops a planet's sky from far: its shells' materials and textures
  static void ReleaseFarSky(PlanetState& state);
  // Steps the planet's cloud cover and makes or updates its shells
  void FarSky(Entity volume, const PlanetGenerator& generator,
              PlanetState& state);
  // Makes the planet's far material once its height cube is in, again when
  // its terrain look changes
  void FarLook(Entity volume, const PlanetGenerator& generator,
               PlanetState& state);

  // The terrain mesh each region volume's terrain renders
  std::unordered_map<Entity, std::unique_ptr<Mesh>> meshes_;
  std::unordered_map<Entity, PlanetState> planets_;
  std::unordered_map<Entity, TerrainLook> looks_;
  std::filesystem::path root_;
};

}  // namespace ProcWorld

#endif  // PROCWORLD_H
