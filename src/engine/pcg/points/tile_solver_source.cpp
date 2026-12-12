#include "tile_solver_source.h"

#include <fstream>

#include <glm/gtc/constants.hpp>

namespace PCG {

namespace {

constexpr const char* kTurnNames[] = {"none", "half", "quarter"};

nlohmann::json _Faces(const std::array<std::string, Math::kTileFaces>& faces) {
  nlohmann::json out = nlohmann::json::object();
  for (int f = 0; f < Math::kTileFaces; ++f)
    if (!faces[f].empty())
      out[kTileFaceNames[f]] = faces[f];
  return out;
}

void _Faces(const nlohmann::json& in,
            std::array<std::string, Math::kTileFaces>& faces) {
  if (!in.is_object())
    return;
  for (int f = 0; f < Math::kTileFaces; ++f)
    faces[f] = in.value(kTileFaceNames[f], std::string());
}

}  // namespace

nlohmann::json WriteTileSet(const TileSetFile& file) {
  nlohmann::json tiles = nlohmann::json::array();
  for (size_t i = 0; i < file.set.tiles.size(); ++i) {
    const Math::Tile& tile = file.set.tiles[i];
    tiles.push_back(
        {{"name", tile.name},
         {"model", i < file.models.size() ? file.models[i] : std::string()},
         {"weight", tile.weight},
         {"turns", kTurnNames[static_cast<int>(tile.turns)]},
         {"sockets", _Faces(tile.sockets)}});
  }
  nlohmann::json pairs = nlohmann::json::array();
  for (const auto& [a, b] : file.set.pairs)
    pairs.push_back({a, b});
  return {{"tiles", tiles},
          {"pairs", pairs},
          {"boundary", _Faces(file.set.boundary)}};
}

bool ReadTileSet(const nlohmann::json& in, TileSetFile& file,
                 std::string& error) {
  if (!in.is_object() || !in.contains("tiles") || !in["tiles"].is_array()) {
    error = "Not a tile set: it has no \"tiles\" list";
    return false;
  }
  file = {};
  try {
    for (const nlohmann::json& t : in["tiles"]) {
      Math::Tile& tile = file.set.tiles.emplace_back();
      tile.name = t.value("name", std::string());
      tile.weight = t.value("weight", 1.0f);
      const std::string turns = t.value("turns", std::string("none"));
      for (int i = 0; i < 3; ++i)
        if (turns == kTurnNames[i])
          tile.turns = static_cast<Math::TileTurns>(i);
      if (const auto it = t.find("sockets"); it != t.end())
        _Faces(*it, tile.sockets);
      file.models.push_back(t.value("model", std::string()));
    }
    if (const auto it = in.find("pairs"); it != in.end())
      for (const nlohmann::json& pair : *it)
        file.set.pairs.emplace_back(pair.at(0).get<std::string>(),
                                    pair.at(1).get<std::string>());
    if (const auto it = in.find("boundary"); it != in.end())
      _Faces(*it, file.set.boundary);
  } catch (const nlohmann::json::exception& e) {
    error = std::string("Not a tile set: ") + e.what();
    return false;
  }
  return true;
}

bool LoadTileSet(const std::filesystem::path& path, TileSetFile& file,
                 std::string& error) {
  std::ifstream stream(path);
  if (!stream) {
    error = "Can't open " + path.generic_string();
    return false;
  }
  const nlohmann::json in = nlohmann::json::parse(stream, nullptr, false);
  if (in.is_discarded()) {
    error = path.filename().string() + " isn't valid JSON";
    return false;
  }
  return ReadTileSet(in, file, error);
}

bool SaveTileSet(const std::filesystem::path& path, const TileSetFile& file,
                 std::string& error) {
  std::ofstream stream(path, std::ios::binary);
  if (!stream) {
    error = "Can't write " + path.generic_string();
    return false;
  }
  stream << WriteTileSet(file).dump(2) << '\n';
  return true;
}

nlohmann::json TileSolverSource::Write() const {
  return {{"type", Type()},
          {"tile_set", tile_set},
          {"size", {size.x, size.y, size.z}},
          {"cell_size", {cell_size.x, cell_size.y, cell_size.z}},
          {"seed", seed},
          {"attempts", attempts}};
}

void TileSolverSource::Read(const nlohmann::json& in) {
  tile_set = in.value("tile_set", tile_set);
  if (const auto it = in.find("size"); it != in.end())
    size = {it->at(0).get<int>(), it->at(1).get<int>(), it->at(2).get<int>()};
  if (const auto it = in.find("cell_size"); it != in.end())
    cell_size = {it->at(0).get<float>(), it->at(1).get<float>(),
                 it->at(2).get<float>()};
  seed = in.value("seed", seed);
  attempts = in.value("attempts", attempts);
}

void TilePoints(const TileSetFile& file, const Math::TileGrid& grid,
                glm::vec3 cell_size, std::vector<Point>& points) {
  const glm::vec2 centre =
      0.5f * glm::vec2(grid.size.x - 1, grid.size.z - 1) *
      glm::vec2(cell_size.x, cell_size.z);
  for (int y = 0; y < grid.size.y; ++y)
    for (int z = 0; z < grid.size.z; ++z)
      for (int x = 0; x < grid.size.x; ++x) {
        const Math::TileCell& cell = grid.at({x, y, z});
        if (cell.tile < 0 ||
            static_cast<size_t>(cell.tile) >= file.models.size() ||
            file.models[cell.tile].empty())
          continue;
        Point& point = points.emplace_back();
        point.name = "Tile " + std::to_string(x) + "," + std::to_string(y) +
                     "," + std::to_string(z);
        point.position = {x * cell_size.x - centre.x, y * cell_size.y,
                          z * cell_size.z - centre.y};
        point.rotation = glm::angleAxis(
            cell.turn * glm::half_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
        point.attributes = {{"model", file.models[cell.tile]},
                            {"tile", file.set.tiles[cell.tile].name},
                            {"turn", cell.turn},
                            {"x", x},
                            {"y", y},
                            {"z", z}};
      }
}

bool TileSolverSource::Build(const std::filesystem::path& root,
                             std::vector<Point>& points,
                             std::string& error) const {
  if (tile_set.empty()) {
    error = "No tile set chosen";
    return false;
  }
  TileSetFile file;
  if (!LoadTileSet(root / tile_set, file, error))
    return false;
  Math::TileGrid grid;
  if (!Math::SolveTiles(file.set, size, seed, {}, grid, error, attempts))
    return false;
  TilePoints(file, grid, cell_size, points);
  return true;
}

}  // namespace PCG
