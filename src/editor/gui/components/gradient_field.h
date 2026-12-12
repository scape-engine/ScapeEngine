#ifndef GRADIENT_FIELD_H
#define GRADIENT_FIELD_H

#include <imgui.h>

#include "engine/math/gradient.h"

// A Math::Gradient as Blender's Color Ramp: its colours across a band
// `size` (width 0: the space left) over a checkerboard, its stops as marks
// under it. Editable: click a mark to select it and drag it along, click
// the band to add a stop there (its colour as it was), right-click a mark
// to remove it (one stays); the selected stop's place and colour, and the
// interpolation, below. True while it changes. Not editable, the band only
// (a node's face). `linear`: its colours are linear light (a texture
// graph's), shown and picked as sRGB
namespace GradientField {

bool Draw(const char* id, Math::Gradient& gradient, ImVec2 size,
          bool editable = true, bool linear = false);

}  // namespace GradientField

#endif  // GRADIENT_FIELD_H
