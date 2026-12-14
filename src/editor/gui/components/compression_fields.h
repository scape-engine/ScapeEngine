#ifndef COMPRESSION_FIELDS_H
#define COMPRESSION_FIELDS_H

#include "engine/content/image_data.h"

namespace IMComponents {

// A texture's GPU settings as rows: its Compression, listing those that fit
// its texels (`half`: 16-bit floats, else 8 bits), and its Mips. `when`
// says when they show ("once saved"). True when either changed
bool CompressionFields(Content::Compression& compression, bool& mips,
                       bool half, const char* when);

}  // namespace IMComponents

#endif  // COMPRESSION_FIELDS_H
