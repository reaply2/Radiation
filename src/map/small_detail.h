#pragma once
// Small blocks that hide nothing cost the compiler and the game a lot of time
// when they are structural, because each one divides the map into more parts.
// This finds those that may be detail: small, and nowhere at the edge of the
// map, so that taking them away could never open a leak.
#include "map/document.h"

namespace spline {

struct SmallBlocks {
    std::vector<ObjectId> found;
    std::size_t structural = 0; // all of them
    bool closed = false;        // false when the map has a hole, and then nothing is found
};
SmallBlocks find_small_blocks(const MapContent& map);
// For the copy of a map that goes to the compiler. Counts them, and tells which.
std::size_t make_small_detail(MapContent& map, std::vector<std::string>* notes = nullptr, std::vector<ObjectId>* changed = nullptr);
// Takes it back for these blocks.
void undo_small_detail(MapContent& map, const std::vector<ObjectId>& changed);

} // namespace spline
