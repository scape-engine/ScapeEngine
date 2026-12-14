#include "compression_fields.h"

#include <string>
#include <vector>

#include "editor/gui/components/im_components.h"

namespace IMComponents {

bool CompressionFields(Content::Compression& compression, bool& mips,
                       bool half, const char* when) {
  // None, then the ones for its texels
  std::vector<Content::Compression> fits{Content::Compression::None};
  for (int i = 1; i < Content::kCompressionCount; ++i)
    if (Content::CompressionForHalf(Content::Compression(i)) == half)
      fits.push_back(Content::Compression(i));
  std::vector<const char*> names;
  int index = 0;
  for (size_t i = 0; i < fits.size(); ++i) {
    names.push_back(Content::kCompressionNames[int(fits[i])]);
    if (fits[i] == compression)
      index = int(i);
  }
  const std::string compression_tip =
      std::string(half ? "Block compression on the GPU, made once and kept "
                         "in the project's .cache: BC6H colour past 0 to 1 "
                         "(HDR), a quarter of 16-bit's memory. None: as it "
                         "is. Shows "
                       : "Block compression on the GPU, made once and kept "
                         "in the project's .cache: BC1 colour (an eighth of "
                         "the memory, no alpha), BC3 colour and alpha (a "
                         "quarter), BC5 two channels (normals: red and "
                         "green). None: as it is. Shows ") +
      when;
  bool changed = false;
  if (Choice("Compression", index, names.data(), int(names.size()),
             compression_tip.c_str())) {
    compression = fits[index];
    changed = true;
  }
  changed |= Checkbox("Mips", &mips);
  Tooltip(std::string("Smaller copies for when it's seen small or far, so "
                      "it averages rather than shimmers. Off: only its full "
                      "size (UI images, textures always seen close). "
                      "16-bit textures have none yet. Shows ") +
          when);
  return changed;
}

}  // namespace IMComponents
