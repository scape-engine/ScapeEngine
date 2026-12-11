#ifndef ITEM_ID_H
#define ITEM_ID_H

#include <cstdint>
#include <vector>

// A new id for an item of a list, which other components refer to it by in
// place of its index: random, nonzero and none of `taken`, so a removed
// item's id is never given to a new one in practice
uint32_t NewItemId(const std::vector<uint32_t>& taken);

#endif  // ITEM_ID_H
