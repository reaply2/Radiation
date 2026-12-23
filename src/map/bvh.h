#pragma once
// A tree of boxes, to find what a camera sees or a ray hits.
#include "core/math.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace spline {

struct Ray {
    Vec3 origin, direction; // the direction has length 1
};

// Distance where the ray enters the box, 0 when it starts inside, or -1.
double hit_box(const Ray& ray, const Aabb& box);

struct Frustum {
    std::array<Plane, 6> planes; // normals point outwards
    int count = 6;
};

class Bvh {
public:
    void build(std::span<const Aabb> boxes); // empty boxes are left out
    // Follows moved boxes without a new tree. Call build() again now and then,
    // because the tree gets worse the more things move.
    void refit(std::span<const Aabb> boxes);
    // Puts a new item beside the tree, where it is found by a plain search.
    // For a few new things at a time. Call refit() after it.
    void add(std::uint32_t item);
    std::size_t loose() const { return loose_.size(); }

    // Adds the numbers of all boxes that may be visible.
    void visible(const Frustum& frustum, std::vector<std::uint32_t>& out) const;
    // Calls test(item, nearest) for boxes along the ray, near ones first. It
    // returns the distance of its hit, or a negative number.
    template <class Test>
    void cast(const Ray& ray, const Test& test) const;

private:
    struct Node {
        Aabb box;
        std::uint32_t first = 0; // child on the left, or first item
        std::uint32_t count = 0; // items, 0 for inner nodes
    };
    void split(std::uint32_t node, std::uint32_t first, std::uint32_t count, std::span<const Aabb> boxes);

    std::vector<Node> nodes_;
    std::vector<std::uint32_t> items_;
    struct Loose {
        std::uint32_t item = 0;
        Aabb box;
    };
    std::vector<Loose> loose_;
    std::vector<std::uint8_t> known_; // by item: in the tree or loose
};

template <class Test>
void Bvh::cast(const Ray& ray, const Test& test) const {
    double nearest = Aabb::inf;
    for (const Loose& l : loose_) {
        if (hit_box(ray, l.box) < 0) continue;
        const double hit = test(l.item, nearest);
        if (hit >= 0 && hit < nearest) nearest = hit;
    }
    if (nodes_.empty()) return;
    std::array<std::pair<double, std::uint32_t>, 64> stack;
    std::size_t depth = 0;
    if (const double d = hit_box(ray, nodes_[0].box); d >= 0) stack[depth++] = {d, 0};
    while (depth > 0) {
        const auto [distance, index] = stack[--depth];
        if (distance > nearest) continue;
        const Node& node = nodes_[index];
        if (node.count > 0) {
            for (std::uint32_t i = node.first; i < node.first + node.count; ++i) {
                const double hit = test(items_[i], nearest);
                if (hit >= 0 && hit < nearest) nearest = hit;
            }
            continue;
        }
        const double a = hit_box(ray, nodes_[node.first].box), b = hit_box(ray, nodes_[node.first + 1].box);
        const bool a_first = a <= b;
        const std::pair<double, std::uint32_t> far_child = a_first ? std::pair(b, node.first + 1) : std::pair(a, node.first);
        const std::pair<double, std::uint32_t> near_child = a_first ? std::pair(a, node.first) : std::pair(b, node.first + 1);
        for (const auto& child : {far_child, near_child}) {
            if (child.first >= 0 && child.first <= nearest && depth < stack.size()) stack[depth++] = child;
        }
    }
}

} // namespace spline
