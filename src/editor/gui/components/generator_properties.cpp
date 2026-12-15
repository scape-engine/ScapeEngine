#include "generator_properties.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "editor/events.h"
#include "editor/gui/components/im_components.h"
#include "editor/gui/components/json_fields.h"
#include "editor/gui/components/inspectable_components.h"
#include "editor/gui/components/instance_edits.h"
#include "editor/gui/icons/asset_icons.h"
#include "editor/project/asset_templates.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/content/loaders/texture_array_loader.h"
#include "engine/core/item_id.h"
#include "engine/renderer/texture/texture_registry.h"
#include "engine/context/engine_context.h"
#include "engine/core/logger.h"
#include "engine/ecs/components/activation_component.h"
#include "engine/ecs/components/hlod_component.h"
#include "engine/ecs/components/procedural_instance_component.h"
#include "engine/ecs/components/transform_component.h"
#include "engine/ecs/components/volume_component.h"
#include "engine/ecs/world.h"
#include "engine/pcg/generator_profile.h"
#include "engine/pcg/generator_resource.h"
#include "engine/pcg/graph/generator_graph.h"
#include "engine/pcg/points/spawner_generator.h"
#include "engine/pcg/points/l_system_source.h"
#include "engine/pcg/points/part_grammar_source.h"
#include "engine/pcg/points/tile_solver_source.h"
#include "engine/pcg/procworld/generator_settings.h"
#include "engine/pcg/procworld/fleet_source.h"
#include "engine/pcg/procworld/planet_generator.h"
#include "engine/pcg/procworld/region_generator.h"
#include "engine/pcg/procworld/star_system_source.h"
#include "engine/pcg/stage.h"
#include "engine/scene/scene_serializer.h"

namespace GeneratorProperties {

// Marks the volumes using the generator for a rebuild, and the scene, which
// saves its settings, changed
static void _RequestRebuild(ResourceID id) {
  for (auto [entity, volume] : ECS::Main().View<VolumeComponent>().each()) {
    if (volume.generator_id == id)
      volume.dirty = true;
  }
  Runtime::Project().MarkSceneDirty();
}

// A path field, project-relative; true once one is entered
// A project file of a kind, picked or dropped from the asset browser
static const IMComponents::AssetKind kJson = {"JSON", ICON_FA_FILE_CODE,
                                              {".json"}};

static bool _Path(const char* label, std::string& path, const char* tooltip,
                  const IMComponents::AssetKind& kind = kJson) {
  return IMComponents::AssetField(
      label, path, kind,
      [&kind] { return Runtime::Project().Files(kind.extensions); },
      tooltip);
}

// The project's folders, project-relative
static std::vector<std::string> _Folders() {
  std::vector<std::string> folders;
  const std::filesystem::path root = Runtime::Project().AbsolutePath("");
  std::error_code error;
  for (auto it = std::filesystem::recursive_directory_iterator(root, error);
       it != std::filesystem::recursive_directory_iterator();
       it.increment(error)) {
    if (error)
      break;
    const std::string name = it->path().filename().string();
    if (!name.empty() && name[0] == '.') {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_directory())
      folders.push_back(
          std::filesystem::relative(it->path(), root).generic_string());
  }
  std::sort(folders.begin(), folders.end());
  return folders;
}

// A drawn material's blend and its order among the blended draws
static bool _Blend(Content::MaterialBlend& blend, int& order) {
  static const char* const kBlends[] = {"Opaque", "Mask", "Blend", "Additive",
                                        "Alpha Additive"};
  int index = static_cast<int>(blend);
  bool edited = IMComponents::Choice(
      "Blend", index, kBlends, 5,
      "Blend: mixed in by alpha; Additive: its colour added; Alpha Additive: "
      "its colour times alpha added");
  if (edited)
    blend = static_cast<Content::MaterialBlend>(index);
  edited |= IMComponents::Slider("Draw Order", order, -8, 8,
                                 "Blended draws go lowest first");
  return edited;
}

static bool _Seed(uint64_t& seed) {
  return IMComponents::Row("Seed", [&] {
    ImGui::InputScalar("##seed", ImGuiDataType_U64, &seed);
    return ImGui::IsItemDeactivatedAfterEdit();
  });
}

// What the last build gave, or its error
static void _Status(const std::string& error, const std::string& status) {
  if (!error.empty())
    IMComponents::Label(error, EditorColor::console_error);
  else
    IMComponents::Label(status, EditorColor::text_dim);
}

// Tile colours and material settings; they apply without a rebuild
static void _DrawTerrainLook(TerrainMaterialData& look) {
  if (!IMComponents::Foldout("Terrain Look"))
    return;
  IMComponents::Slider("Roughness", look.roughness, 0.04f, 1.0f);
  // Which look of a tile shows, from two noise samples
  if (IMComponents::Foldout("Tile Noise")) {
    glm::vec4& noise = look.tile_noise;
    IMComponents::Drag("First Frequency", noise.x, 0.001f, 0.0f, 10.0f,
                       "%.3f", "The first sample's, per metre");
    IMComponents::Drag("Second Frequency", noise.y, 0.001f, 0.0f, 10.0f,
                       "%.3f", "The second sample's, per metre");
    IMComponents::Drag("Second Weight", noise.z, 0.01f, 0.0f, 2.0f, "%.2f",
                       "How much the second sample counts");
    IMComponents::Drag("Offset", noise.w, 0.01f, -1.0f, 1.0f, "%.2f",
                       "Shifts the blend toward one look or the other");
  }
  static const IMComponents::AssetKind array_kind = {
      "Texture Array", ICON_FA_LAYER_GROUP,
      EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::TextureArray)};
  _Path("Tile Array", look.tile_array,
        "A texture array whose layer i is tile i's image, in place of each "
        "tile's own Image",
        array_kind);
  _Path("Normal Array", look.tile_normal_array,
        "A texture array whose layer i is tile i's normal image (red along "
        "the image's u, green along v); none or a missing layer: flat",
        array_kind);
  IMComponents::Drag("Tile Repeat", look.tile_repeat, 0.1f, 0.1f, 4096.0f,
                     "%.1f m", "Metres a tile image repeats over");
  {
    const auto any = [](const std::string& array,
                        const std::array<std::string,
                                         TerrainMaterialData::tile_count>&
                            images) {
      return !array.empty() ||
             std::any_of(images.begin(), images.end(),
                         [](const std::string& s) { return !s.empty(); });
    };
    const bool normals =
        any(look.tile_normal_array, look.tile_normal_images) ||
        (look.far_tiles &&
         any(look.tile_far_normal_array, look.tile_far_normal_images));
    IMComponents::BeginDisabledIf(
        !normals, "No normal images (Normal Array or a tile's Normal Image)");
    IMComponents::Drag("Normal Strength", look.normal_strength, 0.01f, 0.0f,
                       8.0f, "%.2f",
                       "How much the normal images tilt the surface");
    IMComponents::Input("Green Down", look.green_down,
                        "Green points down the image (DirectX's convention); "
                        "off: up (OpenGL's)");
    IMComponents::EndDisabledIf();
  }
  if (IMComponents::Foldout("Far Tiles")) {
    IMComponents::Input("Enabled", look.far_tiles,
                        "Far away other images show: the far arrays, or the "
                        "near ones repeating over Far Repeat");
    IMComponents::BeginDisabledIf(!look.far_tiles, "Far Tiles is off");
    _Path("Far Array", look.tile_far_array,
          "Layer i is tile i's far image, in place of each tile's own Far "
          "Image; none or a missing layer: the near one",
          array_kind);
    _Path("Far Normal Array", look.tile_far_normal_array,
          "Layer i is tile i's far normal image, in place of each tile's "
          "own Far Normal Image; none at all: the near normals",
          array_kind);
    IMComponents::Drag("Far Repeat", look.far_repeat, 0.1f, 0.1f, 4096.0f,
                       "%.1f m", "Metres a far image repeats over");
    IMComponents::DragRange("Fade", look.far_start, look.far_end, 0.5f, 0.0f,
                            100000.0f, "%.0f m",
                            "From the viewer: the far images fade in "
                            "between these distances");
    IMComponents::EndDisabledIf();
  }
  // Its layers, to name the tiles by (read again once it's saved)
  static std::string read_array;
  static uint64_t read_at = 0;
  static Content::TextureArray array;
  if (read_array != look.tile_array ||
      read_at != TextureRegistry::Instance().Reloads()) {
    read_array = look.tile_array;
    read_at = TextureRegistry::Instance().Reloads();
    array = {};
    std::string error;
    if (!look.tile_array.empty())
      Content::LoadTextureArray(
          Runtime::Project().AbsolutePath(look.tile_array), array, error);
  }
  for (int i = 0; i < TerrainMaterialData::tile_count; ++i) {
    ImGui::PushID(i);
    const std::string& shown =
        look.tile_array.empty()
            ? look.tile_images[i]
            : (size_t(i) < array.layers.size() ? array.layers[i]
                                               : std::string());
    const std::string title =
        "Tile " + std::to_string(i) +
        (shown.empty() ? std::string() : "  " + shown) + "###Tile";
    if (IMComponents::Foldout(title.c_str())) {
      IMComponents::ColorPicker(
          "Colour", look.tile_colours[i],
          "Tiles 0-15: groups of steep (even) and flat (odd)");
      static const IMComponents::AssetKind image = {
          "Image", ICON_FA_IMAGE,
          EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Texture)};
      IMComponents::BeginDisabledIf(
          !look.tile_array.empty(),
          "Tile Array: this tile's image is the array's layer of its number");
      _Path("Image", look.tile_images[i], "RGB colour, alpha height",
            image);
      IMComponents::EndDisabledIf();
      IMComponents::BeginDisabledIf(
          !look.tile_normal_array.empty(),
          "Normal Array: this tile's normal image is the array's layer");
      _Path("Normal Image", look.tile_normal_images[i],
            "Tangent-space normals: red along the image's u, green along v "
            "(see Green Down); none: flat",
            image);
      IMComponents::EndDisabledIf();
      IMComponents::BeginDisabledIf(!look.far_tiles, "Far Tiles is off");
      IMComponents::BeginDisabledIf(
          !look.tile_far_array.empty(),
          "Far Array: this tile's far image is the array's layer");
      _Path("Far Image", look.tile_far_images[i],
            "Shown far away (Far Tiles), RGB colour, alpha height; none: the "
            "Image",
            image);
      IMComponents::EndDisabledIf();
      IMComponents::BeginDisabledIf(
          !look.tile_far_normal_array.empty(),
          "Far Normal Array: this tile's far normal image is the array's "
          "layer");
      _Path("Far Normal Image", look.tile_far_normal_images[i],
            "Far away normals (Far Tiles); none: flat, or the near normals "
            "when no tile has one",
            image);
      IMComponents::EndDisabledIf();
      IMComponents::EndDisabledIf();
      IMComponents::Input("Height Offset", look.height_offset[i], 0.01f);
      IMComponents::Input("Height Scale", look.height_scale[i], 0.01f);
    }
    ImGui::PopID();
  }
}

//
//  REGION PROPERTIES
//
static void _DrawRegion(ResourceID id) {
  auto resource =
      EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
          id);
  if (!resource || !resource->Get() ||
      resource->GetGeneratorType() != PCG::GeneratorType::Region) {
    IMComponents::Label("The generator no longer exists", EditorColor::text_dim);
    return;
  }
  auto& region = static_cast<ProcWorld::RegionGenerator&>(*resource->Get());

  bool changed = false;
  changed |= _Path("Content", region.content_path,
                   "JSON region content, relative to the project");
  changed |= IMComponents::Row(
      "Cell",
      [&] {
        return ImGui::InputInt3("##cell", &region.cell.x,
                                ImGuiInputTextFlags_EnterReturnsTrue);
      },
      "Planet-space cell centre; zero: above the north pole");
  changed |= _Path("Planet", region.planet_path,
                   "JSON planet content, optional: its buildings");
  changed |= _Seed(region.seed);

  changed |= ImGui::Button("Regenerate");

  _DrawTerrainLook(region.look);

  _Status(region.error, std::to_string(region.vertex_count) + " vertices, " +
                            std::to_string(region.instance_count) +
                            " objects");

  if (changed)
    _RequestRebuild(id);
}

//
//  PLANET PROPERTIES
//

// A stage's settings: its common ones, then (while this returns true) its
// own. Only the stage `only` names draws; with `titled`, in a foldout
// titled by its name with its on/off checkbox (otherwise its section has
// them). `grid_tooltip` and `radius_tooltip` say what the grid and the
// radius mean for it (null: it has none). With `rebuild`, editing them
// regenerates the planet; turning it off never does (it keeps what it made,
// hidden)
static bool _BeginStage(PCG::Stage& stage, const char* id,
                        const std::string& only, bool titled,
                        const char* grid_tooltip, int grid_min, int grid_max,
                        const char* radius_tooltip, bool rebuild,
                        bool& changed) {
  if (only != id)
    return false;
  if (titled) {
    const std::string title =
        (stage.name.empty() ? std::string("Unnamed") : stage.name) + "###" +
        id;
    if (!IMComponents::Foldout(title.c_str(), &stage.enabled))
      return false;
  }
  ImGui::PushID(id);
  bool edited = false;
  IMComponents::InputText("Name", stage.name, "",
                          "Shown in the stage list and in its entities' path");
  if (grid_tooltip)
    edited |= IMComponents::Slider("Grid", stage.grid, grid_min, grid_max,
                                   grid_tooltip);
  if (radius_tooltip)
    edited |= IMComponents::Drag("Generation Radius", stage.generation_radius,
                                 16.0f, 0.0f, 1.0e6f, "%.0f m", radius_tooltip);
  ImGui::PopID();
  if (rebuild)
    changed |= edited;
  return true;
}

// The entity the planet's stage `stage` made (its sky, its far terrain), the
// first found; null without one
// The name the Weather stage gives the kind with `id`, added when missing
static std::string& _KindName(ProcWorld::WeatherStage& weather, uint32_t id) {
  for (WeatherKind& kind : weather.kinds)
    if (kind.id_ == id)
      return kind.name_;
  weather.kinds.push_back({.id_ = id});
  return weather.kinds.back().name_;
}

static Entity _StageEntity(const ProcWorld::PlanetGenerator& planet,
                           const char* stage) {
  auto& ecs = ECS::Main();
  auto& resources = EngineContext::resourceManager();
  for (auto [volume, component] : ecs.View<VolumeComponent>().each()) {
    auto resource =
        resources.GetResourceAs<PCG::GeneratorResource>(component.generator_id);
    if (!resource || resource->Get() != &planet)
      continue;
    for (const Entity child : ecs.Get<TransformComponent>(volume).children_)
      if (const auto* instance =
              ecs.Reg().try_get<ProceduralInstanceComponent>(child);
          instance && instance->stage_ == stage)
        return child;
  }
  return entt::null;
}

// The planet's stage `only` names (its name in the settings); `titled`: in
// a foldout
static void _DrawStage(ProcWorld::PlanetGenerator& planet,
                       const std::string& only, bool titled, bool& changed) {
  // Loading settings apply from the next frame, no rebuild needed
  ProcWorld::TerrainStage& terrain = planet.terrain;
  if (_BeginStage(terrain, "terrain", only, titled, "The finest level", 0, 5,
                  "Regions farther are not loaded; 0: no limit", false,
                  changed)) {
    IMComponents::Slider("Coarsest Level", terrain.coarsest_level,
                         terrain.grid, 9);
    static const char* const selections[] = {"Split", "Rings"};
    int selection = static_cast<int>(terrain.selection);
    if (IMComponents::Choice(
            "Selection", selection, selections, 2,
            "Split: a quadtree, one level per spot, finer near the viewer. "
            "Rings: each streamed level loads the cells within its ladder "
            "reach; finer ones hide the coarser cells they cover"))
      terrain.selection =
          static_cast<ProcWorld::TerrainStage::Selection>(selection);
    const bool rings =
        terrain.selection == ProcWorld::TerrainStage::Selection::Rings;
    IMComponents::BeginDisabledIf(rings, "Split selection");
    IMComponents::Slider("Split Distance", terrain.split_distance, 0.5f, 8.0f,
                         "%.2f",
                         "A region splits when nearer than this many widths");
    IMComponents::EndDisabledIf();
    static const IMComponents::AssetKind ladder = {
        "Level Ladder", ICON_FA_STAIRS, {".levelladder"}};
    static const IMComponents::AssetKind bands = {
        "Level Bands", ICON_FA_LAYER_GROUP, {".levelbands"}};
    IMComponents::BeginDisabledIf(!rings, "Rings selection");
    IMComponents::AssetField(
        "Ladder", terrain.ladder, ladder,
        [] { return Runtime::Project().Files(ladder.extensions); },
        "How far each level loads round the viewer");
    IMComponents::EndDisabledIf();
    if (rings && terrain.ladder.empty())
      IMComponents::HelpBox("Rings selection needs a ladder: no level loads",
                            IMComponents::Message::Warning);
    IMComponents::AssetField(
        "Bands", terrain.bands, bands,
        [] { return Runtime::Project().Files(bands.extensions); },
        "Which levels stream by the viewer's altitude or distance; none: "
        "every level from the finest to the coarsest");
    IMComponents::BeginDisabledIf(!rings, "Rings selection");
    IMComponents::Slider(
        "Walk Root Cells", terrain.walk_root_cells, 1, 64,
        "The search for wanted regions starts from the finest level with at "
        "most this many cells across a face: fewer, it passes over more of "
        "the planet at once");
    IMComponents::Drag(
        "Cell Margin", terrain.cell_margin, 0.01f, 1.0f, 4.0f, "%.2f",
        "How far a cell's ground may lie from its centre, in grid widths, "
        "where the grid undercounts it on the sphere: too small, regions at "
        "the reach's edge are missed; larger, the search visits more cells");
    IMComponents::EndDisabledIf();
    // The assets' own editors: they save their files, and the planets read
    // them again
    for (const std::string* path : {&terrain.ladder, &terrain.bands})
      if (!path->empty() &&
          IMComponents::Foldout((*path + "###LevelAsset" +
                                 std::to_string(path == &terrain.bands))
                                    .c_str())) {
        if (auto asset = Runtime::Project().Assets().Find(*path))
          asset->DrawInspectorUI();
        else
          IMComponents::Label("Not an asset of the project",
                              EditorColor::text_dim);
      }
    // The regions' meshes share pages of vertex and index buffers (bgfx has
    // a few thousand buffers in all); new sizes apply to regions loaded next
    const auto page_size = [](const char* label, uint32_t& value,
                              const char* tooltip) {
      IMComponents::Row(
          label,
          [&] {
            uint32_t edited = value;
            ImGui::InputScalar("##page", ImGuiDataType_U32, &edited);
            if (ImGui::IsItemDeactivatedAfterEdit() && edited > 0)
              value = edited;
            return false;
          },
          tooltip);
    };
    page_size("Page Vertices", terrain.buffers.page_vertices,
              "Vertices in each shared buffer page: bigger takes fewer of "
              "bgfx's buffers, smaller leaves less unused. A region bigger "
              "than a page gets buffers of its own");
    page_size("Page Indices", terrain.buffers.page_indices,
              "Indices in each shared buffer page");
    IMComponents::IndicatorLabel(
        "Pages", static_cast<uint32_t>(MeshPool::Instance().PageCount()),
        "in use, every planet");
  }

  _BeginStage(planet.buildings, "buildings", only, titled,
              "Placed on the terrain's regions of this level or finer", 0, 9,
              "Only on regions this near; 0: as far as the terrain", true,
              changed);

  if (_BeginStage(planet.objects, "objects", only, titled, nullptr, 0, 0,
                  "No kind places farther; 0: each as far as it draws", false,
                  changed)) {
    // Each kind's own editor: it saves the file and rebuilds the planets
    int remove = -1;
    for (size_t i = 0; i < planet.objects.assets.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::SmallButton("Remove"))
        remove = static_cast<int>(i);
      ImGui::SameLine();
      if (IMComponents::Foldout(
              (planet.objects.assets[i] + "###Object").c_str())) {
        if (auto asset =
                Runtime::Project().Assets().Find(planet.objects.assets[i]))
          asset->DrawInspectorUI();
        else
          IMComponents::Label("Not an asset of the project",
                              EditorColor::text_dim);
      }
      ImGui::PopID();
    }
    if (remove >= 0) {
      planet.objects.assets.erase(planet.objects.assets.begin() + remove);
      changed = true;
    }
    // Picked, or dropped from the asset browser
    static const IMComponents::AssetKind object = {
        "Object", ICON_FA_CUBE, {".object"}};
    std::string added;
    if (IMComponents::AssetField(
            "Add", added, object,
            [] { return Runtime::Project().Files(object.extensions); },
            "A kind of object to place, after the region content's own: by "
            "the cells of its placement size, as far as it draws") &&
        !added.empty()) {
      planet.objects.assets.push_back(added);
      changed = true;
    }
  }

  // Applies from the next frame, no rebuild needed
  if (_BeginStage(planet.herds, "herds", only, titled,
                  "Herds come from the cells of this level", 0, 5,
                  "Only over regions this near; 0: as far as the level",
                  false, changed)) {
    ProcWorld::HerdSettings& herd = planet.herds.creatures;
    IMComponents::Input("Roam", herd.roam);
    IMComponents::Drag("Walk Speed", herd.walk_speed, 0.05f, 0.0f, 50.0f,
                       "%.2f m/s",
                       "Every creature's speed, times its model's speed "
                       "scale");
    IMComponents::Drag("Turn Rate", herd.turn_rate, 1.0f, 1.0f, 1080.0f,
                       "%.0f deg/s");
    IMComponents::Drag("Roam Radius", herd.roam_radius, 0.5f, 0.0f, 1000.0f,
                       "%.1f m",
                       "Walks end this near where a creature was placed");
    IMComponents::DragRange("Rest", herd.rest_min, herd.rest_max, 0.1f, 0.0f,
                            600.0f, "%.1f s");
    IMComponents::Drag("Nav Reach", herd.nav_reach, 0.1f, 0.0f, 100.0f,
                       "%.1f m", "Points find navmesh polygons this near");
    IMComponents::Drag("Roam Distance", herd.roam_distance, 5.0f, 0.0f,
                       1.0e5f, "%.0f m",
                       "Only creatures this near the viewer roam");
    const char* clip_tooltip =
        "The first clip whose name holds this, in any case";
    IMComponents::InputText("Walk Clip", herd.walk_clip, "", clip_tooltip);
    IMComponents::InputText("Rest Clip", herd.rest_clip, "", clip_tooltip);
    IMComponents::Drag("Fade", herd.fade, 0.01f, 0.0f, 5.0f, "%.2f s");
    IMComponents::Input("Forward", herd.forward, 0.01f,
                        "The axis the models face along; zero: each walk "
                        "clip's own");
    IMComponents::Input("Gaits", herd.match_stride,
                        "The gait nearest the speed, at a rate within its "
                        "own. Off: the first clip at speed 1, at Walk Speed");
    IMComponents::DragRange("Walk Rates", herd.walk_min_rate,
                            herd.walk_max_rate, 0.01f, 0.0f, 10.0f, "%.2fx",
                            "For models without gaits: the walk clip's rates");
    IMComponents::Input("Keep Pace", herd.keep_pace,
                        "Move as fast as the gait reaches, so feet don't "
                        "slide");
    if (IMComponents::Foldout("Animation"))
      InspectableComponents::DrawAnimatorSettings(herd.animation);
  }

  // Turned on or off, the ground changes: regenerated
  const bool stamping = planet.stamps.enabled;
  const bool stamps_open = _BeginStage(planet.stamps, "stamps", only, titled,
                  "The coarsest regions stamped; coarser ones show the plain "
                  "ground. Each level shows only stamps big enough for its "
                  "voxels (Min Voxels)",
                  0, 5, nullptr, true, changed);
  if (planet.stamps.enabled != stamping)
    changed = true;
  if (stamps_open) {
    // Each edit regenerates the planet
    ProcWorld::StampScatter& s = planet.stamps.scatter;
    static const char* const kShapes[] = {"Sphere", "Box", "Supershape"};
    static const char* const kOperations[] = {"Add", "Carve"};
    int shape = static_cast<int>(s.shape);
    if (IMComponents::Choice("Shape", shape, kShapes, 3)) {
      s.shape = static_cast<Math::ShapeStamp::Shape>(shape);
      changed = true;
    }
    int operation = static_cast<int>(s.operation);
    if (IMComponents::Choice("Operation", operation, kOperations, 2,
                             "Add: solid ground in the shape (boulders, "
                             "arches). Carve: the shape dug out (pits, "
                             "hollows)")) {
      s.operation = static_cast<Math::ShapeStamp::Operation>(operation);
      changed = true;
    }
    changed |= IMComponents::Row("Seed", [&] {
      ImGui::DragScalar("##seed", ImGuiDataType_U64, &s.seed);
      return ImGui::IsItemDeactivatedAfterEdit();
    });
    char cell[64];
    std::snprintf(cell, sizeof(cell), "Scattered on cells %d m across",
                  32 << s.cell_level);
    changed |= IMComponents::Slider("Cell Level", s.cell_level, 0, 9, cell);
    changed |= IMComponents::Drag("Per Cell", s.per_cell, 0.05f, 0.0f, 64.0f,
                                  "%.2f",
                                  "Stamps on a cell on average; a fraction "
                                  "is the chance of one more");
    changed |= IMComponents::DragRange("Size", s.size.min, s.size.max, 0.1f,
                                       0.1f, 500.0f, "%.1f m",
                                       "Half its width");
    changed |= IMComponents::DragRange("Height", s.height.min, s.height.max,
                                       0.01f, 0.05f, 10.0f, "%.2f",
                                       "Times its size");
    changed |= IMComponents::Drag("Sink", s.sink, 0.01f, -1.0f, 1.0f, "%.2f",
                                  "Share of its height under the ground: 0 "
                                  "stands on it, 0.5 half in");
    changed |= IMComponents::Drag("Tilt", s.tilt, 0.5f, 0.0f, 90.0f,
                                  "%.0f deg", "How far it may lean");
    changed |= IMComponents::Drag("Blend", s.blend, 0.05f, 0.0f, 50.0f,
                                  "%.1f m",
                                  "How far it melts into the ground");
    changed |= IMComponents::Slider(
        "Material", s.material, -1, 15,
        "The voxel material where it adds ground; -1: the region's commonest");
    changed |= IMComponents::Drag(
        "Min Voxels", s.min_voxels, 0.05f, 0.0f, 16.0f, "%.2f",
        "A region shows a stamp only when it is at least this many of the "
        "region's voxels across: far, coarse regions leave small stamps out "
        "and they show as you near, as small objects do");
    if (s.shape == Math::ShapeStamp::Shape::SuperShape) {
      const auto curve = [&](const char* title,
                             ProcWorld::StampScatter::CurveRange& c) {
        if (!IMComponents::Foldout(title))
          return;
        ImGui::PushID(title);
        changed |= IMComponents::DragRange(
            "Symmetry (m)", c.m.min, c.m.max, 0.1f, 0.0f, 24.0f, "%.0f",
            "Lobes or corners round it, rounded to whole");
        changed |= IMComponents::DragRange("n1", c.n1.min, c.n1.max, 0.05f,
                                           0.05f, 20.0f);
        changed |= IMComponents::DragRange("n2", c.n2.min, c.n2.max, 0.05f,
                                           0.05f, 20.0f);
        changed |= IMComponents::DragRange("n3", c.n3.min, c.n3.max, 0.05f,
                                           0.05f, 20.0f);
        ImGui::PopID();
      };
      curve("Longitude (round)", s.longitude);
      curve("Latitude (pole to pole)", s.latitude);
    }
  }

  if (_BeginStage(planet.sea, "sea", only, titled, nullptr, 0, 0, nullptr,
                  true, changed)) {
    // The surface is made again on regenerating
    Water::SurfaceSettings& water = planet.sea.water;
    changed |= IMComponents::Drag("Patch Size", water.patch_size, 16.0f,
                                  16.0f, 1.0e5f, "%.0f m",
                                  "Across the grid drawn under the viewer");
    changed |= IMComponents::Slider("Grid Resolution", water.grid_resolution,
                                    2, 1024);
    changed |= IMComponents::Drag(
        "Draw Altitude", water.draw_altitude, 100.0f, 0.0f, 1.0e6f, "%.0f m",
        "Drawn while the viewer is at most this high over the sea; 0: at "
        "any height. Higher, the far terrain draws the sea");
    changed |= IMComponents::Slider(
        "Tiles", water.tiles, 1, 64,
        "Tiles across the grid; each draws only where the ground under it "
        "can be lower than the sea + Cull Margin");
    changed |= IMComponents::Drag(
        "Cull Margin", water.cull_margin, 1.0f, 0.0f, 1000.0f, "%.0f m",
        "Ground this far over the sea still draws its tile: waves, and "
        "detail the ground grid misses");
    changed |= IMComponents::Slider(
        "Ground Grid", planet.sea.ground_grid, 8, 1024,
        "Texels across each cube face of the planet's ground heights the "
        "tiles are culled by, made on a worker with the sea");
    changed |= IMComponents::Slider("Cascades", water.cascades.count, 1, 16);
    changed |= IMComponents::Slider("Cascade Resolution",
                                    water.cascades.resolution, 8, 1024);
    changed |= IMComponents::Drag(
        "Base Scale", water.cascades.base_scale, 0.05f, 0.01f, 100.0f, "%.2f",
        "Cascade 0 is base scale x 4 m; each next one twice");
    changed |= IMComponents::Drag("Min Texels", water.cascades.min_texels,
                                  0.1f, 1.0f, 64.0f, "%.2f",
                                  "Texels across a cascade's shortest wave");
    changed |= IMComponents::Drag("Gravity", water.cascades.gravity, 0.05f,
                                  0.0f, 100.0f, "%.2f m/s2");
    changed |= IMComponents::ColorPicker("Colour", water.look.colour);
    changed |= IMComponents::Row("Roughness", [&] {
      ImGui::SliderFloat("##roughness", &water.look.roughness, 0.0f, 1.0f);
      return ImGui::IsItemDeactivatedAfterEdit();
    });

    IMComponents::Input("Force Weather Event", planet.force_weather_event,
                        "Picks as though a weather event is under way");
    if (planet.water_state < 0)
      IMComponents::Label("The planet content has no water states",
                          EditorColor::text_dim);
    else
      IMComponents::KeyValue(
          "State", std::to_string(planet.water_state) + " (from " +
                       std::to_string(planet.water_state_from) + ", " +
                       std::to_string(static_cast<int>(
                           planet.water_blend * 100.0f)) +
                       "%)");
  }

  if (_BeginStage(planet.weather, "weather", only, titled, nullptr, 0, 0,
                  nullptr, false, changed)) {
    // Applied as they are edited
    ProcWorld::WeatherStage& weather = planet.weather;
    IMComponents::Label(
        "A Weather entity following an Event Schedule beside it, from the "
        "planet's seed; other systems link to it (the sky's Sky Weather)",
        EditorColor::text_dim);
    IMComponents::Input("Content Schedule", weather.content_schedule,
                        "The planet content's schedule and kinds, where it "
                        "has them (none: no events). Off: the schedule "
                        "below");
    IMComponents::BeginDisabledIf(weather.content_schedule,
                                  "Content Schedule is on");
    if (IMComponents::Foldout("Schedule")) {
      EventScheduleComponent& schedule = weather.schedule;
      IMComponents::Input("Interval", schedule.interval_, 1.0f, "Seconds");
      IMComponents::Input("Min Length", schedule.min_length_, 1.0f,
                          "Seconds");
      IMComponents::Input("Max Length", schedule.max_length_, 1.0f,
                          "Seconds");
      IMComponents::Slider("Jitter", schedule.jitter_, 0.0f, 1.0f, "%.2f");
      int warning = static_cast<int>(schedule.warning_);
      IMComponents::Input("Warning", warning, 1.0f, "Seconds");
      schedule.warning_ = static_cast<uint32_t>(std::max(warning, 0));
      int transition = static_cast<int>(schedule.transition_);
      IMComponents::Input("Transition", transition, 1.0f, "Seconds");
      schedule.transition_ = static_cast<uint32_t>(std::max(transition, 0));
      size_t gone = schedule.options_.size();
      for (size_t i = 0; i < schedule.options_.size(); ++i) {
        EventOption& option = schedule.options_[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::SeparatorText(("Kind " + std::to_string(i + 1)).c_str());
        IMComponents::InputText("Name", _KindName(weather, option.id_));
        IMComponents::Drag("Weight", option.weight_, 0.01f, 0.0f, 1e4f,
                           "%.2f");
        IMComponents::DragRange("Intensity", option.intensity_min_,
                                option.intensity_max_, 0.01f, 0.0f, 100.0f,
                                "%.2f");
        if (ImGui::Button("Remove Kind"))
          gone = i;
        ImGui::PopID();
      }
      if (gone < schedule.options_.size())
        schedule.options_.erase(schedule.options_.begin() + gone);
      if (ImGui::Button("Add Kind")) {
        std::vector<uint32_t> taken;
        for (const EventOption& option : schedule.options_)
          taken.push_back(option.id_);
        schedule.options_.push_back({.id_ = NewItemId(taken)});
      }
    }
    IMComponents::EndDisabledIf();
    // The content's kinds are 1 to n in its order
    IMComponents::BeginDisabledIf(!weather.content_schedule,
                                  "Content Schedule is off: named above");
    if (IMComponents::Foldout("Content Kind Names")) {
      size_t gone = weather.kinds.size();
      uint32_t last = 0;
      for (size_t i = 0; i < weather.kinds.size(); ++i) {
        WeatherKind& kind = weather.kinds[i];
        if (kind.id_ >= (1u << 16))
          continue;  // the stage's own kinds'
        last = std::max(last, kind.id_);
        ImGui::PushID(static_cast<int>(i));
        IMComponents::InputText("Kind " + std::to_string(kind.id_),
                                kind.name_);
        ImGui::SameLine();
        if (ImGui::SmallButton(ICON_FA_XMARK))
          gone = i;
        ImGui::PopID();
      }
      if (gone < weather.kinds.size())
        weather.kinds.erase(weather.kinds.begin() + gone);
      if (ImGui::Button("Add Name"))
        weather.kinds.push_back(
            {.id_ = last + 1, .name_ = "Kind " + std::to_string(last + 1)});
    }
    IMComponents::EndDisabledIf();
    const Entity weather_entity = _StageEntity(planet, "weather");
    IMComponents::BeginDisabledIf(weather_entity == entt::null,
                                  "The planet has no Weather (no content "
                                  "yet)");
    if (IMComponents::ButtonBig("Edit Weather",
                                "Selects the planet's Weather entity: its "
                                "kinds' names and schedule for this planet "
                                "only"))
      Runtime::State().SelectEntity(weather_entity);
    IMComponents::EndDisabledIf();
  }

  if (_BeginStage(planet.sky, "sky", only, titled, nullptr, 0, 0, nullptr,
                  false, changed)) {
    // How the stage makes each planet's sky; the sky's own settings are its
    // Sky entity's components
    ProcWorld::SkyStage& sky = planet.sky;
    IMComponents::Input("Content Cover", sky.content_cover,
                        "The planet content's cloud cover, when it has "
                        "cloud ranges, over the layer's Coverage");
    IMComponents::Input("Content Cloud Layer", sky.content_cloud_layer,
                        "The planet content's cloud layer heights (by its "
                        "atmosphere variant), when it has them, over the "
                        "layer's bottom and height");
    IMComponents::Input("Content Space Fog Heights",
                        sky.content_space_fog_heights,
                        "The planet content's space fog heights (by its "
                        "atmosphere variant), when it has them, over the "
                        "minimum height and colour band of the fog layers "
                        "that follow the replacing one");
    IMComponents::Input("Content Space Fade", sky.content_space_fade,
                        "The planet content's haze fade band, when it has "
                        "one, as the atmosphere's space fade: its sky fades "
                        "to space where its haze hands over");
    IMComponents::Drag("Reference Radius", sky.cloud_reference_radius, 100.0f,
                       0.0f, 1e7f, "%.0f m",
                       "The planet radius the clouds' lengths are given "
                       "for: each planet scales them by its radius over "
                       "this, the same layer in proportion (the fog and "
                       "the far shells' heights too). 0: as given on any "
                       "planet (the reference game: 64512 on its "
                       "smallest)");
    IMComponents::BeginDisabledIf(sky.cloud_reference_radius <= 0.0f,
                                  "Not scaled (Reference Radius 0)");
    IMComponents::Drag("Min Gap", sky.cloud_min_gap, 1.0f, 0.0f, 1e5f,
                       "%.0f m",
                       "The least gap between the ground and the scaled "
                       "layer's bottom; the layer is scaled up to keep it, "
                       "so it never sits on the terrain");
    IMComponents::EndDisabledIf();
    IMComponents::Drag("Transition Altitude", sky.transition_altitude, 10.0f,
                       0.0f, 1e6f, "%.0f m",
                       "Where the sky starts handing over from near to far "
                       "as the viewer rises: the cloud layer fades out, the "
                       "far cloud shell fades in and the far atmosphere "
                       "shell narrows (each that follows it)");
    IMComponents::Drag("Transition Length", sky.transition_length, 10.0f,
                       0.0f, 1e6f, "%.0f m",
                       "Over which it hands over. 0: the cloud layer never "
                       "fades, the far shells never show");
    IMComponents::Input("Layer Follows Transition",
                        sky.layer_follows_transition,
                        "The cloud layer fades out over the transition. "
                        "Off: over its own Fade Altitude and Length");

    const bool blended = planet.far_sky.sky_colours;
    const char* unblended = "The Far Sky stage's Sky Colours is off: no "
                            "blended colours";
    IMComponents::BeginDisabledIf(!blended, unblended);
    IMComponents::Input("Cloud Colours", sky.cloud_colours,
                        "The layer's ambient from the blended cloud "
                        "colours, as the reference game lights its clouds");
    IMComponents::BeginDisabledIf(!sky.cloud_colours, "Cloud Colours is off");
    IMComponents::Drag("Ambient Scale", sky.cloud_ambient_scale, 0.001f, 0.0f,
                       10.0f, "%.4f",
                       "Times the cloud colour, per unit of the sun's light "
                       "(the game: half its colour against a light of 7)");
    IMComponents::Input("Ambient From Cover", sky.cloud_ambient_from_cover,
                        "Blend the cloud colours by the planet's cloud cover "
                        "(the Far Sky's cloud settings), as the reference "
                        "game does; without them, by Ambient Factor");
    IMComponents::Slider("Ambient Factor", sky.cloud_ambient_factor, 0.0f,
                         1.0f, "%.2f",
                         "Between the second cloud colour (0.5 and under) "
                         "and the first (1); used when Ambient From Cover "
                         "is off or the planet has no cloud settings");
    IMComponents::Drag("Ambient Brightness", sky.cloud_ambient.scale, 0.01f,
                       0.0f, 10.0f, "%.3f");
    IMComponents::Drag("Ambient Gamma", sky.cloud_ambient.gamma, 0.01f, 0.1f,
                       5.0f, "%.2f", "The cloud colours are raised to it");
    IMComponents::EndDisabledIf();
    IMComponents::Input("Light Colour", sky.light_colour,
                        "The blended light colour tints the suns' light "
                        "while this planet's sky is shown");
    IMComponents::EndDisabledIf();
    IMComponents::Input("Fog", sky.fog,
                        "A Height Fog round the planet, its settings on "
                        "the Sky entity");
    IMComponents::BeginDisabledIf(!sky.fog, "Fog is off");
    IMComponents::BeginDisabledIf(!blended, unblended);
    IMComponents::Input("Fog Colours", sky.fog_colours,
                        "Its colours from the blend and, with the planet "
                        "content's weather fogs, its densities too, toward "
                        "the storm's in a weather event");
    IMComponents::EndDisabledIf();
    IMComponents::EndDisabledIf();
    IMComponents::Input("Sky Weather", sky.sky_weather,
                        "The sky follows the planet's Weather entity (made "
                        "on planets with a weather schedule, which drives "
                        "it): a Sky Weather component on the Sky entity, its "
                        "colours per kind. They add to the Far Sky stage's "
                        "Weather Colours: turn those off to use only these");
    const Entity sky_entity = _StageEntity(planet, "sky");
    IMComponents::BeginDisabledIf(sky_entity == entt::null,
                                  "The planet has no sky yet (no content "
                                  "radius, or still loading)");
    if (IMComponents::ButtonBig("Edit Sky",
                                "Selects the planet's Sky entity: its "
                                "atmosphere, clouds and fog, for this planet "
                                "only"))
      Runtime::State().SelectEntity(sky_entity);
    IMComponents::EndDisabledIf();
  }

  if (_BeginStage(planet.far_terrain, "far_terrain", only, titled, nullptr, 0,
                  0, nullptr, false, changed)) {
    // Applied as they are edited, without regenerating
    ProcWorld::FarTerrainStage& far = planet.far_terrain;
    FarTerrainMaterialData& look = far.look;
    bool edited = false;
    IMComponents::Label(
        "The planet whole, as the reference game draws it from space: a tile "
        "of its look, bumped, and the sea from its height cube, on a sphere "
        "just under the terrain, drawn at any distance. The defaults are the "
        "game's",
        EditorColor::text_dim);
    edited |= IMComponents::Slider(
        "Segments", far.segments, 16, 512,
        "Round the sphere's equator, half as many rings: a finer silhouette "
        "and sea edge for more vertices. The reference game's cap is about "
        "as fine as 128");
    edited |= IMComponents::Slider(
        "Tile", look.tile, 0, TerrainMaterialData::tile_count - 1,
        "The tile of the terrain look whose image and colour show (the "
        "game's: 1)");
    edited |= IMComponents::Drag("Near Size", look.near_size, 10.0f, 1.0f,
                                 1e6f, "%.0f m",
                                 "Metres per repeat of the image's finer "
                                 "projection; the two are averaged");
    edited |= IMComponents::Drag("Far Size", look.far_size, 10.0f, 1.0f, 1e6f,
                                 "%.0f m",
                                 "Metres per repeat of the coarser one");

    if (IMComponents::Foldout("Bump")) {
      static const IMComponents::AssetKind texture = {
          "Texture", ICON_FA_IMAGE,
          EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Texture)};
      edited |= _Path("Normal Map", far.normal_map,
                      "The tile's normal map: red and green the slope, alpha "
                      "the roughness. None: no slope from it",
                      texture);
      edited |= IMComponents::Input(
          "Tile Normals", look.tile_normals,
          "The tile's normal image from the terrain look (its far one with "
          "Far Tiles), when it has one, in place of the Normal Map");
      edited |= _Path("Noise Map", far.noise_map,
                      "Red and green a slope added on top, alpha taken off "
                      "the roughness (the game's VALUENOISE2D.NORMAL). None: "
                      "no noise",
                      texture);
      IMComponents::BeginDisabledIf(far.normal_map.empty() &&
                                        far.noise_map.empty() &&
                                        !look.tile_normals,
                                    "No normal or noise map to bump with");
      edited |= IMComponents::Slider("Bump", look.bump, 0.0f, 1.0f, "%.2f",
                                     "How far the land's normal bends to "
                                     "the bumped one");
      IMComponents::EndDisabledIf();
      IMComponents::BeginDisabledIf(far.noise_map.empty(), "No noise map");
      edited |= IMComponents::Drag("Noise Scale", look.noise_scale, 0.001f,
                                   0.0f, 100.0f, "%.4f",
                                   "Noise repeats per repeat of the image");
      edited |= IMComponents::Slider("Noise Strength", look.noise_strength,
                                     0.0f, 2.0f, "%.2f",
                                     "The noise slope's share");
      edited |= IMComponents::Slider("Noise Roughness", look.noise_roughness,
                                     0.0f, 1.0f, "%.2f",
                                     "How much the noise's alpha takes off "
                                     "the normal map's roughness");
      IMComponents::EndDisabledIf();
    }
    if (IMComponents::Foldout("Liquid")) {
      edited |= IMComponents::Slider("Flatten", look.liquid_flatten, 0.0f,
                                     1.0f, "%.2f",
                                     "How far the liquid's normal goes back "
                                     "to the sphere's");
      edited |= IMComponents::Slider("Roughness", look.liquid_roughness, 0.0f,
                                     1.0f, "%.2f", "The liquid's roughness");
      IMComponents::Label("Its colour is the Sea stage's",
                          EditorColor::text_dim);
    }
    if (edited)
      Runtime::Project().MarkSceneDirty();
  }

  if (_BeginStage(planet.far_sky, "far_sky", only, titled, nullptr, 0, 0,
                  nullptr, false, changed)) {
    // Applied as they are edited, without regenerating
    ProcWorld::FarSkyStage& sky = planet.far_sky;
    bool edited = false;
    const auto vec4 = [&](const char* label, glm::vec4& value,
                          const char* tooltip) {
      edited |= IMComponents::Row(
          label,
          [&] {
            ImGui::DragFloat4((std::string("##") + label).c_str(), &value.x,
                              0.001f);
            return ImGui::IsItemDeactivatedAfterEdit();
          },
          tooltip);
    };
    const auto colour = [&](const char* label, glm::vec4& value,
                            const char* w_label, const char* tooltip) {
      glm::vec3 rgb(value);
      if (IMComponents::ColorPicker(label, rgb, tooltip)) {
        value = glm::vec4(rgb, value.w);
        edited = true;
      }
      edited |= IMComponents::Drag(w_label, value.w, 0.001f, -1e4f, 1e4f,
                                   "%.4f");
    };
    IMComponents::Label(
        "The planet's sky as the reference game draws it from space: a shell "
        "of clouds and one of scattered light, drawn at any distance and "
        "shown as the viewer rises",
        EditorColor::text_dim);
    edited |= IMComponents::Slider("Segments", sky.segments, 16, 512,
                                   "Round each shell's equator");
    edited |= IMComponents::Input("Clouds", sky.clouds,
                                  "The cloud shell, on planets whose content "
                                  "has clouds");
    edited |= IMComponents::Input("Atmosphere", sky.atmosphere,
                                  "The shell of scattered light");
    edited |= IMComponents::Input(
        "Shells From Sea Level", sky.shells_from_sea,
        "The shells' heights counted from the sea level, not the planet's "
        "radius: for planets whose sea stands high over their radius");

    if (IMComponents::Foldout("Cloud Shell")) {
      static const IMComponents::AssetKind texture = {
          "Texture", ICON_FA_IMAGE,
          {".png", ".jpg", ".jpeg", ".bmp", ".tga", ".gif", ".hdr", ".dds",
           ".ktx", ".texture"}};
      edited |= _Path("Cloud Map", sky.cloud_map,
                      "Red: cloud, read three times scrolled. None: no "
                      "clouds",
                      texture);
      edited |= _Path("Normal Map", sky.cloud_normal_map,
                      "Red and green: the clouds' normal x and y", texture);
      CloudShellMaterialData& cloud = sky.cloud;
      edited |= IMComponents::Drag("Height", cloud.height, 0.001f, 0.0f, 1.0f,
                                   "%.3f",
                                   "Over the radius, a share of it");
      edited |= IMComponents::Input(
          "Height With Cloud Layer", cloud.height_with_layer,
          "On: scaled as the volumetric cloud layer is, meeting it (small "
          "planets show the shell past their edge). Off: the height as it "
          "is, as the game's");
      edited |= IMComponents::Drag(
          "Map Scale", cloud.map_scale, 0.01f, 0.01f, 4.0f, "%.3f",
          "How much of the cloud map one turn round reads: 1 all of it (the "
          "game's); less, bigger clouds (a part mirrored back)");
      edited |= IMComponents::Input(
          "Map With Cloud Layer", cloud.map_with_layer,
          "On: the map scaled as the volumetric cloud layer is, its clouds "
          "the size they are next to the layer's on the reference planet. "
          "Off: the map scale as it is");
      edited |= IMComponents::Input(
          "Anisotropic Filtering", cloud.anisotropic,
          "The maps filtered anisotropically, as the game samples them: "
          "sharper at grazing angles (the project's Max Anisotropy sets how "
          "much)");
      edited |= IMComponents::Slider(
          "Follow Cloud Layer", cloud.follow_layer, 0.0f, 1.0f, "%.2f",
          "How much the cover follows the volumetric cloud layer's clouds: "
          "0 the cloud map's alone (the game's), 1 clouds only where the "
          "layer has them. Read from the layer's settings, so it shows from "
          "space before the layer is ever drawn");
      edited |= IMComponents::Slider(
          "Cloud Layer Follows Map", sky.layer_weather, 0.0f, 1.0f, "%.2f",
          "How much the volumetric cloud layer's cover is this map's, read "
          "as the shell reads it, so its clouds stand where the shell's are: "
          "0 the layer's own weather noise (the game's), 1 the map's alone");
      if (cloud.follow_layer <= 0.0f)
        ImGui::BeginDisabled();
      edited |= IMComponents::Slider(
          "Layer Samples", cloud.layer_samples, 1, 16,
          "Heights of the layer read through, bottom to top (more: closer "
          "to its look, slower)");
      if (cloud.follow_layer <= 0.0f)
        ImGui::EndDisabled();
      edited |= IMComponents::Slider(
          "Detail", cloud.detail, 0.0f, 1.0f, "%.2f",
          "Wears the clouds' edges with the cloud layer's noise where the "
          "map is seen close (its texels are about 200 m on a game-size "
          "planet). 0: none, the game's look");
      IMComponents::BeginDisabledIf(cloud.detail <= 0.0f, "Detail above 0");
      edited |= IMComponents::Drag("Detail Size", cloud.detail_size, 10.0f,
                                   1.0f, 1.0e6f, "%.0f m",
                                   "Metres one tile of the noise spans");
      edited |= IMComponents::DragRange(
          "Detail Distance", cloud.detail_near, cloud.detail_far, 100.0f,
          0.0f, 1.0e7f, "%.0f m",
          "From the camera to the shell: full detail up to the first, "
          "fading out to none at the second. The shell is under the camera "
          "by its altitude less about 1 % of the radius");
      IMComponents::EndDisabledIf();
      edited |= IMComponents::ColorPicker("Colour", cloud.colour,
                                          "Tints the clouds by its hue");
      edited |= IMComponents::ColorPicker("Ambient", cloud.ambient,
                                          "Tints the clouds by its hue");
      edited |= IMComponents::Drag("Tint", cloud.tint, 0.01f, 0.0f, 4.0f,
                                   "%.2f",
                                   "How much the tint shows where the light "
                                   "doesn't");
      edited |= IMComponents::Row(
          "Tint Mix",
          [&] {
            ImGui::SliderFloat3("##tint_mix", &cloud.tint_mix.x, 0.0f, 1.0f);
            return ImGui::IsItemDeactivatedAfterEdit();
          },
          "x: colour and ambient each from white, y: from colour to "
          "ambient, z: the tint from white");
      edited |= IMComponents::Input(
          "Follow Transition", sky.cloud_follows_transition,
          "Fades in over the Sky stage's transition band, as the volumetric "
          "layer fades out (the game's). Off: over its own");
      IMComponents::BeginDisabledIf(sky.cloud_follows_transition,
                                    "Set by the Sky stage's transition");
      edited |= IMComponents::Drag("Fade Altitude", cloud.fade_altitude,
                                   10.0f, 0.0f, 1e6f, "%.0f m",
                                   "Hidden below this altitude");
      edited |= IMComponents::Drag("Fade Length", cloud.fade_length, 10.0f,
                                   0.0f, 1e6f, "%.0f m",
                                   "Shown whole this far above it. 0: never "
                                   "shown");
      IMComponents::EndDisabledIf();
      edited |= _Blend(cloud.blend, cloud.order);
      edited |= IMComponents::Slider("Shade", cloud.shade, 0.0f, 1.0f, "%.2f",
                                     "Black drawn under the clouds first, "
                                     "this much at most. 0: none");
      edited |= IMComponents::Slider("Shade Cover", cloud.shade_cover, 0.01f,
                                     1.0f, "%.2f",
                                     "The cloud cover the shade is full at");
      edited |= IMComponents::Drag(
          "Shade Gap", cloud.shade_gap, 0.0005f, 0.0f, 1.0f, "%.4f",
          "How far under the clouds the shade is, a share of the radius "
          "(the game's: 0.005). Never under the radius");
      edited |= IMComponents::Slider("Shade Order", cloud.shade_order, -8, 8,
                                     "Blended draws go lowest first");
      Worldgen::CloudCoverRules& rules = sky.cover_rules;
      edited |= IMComponents::Slider("Max Cover", rules.max_cover, 0.0f, 1.0f);
      edited |= IMComponents::Slider("Max Event Cover", rules.max_event_cover,
                                     0.0f, 1.0f, "%.2f",
                                     "The most a weather event covers");
      edited |= IMComponents::Drag("Cover Time", rules.cover_smooth_time,
                                   0.1f, 0.0f, 600.0f, "%.1f s",
                                   "The cover's smoothing time");
      edited |= IMComponents::Drag("Ratio Time", rules.ratio_smooth_time,
                                   0.1f, 0.0f, 600.0f, "%.1f s");
      edited |= IMComponents::Drag("Event Time", rules.event_smooth_time,
                                   0.1f, 0.0f, 600.0f, "%.1f s",
                                   "Smoothing toward an event's cover");
    }

    if (IMComponents::Foldout("Sky Colours")) {
      edited |= IMComponents::Input(
          "Sky Colours", sky.sky_colours,
          "The atmosphere shell's sky, horizon and sun colours and its "
          "scattering from these, blended over the day; off: the shell's own");
      IMComponents::BeginDisabledIf(!sky.sky_colours, "Sky Colours is off");
      edited |= IMComponents::Input(
          "Content Sky Sets", sky.content_sky_sets,
          "The planet content's sky colour sets, as its sky pick chose them, "
          "in place of Day, Dusk and Night where the content lists them");
      // A colour's rgb (sRGB)
      const auto rgb = [&](const char* label, Worldgen::Colour& c,
                           const char* tooltip = "") {
        glm::vec3 value(c.r, c.g, c.b);
        if (IMComponents::ColorPicker(label, value, tooltip)) {
          c.r = value.r;
          c.g = value.g;
          c.b = value.b;
          edited = true;
        }
      };
      const auto set = [&](const char* name, Worldgen::SkyColours& c) {
        if (!IMComponents::Foldout(name))
          return;
        ImGui::PushID(name);
        rgb("Sky", c.sky);
        edited |= IMComponents::Drag("Sky Alpha", c.sky.a, 0.01f, 0.0f, 1.0f);
        rgb("Sky Upper", c.sky_upper);
        rgb("Sky Solar", c.sky_solar, "Round the sun");
        rgb("Horizon", c.horizon);
        edited |= IMComponents::Drag("Horizon Alpha", c.horizon.a, 0.01f,
                                     0.0f, 1.0f);
        rgb("Sun", c.sun);
        edited |= IMComponents::Row(
            "Gradient Speed",
            [&] {
              ImGui::DragFloat3("##gradient", c.gradient_speed, 0.01f);
              return ImGui::IsItemDeactivatedAfterEdit();
            },
            "Per channel");
        // TODO: the cloud, fog and light colours once those take them
        rgb("Cloud 1", c.cloud1, "Not drawn by the shells yet");
        rgb("Cloud 2", c.cloud2, "Not drawn by the shells yet");
        rgb("Fog", c.fog, "Not drawn by the shells yet");
        rgb("Height Fog", c.height_fog, "Not drawn by the shells yet");
        rgb("Light", c.light, "Not drawn by the shells yet");
        ImGui::PopID();
      };
      edited |= IMComponents::Input(
          "Weather Colours", sky.weather_colours,
          "The planet content's weather colours change these: its weather "
          "type's in extreme weather, and a weather event's while it lasts, "
          "its clouds toward the content's storm cloud colours");
      set("Day", sky.day);
      set("Dusk", sky.dusk);
      set("Night", sky.night);
      if (IMComponents::Foldout("Shading")) {
        edited |= IMComponents::Input(
            "Weather Shading", sky.weather_shading,
            "A weather type with its own shading (from the planet content) "
            "replaces these values");
        Worldgen::SkyShading& s = sky.shading;
        edited |= IMComponents::Drag("Thickness", s.atmosphere_thickness,
                                     0.001f, 0.0f, 10.0f, "%.4f");
        edited |= IMComponents::Drag("Horizon Tightness",
                                     s.day_horizon_tightness, 0.01f, 0.0f,
                                     100.0f);
        edited |= IMComponents::Drag("Horizon", s.horizon_multiplier, 0.01f,
                                     0.0f, 100.0f, "%.4f",
                                     "The horizon's brightness by day");
        edited |= IMComponents::Drag("Dusk Horizon", s.dusk_horizon_multiplier,
                                     0.01f, 0.0f, 100.0f, "%.4f");
        edited |= IMComponents::Drag("Night Horizon",
                                     s.night_horizon_multiplier, 0.01f, 0.0f,
                                     100.0f, "%.4f");
        edited |= IMComponents::Drag("Horizon Fade", s.horizon_fade_speed,
                                     0.01f, 0.0f, 100.0f);
        edited |= IMComponents::Drag("Sun Size", s.sun_size, 0.01f, 0.0f,
                                     100.0f, "%.4f");
        edited |= IMComponents::Drag("Sun Strength", s.sun_strength, 0.001f,
                                     0.0f, 100.0f, "%.4f");
        edited |= IMComponents::Drag("Surround Size", s.sun_surround_size,
                                     0.01f, 0.0f, 100.0f);
        edited |= IMComponents::Drag("Surround Strength",
                                     s.sun_surround_strength, 0.01f, 0.0f,
                                     100.0f);
        edited |= IMComponents::Drag("Upper Fade Offset", s.upper_fade_offset,
                                     0.001f, 0.0f, 10.0f, "%.3f");
        edited |= IMComponents::Drag("Upper Fade Speed", s.upper_fade_speed,
                                     0.01f, 0.0f, 100.0f);
      }
      if (IMComponents::Foldout("Blend")) {
        Worldgen::SkyBlendRules& b = sky.blend;
        IMComponents::Label("How low the sun stands: 0 overhead, 1 straight "
                            "below the viewer",
                            EditorColor::text_dim);
        edited |= IMComponents::DragRange("Sunset", b.sunset_low,
                                          b.sunset_high, 0.001f, 0.0f, 1.0f,
                                          "%.3f", "The sky and upper sky");
        edited |= IMComponents::DragRange("Dusk", b.dusk_low, b.dusk_high,
                                          0.001f, 0.0f, 1.0f, "%.3f",
                                          "The other colours");
        edited |= IMComponents::DragRange("Night", b.night_low, b.night_high,
                                          0.001f, 0.0f, 1.0f, "%.3f");
        edited |= IMComponents::Drag("Fade Height", b.fade_height, 10.0f,
                                     0.0f, 1e6f, "%.0f m",
                                     "From here up the colours fade back to "
                                     "the day ones");
        edited |= IMComponents::Drag("Fade Length", b.fade_length, 10.0f,
                                     1.0f, 1e6f, "%.0f m");
      }
      if (IMComponents::Foldout("Height Fade")) {
        edited |= IMComponents::Input(
            "Height Fade", sky.height_fade,
            "Seen from high up, the sky colour toward the day sky's hue and "
            "the light toward the system light, over the Blend's fade "
            "height and length");
        IMComponents::BeginDisabledIf(!sky.height_fade, "Height Fade is off");
        Worldgen::HeightFadeRules& h = sky.height_fade_rules;
        edited |= IMComponents::Drag("Saturation", h.saturation, 0.01f, 0.0f,
                                     1.0f, "%.3f",
                                     "The high sky's saturation (its hue the "
                                     "day sky's)");
        edited |= IMComponents::Drag("Value", h.value, 0.01f, 0.0f, 1.0f,
                                     "%.3f", "The high sky's brightness");
        rgb("System Light", sky.system_light,
            "The light colour seen from high up");
        IMComponents::EndDisabledIf();
      }
      if (IMComponents::Foldout("Night Variation")) {
        edited |= IMComponents::Input(
            "Night Variation", sky.night_variation,
            "The night toward the dark colours near local midnight and by "
            "the seed, and the upper sky toward a planet colour's hue");
        IMComponents::BeginDisabledIf(!sky.night_variation,
                                      "Night Variation is off");
        Worldgen::NightVariationRules& n = sky.night_rules;
        edited |= IMComponents::Drag(
            "Darkness", sky.darkness_variation, 0.01f, 0.0f, 10.0f, "%.2f",
            "Scales the whole dark weight (the biome's in the game)");
        edited |= IMComponents::Drag("Midnight Weight", n.midnight_weight,
                                     0.01f, 0.0f, 1.0f, "%.3f",
                                     "How dark at local midnight");
        edited |= IMComponents::Drag("Random Weight", n.random_weight, 0.01f,
                                     0.0f, 1.0f, "%.3f",
                                     "Times the seed's draw, at any hour");
        edited |= IMComponents::Drag("Ramp Width", n.ramp_width, 0.01f, 0.01f,
                                     0.5f, "%.3f days",
                                     "The midnight darkening fades out this "
                                     "far either side of midnight");
        edited |= IMComponents::Drag("Hue Weight", n.hue_weight, 0.01f, 0.0f,
                                     1.0f, "%.3f",
                                     "How far the upper sky takes the hue, "
                                     "times the seed's draw");
        rgb("Hue", sky.night_hue,
            "Used when the planet content has no palettes; with them, its "
            "first palette colour");
        set("Dark", sky.dark);
        IMComponents::EndDisabledIf();
      }
      IMComponents::EndDisabledIf();
    }

    if (IMComponents::Foldout("Atmosphere Shell")) {
      AtmosphereShellMaterialData& air = sky.air;
      edited |= IMComponents::Input(
          "Follow Transition", sky.air_follows_transition,
          "Narrows over the Sky stage's transition band (the game's: the "
          "same band as the clouds). Off: over its own");
      IMComponents::BeginDisabledIf(sky.air_follows_transition,
                                    "Set by the Sky stage's transition");
      edited |= IMComponents::Drag("Fade Altitude", air.fade_altitude, 10.0f,
                                   0.0f, 1e6f, "%.0f m",
                                   "The shell narrows from the air's depth to "
                                   "its faded depth over this and the fade "
                                   "length");
      edited |= IMComponents::Drag("Fade Length", air.fade_length, 10.0f, 1.0f,
                                   1e6f, "%.0f m");
      IMComponents::EndDisabledIf();
      edited |= IMComponents::Drag(
          "Air Depth", air.air_depth, 0.001f, 0.001f, 1.0f, "%.3f",
          "The air's top over the ground, a share of the radius");
      edited |= IMComponents::Slider(
          "March Steps", air.march_steps, 1, 64,
          "Steps the light is marched in through the air");
      edited |= IMComponents::Drag(
          "Faded Depth", air.faded_depth, 0.001f, 0.0f, 1.0f, "%.3f",
          "The shell's depth once faded in, a share of the air's");
      edited |= IMComponents::Drag(
          "Far Depth", air.far_depth, 0.001f, 0.0f, 1.0f, "%.3f",
          "The shell's depth from 50 km up, a share of the air's");
      edited |= IMComponents::Input(
          "Fade In", air.fade_in,
          "Shown from the fade altitude + length up, as the cloud shell. "
          "Off: at every height (the game's shader); on a small planet the "
          "viewer rises out of it near the ground and sees its edge as a band");
      edited |= IMComponents::Input(
          "Content Fog Fade", sky.content_fog_fade,
          "The planet content's haze fade band, when it has one, as the fog "
          "fade height and length");
      IMComponents::BeginDisabledIf(sky.content_fog_fade,
                                    "Set by Content Fog Fade");
      edited |= IMComponents::Drag("Fog Fade Height", air.fog_fade_height,
                                   10.0f, 0.0f, 1e6f, "%.0f m",
                                   "Where the ground colours fade into "
                                   "space's");
      edited |= IMComponents::Drag("Fog Fade Length", air.fog_fade_length,
                                   10.0f, 1.0f, 1e6f, "%.0f m");
      IMComponents::EndDisabledIf();
      edited |= _Blend(air.blend, air.order);
      edited |= IMComponents::Input(
          "Far Side", air.far_side,
          "Its far side drawn, behind the planet: light past the planet's "
          "edge only (the game's). Off: its near side, over the planet too");
      edited |= IMComponents::Input(
          "HDR Layer", air.hdr_layer,
          "Its light added up in a float layer, tone mapped over the scene "
          "by its alpha (the game's): the band keeps its gradient and covers "
          "space behind it. Off: added over the scene, where it clips");
      IMComponents::BeginDisabledIf(sky.sky_colours, "Set by Sky Colours");
      vec4("Scattering", air.scattering,
           "x: horizon, y: density, z: brightness, w: rayleigh weight");
      IMComponents::EndDisabledIf();
      vec4("Space Scattering", air.space_scattering, "The same from space");
      edited |= IMComponents::Drag("Far Density", air.space_far_density,
                                   0.001f, 0.0f, 10.0f, "%.3f",
                                   "The density from 300 km up");
      IMComponents::BeginDisabledIf(sky.sky_colours, "Set by Sky Colours");
      colour("Sky", air.sky_colour, "Sky Alpha", "");
      colour("Sky Upper", air.sky_upper_colour, "Solar Mie G", "");
      edited |= IMComponents::Drag("Upper Start", air.sky_upper_start, 0.001f,
                                   0.0f, 10.0f, "%.3f");
      colour("Sky Solar", air.sky_solar_colour, "Solar Scale", "");
      vec4("Gradient Speed", air.sky_gradient_speed,
           "xyz: per channel speed, w: scale");
      colour("Horizon", air.horizon_colour, "Horizon Alpha", "");
      colour("Sun", air.sun_colour, "Sun Mie G", "Near the ground");
      IMComponents::EndDisabledIf();
      colour("Space Sun", air.space_sun_colour, "Space Sun Mie G",
             "From space");
      IMComponents::BeginDisabledIf(sky.sky_colours, "Set by Sky Colours");
      edited |= IMComponents::Drag("Sun Strength", air.sun_strength, 0.1f,
                                   0.0f, 1e4f, "%.2f");
      IMComponents::EndDisabledIf();
      edited |= IMComponents::Drag("Space Sun Strength",
                                   air.space_sun_strength, 0.1f, 0.0f, 1e4f,
                                   "%.2f");
      edited |= IMComponents::Drag("Sun 2 Mie G", air.space_sun2_g, 0.0001f,
                                   -1.0f, 1.0f, "%.5f");
      edited |= IMComponents::Drag("Sun 3 Mie G", air.space_sun3_g, 0.0001f,
                                   -1.0f, 1.0f, "%.5f");
      edited |= IMComponents::Drag("Edge Scale", air.edge_scale, 0.01f, 0.0f,
                                   100.0f, "%.2f",
                                   "Thin on screen, the shell widens to about "
                                   "2160 x this / frame height pixels");
    }
    if (edited)
      Runtime::Project().MarkSceneDirty();
  }
}

// The planet's stages, grouped by type
static void _DrawStages(ProcWorld::PlanetGenerator& planet, bool& changed) {
  static constexpr const char* ids[] = {"terrain", "stamps", "buildings",
                                        "objects", "herds", "sea", "sky",
                                        "far_terrain", "far_sky"};
  ImGui::Indent(12.0f);
  for (const PCG::StageType type :
       {PCG::StageType::Surface, PCG::StageType::InstanceSpawner,
        PCG::StageType::EntitySpawner}) {
    const std::string group = std::string(PCG::StageTypeName(type)) + "s";
    if (!IMComponents::Foldout(group.c_str(), true))
      continue;
    ImGui::Indent(12.0f);
    for (const char* id : ids)
      if (planet.GetStage(id)->type == type)
        _DrawStage(planet, id, true, changed);
    ImGui::Unindent(12.0f);
  }
  ImGui::Unindent(12.0f);
}

static void _DrawPlanet(ResourceID id) {
  auto resource =
      EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
          id);
  if (!resource || !resource->Get() ||
      resource->GetGeneratorType() != PCG::GeneratorType::Planet) {
    IMComponents::Label("The generator no longer exists", EditorColor::text_dim);
    return;
  }
  auto& planet = static_cast<ProcWorld::PlanetGenerator&>(*resource->Get());

  bool changed = false;
  changed |= _Path("Content", planet.content_path,
                   "JSON region content, relative to the project");
  changed |= _Path("Planet", planet.planet_path,
                   "JSON planet content, optional: terrain, radius, colours");
  changed |= _Seed(planet.seed);
  changed |= IMComponents::Row("Biome", [&] {
    ImGui::InputInt("##biome", &planet.biome);
    return ImGui::IsItemDeactivatedAfterEdit();
  });
  changed |= IMComponents::Row("Subtype", [&] {
    ImGui::InputInt("##subtype", &planet.subtype);
    return ImGui::IsItemDeactivatedAfterEdit();
  });
  changed |= IMComponents::Row("Size Class", [&] {
    ImGui::InputInt("##size", &planet.size);
    return ImGui::IsItemDeactivatedAfterEdit();
  });
  changed |= IMComponents::Row(
      "Atmosphere Variant",
      [&] {
        ImGui::InputInt("##atmosphere_variant", &planet.atmosphere_variant);
        return ImGui::IsItemDeactivatedAfterEdit();
      },
      "The planet content's atmosphere variant (fogs and haze) it takes; "
      "-1: the content's own");
  changed |= IMComponents::Row(
      "Terrain Variant",
      [&] {
        ImGui::InputInt("##terrain_variant", &planet.terrain_variant);
        return ImGui::IsItemDeactivatedAfterEdit();
      },
      "The planet content's terrain rules variant it takes; -1: the "
      "content's own");

  IMComponents::Slider("Worker Jobs", planet.worker_jobs, 0, 32,
                       "Regions building at once; 0: one per core but one");
  IMComponents::Input("Worker Meshing", planet.worker_meshing,
                      "Regions' meshes made on the worker threads; off, on "
                      "the main thread as each region is made");
  IMComponents::Drag("Fade Time", planet.fade_time, 0.01f, 0.0f, 10.0f,
                     "%.2f s", "Regions' content fades in and out; 0: at once");

  changed |= ImGui::Button("Regenerate");

  _DrawTerrainLook(planet.look);

  if (IMComponents::Foldout("Weather")) {
    if (!planet.weather_events)
      IMComponents::Label("The planet has no weather events",
                          EditorColor::text_dim);
    else if (!planet.weather_event)
      IMComponents::KeyValue(
          "Clear", "next event in " +
                       std::to_string(static_cast<int>(
                           planet.weather_event_change)) +
                       " s");
    else
      IMComponents::KeyValue(
          planet.weather_event_warning ? "Warning" : "Event",
          "kind " + std::to_string(planet.weather_event_kind + 1) +
              ", intensity " +
              std::to_string(
                  static_cast<int>(planet.weather_event_intensity * 100.0f)) +
              "%, strength " +
              std::to_string(
                  static_cast<int>(planet.weather_event_strength * 100.0f)) +
              "%, next stage in " +
              std::to_string(static_cast<int>(planet.weather_event_change)) +
              " s");
  }

  if (IMComponents::Foldout("Stages", true))
    _DrawStages(planet, changed);

  InstanceEdits::DrawLayer(*resource, planet.orphan_edits);

  std::string status = std::to_string(planet.loaded_regions) +
                       " regions loaded, " +
                       std::to_string(planet.building_regions) +
                       " building, " + std::to_string(planet.queued_regions) +
                       " queued";
  if (planet.planet_terrain)
    status += "; terrain from the planet";
  if (planet.planet_radius > 0.0f)
    status += "; radius " +
              std::to_string(static_cast<int>(planet.planet_radius)) +
              " m from the size class";
  if (planet.planet_tile_colours > 0)
    status += "; " + std::to_string(planet.planet_tile_colours) +
              " tile colours from the planet";
  _Status(planet.error, status);

  if (changed)
    _RequestRebuild(id);
}

//
//  PROFILE
//

// Profiles as last loaded or saved, by project-relative path
// TODO: reload when the asset changes on disk
static std::unordered_map<std::string, nlohmann::json> s_profiles;

static const nlohmann::json& _Profile(const std::string& path) {
  auto it = s_profiles.find(path);
  if (it == s_profiles.end())
    it = s_profiles
             .emplace(path,
                      PCG::LoadProfile(Runtime::Project().AbsolutePath(path)))
             .first;
  return it->second;
}

// Marks every volume whose generator starts from the profile for a rebuild
// and gives each its settings: the profile with its own overrides
static void _ApplyProfile(const std::string& path,
                          const nlohmann::json& previous,
                          const nlohmann::json& profile) {
  auto& resources = EngineContext::resourceManager();
  for (auto [entity, volume] : ECS::Main().View<VolumeComponent>().each()) {
    auto resource =
        resources.GetResourceAs<PCG::GeneratorResource>(volume.generator_id);
    if (!resource || !resource->Get() || resource->profile_ != path)
      continue;
    nlohmann::json settings = profile;
    settings.merge_patch(PCG::ProfileOverrides(
        previous, ProcWorld::WriteSettings(*resource->Get())));
    ProcWorld::ReadSettings(*resource->Get(), settings);
    volume.dirty = true;
  }
}

// The profile asset the generator's settings start from and what the
// generator sets over it
static void _DrawProfile(ResourceID id, PCG::GeneratorResource& resource) {
  PCG::Generator& generator = *resource.Get();
  if (!IMComponents::Foldout("Profile", true))
    return;

  if (resource.profile_.empty()) {
    static char path[260] = "";
    IMComponents::Row(
        "Profile",
        [&] {
          ImGui::InputTextWithHint("##profile", "profiles/planet.generator",
                                   path, sizeof(path));
          return false;
        },
        "Settings shared with other generators: a .generator asset, "
        "project-relative");
    if (ImGui::Button("Use") && path[0] != '\0') {
      const nlohmann::json& profile = _Profile(path);
      if (profile.value("type", std::string()) !=
          PCG::GetGeneratorTypeName(generator.GetType())) {
        s_profiles.erase(path);
        Logger::getInstance().Log(
            LogLevel::Warning,
            std::string("Not a profile for this generator: ") + path);
      } else {
        ProcWorld::ReadSettings(generator, profile);
        resource.profile_ = path;
        _RequestRebuild(id);
        Runtime::Project().MarkSceneDirty();
      }
    }
    IMComponents::Tooltip("Take its settings");
    ImGui::SameLine();
    if (ImGui::Button("Save As") && path[0] != '\0') {
      const nlohmann::json settings = ProcWorld::WriteSettings(generator);
      if (PCG::SaveProfile(Runtime::Project().AbsolutePath(path), settings)) {
        s_profiles[path] = settings;
        resource.profile_ = path;
        Runtime::Project().MarkSceneDirty();
      } else {
        Logger::getInstance().Log(
            LogLevel::Error, std::string("Can't save the profile ") + path);
      }
    }
    IMComponents::Tooltip("Write these settings to it");
    return;
  }

  IMComponents::KeyValue("Profile", resource.profile_);
  const nlohmann::json& profile = _Profile(resource.profile_);
  if (profile.is_null())
    IMComponents::Label("Missing: every setting is this generator's own",
                        EditorColor::console_error);
  const nlohmann::json overrides =
      PCG::ProfileOverrides(profile, ProcWorld::WriteSettings(generator));
  IMComponents::Label(overrides.empty() ? "No overrides" : "Overrides",
                      EditorColor::text_dim);
  std::string revert;
  for (const auto& [key, value] : overrides.items()) {
    ImGui::PushID(key.c_str());
    if (ImGui::SmallButton("Revert"))
      revert = key;
    ImGui::SameLine();
    ImGui::TextUnformatted(key.c_str());
    ImGui::PopID();
  }
  if (!revert.empty() && profile.contains(revert)) {
    ProcWorld::ReadSettings(generator, {{revert, profile.at(revert)}});
    _RequestRebuild(id);
  }

  if (ImGui::Button("Apply to Profile")) {
    // The other generators keep their own overrides
    const std::string path = resource.profile_;
    const nlohmann::json previous = profile;
    const nlohmann::json settings = ProcWorld::WriteSettings(generator);
    if (PCG::SaveProfile(Runtime::Project().AbsolutePath(path), settings)) {
      s_profiles[path] = settings;
      _ApplyProfile(path, previous, settings);
      Runtime::Project().MarkSceneDirty();
    } else {
      Logger::getInstance().Log(LogLevel::Error,
                                "Can't save the profile " + path);
    }
    return;
  }
  IMComponents::Tooltip(
      "These settings become the profile's, for every generator using it");
  ImGui::SameLine();
  if (ImGui::Button("Revert All") && !profile.is_null()) {
    ProcWorld::ReadSettings(generator, profile);
    _RequestRebuild(id);
  }
  IMComponents::Tooltip("Drop every override");
  ImGui::SameLine();
  if (ImGui::Button("Detach")) {
    resource.profile_.clear();
    Runtime::Project().MarkSceneDirty();
  }
  IMComponents::Tooltip("Keep these settings as the generator's own");
}

void DrawStage(ResourceID id, const std::string& stage) {
  auto resource =
      EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
          id);
  if (!resource || !resource->Get() ||
      resource->GetGeneratorType() != PCG::GeneratorType::Planet)
    return;
  bool changed = false;
  ImGui::PushID(static_cast<int>(id));
  ImGui::PushTextWrapPos(0.0f);
  _DrawStage(static_cast<ProcWorld::PlanetGenerator&>(*resource->Get()),
             stage, false, changed);
  ImGui::PopTextWrapPos();
  ImGui::PopID();
  if (changed)
    _RequestRebuild(id);
}

//
//  SPAWNER PROPERTIES
//


static void _DrawSource(PCG::SpawnerGenerator& spawner, bool& changed) {
  static const char* const types[] = {"Grid", "StarSystem", "Fleet",
                                      "TileSolver", "PartGrammar", "LSystem"};
  static const char* const names[] = {"Grid", "Star System", "Fleet",
                                      "Tile Solver", "Part Grammar",
                                      "L-System"};
  int type = static_cast<int>(
      std::find(std::begin(types), std::end(types), spawner.source->Type()) -
      std::begin(types));
  if (type == IM_ARRAYSIZE(types))
    type = 0;
  if (IMComponents::Choice("Source", type, names, IM_ARRAYSIZE(types),
                           "Where the points come from")) {
    spawner.source = ProcWorld::CreatePointSource({{"type", types[type]}});
    // A fleet's, a tile solver's, a part grammar's and an L-system's points
    // name their models: instanced by them, unless a model is chosen
    // already
    if (type >= 2 && spawner.model_attribute.empty()) {
      spawner.output = PCG::SpawnOutput::Instances;
      spawner.model.clear();
      spawner.model_attribute = "model";
      spawner.attribute_is_model = true;
    }
    // A system's points carry a planet's inputs: bound to a planet
    // template's settings of the same names, and its fog layers to its
    // sky's fog, unless set already
    if (type == 1 && spawner.bindings.empty()) {
      for (const char* input :
           {"seed", "biome", "subtype", "size", "atmosphere_variant",
            "terrain_variant"})
        spawner.bindings.push_back({input, std::string("/") + input});
      spawner.bindings.push_back({"fog_layers", "/sky/fog_settings/layers_"});
    }
    changed = true;
  }
  if (auto* grid = dynamic_cast<PCG::GridSource*>(spawner.source.get())) {
    changed |= IMComponents::Row(
        "Count",
        [&] {
          return ImGui::InputInt2("##count", &grid->count.x,
                                  ImGuiInputTextFlags_EnterReturnsTrue);
        },
        "Points across x and z");
    changed |= IMComponents::Drag("Spacing", grid->spacing, 1.0f, 0.0f,
                                  100000.0f, "%.1f", "Metres between points");
    changed |= _Seed(grid->seed);
  } else if (auto* system = dynamic_cast<ProcWorld::StarSystemSource*>(
                 spawner.source.get())) {
    changed |= _Path("Content", system->content_path,
                     "JSON system content, relative to the project");
    Worldgen::SystemAddress& address = system->address;
    changed |= IMComponents::Row(
        "Region",
        [&] {
          return ImGui::InputInt3("##region", &address.x,
                                  ImGuiInputTextFlags_EnterReturnsTrue);
        },
        "The galaxy region: x and z in -2047..2047, y in -127..127");
    changed |= IMComponents::Row("Galaxy", [&] {
      return ImGui::InputInt("##galaxy", &address.galaxy, 1, 1,
                             ImGuiInputTextFlags_EnterReturnsTrue);
    });
    changed |= IMComponents::Row(
        "System",
        [&] {
          return ImGui::InputInt("##system", &address.index, 1, 1,
                                 ImGuiInputTextFlags_EnterReturnsTrue);
        },
        "The system's index in its region, from 1");
    IMComponents::BeginDisabledIf(system->output != "voxel_asteroids",
                                  "Points: voxel_asteroids");
    changed |= IMComponents::Row(
        "Grid Seed",
        [&] {
          ImGui::InputScalar("##grid_seed", ImGuiDataType_U64,
                             &system->grid_seed);
          return ImGui::IsItemDeactivatedAfterEdit();
        },
        "The voxel asteroid grid's seed (the reference game counts these "
        "through its session)");
    changed |= IMComponents::Slider("Asteroid Level", system->asteroid_level,
                                    1, 2, "2: more of the rare kind");
    changed |= IMComponents::Row(
        "Prime Atmosphere",
        [&] {
          ImGui::InputInt("##prime_atmosphere",
                          &system->prime_atmosphere_variant);
          return ImGui::IsItemDeactivatedAfterEdit();
        },
        "The atmosphere variant prime planets' points carry; -1: none");
    changed |= IMComponents::Row(
        "Prime Terrain",
        [&] {
          ImGui::InputInt("##prime_terrain", &system->prime_terrain_variant);
          return ImGui::IsItemDeactivatedAfterEdit();
        },
        "The terrain rules variant prime planets' points carry; -1: none");
    changed |= IMComponents::Row(
        "Special Terrain",
        [&] {
          ImGui::InputInt("##special_terrain",
                          &system->special_terrain_variant);
          return ImGui::IsItemDeactivatedAfterEdit();
        },
        "The terrain rules variant a special system's planets' points "
        "carry (they are all prime); -1: the prime one");
    changed |= IMComponents::Row(
        "Grid Centre",
        [&] {
          return ImGui::InputInt3("##grid_centre", system->grid_centre,
                                  ImGuiInputTextFlags_EnterReturnsTrue);
        },
        "The grid cell the voxel asteroids are about (a viewer's)");
    IMComponents::EndDisabledIf();
  } else if (auto* tiles =
                 dynamic_cast<PCG::TileSolverSource*>(spawner.source.get())) {
    static const IMComponents::AssetKind kTileSet = {"Tile Set",
                                                     ICON_FA_TABLE_CELLS,
                                                     {".tileset"}};
    changed |= _Path("Tile Set", tiles->tile_set,
                     "The tiles and the rules they meet by (.tileset)",
                     kTileSet);
    if (tiles->tile_set.empty()) {
      if (IMComponents::HelpBox("Choose a tile set, or make a new one",
                                IMComponents::Message::Info, "New Tile Set")) {
        tiles->tile_set = AssetTemplates::Create(
            *AssetTemplates::Find("Tile Set"),
            Runtime::Project().AbsolutePath("tilesets"));
        if (!tiles->tile_set.empty()) {
          changed = true;
          EditorEvents::open_tile_set(tiles->tile_set);
        }
      }
    } else if (ImGui::Button(ICON_FA_PEN " Edit Tile Set")) {
      EditorEvents::open_tile_set(tiles->tile_set);
    }
    changed |= IMComponents::Row(
        "Size",
        [&] {
          if (!ImGui::InputInt3("##size", &tiles->size.x,
                                ImGuiInputTextFlags_EnterReturnsTrue))
            return false;
          tiles->size = glm::clamp(tiles->size, glm::ivec3(1), glm::ivec3(512));
          return true;
        },
        "Cells across x, up y (layers) and across z");
    changed |= IMComponents::Row(
        "Cell Size",
        [&] {
          return ImGui::InputFloat3("##cell_size", &tiles->cell_size.x, "%.2f",
                                    ImGuiInputTextFlags_EnterReturnsTrue);
        },
        "Metres between cell centres along x, y and z");
    changed |= _Seed(tiles->seed);
    changed |= IMComponents::Slider(
        "Attempts", tiles->attempts, 1, 100,
        "Fresh starts after a dead end before giving up");
  } else if (auto* parts = dynamic_cast<PCG::PartGrammarSource*>(
                 spawner.source.get())) {
    static const IMComponents::AssetKind kGrammar = {
        "Part Grammar", ICON_FA_SITEMAP, {".partgrammar"}};
    changed |= _Path("Part Grammar", parts->grammar,
                     "The parts and the rules they grow by (.partgrammar)",
                     kGrammar);
    if (parts->grammar.empty()) {
      if (IMComponents::HelpBox("Choose a part grammar, or make a new one",
                                IMComponents::Message::Info,
                                "New Part Grammar")) {
        parts->grammar = AssetTemplates::Create(
            *AssetTemplates::Find("Part Grammar"),
            Runtime::Project().AbsolutePath("grammars"));
        if (!parts->grammar.empty()) {
          changed = true;
          EditorEvents::open_part_grammar(parts->grammar);
        }
      }
    } else if (ImGui::Button(ICON_FA_PEN " Edit Part Grammar")) {
      EditorEvents::open_part_grammar(parts->grammar);
    }
    changed |= _Seed(parts->seed);
    changed |= IMComponents::Slider(
        "Attempts", parts->attempts, 1, 100,
        "Fresh starts when a build falls short of an At Least count");
  } else if (auto* plant =
                 dynamic_cast<PCG::LSystemSource*>(spawner.source.get())) {
    static const IMComponents::AssetKind kLSystem = {"L-System", ICON_FA_TREE,
                                                     {".lsystem"}};
    changed |= _Path("L-System", plant->system,
                     "The plant: its branches and the models its marks place "
                     "(.lsystem)",
                     kLSystem);
    if (plant->system.empty()) {
      if (IMComponents::HelpBox("Choose an L-system, or make a new one",
                                IMComponents::Message::Info,
                                "New L-System")) {
        plant->system = AssetTemplates::Create(
            *AssetTemplates::Find("L-System"),
            Runtime::Project().AbsolutePath("plants"));
        if (!plant->system.empty()) {
          changed = true;
          EditorEvents::open_l_system(plant->system);
        }
      }
    } else if (ImGui::Button(ICON_FA_PEN " Edit L-System")) {
      EditorEvents::open_l_system(plant->system);
    }
    changed |= IMComponents::Row(
        "Variant",
        [&] {
          if (!ImGui::InputInt("##variant", &plant->variant, 1, 1,
                               ImGuiInputTextFlags_EnterReturnsTrue))
            return false;
          plant->variant = std::max(0, plant->variant);
          return true;
        },
        "Which of the plant's variants, each grown from its own seed; 0: "
        "the asset's own");
  } else if (auto* fleet = dynamic_cast<ProcWorld::FleetSource*>(
                 spawner.source.get())) {
    changed |= _Path("Content", fleet->content_path,
                     "JSON vehicle content, relative to the project");
    changed |= _Seed(fleet->seed);
    changed |= IMComponents::Input(
        "Lawless", fleet->lawless,
        "Some vehicles change class at the content's chances");
    changed |= IMComponents::Input(
        "Legacy Colours", fleet->legacy_colours,
        "Palettes drawn the older way, as old saves keep");
    for (const auto& [label, bound] :
         {std::pair{"Bounds Min", &fleet->bounds_min},
          {"Bounds Max", &fleet->bounds_max}})
      changed |= IMComponents::Row(
          label,
          [&] {
            return ImGui::InputFloat3(label, &bound->x, "%.1f",
                                      ImGuiInputTextFlags_EnterReturnsTrue);
          },
          "The box the vehicles stand in, in the spawner's space (metres)");
  }
  // The source's sets of points, as its content offers them
  const std::filesystem::path root = Runtime::Project().AbsolutePath("");
  if (!spawner.source->Outputs(root).empty())
    changed |= IMComponents::Pick(
        "Points", spawner.source->output,
        [&] { return spawner.source->Outputs(root); }, "",
        "Which of the source's sets of points it makes (its content's)",
        "The first");
}

// The names of the attributes the source's points have, sorted
static std::vector<std::string> _AttributeNames(
    const PCG::SpawnerGenerator& spawner) {
  std::vector<std::string> names;
  for (const PCG::Point& point : spawner.points)
    for (const auto& [name, value] : point.attributes.items())
      if (std::find(names.begin(), names.end(), name) == names.end())
        names.push_back(name);
  std::sort(names.begin(), names.end());
  return names;
}

// Instances: the default model and one per value of the chosen attribute
static void _DrawInstances(PCG::SpawnerGenerator& spawner, bool& changed) {
  static const IMComponents::AssetKind model = {
      "None", ICON_FA_CUBE,
      EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Model)};
  const auto files = [] { return Runtime::Project().Files(model.extensions); };
  changed |= IMComponents::AssetField(
      "Model", spawner.model, model, files,
      "Each point's model unless Models By gives it one: a model file, a "
      "procmodel (procmodel:<descriptor>) or a primitive "
      "(primitive:sphere); none: those points get nothing");
  changed |= IMComponents::Pick(
      "Models By", spawner.model_attribute,
      [&] { return _AttributeNames(spawner); }, "",
      "The attribute whose value picks each point's model", "None",
      "The source hasn't made its points yet (see Points)");
  IMComponents::BeginDisabledIf(spawner.model_attribute.empty(),
                                "Models By");
  changed |= IMComponents::Input(
      "Value Is Model", spawner.attribute_is_model,
      "The attribute's value is the model source itself (a fleet's \"model\"), "
      "not a key of the table below");
  IMComponents::EndDisabledIf();
  int variants = spawner.model_variants;
  if (IMComponents::Row(
          "Variants",
          [&] {
            return ImGui::InputInt("##variants", &variants, 1, 4,
                                   ImGuiInputTextFlags_EnterReturnsTrue);
          },
          "Made models (.lsystem plants) come in this many variants, each "
          "point taking one by its seed; 1: all the same")) {
    spawner.model_variants = std::clamp(variants, 1, 256);
    changed = true;
  }
  int texture_size = spawner.texture_size;
  if (IMComponents::Row(
          "Texture Size",
          [&] {
            return ImGui::InputInt("##texture_size", &texture_size, 64, 256,
                                   ImGuiInputTextFlags_EnterReturnsTrue);
          },
          "A procmodel's composited textures (its point's \"textures\") at "
          "most this many pixels a side")) {
    spawner.texture_size = std::clamp(texture_size, 16, 8192);
    changed = true;
  }
  if (spawner.model_attribute.empty() || spawner.attribute_is_model)
    return;
  // A row per value the points have, as the table keys them (text)
  std::vector<std::string> values;
  for (const PCG::Point& point : spawner.points)
    if (const auto it = point.attributes.find(spawner.model_attribute);
        it != point.attributes.end()) {
      const std::string key =
          it->is_string() ? it->get<std::string>() : it->dump();
      if (std::find(values.begin(), values.end(), key) == values.end())
        values.push_back(key);
    }
  std::sort(values.begin(), values.end());
  if (values.empty())
    IMComponents::HelpBox("No point has " + spawner.model_attribute,
                          IMComponents::Message::Warning);
  if (!spawner.models.is_object())
    spawner.models = nlohmann::json::object();
  for (const std::string& value : values) {
    std::string source = spawner.models.value(value, std::string());
    if (IMComponents::AssetField(value, source, model, files,
                                 "Its points' model; none: the Model")) {
      if (source.empty())
        spawner.models.erase(value);
      else
        spawner.models[value] = source;
      changed = true;
    }
  }
}

// JSON pointers to `value`'s settings under `at`: objects opened, arrays
// and values whole
static void _Pointers(const nlohmann::json& value, const std::string& at,
                      std::vector<std::string>& out) {
  if (!value.is_object()) {
    if (!at.empty())
      out.push_back(at);
    return;
  }
  for (const auto& [key, child] : value.items()) {
    std::string escaped;
    for (const char c : key)
      escaped += c == '~' ? "~0" : c == '/' ? "~1" : std::string(1, c);
    _Pointers(child, at + "/" + escaped, out);
  }
}

// A spawner component at its defaults with the fields it sets
static nlohmann::json _Component(const std::string& key,
                                 const nlohmann::json& set) {
  nlohmann::json component = SceneSerializer::ComponentDefaults(key);
  component.merge_patch(set);
  return component;
}

// The components each spawned entity gets, each with its fields (its
// defaults until set); bindings into /components/<key>/<field> set them per
// point
static void _DrawComponents(PCG::SpawnerGenerator& spawner, bool& changed) {
  if (!IMComponents::Foldout("Components", true))
    return;
  std::string remove;
  for (auto& [key, value] : spawner.components.items()) {
    ImGui::PushID(key.c_str());
    const bool open = IMComponents::Foldout(key.c_str(), true);
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 50.0f);
    if (ImGui::SmallButton("Remove"))
      remove = key;
    if (open) {
      ImGui::Indent();
      nlohmann::ordered_json fields = _Component(key, value);
      if (IMComponents::JsonFields(fields)) {
        value = nlohmann::json(fields);
        changed = true;
      }
      ImGui::Unindent();
    }
    ImGui::PopID();
  }
  if (!remove.empty()) {
    spawner.components.erase(remove);
    changed = true;
  }
  std::string adding;
  if (IMComponents::Pick(
          "Add Component", adding,
          [&] {
            std::vector<std::string> keys;
            for (const std::string& key : SceneSerializer::ComponentKeys())
              if (!spawner.components.contains(key))
                keys.push_back(key);
            return keys;
          },
          "Choose...",
          "A component each spawned entity gets: one a scene stores, or "
          "another's key typed in") &&
      !adding.empty() && !spawner.components.contains(adding)) {
    spawner.components[adding] = nlohmann::json::object();
    changed = true;
  }
}

// Why a binding does nothing, and the fix's button (empty: it works). With
// no points built yet its attribute can't be judged
struct BindingProblem {
  std::string text;
  std::string action;
};
static BindingProblem _Problem(const PCG::SpawnerGenerator& spawner,
                               const PCG::SpawnerGenerator::Binding& binding) {
  if (binding.attribute.empty() || binding.setting.empty())
    return {"Choose an attribute and the setting it sets", ""};
  if (!spawner.points.empty() &&
      std::none_of(spawner.points.begin(), spawner.points.end(),
                   [&](const PCG::Point& point) {
                     return point.attributes.contains(binding.attribute);
                   }))
    return {"The points have no '" + binding.attribute + "'", "Remove"};
  const std::string components = "/components/";
  if (binding.setting.starts_with(components)) {
    const std::string rest = binding.setting.substr(components.size());
    const std::string key = rest.substr(0, rest.find('/'));
    if (!spawner.components.contains(key))
      return {"The spawner adds no " + key + " component", "Add " + key};
    std::vector<std::string> fields;
    _Pointers(_Component(key, spawner.components[key]), components + key,
              fields);
    if (std::find(fields.begin(), fields.end(), binding.setting) ==
        fields.end())
      return {key + " has no field " + rest.substr(key.size()), "Remove"};
  } else if (spawner.template_profile.empty()) {
    return {"No template to set " + binding.setting + " on", "Remove"};
  }
  return {};
}

static void _DrawBindings(PCG::SpawnerGenerator& spawner, bool& changed) {
  if (!IMComponents::Foldout("Bindings", true))
    return;
  int remove = -1;
  for (size_t i = 0; i < spawner.bindings.size(); ++i) {
    PCG::SpawnerGenerator::Binding& binding = spawner.bindings[i];
    ImGui::PushID(static_cast<int>(i));
    if (const BindingProblem problem = _Problem(spawner, binding);
        !problem.text.empty() &&
        IMComponents::HelpBox(problem.text, IMComponents::Message::Warning,
                              problem.action.empty()
                                  ? nullptr
                                  : problem.action.c_str())) {
      if (problem.action == "Remove") {
        remove = static_cast<int>(i);
      } else {
        // "Add <key>"
        spawner.components[problem.action.substr(4)] =
            nlohmann::json::object();
        changed = true;
      }
    }
    changed |= IMComponents::Pick(
        "Attribute", binding.attribute,
        [&] { return _AttributeNames(spawner); },
        "Choose...",
        "The point's attribute (those of the source's points; see Points)",
        nullptr, "The source hasn't made its points yet (see Points)");
    changed |= IMComponents::Pick(
        "Setting", binding.setting,
        [&] {
          std::vector<std::string> settings;
          if (!spawner.template_profile.empty()) {
            nlohmann::json profile = PCG::LoadProfile(
                Runtime::Project().AbsolutePath(spawner.template_profile));
            if (profile.is_object())
              profile.erase("type");
            _Pointers(profile, "", settings);
          }
          for (const auto& [key, value] : spawner.components.items())
            _Pointers(_Component(key, value), "/components/" + key,
                      settings);
          return settings;
        },
        "Choose...",
        "What it sets: one of the template's settings, or a field of a "
        "component the spawner adds (/components/...)",
        nullptr, "Choose a Template or add a component first");
    std::string table = binding.table.is_null() ? "" : binding.table.dump();
    if (IMComponents::InputText(
            "Table", table, "{\"0\": \"worldgen/lush.json\"}",
            "Optional: the setting's value for each of the attribute's "
            "(JSON object); one it doesn't list keeps the template's")) {
      const nlohmann::json parsed =
          nlohmann::json::parse(table, nullptr, false);
      if (table.empty() || parsed.is_object()) {
        binding.table = table.empty() ? nlohmann::json() : parsed;
        changed = true;
      }
    }
    if (ImGui::SmallButton("Remove"))
      remove = static_cast<int>(i);
    ImGui::Separator();
    ImGui::PopID();
  }
  if (remove >= 0) {
    spawner.bindings.erase(spawner.bindings.begin() + remove);
    changed = true;
  }
  if (ImGui::SmallButton("Add Binding")) {
    spawner.bindings.emplace_back();
    changed = true;
  }
}

static void _DrawPoints(ResourceID id, const PCG::SpawnerGenerator& spawner) {
  if (!IMComponents::Foldout("Points") || spawner.points.empty())
    return;
  // The spawner's volume: its spawned generators are its children
  auto& ecs = ECS::Main();
  Entity volume = entt::null;
  for (auto [entity, component] : ecs.View<VolumeComponent>().each())
    if (component.generator_id == id)
      volume = entity;
  constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg |
                                    ImGuiTableFlags_BordersInnerV |
                                    ImGuiTableFlags_SizingStretchProp;
  if (!ImGui::BeginTable("##points", 2, flags))
    return;
  ImGui::TableSetupColumn("Point", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("Attributes");
  ImGui::TableHeadersRow();
  for (const PCG::Point& point : spawner.points) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    // Selects what was spawned there
    if (ImGui::Selectable(point.name.c_str()) && volume != entt::null)
      for (const Entity child : ecs.Get<TransformComponent>(volume).children_)
        if (ecs.Get<TransformComponent>(child).name_ == point.name)
          Runtime::State().SelectEntity(child);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(point.attributes.dump().c_str());
  }
  ImGui::EndTable();
}

static void _DrawSpawner(ResourceID id) {
  auto resource =
      EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
          id);
  if (!resource || !resource->Get() ||
      resource->GetGeneratorType() != PCG::GeneratorType::Spawner) {
    IMComponents::Label("The generator no longer exists", EditorColor::text_dim);
    return;
  }
  auto& spawner = static_cast<PCG::SpawnerGenerator&>(*resource->Get());

  bool changed = false;
  _DrawSource(spawner, changed);
  static const char* const outputs[] = {"Entities", "Instances"};
  int output = static_cast<int>(spawner.output);
  if (IMComponents::Choice(
          "Output", output, outputs, IM_ARRAYSIZE(outputs),
          "Entities: an entity per point, with its components and a "
          "generator from the Template. Instances: a model per point, drawn "
          "instanced where it can be")) {
    spawner.output = static_cast<PCG::SpawnOutput>(output);
    changed = true;
  }
  if (spawner.output == PCG::SpawnOutput::Instances) {
    _DrawInstances(spawner, changed);
    changed |= ImGui::Button("Regenerate");
    char timing[32];
    std::snprintf(timing, sizeof(timing), "%.1f", spawner.build_ms);
    _Status(spawner.error, std::to_string(spawner.points.size()) +
                               " points (" + timing + " ms)");
    _DrawPoints(id, spawner);
    if (changed)
      _RequestRebuild(id);
    return;
  }
  static const IMComponents::AssetKind profile = {
      "Generator", ICON_FA_DIAGRAM_PROJECT, {".generator"}};
  changed |= IMComponents::AssetField(
      "Template", spawner.template_profile, profile,
      [] { return Runtime::Project().Files(profile.extensions); },
      "The generator profile each point's generator starts from; drop a "
      ".generator from the asset browser, or pick one");
  const bool generators = !spawner.template_profile.empty();
  if (generators && !spawner.components.empty()) {
    const std::string name =
        std::filesystem::path(spawner.template_profile).stem().string();
    if (IMComponents::HelpBox("Each point gets a generator from " + name +
                                  " as well as the components",
                              IMComponents::Message::Info,
                              "Clear Template")) {
      spawner.template_profile.clear();
      changed = true;
    }
  } else if (!generators && spawner.components.empty()) {
    IMComponents::HelpBox(
        "The points get nothing: choose a Template, or add Components",
        IMComponents::Message::Warning);
  }
  const char* needs_template =
      "Needs a Template: this is for the generators it spawns";
  IMComponents::BeginDisabledIf(!generators, needs_template);
  changed |= IMComponents::Pick(
      "Edits Folder", spawner.edits_folder, _Folders, "",
      "Where each spawned generator keeps its hand edits, one file per "
      "point; a new folder can be typed in",
      "edits/<this volume's name>");
  IMComponents::EndDisabledIf();
  _DrawBindings(spawner, changed);
  _DrawComponents(spawner, changed);
  // Applied to the spawned generators as they are, without a respawn
  IMComponents::BeginDisabledIf(!generators, needs_template);
  bool activation = IMComponents::Drag(
      "Active Within", spawner.activation_distance, 10.0f, 0.0f, 1.0e7f,
      "%.0f m",
      "A spawned generator works fully (a planet streams) only with a "
      "viewer this near its surface, else it shows a stand-in; 0: always");
  int max_active = static_cast<int>(spawner.max_active);
  activation |= IMComponents::Row(
      "Max Active",
      [&] {
        return ImGui::InputInt("##max_active", &max_active, 1, 1,
                               ImGuiInputTextFlags_EnterReturnsTrue);
      },
      "At most this many active at once, the nearest; 0: no cap");
  spawner.max_active = static_cast<uint32_t>(std::max(max_active, 0));
  activation |= IMComponents::Checkbox("HLOD", &spawner.hlod);
  if (spawner.hlod) {
    static const IMComponents::AssetKind model = {
        "Sphere", ICON_FA_CUBE,
        EditorIcons::GetAssetExtensions(EditorIcons::AssetKind::Model)};
    activation |= IMComponents::AssetField(
        "HLOD Model", spawner.hlod_source, model,
        [] { return Runtime::Project().Files(model.extensions); },
        "What stands in for each inactive one, at its extent (a model of "
        "radius 1 covers a planet), in the colour its system gives it; "
        "none: a sphere");
  }
  IMComponents::EndDisabledIf();
  if (activation)
    Runtime::Project().MarkSceneDirty();
  changed |= ImGui::Button("Regenerate");

  char timing[32];
  std::snprintf(timing, sizeof(timing), "%.1f", spawner.build_ms);
  _Status(spawner.error, std::to_string(spawner.points.size()) + " points, " +
                             std::to_string(spawner.spawned) + " spawned (" +
                             timing + " ms)");
  _DrawPoints(id, spawner);

  if (changed)
    _RequestRebuild(id);
}

static void _DrawGraph(ResourceID id) {
  auto resource =
      EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
          id);
  if (!resource || !resource->Get() ||
      resource->GetGeneratorType() != PCG::GeneratorType::Graph) {
    IMComponents::Label("The generator no longer exists", EditorColor::text_dim);
    return;
  }
  auto& generator = static_cast<PCG::GeneratorGraph&>(*resource->Get());

  static const IMComponents::AssetKind graph = {
      "PCG Graph", ICON_FA_DIAGRAM_PROJECT, {".pcggraph"}};
  if (IMComponents::AssetField(
          "Graph", generator.graph_path, graph,
          [] { return Runtime::Project().Files(graph.extensions); },
          "The PCG graph it runs; drop a .pcggraph from the asset browser, "
          "or pick one")) {
    if (!generator.graph_path.empty() &&
        !generator.Load(
            Runtime::Project().AbsolutePath(generator.graph_path).string()))
      Logger::getInstance().Log(
          LogLevel::Error, "Can't read the graph " + generator.graph_path);
    _RequestRebuild(id);
  }
  ImGui::BeginDisabled(generator.graph_path.empty());
  if (ImGui::Button(ICON_FA_PEN_TO_SQUARE " Edit"))
    EditorEvents::open_pcg_graph(generator.graph_path);
  ImGui::EndDisabled();
  IMComponents::Tooltip("Open the graph in the PCG Graph tab");
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_PLUS " New")) {
    const std::string path = AssetTemplates::Create(
        *AssetTemplates::Find("PCG Graph"),
        Runtime::Project().AbsolutePath("graphs"));
    if (!path.empty()) {
      generator.graph_path = path;
      generator.Load(Runtime::Project().AbsolutePath(path).string());
      _RequestRebuild(id);
      EditorEvents::open_pcg_graph(path);
    }
  }
  IMComponents::Tooltip("An empty graph asset for this generator, in graphs/");
  if (!generator.graph_path.empty() && !generator.IsCompiled())
    IMComponents::Label("The graph doesn't compile", EditorColor::text_dim);

  // How its terrain streams: sizes make the blocks again, reach doesn't
  IMComponents::SectionTitle("Terrain");
  PCG::GeneratorGraph::Terrain& terrain = generator.terrain;
  bool remake = IMComponents::Drag(
      "Block size", terrain.block_size, 1.0f, 1.0f, 100000.0f, "%.0f m",
      "A finest block's side; each coarser level's is twice the one before");
  remake |= IMComponents::Slider(
      "Block samples", terrain.block_samples, 2, 129,
      "Samples along a block's side, at every level: its detail");
  remake |= IMComponents::Slider(
      "Levels", terrain.levels, 1, 12,
      "How many sizes of block, the coarsest the block size times "
      "2^(levels - 1); far blocks are coarser");
  bool moved = IMComponents::Drag(
      "View distance", terrain.view_distance, 10.0f, 0.0f, 1000000.0f,
      "%.0f m", "How far from the viewer blocks load");
  moved |= IMComponents::Input(
      "Endless", terrain.endless,
      "Blocks everywhere around the viewer, as godot_voxel's "
      "VoxelLodTerrain; off: only inside the volume's bounds");
  static const IMComponents::AssetKind material = {
      "Material", ICON_FA_CIRCLE_HALF_STROKE, {".material", ".mat"}};
  moved |= IMComponents::AssetField(
      "Material", terrain.material, material,
      [] { return Runtime::Project().Files(material.extensions); },
      "The material asset its blocks draw with; drop a .material from the "
      "asset browser, or pick one. None: the default material");
  if (ImGui::Button(ICON_FA_PLUS " New material")) {
    const std::string path = AssetTemplates::Create(
        *AssetTemplates::Find("Material"),
        Runtime::Project().AbsolutePath("materials"));
    if (!path.empty()) {
      terrain.material = path;
      moved = true;
    }
  }
  IMComponents::Tooltip(
      "A new material asset for its blocks, in materials/; select it in the "
      "asset browser to edit it");

  // Material layers, blended by the graph's Output Weight nodes: shown as
  // set, nothing made again
  IMComponents::SectionTitle("Layers");
  const bool weighted = generator.WeightLayers() != 0;
  if (!terrain.layers.empty() && !weighted)
    IMComponents::Label("The graph has no Output Weight node: its blocks "
                        "draw with the material above",
                        EditorColor::text_dim);
  for (size_t i = 0; i < terrain.layers.size(); ++i) {
    PCG::GeneratorGraph::Layer& layer = terrain.layers[i];
    ImGui::PushID(static_cast<int>(i));
    const std::string number = std::to_string(i);
    moved |= IMComponents::AssetField(
        "Layer " + number, layer.material, material,
        [] { return Runtime::Project().Files(material.extensions); },
        ("Shows where Output Weight nodes with layer " + number +
         " weigh most; its base colour, metallic, roughness and albedo map")
            .c_str());
    moved |= IMComponents::Drag(
        "Tiling", layer.tiling, 0.1f, 0.01f, 10000.0f, "%.1f m",
        "Metres per repeat of its albedo map, projected from three sides");
    if (ImGui::Button(ICON_FA_TRASH " Remove")) {
      terrain.layers.erase(terrain.layers.begin() + i);
      moved = true;
      ImGui::PopID();
      break;
    }
    ImGui::PopID();
  }
  ImGui::BeginDisabled(terrain.layers.size() >= PCG::Sample::kLayers);
  if (ImGui::Button(ICON_FA_PLUS " Add layer")) {
    terrain.layers.emplace_back();
    moved = true;
  }
  ImGui::EndDisabled();
  IMComponents::Tooltip("Layer n shows where the graph's Output Weight nodes "
                        "with layer n weigh most (UE's landscape layers)");
  if (remake)
    _RequestRebuild(id);
  else if (moved)
    Runtime::Project().MarkSceneDirty();
}

void ReloadGraph(const std::string& graph) {
  for (auto [entity, volume] : ECS::Main().View<VolumeComponent>().each()) {
    auto resource =
        EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
            volume.generator_id);
    if (!resource || !resource->Get() ||
        resource->GetGeneratorType() != PCG::GeneratorType::Graph)
      continue;
    auto& generator = static_cast<PCG::GeneratorGraph&>(*resource->Get());
    if (generator.graph_path != graph)
      continue;
    generator.Load(Runtime::Project().AbsolutePath(graph).string());
    volume.dirty = true;
  }
}

void OpenGraph(Entity entity) {
  const auto* volume = ECS::Main().Reg().try_get<VolumeComponent>(entity);
  if (!volume)
    return;
  auto resource =
      EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
          volume->generator_id);
  if (!resource || !resource->Get() ||
      resource->GetGeneratorType() != PCG::GeneratorType::Graph)
    return;
  const auto& generator = static_cast<PCG::GeneratorGraph&>(*resource->Get());
  if (!generator.graph_path.empty())
    EditorEvents::open_pcg_graph(generator.graph_path);
}

void Draw(ResourceID id) {
  auto resource =
      EngineContext::resourceManager().GetResourceAs<PCG::GeneratorResource>(
          id);
  if (!resource)
    return;
  ImGui::PushID(static_cast<int>(id));
  // Long texts wrap in the narrow Inspector
  ImGui::PushTextWrapPos(0.0f);
  if (resource->Get() &&
      !ProcWorld::WriteSettings(*resource->Get()).is_null())
    _DrawProfile(id, *resource);
  switch (resource->GetGeneratorType()) {
    case PCG::GeneratorType::Region:
      _DrawRegion(id);
      break;
    case PCG::GeneratorType::Planet:
      _DrawPlanet(id);
      break;
    case PCG::GeneratorType::Spawner:
      _DrawSpawner(id);
      break;
    case PCG::GeneratorType::Graph:
      _DrawGraph(id);
      break;
    default:
      break;
  }
  ImGui::PopTextWrapPos();
  ImGui::PopID();
}

void Create(Entity entity, PCG::GeneratorType type) {
  auto& ecs = ECS::Main();
  VolumeComponent& volume = ecs.Get<VolumeComponent>(entity);
  auto [id, resource] =
      EngineContext::resourceManager().Create<PCG::GeneratorResource>(
          PCG::GetGeneratorTypeName(type));
  switch (type) {
    case PCG::GeneratorType::Region:
      resource->SetGenerator(std::make_unique<ProcWorld::RegionGenerator>());
      break;
    case PCG::GeneratorType::Planet: {
      auto planet = std::make_unique<ProcWorld::PlanetGenerator>();
      if (!ecs.Has<ActivationComponent>(entity))
        ecs.Add<ActivationComponent>(entity).distance =
            planet->terrain.generation_radius;
      if (!ecs.Has<HlodComponent>(entity))
        ecs.Add<HlodComponent>(entity);
      resource->SetGenerator(std::move(planet));
      break;
    }
    case PCG::GeneratorType::Spawner:
      resource->SetGenerator(std::make_unique<PCG::SpawnerGenerator>());
      break;
    default:
      resource->SetGenerator(PCG::CreateGenerator(type));
      break;
  }
  volume.generator_id = id;
  volume.dirty = true;
}

Entity AddGenerator(Entity world, PCG::GeneratorType type) {
  auto& ecs = ECS::Main();
  const Entity entity =
      std::get<0>(ecs.CreateEntity(PCG::GetGeneratorTypeName(type), world));
  ecs.Add<VolumeComponent>(entity);
  Create(entity, type);
  return entity;
}

}  // namespace GeneratorProperties
