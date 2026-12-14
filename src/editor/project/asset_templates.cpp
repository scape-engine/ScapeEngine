#include "asset_templates.h"

#include <fstream>

#include "content_json.h"
#include "editor/runtime/runtime.h"
#include "editor/vendor/IconFontCppHeaders/IconsFontAwesome6.h"
#include "engine/content/loaders/texture_array_loader.h"
#include "engine/core/logger.h"
#include "engine/ecs/world.h"
#include "engine/paging/level_bands.h"
#include "engine/pcg/graph/graph_serializer.h"
#include "engine/pcg/graph/node_types.h"
#include "engine/pcg/points/l_system_source.h"
#include "engine/pcg/points/part_grammar_source.h"
#include "engine/pcg/points/tile_solver_source.h"
#include "engine/pcg/texture/shader_graph.h"
#include "engine/pcg/texture/texture_graph.h"
#include "engine/renderer/material/material_library.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_template.h"

namespace AssetTemplates {

namespace {

bool _WriteText(const std::filesystem::path& path, const std::string& text) {
  std::ofstream file(path, std::ios::binary);
  return file && (file << text);
}

}  // namespace

const std::vector<Template>& All() {
  static const std::vector<Template> templates = {
      // The default scene (File > New Scene's), made in a world of its own:
      // the open scene stays as it is
      {"Scene", ICON_FA_CLAPPERBOARD, "New Scene.scene",
       [](const std::filesystem::path& path) {
         ECS world;
         SceneTemplate().Create(world);
         return _WriteText(
             path, SceneSerializer::Serialize(
                       world, Runtime::Project().GetProject().path_)
                       .dump(2));
       }},
      {"Material", ICON_FA_CIRCLE_HALF_STROKE, "New Material.material",
       [](const std::filesystem::path& path) {
         return _WriteText(
             path, MaterialFile::Write(Content::MaterialData{},
                                       Runtime::Project().GetProject().path_)
                       .dump(2));
       }},
      {"PCG Graph", ICON_FA_DIAGRAM_PROJECT, "New Graph.pcggraph",
       [](const std::filesystem::path& path) {
         return PCG::GraphSerializer::SaveToFile(PCG::ProgramGraph(),
                                                 path.string());
       }},
      // A checker into Output Colour: something to see, and to replace
      {"Texture", ICON_FA_PALETTE, "New Texture.texture",
       [](const std::filesystem::path& path) {
         PCG::ProgramGraph graph;
         const uint32_t checker =
             PCG::NodeTypeDB::Instance()
                 .AddNode(graph,
                          static_cast<uint32_t>(PCG::NodeTypeID::Checker))
                 .id;
         PCG::ProgramGraph::Node& output = PCG::NodeTypeDB::Instance().AddNode(
             graph, static_cast<uint32_t>(PCG::NodeTypeID::OutputColour));
         output.gui_position = glm::vec2(320.0f, 0.0f);
         graph.Connect({checker, 0}, {output.id, 0});
         PCG::TextureGraph::Asset asset;
         asset.graph = PCG::GraphSerializer::ToJson(graph);
         return _WriteText(path, PCG::TextureGraph::Write(asset).dump(2));
       }},
      // A shader graph whose Material Output waits for its inputs
      {"Shader Graph", ICON_FA_CIRCLE_NODES, "New Shader Graph.shadergraph",
       [](const std::filesystem::path& path) {
         PCG::ProgramGraph graph;
         PCG::NodeTypeDB::Instance().AddNode(
             graph, static_cast<uint32_t>(PCG::NodeTypeID::MaterialOutput));
         PCG::ShaderGraph::Asset asset;
         asset.graph = PCG::GraphSerializer::ToJson(graph);
         return _WriteText(path, PCG::ShaderGraph::Write(asset).dump(2));
       }},
      // No layers yet; the project adds its images
      {"Texture Array", ICON_FA_LAYER_GROUP, "New Texture Array.texarray",
       [](const std::filesystem::path& path) {
         return _WriteText(
             path, Content::WriteTextureArray(Content::TextureArray{}).dump(2));
       }},
      // One plain tile that fills any grid; the project adds its own
      {"Tile Set", ICON_FA_TABLE_CELLS, "New Tile Set.tileset",
       [](const std::filesystem::path& path) {
         PCG::TileSetFile file;
         file.set.tiles.push_back({"Tile"});
         file.models.push_back("primitive:cube");
         return _WriteText(path, PCG::WriteTileSet(file).dump(2));
       }},
      // One plain part with nothing to grow; the project adds its own
      {"Part Grammar", ICON_FA_SITEMAP, "New Part Grammar.partgrammar",
       [](const std::filesystem::path& path) {
         PCG::PartGrammarFile file;
         file.grammar.parts.push_back({"Part"});
         file.models.push_back("primitive:cube");
         return _WriteText(path, PCG::WritePartGrammar(file).dump(2));
       }},
      // A single stem; the project writes its own rules
      {"L-System", ICON_FA_TREE, "New L-System.lsystem",
       [](const std::filesystem::path& path) {
         return _WriteText(path, PCG::WriteLSystem({}).dump(2));
       }},
      {"Object", ICON_FA_TREE, "New Object.object",
       [](const std::filesystem::path& path) {
         return _WriteText(path, Worldgen::Json::SaveRegionObject({}));
       }},
      // Level streaming (LevelBands), empty: the project fills them
      {"Level Ladder", ICON_FA_STAIRS, "New Ladder.levelladder",
       [](const std::filesystem::path& path) {
         return _WriteText(path,
                           LevelBands::Write(LevelBands::Ladder{}).dump(2));
       }},
      {"Level Mask", ICON_FA_LAYER_GROUP, "New Mask.levelmask",
       [](const std::filesystem::path& path) {
         return _WriteText(path, LevelBands::Write(LevelBands::Mask{}).dump(2));
       }},
      {"Level Bands", ICON_FA_LAYER_GROUP, "New Bands.levelbands",
       [](const std::filesystem::path& path) {
         return _WriteText(path,
                           LevelBands::Write(LevelBands::BandSet{}).dump(2));
       }},
  };
  return templates;
}

std::string Create(const Template& kind, const std::filesystem::path& folder) {
  const std::filesystem::path file = kind.file;
  std::filesystem::path path = folder / file;
  for (int n = 2; std::filesystem::exists(path); ++n)
    path = folder / (file.stem().string() + " " + std::to_string(n) +
                     file.extension().string());
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  if (!kind.write(path)) {
    Logger::getInstance().Log(LogLevel::Error,
                              "Can't write " + path.string());
    return {};
  }
  return Runtime::Project().RelativePath(path).generic_string();
}

const Template* Find(const std::string& name) {
  for (const Template& kind : All())
    if (name == kind.name)
      return &kind;
  return nullptr;
}

}  // namespace AssetTemplates
