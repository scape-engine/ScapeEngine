#ifndef TEXTURE_ENCODING_H
#define TEXTURE_ENCODING_H

#include <bgfx/bgfx.h>

#include <cstdint>
#include <vector>

#include "engine/content/image_data.h"

// The bgfx format a compression uploads as (RGBA8 for None)
bgfx::TextureFormat::Enum CompressedFormat(Content::Compression compression);

// `chain`, RGBA8 texels of `layers` layers, each its `levels` mips from
// width x height down (halving, at least 1), block compressed level by level
// in the same order, as bgfx takes them (bimg's encoders). False, leaving it
// as it is, for None or a format the renderer can't sample
bool CompressChain(std::vector<uint8_t>& chain, int width, int height,
                   int levels, int layers, Content::Compression compression);

#endif  // TEXTURE_ENCODING_H
