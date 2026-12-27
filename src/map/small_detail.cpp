#include "map/small_detail.h"

#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/fence.h"
#include "map/stairs.h"
#include "map/terrain.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>

namespace spline {
namespace {

struct Solid {
    std::vector<Plane> planes;
    Aabb box;
};

// Where a line lies inside of a solid, as parts of it.
bool pierce(const Solid& s, Vec3 from, Vec3 way, double& enter, double& leave, double grow) {
    enter = -1e18, leave = 1e18;
    for (const Plane& p : s.planes) {
        const double start = dot(p.normal, from) - p.dist - grow, move = dot(p.normal, way);
        if (std::abs(move) < 1e-9) {
            if (start >= 0) return false;
        } else if (move < 0) enter = std::max(enter, -start / move);
        else leave = std::min(leave, -start / move);
        if (enter >= leave) return false;
    }
    return true;
}

bool is_tool(std::string_view shader) {
    const std::string name = ascii_lower(shader);
    return name.starts_with("common/") && name != "common/caulk" && name != "common/nodraw";
}

} // namespace

SmallBlocks find_small_blocks(const MapContent& map) {
    SmallBlocks out;
    std::vector<Solid> solids;
    struct Candidate {
        ObjectId id;
        std::size_t solid;
        BrushShape shape;
    };
    std::vector<Candidate> candidates;
    std::vector<Aabb> portals;
    Aabb all;
    for (const Entity& e : map.entities) {
        const bool world = &e == &map.entities[0];
        if (!world && !iequals(e.classname(), "func_group")) continue;
        const bool made_of_steps = e.find(stairs_key) || e.find(fence_key), ground = is_terrain(e);
        for (const PrimitivePtr& p : e.primitives) {
            const Brush* b = p->brush();
            if (!b || b->faces.empty()) continue;
            const auto name = [&](const Face& f) { return ascii_lower(map.shaders.name(f.shader)); };
            if (std::any_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return name(f).find("areaportal") != std::string::npos; })) {
                if (const BrushShape shape = build_shape(*b); shape.usable()) portals.push_back(shape.bounds);
                continue;
            }
            if (b->faces[0].flags[0] & contents_detail) continue;
            if (std::any_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return is_tool(map.shaders.name(f.shader)); })) continue;
            BrushShape shape = build_shape(*b);
            if (!shape.usable()) continue;
            Solid s;
            for (const Face& f : b->faces) s.planes.push_back(f.plane());
            s.box = shape.bounds;
            all.add(s.box.min), all.add(s.box.max);
            ++out.structural;
            const Vec3 size = s.box.size();
            std::array<double, 3> sides{size.x, size.y, size.z};
            std::sort(sides.begin(), sides.end());
            // What is large in two directions hides something behind it.
            const bool small = sides[1] <= 128 && sides[2] <= 1024;
            const bool sky = std::any_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return name(f).starts_with("skies/"); });
            solids.push_back(std::move(s));
            if ((small || made_of_steps) && !ground && !sky) candidates.push_back({p->id, solids.size() - 1, std::move(shape)});
        }
    }
    if (candidates.empty() || all.empty()) {
        out.closed = !solids.empty();
        return out;
    }

    // A grid of places, and between which neighbours a solid is. What can be reached from outside is not in the map.
    const Vec3 size = all.size();
    double cell = 32;
    while ((size.x / cell + 5) * (size.y / cell + 5) * (size.z / cell + 5) > 3e6 && cell < 4096) cell *= 2;
    const Vec3 origin = all.min - Vec3{cell * 1.63, cell * 1.59, cell * 1.57}; // not on the usual grid, so that no place lies in the surface of a wall
    std::array<int, 3> count;
    for (int a = 0; a < 3; ++a) count[static_cast<std::size_t>(a)] = static_cast<int>(size[a] / cell) + 5;
    const auto index = [&](int x, int y, int z) { return (static_cast<std::size_t>(z) * static_cast<std::size_t>(count[1]) + static_cast<std::size_t>(y)) * static_cast<std::size_t>(count[0]) + static_cast<std::size_t>(x); };
    std::vector<std::uint8_t> state(index(0, 0, count[2]), 0); // bits 1, 2, 4: closed towards the next one of an axis. 8: inside of a solid. 16: outside
    for (const Solid& s : solids) {
        std::array<int, 3> low, high;
        for (std::size_t a = 0; a < 3; ++a) {
            const int i = static_cast<int>(a);
            low[a] = std::clamp(static_cast<int>(std::floor((s.box.min[i] - origin[i]) / cell)), 0, count[a] - 1);
            high[a] = std::clamp(static_cast<int>(std::ceil((s.box.max[i] - origin[i]) / cell)), 0, count[a] - 1);
        }
        for (std::size_t a = 0; a < 3; ++a) {
            const std::size_t u = (a + 1) % 3, v = (a + 2) % 3;
            Vec3 way;
            way[static_cast<int>(a)] = cell;
            for (int i = low[u]; i <= high[u]; ++i) for (int j = low[v]; j <= high[v]; ++j) {
                Vec3 from = origin;
                from[static_cast<int>(u)] += i * cell, from[static_cast<int>(v)] += j * cell;
                double enter = 0, leave = 0;
                if (!pierce(s, from, way, enter, leave, 0.05)) continue; // a little larger, so that nothing slips through a seam
                std::array<int, 3> at{};
                at[u] = i, at[v] = j;
                for (int k = std::max(0, static_cast<int>(std::floor(enter))); k < leave && k < count[a]; ++k) {
                    at[a] = k;
                    std::uint8_t& c = state[index(at[0], at[1], at[2])];
                    c |= static_cast<std::uint8_t>(1u << a);
                    if (k >= enter) c |= 8;
                }
            }
        }
    }
    std::vector<std::array<int, 3>> queue{{0, 0, 0}};
    state[0] |= 16;
    while (!queue.empty()) {
        const auto at = queue.back();
        queue.pop_back();
        for (std::size_t a = 0; a < 3; ++a) for (const int d : {-1, 1}) {
            auto to = at;
            to[a] += d;
            if (to[a] < 0 || to[a] >= count[a]) continue;
            const std::uint8_t gate = state[d > 0 ? index(at[0], at[1], at[2]) : index(to[0], to[1], to[2])];
            std::uint8_t& c = state[index(to[0], to[1], to[2])];
            if ((gate & (1u << a)) || (c & 16)) continue;
            c |= 16;
            queue.push_back(to);
        }
    }
    // Things that belong into the map say whether it is closed.
    std::size_t things = 0, lost = 0;
    for (const Entity& e : map.entities) {
        const std::string* place = e.find("origin");
        Vec3 p;
        if (!place || !e.primitives.empty() || std::sscanf(place->c_str(), "%lf %lf %lf", &p.x, &p.y, &p.z) != 3) continue;
        std::array<int, 3> at;
        bool in = true;
        for (std::size_t a = 0; a < 3; ++a) {
            const double q = (p[static_cast<int>(a)] - origin[static_cast<int>(a)]) / cell;
            in &= q >= 0 && q < count[a] - 1;
            at[a] = in ? static_cast<int>(std::lround(q)) : 0;
        }
        if (in && (state[index(at[0], at[1], at[2])] & 8)) continue;
        ++things, lost += !in || (state[index(at[0], at[1], at[2])] & 16);
    }
    out.closed = things > 0 && lost * 4 < things;
    if (!out.closed) return out;

    // Which solids are near a place.
    constexpr double tile = 256;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> tiles;
    const auto key = [](std::int64_t x, std::int64_t y) { return static_cast<std::uint64_t>(x + (1 << 20)) << 32 | static_cast<std::uint64_t>(y + (1 << 20)); };
    const auto tile_of = [&](double v) { return static_cast<std::int64_t>(std::floor(v / tile)); };
    for (std::uint32_t i = 0; i < solids.size(); ++i) {
        const Aabb& b = solids[i].box;
        for (auto x = tile_of(b.min.x); x <= tile_of(b.max.x); ++x) for (auto y = tile_of(b.min.y); y <= tile_of(b.max.y); ++y) tiles[key(x, y)].push_back(i);
    }
    const auto blocked = [&](Vec3 a, Vec3 b) {
        const Vec3 way = b - a;
        for (auto x = tile_of(std::min(a.x, b.x)); x <= tile_of(std::max(a.x, b.x)); ++x) for (auto y = tile_of(std::min(a.y, b.y)); y <= tile_of(std::max(a.y, b.y)); ++y) {
            const auto it = tiles.find(key(x, y));
            if (it == tiles.end()) continue;
            for (const std::uint32_t i : it->second) {
                double enter = 0, leave = 0;
                if (pierce(solids[i], a, way, enter, leave, 0.05) && enter < 1 && leave > 0) return true;
            }
        }
        return false;
    };
    for (const Candidate& c : candidates) {
        const Aabb& box = solids[c.solid].box;
        const auto touches = [&](const Aabb& p) { for (int a = 0; a < 3; ++a) if (p.min[a] > box.max[a] + 1 || p.max[a] < box.min[a] - 1) return false; return true; };
        if (std::any_of(portals.begin(), portals.end(), touches)) continue; // it may be the frame that closes the portal
        bool inside = true, seen = false;
        for (std::size_t s = 0; inside && s < c.shape.sides.size(); ++s) {
            const auto& corners = c.shape.sides[s];
            if (corners.size() < 3) continue;
            Vec3 middle;
            for (const Vec3& p : corners) middle = middle + p;
            middle = middle * (1.0 / static_cast<double>(corners.size()));
            const Vec3 out_of = solids[c.solid].planes[s].normal * 0.5;
            // Close enough together that nothing larger than a gap lies between them.
            for (std::size_t i = 0; inside && i < corners.size(); ++i) {
                const Vec3 a = corners[i], b = corners[(i + 1) % corners.size()];
                const int along = std::clamp(static_cast<int>(length(b - a) / 24), 1, 24), deep = std::clamp(static_cast<int>(length(a - middle) / 24), 1, 24);
                for (int u = 0; inside && u < along; ++u) for (int v = 0; inside && v <= deep; ++v) {
                    const double in = 0.02 + 0.98 * v / deep;
                    const Vec3 edge = a + (b - a) * ((u + 0.5) / along), p = edge + (middle - edge) * in + out_of;
                    const auto it = tiles.find(key(tile_of(p.x), tile_of(p.y)));
                    const bool covered = it != tiles.end() && std::any_of(it->second.begin(), it->second.end(), [&](std::uint32_t n) { return std::all_of(solids[n].planes.begin(), solids[n].planes.end(), [&](const Plane& q) { return dot(q.normal, p) < q.dist + 0.01; }); });
                    if (covered) continue;
                    // One of the places around it must see it.
                    bool found = false;
                    for (int n = 0; n < 8 && inside; ++n) {
                        std::array<int, 3> at;
                        Vec3 q;
                        for (std::size_t d = 0; d < 3; ++d) {
                            const int e = static_cast<int>(d);
                            at[d] = std::clamp(static_cast<int>(std::floor((p[e] - origin[e]) / cell)) + (n >> d & 1), 0, count[d] - 1);
                            q[e] = origin[e] + at[d] * cell;
                        }
                        const std::uint8_t place = state[index(at[0], at[1], at[2])];
                        if ((place & 8) || (found && !(place & 16)) || blocked(p, q)) continue;
                        found = true;
                        if (place & 16) inside = false;
                    }
                    seen |= found;
                    if (!found) inside = false; // nobody knows
                }
            }
        }
        if (inside && seen) out.found.push_back(c.id);
    }
    return out;
}

namespace {
void set_detail(MapContent& map, const std::vector<ObjectId>& blocks, bool on) {
    const std::unordered_set<ObjectId> ids(blocks.begin(), blocks.end());
    for (Entity& e : map.entities) {
        for (PrimitivePtr& p : e.primitives) {
            if (!ids.contains(p->id)) continue;
            Primitive changed = *p;
            changed.raw = {}; // or the old text would be written
            for (Face& f : std::get<Brush>(changed.data).faces) f.flags[0] = on ? f.flags[0] | contents_detail : f.flags[0] & ~contents_detail;
            p = std::make_shared<const Primitive>(std::move(changed));
        }
    }
}
} // namespace

void undo_small_detail(MapContent& map, const std::vector<ObjectId>& changed) { set_detail(map, changed, false); }

std::size_t make_small_detail(MapContent& map, std::vector<std::string>* notes, std::vector<ObjectId>* changed) {
    SmallBlocks small = find_small_blocks(map);
    if (small.found.empty()) return 0;
    set_detail(map, small.found, true);
    const std::size_t count = small.found.size();
    if (changed) *changed = std::move(small.found);
    if (notes) notes->push_back(std::to_string(count) + " of " + std::to_string(small.structural) + " blocks are small and count as detail, which makes the map faster. Your map file stays as it is.");
    return count;
}

} // namespace spline
