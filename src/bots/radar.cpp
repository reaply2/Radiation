#include "bots/radar.h"

#include "bots/nav_generate.h"
#include "map/brush_geometry.h"
#include "core/platform.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include <utility>

namespace spline {
namespace {

// Measured in the originals, which are 1024 pixels wide. The colours are those of Mirage.
struct Colour {
    float r, g, b;
};
constexpr Colour heights[5] = {{44, 68, 74}, {64, 73, 79}, {84, 84, 84}, {100, 90, 82}, {118, 99, 87}}; // lowest to highest
constexpr double usual = 1.35;                 // which of them the usual height gets
constexpr double colour_step = 90;             // at least so many units from one to the next
constexpr Colour low_cover{104, 104, 104}, high_cover{140, 140, 140}, door_colour{18, 18, 20};
constexpr Colour base_line{72, 158, 66}, objective_line{190, 104, 58}; // where one buys, and where the bomb goes
constexpr float outline_shade = 0.70f;         // of the last pixel of the ground
constexpr float rim_light[] = {.055f, .055f, .05f, .04f, .03f, .02f, .01f, 0}; // along the outline
constexpr float glow_inside[] = {.50f, .34f, .20f, .11f, .05f, .02f, 0};
constexpr float glow_outside[] = {.42f, .22f, .10f, .03f, 0};
constexpr float shadow[] = {.30f, .20f, .13f, .08f, .045f, .02f, .01f, 0}; // beside something higher
constexpr double hatch_x = 11, hatch_y = 8.5; // from one stripe to the next, along each axis
constexpr float dash = 8, dash_gap = 9;

constexpr int size = 1024, fine = 2, side = size * fine; // drawn twice as large, for smooth edges
constexpr double fill = 0.92;                  // how much of the picture the map takes
constexpr double highest_cover = 144;          // above the ground around it. What is higher is a wall
constexpr double widest_thing = 256;           // with sloping sides. A wider one is ground
constexpr double seam = 0.5;                    // closes the joints between parts of a landscape
constexpr double platform = 256.0 * 256.0;     // one that players must jump onto is ground from this size on

constexpr float none = std::numeric_limits<float>::quiet_NaN(), far_away = 1e9f;
constexpr int beside[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}};

struct Cancelled {};

float along(const float* curve, int count, float at) { // pixels from the line
    if (at <= 0) return curve[0];
    const int i = static_cast<int>(at);
    return i + 1 >= count ? 0 : curve[i] + (curve[i + 1] - curve[i]) * (at - static_cast<float>(i));
}
Colour mix(Colour a, Colour b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
Colour times(Colour a, float f) { return {a.r * f, a.g * f, a.b * f}; }
Colour lighter(Colour a, float by) { return {a.r + by, a.g + by, a.b + by}; }

// Where players get to, on a coarse grid with the box of a player.
class Reach {
public:
    struct Node {
        std::uint32_t cell;
        NavWorld::Floor floor;
        std::uint8_t state = 0; // 1 reached, 2 on top of something small
    };
    Reach(const NavWorld& world, JobSystem& jobs, Job* job) : world_(world), jobs_(jobs), job_(job) {}

    bool run(const std::vector<SpawnPlace>& spawns) {
        sample();
        for (const SpawnPlace& s : spawns) {
            // The place itself, and those around it only when there is no wall between. Behind one may be the outside of the map.
            const auto start = [&](int dx, int dy) {
                const int x = column_of(s.feet.x) + dx, y = row_of(s.feet.y) + dy;
                if (!inside(x, y)) return false;
                std::uint32_t best = UINT32_MAX;
                for (std::uint32_t n = first_[cell(x, y)]; n < first_[cell(x, y) + 1]; ++n) {
                    if (nodes_[n].floor.z <= s.feet.z + player::step) best = n;
                }
                if (best == UINT32_MAX || nodes_[best].floor.z <= s.feet.z - 256) return false;
                const Vec3 to = feet(nodes_[best]), from = s.feet + Vec3{0, 0, 24}, over{to.x, to.y, from.z};
                if (world_.trace(from, over, {-1, -1, -1}, {1, 1, 1}, {}) < 1 || world_.trace(over, to + Vec3{0, 0, 4}, {-1, -1, -1}, {1, 1, 1}, {}) < 1) return false;
                add(best, 1);
                return true;
            };
            if (start(0, 0)) continue;
            for (int dy = -2; dy <= 2; ++dy) for (int dx = -2; dx <= 2; ++dx) start(dx, dy);
        }
        if (queue_.empty()) return false;
        walk(1);
        for (bool more = true; more;) {
            if (job_ && job_->cancel_requested()) throw Cancelled{};
            more = climb();
            more = jump() || more;
        }
        return true;
    }

    Aabb bounds() const {
        Aabb out;
        for (const Node& n : nodes_) {
            if (n.state != 1) continue;
            const Vec3 p = feet(n);
            out.add(p - Vec3{player::half_width, player::half_width, 0}), out.add(p + Vec3{player::half_width, player::half_width, 0});
        }
        return out;
    }

    // The heights of the reached places around each cell, sorted.
    void spread() {
        const int r = static_cast<int>(std::ceil((player::half_width + grid_) / grid_)) - 1;
        const auto cells = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
        near_.assign(cells, {});
        jobs_.parallel_for(static_cast<std::size_t>(height_), 8, [&](std::size_t from, std::size_t to) {
            for (int y = static_cast<int>(from); y < static_cast<int>(to); ++y) {
                for (int x = 0; x < width_; ++x) {
                    std::vector<float>& all = near_[cell(x, y)];
                    for (int v = std::max(y - r, 0); v <= std::min(y + r, height_ - 1); ++v) {
                        for (int u = std::max(x - r, 0); u <= std::min(x + r, width_ - 1); ++u) {
                            for (std::uint32_t n = first_[cell(u, v)]; n < first_[cell(u, v) + 1]; ++n) if (nodes_[n].state == 1) all.push_back(nodes_[n].floor.z);
                        }
                    }
                    std::sort(all.begin(), all.end());
                    all.erase(std::unique(all.begin(), all.end(), [](float a, float b) { return b - a < 2; }), all.end());
                    all.shrink_to_fit();
                }
            }
        });
    }
    // The box of a player stands on the highest thing below it, so the ground at a point may be lower.
    bool reached(double x, double y, float z, float above) const { // `above`: the next floor there
        const int u = column_of(x), v = row_of(y);
        if (!inside(u, v)) return false;
        const std::vector<float>& all = near_[cell(u, v)];
        const auto at = std::lower_bound(all.begin(), all.end(), z - 10);
        return at != all.end() && *at <= z + 48 && *at < above - 10;
    }

private:
    std::size_t cell(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x); }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < width_ && y < height_; }
    int column_of(double x) const { return static_cast<int>(std::floor((x - x0_) / grid_ + 0.5)); }
    int row_of(double y) const { return static_cast<int>(std::floor((y - y0_) / grid_ + 0.5)); }
    Vec3 feet(const Node& n) const {
        const auto w = static_cast<std::uint32_t>(width_);
        return {x0_ + grid_ * (n.cell % w), y0_ + grid_ * (n.cell / w), n.floor.z};
    }
    void add(std::uint32_t n, std::uint8_t state) {
        if (nodes_[n].state == 1 || nodes_[n].state == state) return;
        nodes_[n].state = state;
        queue_.push_back(n);
    }

    void sample() {
        const Aabb& b = world_.bounds();
        grid_ = std::clamp(std::max(b.size().x, b.size().y) / 1024, 8.0, 16.0);
        x0_ = b.min.x, y0_ = b.min.y;
        // At most 4096 cells along a side, for maps with something very far away.
        grid_ = std::max(grid_, std::max(b.size().x, b.size().y) / 4096);
        width_ = static_cast<int>(b.size().x / grid_) + 2, height_ = static_cast<int>(b.size().y / grid_) + 2;
        std::vector<std::vector<Node>> rows(static_cast<std::size_t>(height_));
        jobs_.parallel_for(rows.size(), 4, [&](std::size_t from, std::size_t to) {
            std::vector<NavWorld::Span> spans;
            std::vector<NavWorld::Floor> floors;
            for (std::size_t y = from; y < to; ++y) {
                if (job_ && job_->cancel_requested()) return;
                for (int x = 0; x < width_; ++x) {
                    world_.column(x0_ + grid_ * x, y0_ + grid_ * static_cast<double>(y), spans);
                    if (spans.empty()) continue;
                    world_.floors(spans, floors, true);
                    for (const NavWorld::Floor& f : floors) rows[y].push_back({static_cast<std::uint32_t>(cell(x, static_cast<int>(y))), f});
                }
            }
        });
        if (job_ && job_->cancel_requested()) throw Cancelled{};
        first_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) + 1, 0);
        for (const auto& row : rows) {
            for (const Node& n : row) ++first_[n.cell + 1];
            nodes_.insert(nodes_.end(), row.begin(), row.end());
        }
        for (std::size_t i = 1; i < first_.size(); ++i) first_[i] += first_[i - 1];
    }

    // The place where one ends up in the cell beside, or nothing.
    std::uint32_t next(const Node& from, std::size_t to, double up) {
        std::uint32_t best = UINT32_MAX;
        for (std::uint32_t n = first_[to]; n < first_[to + 1]; ++n) if (nodes_[n].floor.z <= from.floor.z + up) best = n;
        if (best == UINT32_MAX || nodes_[best].floor.z >= from.floor.z - player::step) return best;
        // A fall. Something may be in the way, such as the wall above a room.
        const Vec3 p = feet(nodes_[best]);
        world_.column(p.x, p.y, spans_);
        for (const NavWorld::Span& s : spans_) {
            if (world_.solids()[s.solid].kind == SolidKind::solid && s.high > p.z + 0.5 && s.low[2] < from.floor.z) return UINT32_MAX;
        }
        return best;
    }

    void walk(std::uint8_t state, std::vector<std::uint32_t>* visited = nullptr) {
        while (!queue_.empty()) {
            const std::uint32_t n = queue_.back();
            queue_.pop_back();
            if (visited) visited->push_back(n);
            const Node at = nodes_[n];
            const int x = static_cast<int>(at.cell % static_cast<std::uint32_t>(width_)), y = static_cast<int>(at.cell / static_cast<std::uint32_t>(width_));
            const double up = at.floor.marks & NavWorld::deep_water ? 128 : player::step;
            for (const auto& d : beside) {
                if (!inside(x + d[0], y + d[1])) continue;
                const std::uint32_t to = next(at, cell(x + d[0], y + d[1]), up);
                if (to != UINT32_MAX) add(to, state);
            }
        }
    }

    bool climb() {
        bool more = false;
        for (const NavWorld::Solid& s : world_.solids()) {
            if (s.kind != SolidKind::ladder) continue;
            const double r = player::half_width + grid_;
            std::vector<std::uint32_t> all;
            bool any = false;
            for (int y = std::max(row_of(s.box.min.y - r), 0); y <= std::min(row_of(s.box.max.y + r), height_ - 1); ++y) {
                for (int x = std::max(column_of(s.box.min.x - r), 0); x <= std::min(column_of(s.box.max.x + r), width_ - 1); ++x) {
                    for (std::uint32_t n = first_[cell(x, y)]; n < first_[cell(x, y) + 1]; ++n) {
                        if (nodes_[n].floor.z < s.box.min.z - 32 || nodes_[n].floor.z > s.box.max.z + 32) continue;
                        any |= nodes_[n].state == 1;
                        if (nodes_[n].state != 1) all.push_back(n);
                    }
                }
            }
            if (!any || all.empty()) continue;
            more = true;
            for (const std::uint32_t n : all) add(n, 1);
            walk(1);
        }
        return more;
    }

    // Onto things that are too high for a step. A crate stays a thing, and a large platform is ground.
    bool jump() {
        bool more = false;
        std::vector<std::uint32_t> island;
        for (std::uint32_t n = 0; n < nodes_.size(); ++n) {
            if (nodes_[n].state == 0) continue;
            const Node at = nodes_[n];
            const int x = static_cast<int>(at.cell % static_cast<std::uint32_t>(width_)), y = static_cast<int>(at.cell / static_cast<std::uint32_t>(width_));
            for (const auto& d : beside) {
                if (!inside(x + d[0], y + d[1])) continue;
                const std::uint32_t to = next(at, cell(x + d[0], y + d[1]), player::jump);
                if (to == UINT32_MAX || nodes_[to].state != 0) continue;
                more = true;
                island.clear();
                add(to, 2);
                walk(2, &island);
                if (static_cast<double>(island.size()) * grid_ * grid_ < platform) continue;
                for (const std::uint32_t i : island) nodes_[i].state = 1;
            }
        }
        return more;
    }

    const NavWorld& world_;
    JobSystem& jobs_;
    Job* job_;
    double grid_ = 16, x0_ = 0, y0_ = 0;
    int width_ = 0, height_ = 0;
    std::vector<Node> nodes_; // by cell, and from below
    std::vector<std::uint32_t> first_, queue_;
    std::vector<std::vector<float>> near_;
    std::vector<NavWorld::Span> spans_;
};

// A zone with a coloured line: where a team begins, or an objective.
struct Zone {
    std::vector<Plane> planes; // upright sides
    double low = 0, high = 0;
    bool objective = false;
};

double number_of(const Entity& e, const char* key) {
    const std::string* text = e.find(key);
    return text ? std::atof(text->c_str()) : 0;
}

std::vector<Zone> zones_of(const MapContent& map, const std::vector<SpawnPlace>& spawns) {
    std::vector<Zone> out;
    // Spawn points of one team that are close together share a zone.
    std::vector<int> group(spawns.size(), -1);
    int groups = 0;
    std::vector<int> sizes, teams;
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        if (group[i] >= 0) continue;
        std::vector<std::size_t> open{i};
        group[i] = groups;
        Aabb box;
        while (!open.empty()) {
            const std::size_t a = open.back();
            open.pop_back();
            box.add(spawns[a].feet);
            for (std::size_t b = 0; b < spawns.size(); ++b) {
                const Vec3 d = spawns[b].feet - spawns[a].feet;
                if (group[b] >= 0 || spawns[b].teams != spawns[a].teams || std::hypot(d.x, d.y) > 320 || std::abs(d.z) > 96) continue;
                group[b] = groups;
                open.push_back(b);
            }
        }
        ++groups;
        sizes.push_back(static_cast<int>(std::count(group.begin(), group.end(), groups - 1)));
        teams.push_back(spawns[i].teams);
        Zone z;
        constexpr double room = 64;
        z.planes = {{{1, 0, 0}, box.max.x + room}, {{-1, 0, 0}, -box.min.x + room}, {{0, 1, 0}, box.max.y + room}, {{0, -1, 0}, -box.min.y + room}};
        z.low = box.min.z - 72, z.high = box.max.z + 72;
        out.push_back(std::move(z));
    }
    // A lonely spawn point is no base when the team has a real one.
    for (std::size_t n = out.size(); n-- > 0;) {
        bool better = false;
        for (std::size_t m = 0; m < sizes.size(); ++m) better |= (teams[m] == teams[n] || teams[n] == 6) && sizes[m] > 6 * sizes[n];
        if (better) out.erase(out.begin() + static_cast<std::ptrdiff_t>(n));
    }
    std::unordered_map<std::string, const Entity*> names;
    for (const Entity& e : map.entities) {
        if (const std::string* name = e.find("targetname")) names.emplace(ascii_lower(*name), &e);
    }
    for (const Entity& e : map.entities) {
        if (!iequals(e.classname(), "trigger_objective_info")) continue;
        // TANK 8, IS_HEALTHAMMOCABINET 32 and IS_COMMANDPOST 64, see SP_trigger_objective_info in g_trigger.c.
        if (static_cast<int>(number_of(e, "spawnflags")) & (8 | 32 | 64)) continue;
        // Small things that a team builds, such as a nest for a machine gun, are no goal of the attack.
        if (const std::string* target = e.find("target")) {
            const auto to = names.find(ascii_lower(*target));
            // One that stands from the start (CONSTRUCT_START_BUILT 1 in g_local.h) is there to be destroyed.
            const bool stands = to != names.end() && static_cast<int>(number_of(*to->second, "spawnflags")) & 1;
            if (to != names.end() && !stands && iequals(to->second->classname(), "func_constructible") && number_of(*to->second, "constructible_class") < 2) continue;
        }
        for (const PrimitivePtr& p : e.primitives) {
            const Brush* b = p->brush();
            if (!b) continue;
            const BrushShape shape = build_shape(*b);
            if (!shape.usable()) continue;
            Zone z;
            z.objective = true;
            z.low = shape.bounds.min.z - 32, z.high = shape.bounds.max.z;
            for (std::size_t i = 0; i < b->faces.size(); ++i) {
                if (shape.sides[i].size() < 3) continue;
                const Plane plane = Plane::from_points(b->faces[i].points[0], b->faces[i].points[1], b->faces[i].points[2]);
                if (std::abs(plane.normal.z) < 0.01) z.planes.push_back(plane);
                // Large enough to be seen: a zone shows where to go, and not the size of a crate.
                constexpr double least = 224;
                const Vec3 extent = shape.bounds.size();
                if (std::abs(plane.normal.z) < 0.01) z.planes.back().dist += std::max(0.0, least - std::abs(plane.normal.x) * extent.x - std::abs(plane.normal.y) * extent.y) / 2;
            }
            out.push_back(std::move(z));
        }
    }
    return out;
}

using Grid = std::vector<float>;

class Painter {
public:
    Painter(const NavWorld& world, const Reach& reach, const MapArea& area, JobSystem& jobs, Job* job) : world_(world), reach_(reach), area_(area), jobs_(jobs), job_(job), unit_((area.right - area.left) / side) {}

    void run(const std::vector<Zone>& zones, Radar& out) {
        find_ground();
        close_joints();
        find_cover();
        banks();
        trims();
        slabs();
        natural_edges();
        slabs();
        thin_walls();
        clean();
        measure();
        choose_heights();
        paint();
        std::size_t ignored = 0, too_large = 0;
        out.bases = draw_zones(zones, false, ignored), out.objectives = draw_zones(zones, true, too_large);
        if (too_large > 0) out.notes.push_back("An objective covers more than half of the map, so the command map has no orange zone for it. Make its trigger_objective_info smaller to show the place.");
        else if (out.objectives == 0) out.notes.push_back("The map has no objectives with a trigger_objective_info, so no orange zone is drawn.");
        doors();
        finish(out.image);
    }

private:
    enum Kind : std::uint8_t { nothing, path, cover };
    static constexpr std::size_t count = static_cast<std::size_t>(side) * side;
    static std::size_t at(int x, int y) { return static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x); }
    static bool inside(int x, int y) { return x >= 0 && y >= 0 && x < side && y < side; }
    double world_x(int x) const { return area_.left + (x + 0.5) * unit_; }
    double world_y(int y) const { return area_.top - (y + 0.5) * unit_; }
    void rows(const std::function<void(int)>& body) {
        if (job_ && job_->cancel_requested()) throw Cancelled{};
        jobs_.parallel_for(side, 16, [&](std::size_t from, std::size_t to) {
            for (std::size_t y = from; y < to; ++y) body(static_cast<int>(y));
        });
    }

    void find_ground() {
        kind_.assign(count, nothing), top_.assign(count, none), below_.assign(count, none), steep_.assign(count, 1), rise_.assign(count, 0), bank_.assign(count, 0), under_.assign(count, none);
        jobs_.parallel_for(side, 16, [&](std::size_t from, std::size_t to) {
            std::vector<NavWorld::Span> spans;
            std::vector<NavWorld::Floor> floors;
            for (int y = static_cast<int>(from); y < static_cast<int>(to); ++y) {
                if (job_ && job_->cancel_requested()) return;
                for (int x = 0; x < side; ++x) {
                    const double wx = world_x(x), wy = world_y(y);
                    world_.column(wx, wy, spans, seam);
                    if (spans.empty()) continue;
                    world_.floors(spans, floors, true);
                    const std::size_t i = at(x, y);
                    float above = far_away;
                    for (auto f = floors.rbegin(); f != floors.rend(); ++f) {
                        if (!reach_.reached(wx, wy, f->z, std::exchange(above, f->z))) continue;
                        if (std::isnan(top_[i])) {
                            top_[i] = f->z, kind_[i] = path;
                            // A wall that can be blown up stands on the ground, and a landscape that can be is above another one.
                            for (const NavWorld::Span& s : spans) {
                                if (world_.solids()[s.solid].kind == SolidKind::wall && s.high > f->z + 8 && s.low[0] + player::heights[0] < f->z + 24) kind_[i] = cover, rise_[i] = static_cast<float>(s.high) - f->z;
                            }
                            for (const NavWorld::Span& s : spans) if (std::abs(s.high - f->z) < 1 && s.slope > 0) steep_[i] = static_cast<float>(s.slope);
                        } else if (top_[i] - f->z > 56 && f->stance == 0 && std::none_of(spans.begin(), spans.end(), [&](const NavWorld::Span& s) { return world_.solids()[s.solid].hidden && std::abs(s.high - f->z) < 1; })) {
                            // No low space below a floor, and nothing that players should not see.
                            below_[i] = f->z;
                            break;
                        }
                    }
                }
            }
        });
        if (job_ && job_->cancel_requested()) throw Cancelled{};
    }

    // The joints between the parts of a landscape, which are steep for a cell or two.
    void close_joints() {
        std::vector<std::pair<std::size_t, std::size_t>> found; // and the ground beside
        std::vector<NavWorld::Span> spans;
        for (int y = 2; y < side - 2; ++y) {
            for (int x = 2; x < side - 2; ++x) {
                if (kind_[at(x, y)] == path) continue;
                for (int d = 0; d < 8; d += 2) {
                    const auto beside_it = [&](int sign) {
                        for (int n = 1; n <= 2; ++n) {
                            const std::size_t i = at(x + sign * n * beside[d][0], y + sign * n * beside[d][1]);
                            if (kind_[i] == path) return i;
                        }
                        return count;
                    };
                    const std::size_t a = beside_it(1), b = beside_it(-1);
                    if (a == count || b == count || std::abs(top_[a] - top_[b]) > 24) continue;
                    const double z = std::max(top_[a], top_[b]);
                    world_.column(world_x(x), world_y(y), spans, 0);
                    // A thin wall stays.
                    if (std::none_of(spans.begin(), spans.end(), [&](const NavWorld::Span& s) { return s.high > z + 8 && s.low[0] + player::heights[0] < z + 40 && world_.solids()[s.solid].kind != SolidKind::water; })) found.emplace_back(at(x, y), a);
                    break;
                }
            }
        }
        for (const auto& [i, a] : found) kind_[i] = path, top_[i] = top_[a], below_[i] = below_[a], steep_[i] = steep_[a];
    }

    // From the ground outwards: what stands on it and is not too high.
    void find_cover() {
        std::unordered_map<ObjectId, Aabb> objects;
        for (const NavWorld::Solid& s : world_.solids()) objects[s.object].add(s.box);
        struct Open {
            std::uint32_t cell;
            float ground, beside; // where it began, and the height of the cell before
        };
        std::vector<Open> open;
        std::vector<NavWorld::Span> spans;
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                if (kind_[at(x, y)] != path) continue;
                const float z = top_[at(x, y)];
                for (const auto& d : beside) {
                    if (!inside(x + d[0], y + d[1])) continue;
                    const std::size_t to = at(x + d[0], y + d[1]);
                    if (kind_[to] == nothing || top_[to] < z - 40) open.push_back({static_cast<std::uint32_t>(to), z, z});
                }
            }
        }
        for (std::size_t next = 0; next < open.size(); ++next) {
            const auto [i, z, last] = open[next];
            if (kind_[i] == cover || (kind_[i] == path && top_[i] >= z - 40)) continue;
            const int x = static_cast<int>(i % side), y = static_cast<int>(i / side);
            world_.column(world_x(x), world_y(y), spans, seam);
            const auto go_on = [&, ground = z](double height) {
                for (const auto& d : beside) {
                    if (inside(x + d[0], y + d[1])) open.push_back({static_cast<std::uint32_t>(at(x + d[0], y + d[1])), ground, static_cast<float>(height)});
                }
            };
            // The ground itself goes on, only too steep to walk on.
            const NavWorld::Span* hill = nullptr;
            for (const NavWorld::Span& s : spans) {
                const NavWorld::Solid& solid = world_.solids()[s.solid];
                if ((solid.kind != SolidKind::solid && solid.kind != SolidKind::wall) || s.slope < 0.2 || (hill && s.high <= hill->high)) continue;
                const Vec3 extent = objects[solid.object].size();
                if (std::max(extent.x, extent.y) >= 128) hill = &s;
            }
            if (hill && hill->slope < player::walkable && std::abs(hill->high - z) <= highest_cover &&
                std::abs(hill->high - last) <= 4 + 1.5 * unit_ * std::sqrt(1 / (hill->slope * hill->slope) - 1)) {
                below_[i] = kind_[i] == path && hill->high - top_[i] > player::heights[0] ? top_[i] : none;
                kind_[i] = path, top_[i] = static_cast<float>(hill->high), steep_[i] = static_cast<float>(hill->slope), bank_[i] = 1;
                go_on(hill->high);
                continue;
            }
            double top = z;
            double slope = 1;
            ObjectId object = 0;
            bool found = false;
            for (bool more = true; more;) {
                more = false;
                for (const NavWorld::Span& s : spans) {
                    const SolidKind kind = world_.solids()[s.solid].kind;
                    if (kind != SolidKind::solid && kind != SolidKind::wall) continue;
                    // Something that hangs above the head is no cover, and small gaps between parts do not count.
                    const double bottom = s.low[0] + player::heights[0], under = found ? top + 8 : z + 40;
                    if (s.high <= top + 4 || bottom > under) continue;
                    top = s.high, slope = s.slope, object = world_.solids()[s.solid].object, found = more = true;
                }
            }
            if (!found || top - z > highest_cover) continue;
            const Vec3 extent = objects[object].size();
            if (slope < player::walkable && std::max(extent.x, extent.y) > widest_thing) continue;
            if (kind_[i] == path) under_[i] = top_[i];
            kind_[i] = cover, top_[i] = static_cast<float>(top), below_[i] = none, steep_[i] = 1, rise_[i] = static_cast<float>(top - z), bank_[i] = slope < 0.95;
            go_on(top);
        }
    }

    // Rocks and steep ground count where they lie between two ways. At the end
    // of the map they are its edge, and the originals end where one can walk.
    void banks() {
        std::vector<std::uint32_t> gone;
        for (std::size_t i = 0; i < count; ++i) {
            if (!bank_[i]) continue;
            const int x = static_cast<int>(i % side), y = static_cast<int>(i / side);
            const auto way = [&](int d, int sign) {
                for (int n = 1; n < 48 * fine; ++n) {
                    const int u = x + sign * n * beside[d][0], v = y + sign * n * beside[d][1];
                    if (!inside(u, v) || kind_[at(u, v)] == nothing) return false;
                    if (!bank_[at(u, v)]) return true;
                }
                return false;
            };
            if (!(way(0, 1) && way(0, -1)) && !(way(2, 1) && way(2, -1)) && !(way(4, 1) && way(4, -1)) && !(way(5, 1) && way(5, -1))) gone.push_back(static_cast<std::uint32_t>(i));
        }
        for (const std::uint32_t i : gone) kind_[i] = nothing, top_[i] = below_[i] = none, rise_[i] = 0, steep_[i] = 1;
    }

    // Skirtings, pillars that are half in a wall, and the like: too thin for
    // cover, and along the outline. They count as ground, so that the outline is one clean line.
    void trims() {
        const std::vector<std::uint8_t> thin = thinner(cover, std::max(2.6f * fine, static_cast<float>(5 / unit_)));
        std::vector<std::uint32_t> part;
        std::vector<std::uint8_t> seen(count, 0);
        for (std::size_t s = 0; s < count; ++s) {
            if (seen[s] || !thin[s]) continue;
            std::size_t walls = 0, ways = 0;
            fill_part(s, part, seen, [&](std::size_t i) { return thin[i] != 0; }, [&](std::size_t to) { walls += kind_[to] == nothing, ways += kind_[to] == path; });
            if (walls * 4 < ways) continue;
            for (const std::uint32_t i : part) kind_[i] = path, top_[i] -= rise_[i], rise_[i] = 0, steep_[i] = 1;
        }
    }

    // A landscape ends in triangles, where one becomes too steep to walk on. A
    // wall is straight and stays as it is.
    void natural_edges() {
        constexpr int reach = 26 * fine;
        std::vector<std::uint32_t> from(count, UINT32_MAX), now, then; // the nearest ground
        for (std::size_t i = 0; i < count; ++i) if (kind_[i] == path) from[i] = static_cast<std::uint32_t>(i), now.push_back(static_cast<std::uint32_t>(i));
        // A wall in the middle of the map is no end of a landscape, whatever it is made of.
        std::vector<std::uint8_t> seen(count, 0), wide_open(count, 0);
        std::vector<std::uint32_t> part, around;
        for (std::size_t s = 0; s < count; ++s) {
            if (seen[s] || kind_[s] != nothing) continue;
            fill_part(s, part, seen, [&](std::size_t i) { return kind_[i] == nothing; }, [](std::size_t) {});
            if (part.size() > 2500 * fine * fine) for (const std::uint32_t i : part) wide_open[i] = 1;
        }
        for (int step = 0; step < reach && !now.empty(); ++step) {
            then.clear();
            for (const std::uint32_t i : now) {
                const int x = static_cast<int>(i % side), y = static_cast<int>(i / side);
                for (int d = 0; d < (step % 2 ? 8 : 4); ++d) {
                    if (!inside(x + beside[d][0], y + beside[d][1])) continue;
                    const std::size_t j = at(x + beside[d][0], y + beside[d][1]);
                    if (!wide_open[j] || from[j] != UINT32_MAX) continue;
                    from[j] = from[i];
                    then.push_back(static_cast<std::uint32_t>(j)), around.push_back(static_cast<std::uint32_t>(j));
                }
            }
            now.swap(then);
        }
        // Is there more landscape, or something built?
        std::vector<std::uint8_t> nature(count, 0);
        jobs_.parallel_for(around.size(), 1024, [&](std::size_t a, std::size_t b) {
            std::vector<NavWorld::Span> spans;
            for (std::size_t n = a; n < b; ++n) {
                const std::uint32_t i = around[n];
                const double z = top_[from[i]] + 24;
                world_.column(world_x(static_cast<int>(i % side)), world_y(static_cast<int>(i / side)), spans, seam);
                const NavWorld::Span* in_way = nullptr;
                const NavWorld::Span* below = nullptr;
                bool built = false;
                for (const NavWorld::Span& s : spans) {
                    if (world_.solids()[s.solid].kind != SolidKind::solid) continue;
                    if (s.low[0] + player::heights[0] < z && s.high > z) in_way = &s, built |= s.slope > 0.99;
                    else if (s.high <= z && (!below || s.high > below->high)) below = &s;
                }
                if (const NavWorld::Span* s = in_way ? in_way : below; s && !built && s->slope < 0.99) nature[i] = 1;
            }
        });
        // Weights of a wide brush: how much ground and how much landscape is around a place.
        Grid ground(count), wild(count);
        for (std::size_t i = 0; i < count; ++i) ground[i] = kind_[i] == nothing ? 0.0f : 1.0f, wild[i] = nature[i];
        for (int n = 0; n < 3; ++n) blur(ground, 6 * fine), blur(wild, 6 * fine);
        // A narrow way between two hills stays: empty on both sides, and it goes on in both directions.
        const auto narrow_way = [&](std::size_t i) {
            const int x = static_cast<int>(i % side), y = static_cast<int>(i / side);
            const auto far_to = [&](int d, int sign, int most) {
                for (int n = 1; n <= most; ++n) {
                    const int u = x + sign * n * beside[d][0], v = y + sign * n * beside[d][1];
                    if (!inside(u, v) || kind_[at(u, v)] == nothing) return n;
                }
                return most + 1;
            };
            constexpr int wide = 24 * fine;
            for (const auto& [across, on] : {std::pair{0, 2}, {2, 0}, {4, 5}, {5, 4}}) {
                if (far_to(across, 1, wide) + far_to(across, -1, wide) > wide) continue;
                if (far_to(on, 1, wide) > wide && far_to(on, -1, wide) > wide) return true;
            }
            return false;
        };
        std::vector<std::uint8_t> keep(count, 0);
        rows([&](int y) {
            for (int x = 0; x < side; ++x) if (const std::size_t i = at(x, y); kind_[i] != nothing && ground[i] < 0.5f) keep[i] = narrow_way(i);
        });
        for (std::size_t i = 0; i < count; ++i) {
            if (kind_[i] == nothing) {
                if (nature[i] && ground[i] > 0.5f) kind_[i] = path, top_[i] = top_[from[i]], steep_[i] = 0.8f, below_[i] = none, rise_[i] = 0;
            } else if (!keep[i] && ground[i] < 0.5f && wild[i] > 0.8f * (1 - ground[i])) kind_[i] = nothing, top_[i] = below_[i] = none, rise_[i] = 0, steep_[i] = 1;
        }
    }
    void blur(Grid& g, int r) { // the mean of a square
        Grid sums(count);
        const float part = 1.0f / static_cast<float>(2 * r + 1);
        rows([&](int y) {
            float sum = 0;
            for (int x = -r; x < side; ++x) {
                if (x + r < side) sum += g[at(x + r, y)];
                if (x - r - 1 >= 0) sum -= g[at(x - r - 1, y)];
                if (x >= 0) sums[at(x, y)] = sum * part;
            }
        });
        rows([&](int x) {
            float sum = 0;
            for (int y = -r; y < side; ++y) {
                if (y + r < side) sum += sums[at(x, y + r)];
                if (y - r - 1 >= 0) sum -= sums[at(x, y - r - 1)];
                if (y >= 0) g[at(x, y)] = sum * part;
            }
        });
    }

    // What nobody can stand on is no cover when it is part of the edge: rocks, and large blocks. Ground without a way is nothing.
    void slabs() {
        std::vector<std::uint32_t> part;
        std::vector<std::uint8_t> seen(count, 0);
        const auto erase = [&] { for (const std::uint32_t i : part) kind_[i] = nothing, top_[i] = below_[i] = none, rise_[i] = 0, steep_[i] = 1; };
        for (std::size_t s = 0; s < count; ++s) {
            if (seen[s] || kind_[s] != cover) continue;
            std::size_t open = 0, ways = 0, sloping = 0;
            fill_part(s, part, seen, [&](std::size_t i) { return kind_[i] == cover; }, [&](std::size_t to) { open += kind_[to] == nothing, ways += kind_[to] == path; });
            std::size_t roof = 0;
            for (const std::uint32_t i : part) sloping += bank_[i], roof += !std::isnan(under_[i]);
            const bool rock = sloping * 2 > part.size(), large = part.size() > 900 * fine * fine;
            // A large thing over a way is a roof, and one sees the way.
            if (large && roof * 2 > part.size()) {
                for (const std::uint32_t i : part) {
                    if (std::isnan(under_[i])) kind_[i] = nothing, top_[i] = none, rise_[i] = 0;
                    else kind_[i] = path, top_[i] = under_[i], rise_[i] = 0;
                }
            } else if (ways == 0 || ((rock || large) && open * 6 > open + ways)) erase();
        }
        std::fill(seen.begin(), seen.end(), std::uint8_t{0});
        for (std::size_t s = 0; s < count; ++s) {
            if (seen[s] || kind_[s] == nothing) continue;
            fill_part(s, part, seen, [&](std::size_t i) { return kind_[i] != nothing; }, [](std::size_t) {});
            if (part.size() < 350 * fine * fine) erase();
        }
    }

    // All cells that hang together with this one.

    template <class Same, class Border>
    void fill_part(std::size_t start, std::vector<std::uint32_t>& part, std::vector<std::uint8_t>& seen, Same same, Border border) const {
        part.assign(1, static_cast<std::uint32_t>(start));
        seen[start] = 1;
        for (std::size_t n = 0; n < part.size(); ++n) {
            const int x = static_cast<int>(part[n] % side), y = static_cast<int>(part[n] / side);
            for (int d = 0; d < 4; ++d) {
                if (!inside(x + beside[d][0], y + beside[d][1])) continue;
                const std::size_t to = at(x + beside[d][0], y + beside[d][1]);
                if (!same(to)) border(to);
                else if (!seen[to]) seen[to] = 1, part.push_back(static_cast<std::uint32_t>(to));
            }
        }
    }
    // The parts of a kind where a circle of this size (its radius) finds no room.
    std::vector<std::uint8_t> thinner(std::uint8_t kind, float radius) const {
        Grid d(count), wide(count);
        for (std::size_t i = 0; i < count; ++i) d[i] = kind_[i] == kind ? far_away : 0;
        distances(d);
        for (std::size_t i = 0; i < count; ++i) wide[i] = d[i] > radius ? 0 : far_away;
        distances(wide);
        std::vector<std::uint8_t> out(count, 0);
        for (std::size_t i = 0; i < count; ++i) out[i] = kind_[i] == kind && wide[i] > radius + 1;
        return out;
    }

    // A wall between two ways is a gap, as in the originals, and at least two pixels wide.
    void thin_walls() {
        std::vector<std::uint32_t> part;
        std::vector<std::uint8_t> seen(count, 0);
        const std::vector<std::uint8_t> thin = thinner(nothing, 1.0f * fine);
        std::vector<std::uint32_t> wider;
        for (std::size_t s = 0; s < count; ++s) {
            if (seen[s] || !thin[s]) continue;
            fill_part(s, part, seen, [&](std::size_t i) { return thin[i] != 0; }, [](std::size_t) {});
            if (part.size() < 12 * fine * fine) continue;
            for (const std::uint32_t i : part) {
                const int x = static_cast<int>(i % side), y = static_cast<int>(i / side);
                for (int d = 0; d < 4; ++d) if (inside(x + beside[d][0], y + beside[d][1]) && kind_[at(x + beside[d][0], y + beside[d][1])] != nothing) wider.push_back(static_cast<std::uint32_t>(at(x + beside[d][0], y + beside[d][1])));
            }
        }
        for (const std::uint32_t i : wider) kind_[i] = nothing, top_[i] = below_[i] = none, rise_[i] = 0, steep_[i] = 1;
        // Ground that is only a seam between a wall and something else.
        for (int round = 0; round < 2; ++round) {
            Grid d(count), wide(count);
            for (std::size_t i = 0; i < count; ++i) d[i] = kind_[i] == nothing ? 0 : far_away;
            distances(d);
            for (std::size_t i = 0; i < count; ++i) wide[i] = d[i] > 1.5f * fine ? 0 : far_away;
            distances(wide);
            std::fill(seen.begin(), seen.end(), std::uint8_t{0});
            const auto spur = [&](std::size_t i) { return kind_[i] != nothing && wide[i] > 1.5f * fine + 1; };
            for (std::size_t s = 0; s < count; ++s) {
                if (seen[s] || !spur(s)) continue;
                fill_part(s, part, seen, spur, [](std::size_t) {});
                for (const std::uint32_t i : part) kind_[i] = nothing, top_[i] = below_[i] = none, rise_[i] = 0, steep_[i] = 1;
            }
        }
        Grid d(count), wide(count);
        // Fences: at least two pixels wide.
        for (std::size_t i = 0; i < count; ++i) d[i] = kind_[i] == cover ? far_away : 0;
        distances(d);
        for (std::size_t i = 0; i < count; ++i) wide[i] = d[i] > 1.2f * fine ? 0 : far_away;
        distances(wide);
        std::vector<std::pair<std::size_t, std::size_t>> grow;
        for (int y = 1; y < side - 1; ++y) {
            for (int x = 1; x < side - 1; ++x) {
                if (kind_[at(x, y)] != path) continue;
                for (const auto& b : beside) {
                    const std::size_t j = at(x + b[0], y + b[1]);
                    if (kind_[j] == cover && wide[j] > 2.4f * fine) {
                        grow.emplace_back(at(x, y), j);
                        break;
                    }
                }
            }
        }
        for (const auto& [i, j] : grow) kind_[i] = cover, top_[i] = top_[j], rise_[i] = rise_[j], below_[i] = none, steep_[i] = 1;
    }

    // Specks go.
    void clean() {
        std::vector<std::uint8_t> seen(count, 0);
        std::vector<std::uint32_t> part;
        const auto parts = [&](auto same, auto then) {
            std::fill(seen.begin(), seen.end(), std::uint8_t{0});
            for (std::size_t s = 0; s < count; ++s) {
                if (seen[s] || !same(s)) continue;
                part.assign(1, static_cast<std::uint32_t>(s));
                seen[s] = 1;
                for (std::size_t n = 0; n < part.size(); ++n) {
                    const int x = static_cast<int>(part[n] % side), y = static_cast<int>(part[n] / side);
                    for (int d = 0; d < 4; ++d) {
                        if (!inside(x + beside[d][0], y + beside[d][1])) continue;
                        const std::size_t to = at(x + beside[d][0], y + beside[d][1]);
                        if (seen[to] || !same(to)) continue;
                        seen[to] = 1;
                        part.push_back(static_cast<std::uint32_t>(to));
                    }
                }
                then();
            }
        };
        const double speck = 24 * 24 / (unit_ * unit_);
        parts([&](std::size_t i) { return !std::isnan(below_[i]); }, [&] {
            if (static_cast<double>(part.size()) < 2 * speck) for (const std::uint32_t i : part) below_[i] = none;
        });
        parts([&](std::size_t i) { return kind_[i] != nothing; }, [&] {
            if (static_cast<double>(part.size()) < 4 * speck) for (const std::uint32_t i : part) kind_[i] = nothing;
        });
        // Posts and crumbs. The originals have hardly a hole or a thing below 5 pixels.
        const auto beside_part = [&](std::uint8_t kind) {
            for (const std::uint32_t i : part) {
                const int x = static_cast<int>(i % side), y = static_cast<int>(i / side);
                for (int d = 0; d < 4; ++d) if (inside(x + beside[d][0], y + beside[d][1])) if (const std::size_t to = at(x + beside[d][0], y + beside[d][1]); kind_[to] == kind) return to;
            }
            return count;
        };
        parts([&](std::size_t i) { return kind_[i] == nothing; }, [&] {
            if (part.size() >= 24 * fine * fine) return;
            const std::size_t from = beside_part(path);
            if (from == count) return;
            const bool post = part.size() >= 14 * fine * fine;
            for (const std::uint32_t i : part) kind_[i] = post ? cover : path, rise_[i] = post ? 96.0f : 0.0f, top_[i] = top_[from] + rise_[i], below_[i] = none, steep_[i] = 1;
        });
        parts([&](std::size_t i) { return kind_[i] == cover; }, [&] {
            if (part.size() >= 14 * fine * fine) return;
            const std::size_t from = beside_part(path);
            if (from != count) for (const std::uint32_t i : part) kind_[i] = path, top_[i] = top_[from], rise_[i] = 0, below_[i] = below_[from], steep_[i] = 1;
        });
        small_.assign(count, 0);
        parts([&](std::size_t i) { return kind_[i] == nothing; }, [&] {
            if (static_cast<double>(part.size()) < 16 * speck) for (const std::uint32_t i : part) small_[i] = 1;
        });
    }

    // Two passes over the picture, for the distance to the nearest zero, in cells.
    static void distances(Grid& d) {
        const auto take = [&](int x, int y, int u, int v, float cost) {
            if (inside(u, v)) d[at(x, y)] = std::min(d[at(x, y)], d[at(u, v)] + cost);
        };
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) take(x, y, x - 1, y, 1), take(x, y, x, y - 1, 1), take(x, y, x - 1, y - 1, 1.414f), take(x, y, x + 1, y - 1, 1.414f);
        }
        for (int y = side - 1; y >= 0; --y) {
            for (int x = side - 1; x >= 0; --x) take(x, y, x + 1, y, 1), take(x, y, x, y + 1, 1), take(x, y, x + 1, y + 1, 1.414f), take(x, y, x - 1, y + 1, 1.414f);
        }
    }

    // How much higher one cell is than the slope of the ground explains.
    float edge(std::size_t low, std::size_t high) const {
        const float up = top_[high] - top_[low], s = std::min(steep_[low], steep_[high]);
        const float slope = static_cast<float>(unit_) * std::sqrt(std::max(0.0f, 1 / (s * s) - 1)) * 1.5f;
        return up > 4 + slope ? up : 0;
    }

    void measure() {
        out_.assign(count, 0), in_.assign(count, 0);
        for (std::size_t i = 0; i < count; ++i) out_[i] = kind_[i] == nothing ? far_away : 0, in_[i] = kind_[i] == nothing ? 0 : far_away;
        distances(out_), distances(in_);
        edge_.assign(count, 0);
        for (std::size_t i = 0; i < count; ++i) edge_[i] = kind_[i] == nothing && !small_[i] ? 0 : far_away;
        distances(edge_);
        hatch_.assign(count, 0);
        for (std::size_t i = 0; i < count; ++i) hatch_[i] = std::isnan(below_[i]) ? 0 : far_away;
        distances(hatch_);
        // Shadows start beside something higher and stop at the next edge.
        shade_.assign(count, 0), rim_.assign(count, 0);
        std::vector<std::uint32_t> now, then;
        std::vector<float> strength(count, 0);
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                const std::size_t i = at(x, y);
                if (kind_[i] == nothing) continue;
                for (int d = 0; d < 4; ++d) {
                    if (!inside(x + beside[d][0], y + beside[d][1])) continue;
                    const std::size_t j = at(x + beside[d][0], y + beside[d][1]);
                    if (kind_[j] == nothing) continue;
                    if (const float up = edge(i, j); up > 0) strength[i] = std::max(strength[i], std::clamp(0.55f + up / 60, 0.0f, up > 96 ? 1.3f : 1.0f));
                    if (edge(j, i) > 0) rim_[i] = 1;
                }
                if (strength[i] > 0) now.push_back(static_cast<std::uint32_t>(i));
            }
        }
        constexpr int length = static_cast<int>(std::size(shadow));
        for (int step = 0; step < (length - 1) * fine && !now.empty(); ++step) {
            for (const std::uint32_t i : now) shade_[i] = std::max(shade_[i], strength[i] * along(shadow, length, static_cast<float>(step) / fine));
            then.clear();
            for (const std::uint32_t i : now) {
                const int x = static_cast<int>(i % side), y = static_cast<int>(i / side);
                // Straight and slanted in turn, so that it becomes round.
                for (int d = 0; d < (step % 2 ? 8 : 4); ++d) {
                    if (!inside(x + beside[d][0], y + beside[d][1])) continue;
                    const std::size_t j = at(x + beside[d][0], y + beside[d][1]);
                    if (kind_[j] == nothing || strength[j] > 0 || edge(i, j) > 0 || edge(j, i) > 0) continue;
                    strength[j] = strength[i];
                    then.push_back(static_cast<std::uint32_t>(j));
                }
            }
            now.swap(then);
        }
    }

    void choose_heights() {
        std::vector<float> all;
        for (std::size_t i = 0; i < count; i += 7) if (kind_[i] == path) all.push_back(top_[i]);
        if (all.empty()) return;
        std::sort(all.begin(), all.end());
        const auto part = [&](double t) { return all[static_cast<std::size_t>(t * static_cast<double>(all.size() - 1))]; };
        low_ = part(0.01), high_ = part(0.99), middle_ = part(0.5);
    }
    Colour of_height(float z) const {
        // The usual height is in the lower half, and the others spread from there over all colours.
        constexpr double above = 4 - usual;
        const double t = z < middle_ ? usual * std::max(0.0, 1 - (middle_ - z) / std::max(colour_step * usual, middle_ - low_)) : usual + above * std::min(1.0, (z - middle_) / std::max(colour_step * above, high_ - middle_));
        const int i = std::min(static_cast<int>(t), 3);
        return mix(heights[i], heights[i + 1], static_cast<float>(t - i));
    }

    void paint() {
        colour_.assign(count, {0, 0, 0}), alpha_.assign(count, 0);
        rows([&](int y) {
            for (int x = 0; x < side; ++x) {
                const std::size_t i = at(x, y);
                if (kind_[i] == nothing) continue;
                alpha_[i] = 1;
                Colour c = of_height(top_[i]);
                if (kind_[i] == path) {
                    if (hatch_[i] > 1.5f * fine) {
                        // Stripes of the way below, in the shade of the upper one. They rise to the right.
                        const double t = x / (hatch_x * fine) + y / (hatch_y * fine);
                        if (t - std::floor(t) < 0.45) c = times(of_height(below_[i]), 0.74f);
                    }
                    c = times(c, 1 - shade_[i]);
                    if (rim_[i]) c = times(c, 1.05f);
                } else {
                    c = times(mix(low_cover, high_cover, std::clamp((rise_[i] - 24) / 48, 0.0f, 1.0f)), 1 - shade_[i]);
                    if (rim_[i]) c = lighter(c, 6);
                }
                c = in_[i] <= fine ? times(c, outline_shade) : times(c, 1 + along(rim_light, static_cast<int>(std::size(rim_light)), in_[i] / fine - 1));
                colour_[i] = c;
            }
        });
    }

    // All zones of a kind together, so that those which overlap have one line around them.
    std::size_t draw_zones(const std::vector<Zone>& zones, bool objective, std::size_t& too_large) {
        Grid in(count, 0), out(count, far_away);
        std::size_t drawn = 0;
        const auto ground = static_cast<std::size_t>(std::count_if(kind_.begin(), kind_.end(), [](std::uint8_t k) { return k != nothing; }));
        std::vector<std::uint8_t> under(count, 0); // only the way below is in the zone
        for (const Zone& zone : zones) {
            if (zone.objective != objective) continue;
            const auto fits = [&](float z) { return z >= zone.low - 64 && z <= zone.high + 64; };
            std::vector<std::uint32_t> cells;
            for (int y = 0; y < side; ++y) {
                for (int x = 0; x < side; ++x) {
                    const std::size_t i = at(x, y);
                    if (edge_[i] <= 1.5f * fine) continue; // not on the outline. Small holes, such as posts, do not count
                    const Vec3 p{world_x(x), world_y(y), 0};
                    if (!std::all_of(zone.planes.begin(), zone.planes.end(), [&](const Plane& side_of) { return side_of.distance_to(p) <= 0; })) continue;
                    if (kind_[i] == path && !fits(top_[i])) {
                        if (!fits(below_[i])) continue;
                    }
                    cells.push_back(static_cast<std::uint32_t>(i));
                }
            }
            if (cells.size() < 16) continue;
            // An area around the whole map, such as the ground itself that can be blown up, shows no place.
            if (cells.size() > ground / 2) {
                ++too_large;
                continue;
            }
            for (const std::uint32_t i : cells) in[i] = far_away, under[i] = kind_[i] == path && !fits(top_[i]);
            ++drawn;
        }
        if (drawn == 0) return 0;
        // Parts that are too narrow for two lines go.
        constexpr float narrow = 4 * fine;
        distances(in);
        for (std::size_t i = 0; i < count; ++i) out[i] = in[i] > narrow ? 0 : far_away;
        distances(out);
        for (std::size_t i = 0; i < count; ++i) in[i] = in[i] > 0 && out[i] <= narrow * 1.5f ? far_away : 0, out[i] = in[i] > 0 ? 0 : far_away;
        distances(in), distances(out);
        const Colour line = objective ? objective_line : base_line;
        rows([&](int y) {
            for (int x = 0; x < side; ++x) {
                const std::size_t i = at(x, y);
                // Things to hide behind stand on it.
                if (kind_[i] != path || in_[i] <= fine) continue;
                const bool within = in[i] > 0;
                const float d = (within ? in[i] : out[i]) / fine;
                constexpr float width = 1.5f;
                float t = 0;
                if (!within) t = along(glow_outside, static_cast<int>(std::size(glow_outside)), d - 0.5f);
                else if (d > width) t = along(glow_inside, static_cast<int>(std::size(glow_inside)), d - width);
                else t = 0.92f;
                // The zone of a lower way below a higher one has a dashed line.
                if (within && d <= width && under[i] && std::fmod(static_cast<float>(x + y) / fine, dash + dash_gap) > dash) t = 0;
                if (t > 0) colour_[i] = mix(colour_[i], line, t);
            }
        });
        return drawn;
    }

    void doors() {
        for (const NavWorld::Solid& s : world_.solids()) {
            const Vec3 e = s.box.size();
            if (s.kind != SolidKind::door || std::min(e.x, e.y) > 32) continue;
            const auto column = [&](double x) { return static_cast<int>(std::floor((x - area_.left) / unit_)); };
            const auto row = [&](double y) { return static_cast<int>(std::floor((area_.top - y) / unit_)); };
            std::vector<NavWorld::Span> spans;
            for (int y = std::max(row(s.box.max.y) - 1, 0); y <= std::min(row(s.box.min.y) + 1, side - 1); ++y) {
                for (int x = std::max(column(s.box.min.x) - 1, 0); x <= std::min(column(s.box.max.x) + 1, side - 1); ++x) {
                    const std::size_t i = at(x, y);
                    if (kind_[i] != path || top_[i] < s.box.min.z - 40 || top_[i] > s.box.max.z) continue;
                    // At least one pixel wide
                    world_.column(world_x(x), world_y(y), spans, std::max(0.0, fine * unit_ / 2 - std::min(e.x, e.y) / 2));
                    if (std::any_of(spans.begin(), spans.end(), [&](const NavWorld::Span& p) { return &world_.solids()[p.solid] == &s; })) colour_[i] = door_colour;
                }
            }
        }
    }

    void finish(Image& out) const {
        out.width = out.height = size;
        out.has_alpha = true;
        out.rgba.assign(static_cast<std::size_t>(size) * size * 4, 0);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                Colour sum{0, 0, 0};
                float a = 0;
                for (int v = 0; v < fine; ++v) {
                    for (int u = 0; u < fine; ++u) {
                        const std::size_t i = at(x * fine + u, y * fine + v);
                        sum = {sum.r + colour_[i].r * alpha_[i], sum.g + colour_[i].g * alpha_[i], sum.b + colour_[i].b * alpha_[i]}, a += alpha_[i];
                    }
                }
                if (a <= 0) continue;
                std::uint8_t* p = out.rgba.data() + (static_cast<std::size_t>(y) * size + static_cast<std::size_t>(x)) * 4;
                const auto byte = [](float v) { return static_cast<std::uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); };
                p[0] = byte(sum.r / a), p[1] = byte(sum.g / a), p[2] = byte(sum.b / a), p[3] = byte(a / (fine * fine) * 255);
            }
        }
    }

    const NavWorld& world_;
    const Reach& reach_;
    MapArea area_;
    JobSystem& jobs_;
    Job* job_;
    double unit_; // of the map, for one cell
    std::vector<std::uint8_t> kind_, rim_, small_;
    std::vector<std::uint8_t> bank_; // steep ground, or something sloping that stands on it
    Grid top_, below_; // heights: what one sees from above, and a way below it
    Grid steep_;       // z of the normal
    Grid under_;       // a way below cover
    Grid rise_;        // of cover, above the ground
    Grid in_, out_;    // to the end of the ground, from inside and from outside
    Grid edge_;        // from inside, past small holes
    Grid hatch_;       // to the end of a way above another one, from inside
    Grid shade_, alpha_;
    std::vector<Colour> colour_;
    double low_ = 0, middle_ = 0, high_ = 0; // of the ground
};

} // namespace

Result<Radar> draw_radar(const NavWorld& world, const MapContent& map, JobSystem& jobs, Job* job) {
    try {
        if (world.solids().empty()) return Error{ErrorCode::invalid_argument, "the map has no solid brushes yet.", "", "Build a room first."};
        const std::vector<SpawnPlace> spawns = spawn_places(map);
        if (spawns.empty()) return Error{ErrorCode::invalid_argument, "the map has no spawn point.", "", "Place Allies or Axis first. The picture shows what players reach from there."};
        Reach reach(world, jobs, job);
        if (!reach.run(spawns)) return Error{ErrorCode::invalid_argument, "no spawn point has a floor below.", "", "Move the spawn points onto the ground."};
        if (job) job->report(0.3f, "Drawing");
        const Aabb box = reach.bounds();
        Radar out;
        const double half = std::ceil(std::max({box.size().x, box.size().y, 256.0}) / fill / 2 / 8) * 8, x = std::round(box.center().x / 8) * 8, y = std::round(box.center().y / 8) * 8;
        out.area = {x - half, y + half, x + half, y - half};
        reach.spread();
        Painter painter(world, reach, out.area, jobs, job);
        painter.run(zones_of(map, spawns), out);
        return out;
    } catch (const Cancelled&) {
        return Error{ErrorCode::cancelled, "the picture was cancelled.", "", ""};
    }
}

} // namespace spline
