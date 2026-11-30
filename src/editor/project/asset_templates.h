#ifndef ASSET_TEMPLATES_H
#define ASSET_TEMPLATES_H

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// The engine's own files the editor makes new ones of, as Unity's Assets >
// Create and UE's content browser Add menu: each kind's default file
namespace AssetTemplates {

struct Template {
  const char* name;  // in menus, e.g. "Material"
  const char* icon;
  const char* file;  // a new one's name, e.g. "New Material.material"
  // Writes a new one at `path` (absolute); false when it can't
  std::function<bool(const std::filesystem::path& path)> write;
};

const std::vector<Template>& All();

// A new `kind` in `folder` (absolute), under the first free of its name,
// "<name> 2", ...: its project-relative path; empty (logged) when it can't
// be written
// TODO: named on creation (an inline rename in the asset browser)
std::string Create(const Template& kind, const std::filesystem::path& folder);

// The template named `name`; null: none
const Template* Find(const std::string& name);

}  // namespace AssetTemplates

#endif  // ASSET_TEMPLATES_H
