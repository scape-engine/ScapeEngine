#ifndef TEXTURE_ENCODING_H
#define TEXTURE_ENCODING_H

#include <bgfx/bgfx.h>

#include <cstdint>
#include <filesystem>
#include <vector>

#include "engine/content/image_data.h"

// The bgfx format a compression uploads as (RGBA8 for None)
bgfx::TextureFormat::Enum CompressedFormat(Content::Compression compression);

// `chain`, texels of `layers` layers (RGBA8, or RGBA16F for BC6H), each its
// `levels` mips from width x height down (halving, at least 1), block
// compressed level by level in the same order, as bgfx takes them (bimg's
// encoders). False, leaving it as it is, for None or a format the renderer
// can't sample. Made once: kept in the compression cache by what it was
// made from, and read back from there after. Given `queued` and not in the
// cache yet: made in the background (one at a time, into the cache), false
// with `queued` set meanwhile; CompressionsDone counts up once it's there
bool CompressChain(std::vector<uint8_t>& chain, int width, int height,
                   int levels, int layers, Content::Compression compression,
                   bool* queued = nullptr);
// How many background compressions have finished so far
uint64_t CompressionsDone();
// Until no background compression is waiting or running (tests, quitting)
void WaitForCompressions();

// Where compressed textures are kept between runs (a project's
// .cache/textures); empty: nowhere, made at each load
void SetCompressionCache(const std::filesystem::path& folder);
// The cache's oldest files (by last use) removed till it holds at most
// `max_bytes` (0: no limit); returns how many were removed
int PruneCompressionCache(uint64_t max_bytes);

#endif  // TEXTURE_ENCODING_H
