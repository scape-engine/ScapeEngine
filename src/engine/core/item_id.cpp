#include "item_id.h"

#include <algorithm>
#include <random>

uint32_t NewItemId(const std::vector<uint32_t>& taken) {
  static std::mt19937 random{std::random_device{}()};
  // From 2^16 up: low ids are left to generators that number items
  // themselves (a content's kinds, 1 to n)
  std::uniform_int_distribution<uint32_t> draw(1u << 16, UINT32_MAX);
  for (;;) {
    const uint32_t id = draw(random);
    if (std::find(taken.begin(), taken.end(), id) == taken.end())
      return id;
  }
}
