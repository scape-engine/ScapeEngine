#ifndef CURVE_FIELD_H
#define CURVE_FIELD_H

#include <imgui.h>

#include "engine/math/curve.h"

// A Math::Curve drawn `size` (width 0: the space left), framed on its
// points, as Unity's curve field. Editable: drag a point (it stays between
// its neighbours), double-click to add one, right-click one to remove it
// (two stay); true while it changes. Not editable, it only shows (a node's
// face)
// TODO: typed point values, and a view other than the points' bounds
namespace CurveField {

bool Draw(const char* id, Math::Curve& curve, ImVec2 size,
          bool editable = true);

}  // namespace CurveField

#endif  // CURVE_FIELD_H
