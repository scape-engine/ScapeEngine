#ifndef PART_GRAMMAR_PANEL_H
#define PART_GRAMMAR_PANEL_H

#include <map>
#include <string>
#include <vector>

#include <boost/signals2/connection.hpp>

#include "editor/gui/asset_preview.h"
#include "editor/gui/inspectables/mesh_list_inspectable.h"
#include "editor/gui/window_base.h"
#include "engine/math/part_grammar.h"
#include "engine/pcg/points/part_grammar_source.h"

// A part grammar asset (.partgrammar, PCG::PartGrammarFile) in the right
// container while one is open: its base part, parts (model, own locators,
// rules per locator type, the locator it attaches by, its box), counts, and
// a turntable preview of a build grown again after each edit. Save
// writes it and rebuilds the spawners reading it. Opened from the asset
// browser or a Part Grammar source (EditorEvents::open_part_grammar)
class PartGrammarPanel : public WindowBase {
public:
  PartGrammarPanel();

  void Render() override;
  bool IsOpen() const { return !path_.empty(); }
  // With unsaved edits it asks first
  void Close();

private:
  // `path`: project-relative; with unsaved edits it asks first
  void Open(const std::string& path);
  bool Save();
  bool Dirty() const { return PCG::WritePartGrammar(file_) != saved_; }

  // Its model's locators and box, read once per model
  const PCG::PartGrammarFile& ModelData(const std::string& model);
  const std::vector<Math::PartLocator>& ModelLocators(const std::string& model) {
    return ModelData(model).grammar.parts[0].locators;
  }
  // The locator types part `index` has, its own and its model's
  std::vector<std::string> LocatorTypes(size_t index);
  std::vector<std::string> PartNames() const;
  // A part picker over the parts' names; `none` empties it (-1)
  bool PickPart(const char* label, int& part, const char* none,
                const char* tooltip);
  bool DrawPart(size_t index);
  void RemovePart(size_t index);
  bool DrawLimits();
  void DrawPreview();
  void DrawClosePrompt();

  std::string path_;  // project-relative; empty: none open
  PCG::PartGrammarFile file_;
  nlohmann::json saved_;  // as last read or written
  std::string error_;
  std::map<std::string, PCG::PartGrammarFile> model_data_;

  // The file with its models' locators and boxes, as a build grows from it
  PCG::PartGrammarFile Grown();
  void Regrow();
  uint64_t preview_seed_ = 1;
  bool preview_stale_ = true;
  uint64_t reloads_ = 0;  // ModelEntityFactory::Reloads() it was grown at
  std::vector<Math::PartPlacement> preview_;
  std::string preview_error_;
  MeshListInspectable item_;
  AssetPreview view_;

  bool close_asked_ = false;
  std::string next_;  // to open once the open one's edits are dealt with
  boost::signals2::scoped_connection opened_;
};

#endif  // PART_GRAMMAR_PANEL_H
