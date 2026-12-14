#ifndef IMAGE_ARRAY_H
#define IMAGE_ARRAY_H

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include <vector>

#include "engine/content/image_data.h"

// A 2D texture array, one layer per image (RGBA8, all `width` x `height`),
// with mips unless `mips` is false, block compressed as `compression` says
// (when the renderer can). An invalid image's layer is `fill`. Colours are
// stored as they are (not sRGB): shaders convert them. The caller destroys
// it
bgfx::TextureHandle CreateImageArray(
    const std::vector<Content::ImageData>& layers, int width, int height,
    glm::u8vec4 fill,
    Content::Compression compression = Content::Compression::None,
    bool mips = true);

#endif  // IMAGE_ARRAY_H
