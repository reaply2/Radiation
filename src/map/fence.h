#pragma once
// Fences, walls and railings along a line. The posts are the first brushes of
// the group, so the line can be read from them again after it was moved, turned
// or mirrored. The key "_fence" of the group keeps the rest.
#include "map/building.h"

#include <optional>

namespace spline {

constexpr const char* fence_key = "_fence";
enum class FenceKind { fence, wall, railing, planks }; // planks: upright, side by side
constexpr FenceKind fence_kinds[] = {FenceKind::fence, FenceKind::planks, FenceKind::wall, FenceKind::railing};
const char* to_string(FenceKind kind); // for people

struct Fence {
    FenceKind kind = FenceKind::fence;
    std::vector<Vec3> corners; // on the ground
    double height = 64;
    double spacing = 96;       // between two posts at most
    bool ground = true;        // each post stands on what is below it
    bool fit = true;           // more posts when it becomes longer, instead of longer boards
    // Boards that are not all the same, for fences and planks. The same number
    // gives the same fence again, and a longer one keeps its beginning.
    bool random = false;
    double random_height = 4;   // units up or down
    double random_width = 25;   // percent wider or narrower
    double random_missing = 8;  // percent of the boards
    unsigned seed = 1;
    bool has_boards() const { return kind == FenceKind::fence || kind == FenceKind::planks; }
};
constexpr double most_random_height = 24, most_random_width = 60, most_random_missing = 60;
Fence usual_fence(FenceKind kind);

// The height of the ground at a place, the one that is closest to `near`. Nothing where there is none.
using GroundAt = std::function<std::optional<double>(double x, double y, double near)>;
GroundAt ground_of(const MapContent& map, ObjectId without = 0);

struct FenceLine {
    std::vector<Vec3> posts;
    std::vector<int> corners; // which posts are the corners
};
FenceLine posts_of(const Fence& fence, const GroundAt& ground);

struct FoundFence {
    ObjectId entity = 0;
    Fence fence;
    FenceLine line;
    bool as_made = false; // false after somebody changed single parts
};
std::vector<FoundFence> find_fences(const MapDocument& document, std::span<const ObjectId> ids);

Result<ObjectId> add_fence(MapDocument& document, MapEdit& edit, const Fence& fence, const std::string& surface);
// Without new posts only the switches are written down.
Status change_fence(MapDocument& document, MapEdit& edit, ObjectId entity, const Fence& fence, bool make_new = true);

} // namespace spline
