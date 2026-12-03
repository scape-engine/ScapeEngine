#ifndef LEVEL_BANDS_ASSET_H
#define LEVEL_BANDS_ASSET_H

#include <string>

#include "editor/systems/editor_asset.h"
#include "engine/paging/level_bands.h"

// The level streaming assets (LevelBands): a ladder (.levelladder), a mask
// (.levelmask) or a band set (.levelbands), as JSON. Its inspector edits and
// saves it; the volumes using it read it again (LevelBands::Changed)
class LevelBandsAsset : public EditorAsset {
public:
  void OnDefaultLoad(const std::filesystem::path& meta_path) override;
  void OnUnload() override {}
  void OnReload() override;
  void DrawInspectorUI() override;
  uint32_t GetIcon() const override;

private:
  enum class Kind { Ladder, Mask, Bands };
  Kind Of() const;
  nlohmann::json Json() const;
  void DrawLadder();
  void DrawMask();
  void DrawBands();

  LevelBands::Ladder ladder_;
  LevelBands::Mask mask_;
  LevelBands::BandSet bands_;
  std::string error_;  // why the file didn't load; it isn't saved over then
  bool pending_ = false;  // edited, saved once no field is being edited
};

#endif  // LEVEL_BANDS_ASSET_H
