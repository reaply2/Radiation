#include "map/bvh.h"

#include <algorithm>

namespace spline {

double hit_box(const Ray& ray, const Aabb& box) {
    if (box.empty()) return -1;
    double enter = 0, leave = Aabb::inf;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(ray.direction[i]) < 1e-12) {
            if (ray.origin[i] < box.min[i] || ray.origin[i] > box.max[i]) return -1;
            continue;
        }
        const double a = (box.min[i] - ray.origin[i]) / ray.direction[i], b = (box.max[i] - ray.origin[i]) / ray.direction[i];
        enter = std::max(enter, std::min(a, b));
        leave = std::min(leave, std::max(a, b));
    }
    return enter <= leave ? enter : -1;
}

void Bvh::build(std::span<const Aabb> boxes) {
    nodes_.clear();
    items_.clear();
    loose_.clear();
    known_.assign(boxes.size(), 0);
    for (std::uint32_t i = 0; i < boxes.size(); ++i) {
        if (boxes[i].empty()) continue;
        items_.push_back(i);
        known_[i] = 1;
    }
    if (items_.empty()) return;
    nodes_.reserve(items_.size());
    nodes_.emplace_back();
    split(0, 0, static_cast<std::uint32_t>(items_.size()), boxes);
}

// Halves the items at the median, so the depth stays below 32.
void Bvh::split(std::uint32_t index, std::uint32_t first, std::uint32_t count, std::span<const Aabb> boxes) {
    Aabb box, centers;
    for (std::uint32_t i = first; i < first + count; ++i) {
        box.add(boxes[items_[i]]);
        centers.add(boxes[items_[i]].center());
    }
    nodes_[index].box = box;
    if (count <= 4) {
        nodes_[index].first = first;
        nodes_[index].count = count;
        return;
    }
    const Vec3 size = centers.size();
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
    const std::uint32_t half = count / 2;
    const auto begin = items_.begin() + first;
    std::nth_element(begin, begin + half, begin + count, [&](std::uint32_t a, std::uint32_t b) {
        const double x = boxes[a].min[axis] + boxes[a].max[axis], y = boxes[b].min[axis] + boxes[b].max[axis];
        return x != y ? x < y : a < b;
    });
    const auto child = static_cast<std::uint32_t>(nodes_.size());
    nodes_[index].first = child;
    nodes_.emplace_back();
    nodes_.emplace_back();
    split(child, first, half, boxes);
    split(child + 1, first + half, count - half, boxes);
}

void Bvh::add(std::uint32_t item) {
    if (item >= known_.size()) known_.resize(item + 1, 0);
    if (known_[item]) return;
    known_[item] = 1;
    loose_.push_back({item, {}});
}

void Bvh::refit(std::span<const Aabb> boxes) {
    for (Loose& l : loose_) l.box = boxes[l.item];
    // Children always come after their parent.
    for (std::size_t n = nodes_.size(); n-- > 0;) {
        Node& node = nodes_[n];
        node.box = {};
        if (node.count > 0) {
            for (std::uint32_t i = node.first; i < node.first + node.count; ++i) node.box.add(boxes[items_[i]]);
        } else {
            node.box.add(nodes_[node.first].box);
            node.box.add(nodes_[node.first + 1].box);
        }
    }
}

void Bvh::visible(const Frustum& frustum, std::vector<std::uint32_t>& out) const {
    for (const Loose& l : loose_) {
        bool outside = l.box.empty();
        for (int i = 0; i < frustum.count && !outside; ++i) {
            const Plane& plane = frustum.planes[static_cast<std::size_t>(i)];
            const Vec3 n = plane.normal;
            outside = plane.distance_to({n.x > 0 ? l.box.min.x : l.box.max.x, n.y > 0 ? l.box.min.y : l.box.max.y, n.z > 0 ? l.box.min.z : l.box.max.z}) > 0;
        }
        if (!outside) out.push_back(l.item);
    }
    if (nodes_.empty()) return;
    // The second number has a bit for each plane that still needs a test.
    std::array<std::pair<std::uint32_t, unsigned>, 64> stack;
    std::size_t depth = 0;
    stack[depth++] = {0, (1u << frustum.count) - 1};
    while (depth > 0) {
        auto [index, planes] = stack[--depth];
        const Node& node = nodes_[index];
        if (node.box.empty()) continue;
        bool outside = false;
        for (int i = 0; i < frustum.count && !outside; ++i) {
            if (!(planes & 1u << i)) continue;
            const Plane& plane = frustum.planes[static_cast<std::size_t>(i)];
            const Vec3 n = plane.normal;
            const Vec3 near_corner{n.x > 0 ? node.box.min.x : node.box.max.x, n.y > 0 ? node.box.min.y : node.box.max.y, n.z > 0 ? node.box.min.z : node.box.max.z};
            const Vec3 far_corner{n.x > 0 ? node.box.max.x : node.box.min.x, n.y > 0 ? node.box.max.y : node.box.min.y, n.z > 0 ? node.box.max.z : node.box.min.z};
            if (plane.distance_to(near_corner) > 0) outside = true;
            else if (plane.distance_to(far_corner) <= 0) planes &= ~(1u << i);
        }
        if (outside) continue;
        if (node.count > 0) {
            for (std::uint32_t i = node.first; i < node.first + node.count; ++i) out.push_back(items_[i]);
        } else {
            stack[depth++] = {node.first, planes};
            stack[depth++] = {node.first + 1, planes};
        }
    }
}

} // namespace spline
