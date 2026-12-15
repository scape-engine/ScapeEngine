#ifndef DRAW_RANGES_COMPONENT_H
#define DRAW_RANGES_COMPONENT_H

#include <cstdint>
#include <vector>

// Draw only these runs of the entity's mesh indices (first index, count),
// one draw each; without the component the whole mesh draws. A system culling
// parts of one mesh fills it each frame (a water surface's tiles)
struct DrawRangesComponent {
  struct Range {
    uint32_t first = 0;
    uint32_t count = 0;
  };
  std::vector<Range> ranges;
};

#endif  // DRAW_RANGES_COMPONENT_H
