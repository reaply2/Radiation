#include "map/landscape.h"

#include "map/mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <unordered_map>

namespace spline {
namespace {

using Part = std::variant<Brush, Patch, RawBlock>;

Error wrong(std::string what, std::string hint) { return Error{ErrorCode::invalid_argument, std::move(what), "", std::move(hint)}; }
double smooth(double x) { return x = std::clamp(x, 0.0, 1.0), x * x * (3 - 2 * x); }
double eighth(double v) { return std::round(v * 8) / 8 + 0.0; }

// All pieces of the ground, and how low each may go.
struct Ground {
    struct Piece {
        ObjectId id = 0;
        Patch patch;
        double lowest = -65536; // just above the hidden floor
        Aabb box;
        bool changed = false;
    };
    std::vector<Piece> pieces;
    double spacing = 64;

    explicit Ground(const MapContent& map) {
        double widest = 0;
        for (const Entity& e : map.entities) {
            if (!is_terrain(e)) continue;
            Aabb floor;
            for (const PrimitivePtr& p : e.primitives) {
                if (!p || !p->brush()) continue;
                const Aabb box = bounds(build_shape(*p->brush()));
                if (!box.empty() && box.size().z < 64) floor.add(box);
            }
            for (const PrimitivePtr& p : e.primitives) {
                const Patch* patch = p ? p->patch() : nullptr;
                if (!patch || patch->width < 3 || patch->height < 3) continue;
                Piece piece{p->id, *patch, floor.empty() ? -65536 : floor.max.z + 1, {}, false};
                for (const PatchPoint& q : patch->points) piece.box.add(q.position);
                widest = std::max({widest, piece.box.size().x / (patch->width - 1), piece.box.size().y / (patch->height - 1)});
                pieces.push_back(std::move(piece));
            }
        }
        if (widest > 0) spacing = widest;
    }
    static Aabb bounds(const BrushShape& shape) {
        Aabb out;
        for (const Vec3 p : corners_of(shape)) out.add(p);
        return out;
    }
    double lowest_near(const Aabb& area) const {
        double low = -65536;
        for (const Piece& p : pieces) {
            if (p.box.max.x >= area.min.x && p.box.min.x <= area.max.x && p.box.max.y >= area.min.y && p.box.min.y <= area.max.y) low = std::max(low, p.lowest);
        }
        return low;
    }
    // The new height comes from the place alone, so pieces that share an edge stay joined.
    void heights(const Aabb& area, const std::function<double(Vec3)>& height) {
        for (Piece& p : pieces) {
            if (p.box.max.x < area.min.x || p.box.min.x > area.max.x || p.box.max.y < area.min.y || p.box.min.y > area.max.y) continue;
            for (PatchPoint& q : p.patch.points) {
                const double z = eighth(std::clamp(height(q.position), std::max(p.lowest, -65536.0), 65536.0));
                if (z != q.position.z) q.position.z = z, p.changed = true;
            }
        }
    }
    void paint(const Aabb& area, const std::string& texture, const std::function<bool(Vec3)>& inside, bool& full) {
        for (Piece& p : pieces) {
            if (p.box.max.x < area.min.x || p.box.min.x > area.max.x || p.box.max.y < area.min.y || p.box.min.y > area.max.y) continue;
            if (!paint_blend(p.patch, inside, texture)) full = true;
            else p.changed = true;
        }
    }
    Status write(MapEdit& edit) const {
        std::unordered_map<ObjectId, const Patch*> fresh;
        std::vector<ObjectId> ids;
        for (const Piece& p : pieces) {
            if (p.changed) fresh[p.id] = &p.patch, ids.push_back(p.id);
        }
        if (ids.empty()) return {};
        return edit.change(ids, [&](Primitive& p) -> Status {
            p.data = *fresh[p.id];
            p.raw = {};
            return {};
        });
    }
};

// ---- Places along a way

struct Way {
    std::vector<Vec3> points;
    std::vector<double> along; // from the start
    Aabb box;

    explicit Way(std::vector<Vec3> p) : points(std::move(p)) {
        double s = 0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (i) s += std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
            along.push_back(s);
            box.add(points[i]);
        }
    }
    double length() const { return along.back(); }
    struct Near {
        double distance, along;
    };
    Near near(double x, double y) const {
        Near best{1e30, 0};
        for (std::size_t i = 1; i < points.size(); ++i) {
            const Vec3 a = points[i - 1], b = points[i];
            const double dx = b.x - a.x, dy = b.y - a.y, size = dx * dx + dy * dy;
            const double t = size > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / size, 0.0, 1.0) : 0;
            const double d = std::hypot(x - a.x - dx * t, y - a.y - dy * t);
            if (d < best.distance) best = {d, along[i - 1] + std::sqrt(size) * t};
        }
        return best;
    }
    std::size_t before(double s) const { return static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(std::upper_bound(along.begin(), along.end(), s) - along.begin(), 1, static_cast<std::ptrdiff_t>(points.size()) - 1)) - 1; }
    Vec3 at(double s) const {
        const std::size_t i = before(s);
        const double part = along[i + 1] - along[i];
        return points[i] + (points[i + 1] - points[i]) * (part > 0 ? (s - along[i]) / part : 0);
    }
    // To the left, half way between the two directions at a bend and long enough to keep the width.
    Vec3 left(double s) const {
        const auto side = [&](std::size_t i) {
            const Vec3 d = points[i + 1] - points[i];
            return normalized(Vec3{-d.y, d.x, 0});
        };
        const std::size_t i = before(s);
        const Vec3 here = side(i);
        Vec3 other = here;
        if (std::abs(s - along[i]) < 0.01 && i > 0) other = side(i - 1);
        else if (std::abs(s - along[i + 1]) < 0.01 && i + 2 < points.size()) other = side(i + 1);
        const Vec3 middle = normalized(here + other);
        return middle * (1 / std::max(dot(middle, here), 0.5));
    }
    Aabb wide(double margin) const { return {box.min - Vec3{margin, margin, 1e6}, box.max + Vec3{margin, margin, 1e6}}; }
};

// ---- Taking ground away

// One curve of three points between two places on it. Exact, see de Casteljau.
template <class T> std::array<T, 3> part_of(const std::array<T, 3>& p, double a, double b) {
    const auto mix = [&](double u, double v) { return p[0] * ((1 - u) * (1 - v)) + p[1] * ((1 - u) * v + u * (1 - v)) + p[2] * (u * v); };
    return {mix(a, a), mix(a, b), mix(b, b)};
}
using Row = std::array<Vec3, 3>;
struct Curved { // three by three points, with the texture beside them
    std::array<Row, 3> place, texture;
    static std::array<Row, 3> part(const std::array<Row, 3>& p, double x0, double x1, double y0, double y1) {
        std::array<Row, 3> rows, out;
        for (std::size_t x = 0; x < 3; ++x) rows[x] = part_of(p[x], y0, y1);
        for (std::size_t y = 0; y < 3; ++y) {
            const Row line = part_of(Row{rows[0][y], rows[1][y], rows[2][y]}, x0, x1);
            for (std::size_t x = 0; x < 3; ++x) out[x][y] = line[x];
        }
        return out;
    }
    Curved part(double x0, double x1, double y0, double y1) const { return {part(place, x0, x1, y0, y1), part(texture, x0, x1, y0, y1)}; }
};

struct Cut {
    Aabb area; // seen from above
    std::vector<double> xs, ys; // exact lines to cut along. Without them it goes in small steps
    std::function<bool(double x0, double x1, double y0, double y1, double low, double high)> gone;
};

// Rectangles that cover all cells that stay.
struct Block { int x, y, w, h; };
std::vector<Block> cover(std::vector<char> stays, int nx, int ny) {
    std::vector<Block> out;
    const auto at = [&](int x, int y) -> char& { return stays[static_cast<std::size_t>(x * ny + y)]; };
    for (int x = 0; x < nx; ++x) {
        for (int y = 0; y < ny; ++y) {
            if (!at(x, y)) continue;
            int h = 1, w = 1;
            while (y + h < ny && at(x, y + h)) ++h;
            const auto line = [&](int k) {
                for (int j = 0; j < h; ++j) if (!at(k, y + j)) return false;
                return true;
            };
            while (x + w < nx && line(x + w)) ++w;
            for (int i = 0; i < w; ++i) for (int j = 0; j < h; ++j) at(x + i, y + j) = 0;
            out.push_back({x, y, w, h});
        }
    }
    return out;
}

// Only the parts of a patch that the cut touches come in small pieces. The rest
// keeps its points, so that it still fits to its neighbours.
bool cut_patch(const Patch& patch, const Cut& cut, std::vector<Part>& out) {
    const int bx = (patch.width - 1) / 2, by = (patch.height - 1) / 2;
    std::vector<char> whole(static_cast<std::size_t>(bx * by), 1);
    std::vector<Part> pieces;
    const auto blend = blend_of(patch);
    bool any = false;
    for (int i = 0; i < bx; ++i) {
        for (int j = 0; j < by; ++j) {
            Curved c;
            Aabb box;
            for (int x = 0; x < 3; ++x) {
                for (int y = 0; y < 3; ++y) {
                    const PatchPoint& p = patch.at(i * 2 + x, j * 2 + y);
                    c.place[static_cast<std::size_t>(x)][static_cast<std::size_t>(y)] = p.position;
                    c.texture[static_cast<std::size_t>(x)][static_cast<std::size_t>(y)] = {p.s, p.t, 0};
                    box.add(p.position);
                }
            }
            if (box.max.x <= cut.area.min.x || box.min.x >= cut.area.max.x || box.max.y <= cut.area.min.y || box.min.y >= cut.area.max.y) continue;
            // Which way the points run in this patch.
            const double x0 = c.place[0][0].x, x1 = c.place[2][0].x, y0 = c.place[0][0].y, y1 = c.place[0][2].y;
            if (std::abs(x1 - x0) < 1 || std::abs(y1 - y0) < 1) continue;
            const auto lines = [](double a, double b, const std::vector<double>& exact, bool steps) {
                std::vector<double> t{0, 1};
                if (steps) {
                    const int n = std::clamp(static_cast<int>(std::ceil(std::abs(b - a) / 8)), 1, 64);
                    for (int k = 1; k < n; ++k) t.push_back(static_cast<double>(k) / n);
                } else {
                    for (const double v : exact) if (const double u = (v - a) / (b - a); u > 0.001 && u < 0.999) t.push_back(u);
                }
                std::sort(t.begin(), t.end());
                return t;
            };
            const bool steps = cut.xs.empty();
            const std::vector<double> tx = lines(x0, x1, cut.xs, steps), ty = lines(y0, y1, cut.ys, steps);
            const int nx = static_cast<int>(tx.size()) - 1, ny = static_cast<int>(ty.size()) - 1;
            std::vector<char> stays(static_cast<std::size_t>(nx * ny), 1);
            bool touched = false;
            for (int x = 0; x < nx; ++x) {
                for (int y = 0; y < ny; ++y) {
                    const double u0 = tx[static_cast<std::size_t>(x)], u1 = tx[static_cast<std::size_t>(x) + 1], v0 = ty[static_cast<std::size_t>(y)], v1 = ty[static_cast<std::size_t>(y) + 1];
                    double low = 1e30, high = -1e30;
                    const auto small = Curved::part(c.place, u0, u1, v0, v1);
                    for (const Row& row : small) for (const Vec3 p : row) low = std::min(low, p.z), high = std::max(high, p.z);
                    const double ax = x0 + (x1 - x0) * u0, bx1 = x0 + (x1 - x0) * u1, ay = y0 + (y1 - y0) * v0, by1 = y0 + (y1 - y0) * v1;
                    if (cut.gone(std::min(ax, bx1), std::max(ax, bx1), std::min(ay, by1), std::max(ay, by1), low, high)) stays[static_cast<std::size_t>(x * ny + y)] = 0, touched = true;
                }
            }
            if (!touched) continue;
            any = true;
            whole[static_cast<std::size_t>(i * by + j)] = 0;
            for (const Block& b : cover(std::move(stays), nx, ny)) {
                const double u0 = tx[static_cast<std::size_t>(b.x)], u1 = tx[static_cast<std::size_t>(b.x + b.w)], v0 = ty[static_cast<std::size_t>(b.y)], v1 = ty[static_cast<std::size_t>(b.y + b.h)];
                const Curved part = c.part(u0, u1, v0, v1);
                Patch p = patch;
                p.width = p.height = 3;
                p.points.clear();
                std::erase_if(p.comments, [](const std::string& text) { return text.starts_with("// blend "); });
                std::optional<PatchBlend> own;
                if (blend) own = PatchBlend{blend->textures, {}};
                for (std::size_t x = 0; x < 3; ++x) {
                    for (std::size_t y = 0; y < 3; ++y) {
                        p.points.push_back({part.place[x][y], part.texture[x][y].x, part.texture[x][y].y});
                        if (!own) continue;
                        const double u = (u0 + (u1 - u0) * static_cast<double>(x) / 2) * 2, v = (v0 + (v1 - v0) * static_cast<double>(y) / 2) * 2;
                        const int near_x = i * 2 + static_cast<int>(std::lround(u)), near_y = j * 2 + static_cast<int>(std::lround(v));
                        own->on.push_back(blend->on[static_cast<std::size_t>(near_x * patch.height + near_y)]);
                    }
                }
                set_blend(p, own);
                pieces.emplace_back(std::move(p));
            }
        }
    }
    if (!any) return false;
    for (const Block& b : cover(std::move(whole), bx, by)) {
        Patch p = patch;
        p.width = b.w * 2 + 1, p.height = b.h * 2 + 1;
        p.points.clear();
        std::erase_if(p.comments, [](const std::string& text) { return text.starts_with("// blend "); });
        std::optional<PatchBlend> own;
        if (blend) own = PatchBlend{blend->textures, {}};
        for (int x = 0; x < p.width; ++x) {
            for (int y = 0; y < p.height; ++y) {
                p.points.push_back(patch.at(b.x * 2 + x, b.y * 2 + y));
                if (own) own->on.push_back(blend->on[static_cast<std::size_t>((b.x * 2 + x) * patch.height + b.y * 2 + y)]);
            }
        }
        set_blend(p, own);
        out.emplace_back(std::move(p));
    }
    out.insert(out.end(), std::make_move_iterator(pieces.begin()), std::make_move_iterator(pieces.end()));
    return true;
}

Result<std::size_t> cut_ground(MapEdit& edit, const Ground& ground, const Cut& cut) {
    std::size_t count = 0;
    std::vector<ObjectId> gone;
    for (const Ground::Piece& p : ground.pieces) {
        std::vector<Part> parts;
        if (!cut_patch(p.patch, cut, parts)) continue;
        ++count;
        if (parts.empty()) {
            gone.push_back(p.id);
            continue;
        }
        if (const auto done = edit.replace(p.id, std::move(parts)); !done) return done.error();
    }
    if (!gone.empty()) {
        if (auto s = edit.remove_primitives(gone); !s) return s.error();
    }
    return count;
}

// ---- Walls

struct Walls {
    MapEdit& edit;
    ShaderId wall, floor;
    FaceFormat format;
    std::vector<Part> parts;

    void add(std::vector<Vec3> corners, ShaderId shader) {
        for (Vec3& c : corners) c = {eighth(c.x), eighth(c.y), eighth(c.z)};
        auto brush = make_hull(corners, shader, format);
        if (!brush) return;
        for (Face& f : brush->faces) f.flags[0] |= contents_detail, f.has_flags = true;
        parts.emplace_back(std::move(*brush));
    }
    Result<ObjectId> finish() {
        const auto group = edit.add_entity("func_group");
        if (!group) return group;
        if (const auto made = edit.add_primitives(*group, std::move(parts)); !made) return made.error();
        return *group;
    }
};

Status add_lamp(MapEdit& edit, Vec3 at, std::vector<ObjectId>& made) {
    const auto lamp = edit.add_entity("light");
    if (!lamp) return lamp.error();
    char text[96];
    std::snprintf(text, sizeof text, "%.10g %.10g %.10g", std::round(at.x) + 0.0, std::round(at.y) + 0.0, std::round(at.z) + 0.0);
    if (auto s = edit.set_key(*lamp, "origin", text); !s) return s;
    if (auto s = edit.set_key(*lamp, "light", "220"); !s) return s;
    made.push_back(*lamp);
    return {};
}

double noise(unsigned seed, double x, double y) {
    const auto corner = [seed](int i, int j) {
        std::uint32_t h = static_cast<std::uint32_t>(i) * 374761393u + static_cast<std::uint32_t>(j) * 668265263u + seed * 2246822519u;
        h = (h ^ h >> 13) * 1274126177u;
        return static_cast<double>((h ^ h >> 16) & 0xffff) / 32767.5 - 1;
    };
    const int i = static_cast<int>(std::floor(x)), j = static_cast<int>(std::floor(y));
    const double u = smooth(x - i), v = smooth(y - j);
    return (corner(i, j) * (1 - u) + corner(i + 1, j) * u) * (1 - v) + (corner(i, j + 1) * (1 - u) + corner(i + 1, j + 1) * u) * v;
}

// ---- The shapes

constexpr const char* full_note = "A part of the ground has too many textures already, so it was not painted there.";

Result<GroundResult> stamp(MapEdit& edit, Ground& ground, const GroundSpec& s) {
    const Vec3 c = s.points[0];
    const double r = s.width / 2, h = s.height, edge = std::max(s.edge, 1.0);
    const double reach = s.shape == GroundShape::plateau ? r + edge : s.shape == GroundShape::crater ? r * 1.5 : r;
    const Aabb area{c - Vec3{reach, reach, 1e6}, c + Vec3{reach, reach, 1e6}};
    ground.heights(area, [&](Vec3 p) {
        const double d = std::hypot(p.x - c.x, p.y - c.y);
        if (d >= reach) return p.z;
        switch (s.shape) {
        case GroundShape::plateau: return p.z + (c.z + h - p.z) * (1 - smooth((d - r) / edge));
        case GroundShape::crater: return p.z + (d < r ? h * (1.2 * smooth(d / r) - 1) : 0.2 * h * (1 - smooth((d - r) / (reach - r))));
        case GroundShape::rough: return p.z + h * (1 - smooth(d / r * 2 - 1)) * (noise(s.seed, p.x / 220, p.y / 220) * 0.65 + noise(s.seed + 7, p.x / 90, p.y / 90) * 0.35);
        default: return p.z + h * (1 - smooth(d / r));
        }
    });
    GroundResult out;
    bool full = false;
    if (!s.paint.empty()) ground.paint(area, s.paint, [&](Vec3 p) { return std::hypot(p.x - c.x, p.y - c.y) < r + s.paint_more; }, full);
    if (auto st = ground.write(edit); !st) return st.error();
    if (full) out.note = full_note;
    return out;
}

Result<GroundResult> along_way(MapEdit& edit, Ground& ground, const GroundHeight& height, const GroundSpec& s) {
    const Way way(smooth_way(s.points));
    const double half = s.width / 2, edge = std::max(s.edge, 1.0), flat = half + ground.spacing * 0.5;
    // How high the way is: that of the ground, without its bumps.
    std::vector<double> level;
    for (const Vec3 p : way.points) level.push_back(height.at(p.x, p.y).value_or(p.z));
    const double window = 32 + s.even * way.length();
    std::vector<double> even(level.size());
    for (std::size_t i = 0; i < level.size(); ++i) {
        double sum = 0, weight = 0;
        // The same way to both sides, so that the ends stay where they are.
        const double most = std::min({window, way.along[i], way.length() - way.along[i]});
        for (std::size_t k = 0; k < level.size(); ++k) {
            const double w = 1 - std::abs(way.along[k] - way.along[i]) / (most + 1);
            if (w > 0) sum += level[k] * w, weight += w;
        }
        even[i] = sum / weight;
    }
    const double first = level.front(), last = level.back(), straight = smooth(s.even * 2 - 1);
    const auto target = [&](double at) {
        const std::size_t i = way.before(at);
        const double part = way.along[i + 1] - way.along[i], t = part > 0 ? (at - way.along[i]) / part : 0;
        const double z = even[i] + (even[i + 1] - even[i]) * t;
        return z + (first + (last - first) * at / std::max(way.length(), 1.0) - z) * straight;
    };
    const Aabb area = way.wide(flat + edge);
    ground.heights(area, [&](Vec3 p) {
        const auto near = way.near(p.x, p.y);
        const double w = 1 - smooth((near.distance - flat) / edge);
        if (w <= 0) return p.z;
        if (s.shape == GroundShape::road) return p.z + (target(near.along) - p.z) * w;
        // Ditches and ridges run out at both ends.
        const double ends = smooth(near.along / (edge * 2) + 0.3) * smooth((way.length() - near.along) / (edge * 2) + 0.3);
        return p.z + (s.shape == GroundShape::ditch ? -s.height : s.height) * w * ends;
    });
    GroundResult out;
    bool full = false;
    if (!s.paint.empty()) ground.paint(area, s.paint, [&](Vec3 p) { return way.near(p.x, p.y).distance <= half + s.paint_more; }, full);
    if (auto st = ground.write(edit); !st) return st.error();
    if (full) out.note = full_note;
    return out;
}

Result<GroundResult> hole(MapDocument& document, MapEdit& edit, const Ground& ground, const GroundHeight& height, const GroundSpec& s) {
    const Vec3 c = s.points[0];
    const double r = s.width / 2, bottom = c.z - s.height;
    const bool lined = s.lined || s.round;
    Cut cut;
    cut.area = {c - Vec3{r + 12, r + 12, 1e6}, c + Vec3{r + 12, r + 12, 1e6}};
    if (s.round) {
        cut.gone = [&](double x0, double x1, double y0, double y1, double, double) { return std::hypot(std::clamp(c.x, x0, x1) - c.x, std::clamp(c.y, y0, y1) - c.y) < r - 0.5; };
    } else {
        cut.area = {c - Vec3{r, r, 1e6}, c + Vec3{r, r, 1e6}};
        cut.xs = {c.x - r, c.x + r}, cut.ys = {c.y - r, c.y + r};
        cut.gone = [&](double x0, double x1, double y0, double y1, double, double) { return std::abs((x0 + x1) / 2 - c.x) < r && std::abs((y0 + y1) / 2 - c.y) < r; };
    }
    const double lowest = ground.lowest_near(cut.area);
    if (lined && bottom - 16 < lowest) return wrong("the hole is deeper than the ground goes.", "Here it can be " + std::to_string(static_cast<int>(std::max(0.0, std::floor(c.z - lowest - 16)))) + " units deep.");
    const auto count = cut_ground(edit, ground, cut);
    if (!count) return count.error();
    if (*count == 0) return wrong("there is no ground here.", "Click on the ground.");
    GroundResult out;
    if (!lined) {
        out.note = "The hole goes down to the hidden floor below the ground. Build a cellar or stairs into it.";
        return out;
    }
    Walls walls{edit, edit.shader(s.wall), edit.shader(s.floor), document.content().brush_format, {}};
    std::vector<Vec3> in, around;
    if (s.round) {
        constexpr int sides = 24;
        for (int i = 0; i < sides; ++i) {
            const double a = i * 2 * std::numbers::pi / sides;
            // The flat sides stand on the edge of the hole, not inside of it.
            in.push_back({c.x + std::cos(a) * r, c.y + std::sin(a) * r, 0});
            around.push_back({c.x + std::cos(a) * (r + s.thick), c.y + std::sin(a) * (r + s.thick), 0});
        }
    } else {
        for (const auto& [x, y] : {std::pair(1, -1), std::pair(1, 1), std::pair(-1, 1), std::pair(-1, -1)}) {
            in.push_back({c.x + x * r, c.y + y * r, 0});
            around.push_back({c.x + x * (r + s.thick), c.y + y * (r + s.thick), 0});
        }
        // Shorter pieces, so that the rim follows the ground.
        const int pieces = std::clamp(static_cast<int>(s.width / 96), 1, 8);
        std::vector<Vec3> a, b;
        for (std::size_t i = 0; i < 4; ++i) {
            for (int k = 0; k < pieces; ++k) {
                const double t = static_cast<double>(k) / pieces;
                a.push_back(in[i] + (in[(i + 1) % 4] - in[i]) * t);
                b.push_back(around[i] + (around[(i + 1) % 4] - around[i]) * t);
            }
        }
        in = std::move(a), around = std::move(b);
    }
    const auto up = [](Vec3 p, double z) { return Vec3{p.x, p.y, z}; };
    for (std::size_t i = 0; i < in.size(); ++i) {
        const std::size_t k = (i + 1) % in.size();
        double top = -1e30;
        for (const Vec3 p : {in[i], in[k], around[i], around[k], (around[i] + around[k]) * 0.5, (in[i] + in[k]) * 0.5}) top = std::max(top, height.at(p.x, p.y).value_or(c.z));
        top += 4; // a low rim, which hides the edge of the ground
        walls.add({up(in[i], bottom), up(in[k], bottom), up(around[i], bottom), up(around[k], bottom), up(in[i], top), up(in[k], top), up(around[i], top), up(around[k], top)}, walls.wall);
    }
    std::vector<Vec3> plate;
    for (const Vec3 p : around) plate.push_back(up(p, bottom)), plate.push_back(up(p, bottom - 15));
    walls.add(plate, walls.floor);
    const auto made = walls.finish();
    if (!made) return made.error();
    out.objects.push_back(*made);
    if (s.height > 40) out.note = "Players cannot jump out of a hole this deep. Add stairs or a ladder.";
    return out;
}

// Raises a mountain over the way of a tunnel, unless there is one. Higher ground stays.
Result<bool> mountain(MapEdit& edit, Ground& ground, const GroundHeight& height, const GroundSpec& s, bool& full) {
    std::vector<Vec3> corners = s.points;
    for (Vec3& p : corners) p.z = 0;
    const Way way(smooth_way(corners, 64));
    const double size = way.length(), roof = s.height + s.thick, step = ground.spacing, flat = s.width / 2 + s.thick + step;
    const double first = height.at(s.points.front().x, s.points.front().y).value_or(s.points.front().z), last = height.at(s.points.back().x, s.points.back().y).value_or(s.points.back().z);
    if (std::abs(last - first) > size) return wrong("the tunnel would be too steep to walk.", "Put the ends further apart, or at the same height.");
    double covered = 0;
    for (double at = 0; at <= size; at += 8) {
        const Vec3 p = way.at(at);
        if (height.at(p.x, p.y).value_or(-1e30) >= first + (last - first) * at / size + roof) covered += 8;
    }
    if (covered >= std::max(size * 0.2, 64.0)) return false;
    // Open ground in front of each end, then a steep side with the opening in it.
    const double open = step * 3, need = open * 2 + step * 4 + 96;
    if (size < need) return wrong("this is too short for a mountain with a tunnel.", "Click the ends at least " + std::to_string(static_cast<int>(std::ceil(need / 8)) * 8) + " units apart, or make the ground finer.");
    const double front = std::clamp(s.rock * 0.8 + roof * 0.4, step * 2, (size - open * 2 - 96) / 2), side = std::max(s.slope, step * 2);
    const auto part = [&](Vec3 p) { // of the full height
        const auto near = way.near(p.x, p.y);
        const double away = std::max(near.distance - flat, 0.0) * (1 + 0.35 * noise(s.seed + 3, p.x / 260, p.y / 260));
        const double end = std::min(near.along, size - near.along) - open;
        return std::pair{std::min(1.0, end / front * 1.6) * (1 - smooth(away / side)), near.along};
    };
    const Aabb area = way.wide(flat + side * 1.6 + step);
    if (!s.rock_paint.empty()) ground.paint(area, s.rock_paint, [&](Vec3 p) { return part(p).first > 0.06; }, full);
    ground.heights(area, [&](Vec3 p) {
        const auto [w, along] = part(p);
        if (w <= 0) return p.z;
        const double bumps = 0.72 + 0.28 * (noise(s.seed, p.x / 300, p.y / 300) * 0.7 + noise(s.seed + 7, p.x / 120, p.y / 120) * 0.3);
        const double top = first + (last - first) * along / size + roof + 24 + s.rock * bumps;
        return top > p.z ? p.z + (top - p.z) * w : p.z;
    });
    if (auto st = ground.write(edit); !st) return st.error();
    return true;
}

Result<GroundResult> tunnel(MapDocument& document, MapEdit& edit, Ground& ground, const GroundHeight& height, const GroundSpec& s) {
    std::vector<Vec3> corners = s.points;
    for (Vec3& p : corners) p.z = 0;
    const Way way(smooth_way(corners, 64));
    const double half = s.width / 2, size = way.length(), roof = s.height + s.thick;
    const double first = height.at(s.points.front().x, s.points.front().y).value_or(s.points.front().z), last = height.at(s.points.back().x, s.points.back().y).value_or(s.points.back().z);
    const double lowest = ground.lowest_near(way.wide(half + s.thick));

    // The floor: from one end to the other, and lower in between, with slopes that one can walk.
    constexpr double run = 2.5; // units along for one unit down
    const auto floor_at = [&](double at, double deep) {
        const double ramp = std::max(deep * run, 1.0);
        return first + (last - first) * at / size - deep * std::clamp(std::min(at, size - at) / ramp, 0.0, 1.0);
    };
    // The part with enough ground above it.
    const auto covered = [&](double deep) {
        std::pair<double, double> out{-1, -1};
        for (double at = 0; at <= size; at += 8) {
            const Vec3 p = way.at(at);
            if (height.at(p.x, p.y).value_or(-1e30) < floor_at(at, deep) + roof) continue;
            if (out.first < 0) out.first = at;
            out.second = at;
        }
        return out;
    };
    double deep = s.above ? 0 : std::max(s.deeper, 0.0);
    std::pair<double, double> under = covered(deep);
    const auto fits = [&](double d) { return d * run * 2 <= size && std::min(first, last) - d - 18 >= lowest; };
    while (!s.above && under.second - under.first < 64 && fits(deep + 8)) deep += 8, under = covered(deep);
    if (s.above && under.second - under.first < 64) return wrong("the mountain is too small for this tunnel.", "Click the ends further apart, make the tunnel lower, or make the ground finer.");
    if (under.second - under.first < 64) return wrong("there is not enough ground above this tunnel.", "Make it longer so that it can go deeper, lower its height, or lead it through a hill. On level ground it needs about " + std::to_string(static_cast<int>(roof * run * 2 + 128)) + " units.");
    if (std::min(first, last) - deep - 18 < lowest) return wrong("the tunnel is deeper than the ground goes.", "Lower the number at Deeper.");
    if (std::abs(last - first) + deep * 2 > size) return wrong("the tunnel would be too steep to walk.", "Put the ends further apart, or at the same height.");

    // It begins a little before the hill, where the ground is still open.
    const double step = ground.spacing;
    const double from = std::max(under.first - step * 3, 0.0), to = std::min(under.second + step * 3, size);
    const double open_from = std::min(from + step * 2, under.first), open_to = std::max(to - step * 2, under.second);
    const double flat = half + s.thick * 0.5 + step * 0.5, edge = std::max(s.edge, 1.0);
    ground.heights(way.wide(flat + edge + step), [&](Vec3 p) {
        const auto near = way.near(p.x, p.y);
        if (near.along > open_from && near.along < open_to) return p.z;
        const double w = 1 - smooth((near.distance - flat) / edge), z = floor_at(near.along, deep) - 1;
        return p.z + (z - p.z) * w;
    });
    GroundResult out;
    bool full = false;
    if (!s.paint.empty()) {
        ground.paint(way.wide(half + s.paint_more), s.paint, [&](Vec3 p) {
            const auto near = way.near(p.x, p.y);
            return near.distance <= half + s.paint_more && (near.along <= open_from || near.along >= open_to);
        }, full);
    }
    if (full) out.note = full_note;
    if (auto st = ground.write(edit); !st) return st.error();

    Cut cut;
    cut.area = way.wide(half + 12);
    cut.gone = [&](double x0, double x1, double y0, double y1, double low, double high) {
        // Nothing goes away in front of the tunnel, where no wall would hide the gap.
        for (const auto& [x, y] : {std::pair(x0, y0), std::pair(x1, y0), std::pair(x0, y1), std::pair(x1, y1)}) {
            if (const double at = way.near(x, y).along; at < from || at > to) return false;
        }
        const auto inside = [&](double x, double y) {
            const auto near = way.near(x, y);
            if (near.distance >= half) return false;
            const double z = floor_at(near.along, deep);
            return high > z && low < z + s.height;
        };
        return inside(x0, y0) || inside(x1, y0) || inside(x0, y1) || inside(x1, y1) || inside((x0 + x1) / 2, (y0 + y1) / 2);
    };
    if (const auto count = cut_ground(edit, ground, cut); !count) return count.error();

    // The walls, from place to place where the direction or the slope changes.
    std::vector<double> places{from, to};
    for (const double at : way.along) if (at > from + 8 && at < to - 8) places.push_back(at);
    for (const double at : {deep * run, size - deep * run}) if (deep > 0 && at > from + 8 && at < to - 8) places.push_back(at);
    std::sort(places.begin(), places.end());
    places.erase(std::unique(places.begin(), places.end(), [](double a, double b) { return b - a < 8; }), places.end());
    places.back() = to;
    Walls walls{edit, edit.shader(s.wall), edit.shader(s.floor), document.content().brush_format, {}};
    const double w = half, t = s.thick, h = s.height;
    std::vector<std::vector<std::pair<double, double>>> pieces{{{-w - t, -16}, {w + t, -16}, {w + t, 0}, {-w - t, 0}}, {{-w - t, 0}, {-w, 0}, {-w, h + t}, {-w - t, h + t}}, {{w, 0}, {w + t, 0}, {w + t, h + t}, {w, h + t}}};
    if (s.round) {
        const double rise = std::min(w, h * 0.5);
        constexpr int bows = 8;
        for (int i = 0; i < bows; ++i) {
            const double a = std::numbers::pi * i / bows, b = std::numbers::pi * (i + 1) / bows;
            const std::pair p{std::cos(a) * w, h - rise + std::sin(a) * rise}, q{std::cos(b) * w, h - rise + std::sin(b) * rise};
            pieces.push_back({p, q, {q.first, h + t}, {p.first, h + t}});
        }
    } else pieces.push_back({{-w, h}, {w, h}, {w, h + t}, {-w, h + t}});
    for (std::size_t i = 0; i + 1 < places.size(); ++i) {
        for (std::size_t k = 0; k < pieces.size(); ++k) {
            std::vector<Vec3> hull;
            for (const double at : {places[i], places[i + 1]}) {
                const Vec3 middle = way.at(at), left = way.left(at);
                for (const auto& [u, v] : pieces[k]) hull.push_back(middle + left * u + Vec3{0, 0, floor_at(at, deep) + v});
            }
            walls.add(std::move(hull), k == 0 ? walls.floor : walls.wall);
        }
    }
    const auto made = walls.finish();
    if (!made) return made.error();
    out.objects.push_back(*made);
    if (s.lamps) {
        const int count = std::max(1, static_cast<int>(std::round((to - from) / 320)));
        for (int i = 0; i < count; ++i) {
            const double at = from + (to - from) * (i + 0.5) / count;
            if (auto st = add_lamp(edit, way.at(at) + Vec3{0, 0, floor_at(at, deep) + h - 16}, out.objects); !st) return st.error();
        }
    }
    return out;
}

} // namespace

bool follows_path(GroundShape shape) { return shape == GroundShape::road || shape == GroundShape::ditch || shape == GroundShape::ridge || shape == GroundShape::tunnel; }

std::vector<Vec3> smooth_way(const std::vector<Vec3>& given, double step) {
    std::vector<Vec3> points;
    for (const Vec3 p : given) if (points.empty() || std::hypot(p.x - points.back().x, p.y - points.back().y) > 1) points.push_back(p);
    std::vector<Vec3> out;
    if (points.size() < 2) return points;
    if (points.size() == 2 && step >= 64) return points; // straight
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const Vec3 b = points[i], c = points[i + 1], a = i ? points[i - 1] : b * 2 - c, d = i + 2 < points.size() ? points[i + 2] : c * 2 - b;
        const double size = std::hypot(c.x - b.x, c.y - b.y);
        const int steps = std::clamp(static_cast<int>(std::ceil(size / step)), 1, 256);
        // The bend is no wider than the shorter side of a corner.
        const Vec3 m0 = normalized(c - a) * std::min(size, length(b - a)), m1 = normalized(d - b) * std::min(size, length(d - c));
        for (int k = 0; k < steps; ++k) {
            const double t = static_cast<double>(k) / steps, t2 = t * t, t3 = t2 * t;
            out.push_back(b * (2 * t3 - 3 * t2 + 1) + m0 * (t3 - 2 * t2 + t) + c * (3 * t2 - 2 * t3) + m1 * (t3 - t2));
        }
    }
    out.push_back(points.back());
    return out;
}

GroundHeight::GroundHeight(const MapContent& map) {
    Mesh mesh;
    for (const Entity& e : map.entities) {
        if (!is_terrain(e)) continue;
        for (const PrimitivePtr& p : e.primitives) {
            if (!p || !p->patch()) continue;
            mesh.clear();
            build_mesh(*p, mesh);
            const auto corner = [&](std::size_t i) {
                const MeshVertex& v = mesh.vertices[mesh.indices[i]];
                return Vec3{v.position[0], v.position[1], v.position[2]};
            };
            for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const Triangle t{corner(i), corner(i + 1), corner(i + 2)};
                const auto low = [](double a, double b, double c) { return static_cast<int>(std::floor(std::clamp(std::min({a, b, c}), -1e6, 1e6) / cell)); };
                const auto high = [](double a, double b, double c) { return static_cast<int>(std::floor(std::clamp(std::max({a, b, c}), -1e6, 1e6) / cell)); };
                const int x0 = low(t.a.x, t.b.x, t.c.x), x1 = high(t.a.x, t.b.x, t.c.x), y0 = low(t.a.y, t.b.y, t.c.y), y1 = high(t.a.y, t.b.y, t.c.y);
                if (static_cast<double>(x1 - x0 + 1) * (y1 - y0 + 1) > 4096) continue; // no ground is that coarse
                for (int x = x0; x <= x1; ++x) for (int y = y0; y <= y1; ++y) cells_[{x, y}].push_back(t);
            }
        }
    }
}

std::optional<double> GroundHeight::at(double x, double y) const {
    if (!(std::abs(x) < 1e6 && std::abs(y) < 1e6)) return std::nullopt;
    const auto it = cells_.find({static_cast<int>(std::floor(x / cell)), static_cast<int>(std::floor(y / cell))});
    if (it == cells_.end()) return std::nullopt;
    std::optional<double> best;
    for (const auto& [a, b, c] : it->second) {
        const double d = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (std::abs(d) < 1e-9) continue;
        const double u = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / d, v = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / d;
        if (u < -1e-6 || v < -1e-6 || u + v > 1 + 1e-6) continue;
        const double z = a.z + (b.z - a.z) * u + (c.z - a.z) * v;
        if (!best || z > *best) best = z;
    }
    return best;
}

Result<GroundResult> add_ground_shape(MapDocument& document, MapEdit& edit, const GroundSpec& given) {
    GroundSpec s = given;
    for (const Vec3 p : s.points) if (!std::isfinite(p.x + p.y + p.z) || std::abs(p.x) > 65536 || std::abs(p.y) > 65536 || std::abs(p.z) > 65536) return wrong("a place is outside of the map.", "");
    if (s.points.empty() || (follows_path(s.shape) && (s.points.size() < 2 || s.points.size() > 64))) return wrong("this needs a start and an end.", "Click two or more places on the ground, at most 64.");
    if (!(s.width >= 16 && s.width <= 16384 && s.height >= 0 && s.height <= 4096 && s.edge >= 0 && s.edge <= 8192 && s.deeper >= 0 && s.deeper <= 4096 && s.rock >= 0 && s.rock <= 4096 && s.slope >= 0 && s.slope <= 8192 && std::isfinite(s.even + s.paint_more))) return wrong("a size is too small or too large.", "");
    s.even = std::clamp(s.even, 0.0, 1.0);
    s.thick = std::clamp(std::isfinite(s.thick) ? s.thick : 24.0, 16.0, 128.0);
    if (follows_path(s.shape)) {
        double size = 0;
        for (std::size_t i = 1; i < s.points.size(); ++i) size += std::hypot(s.points[i].x - s.points[i - 1].x, s.points[i].y - s.points[i - 1].y);
        if (size < 64) return wrong("the start and the end are too close.", "Click them further apart.");
    }
    if ((s.shape == GroundShape::tunnel || s.shape == GroundShape::hole) && (s.wall.empty() || s.floor.empty())) return wrong("this needs a texture for its walls.", "Choose one in Assets first.");
    if (s.shape == GroundShape::tunnel && (s.height < 72 || s.width < 40)) return wrong("players do not fit through this tunnel.", "Make it at least 72 high and 40 wide."); // 56 is the height of a player, see playerMaxs in bg_pmove.c
    Ground ground(document.content());
    if (ground.pieces.empty()) return wrong("there is no ground in this map yet.", "Choose New in the Ground window and drag on the grid.");
    if (!follows_path(s.shape) && s.shape != GroundShape::hole) return stamp(edit, ground, s);
    const GroundHeight height(document.content());
    if (s.shape == GroundShape::hole) return hole(document, edit, ground, height, s);
    if (s.shape == GroundShape::tunnel && s.above) {
        bool full = false;
        const auto raised = mountain(edit, ground, height, s, full);
        if (!raised) return raised.error();
        if (*raised) {
            Ground after(document.content());
            auto out = tunnel(document, edit, after, GroundHeight(document.content()), s);
            if (out && full && out->note.empty()) out->note = full_note;
            return out;
        }
        auto out = tunnel(document, edit, ground, height, s);
        if (out && out->note.empty()) out->note = "Built through the hill that is already here.";
        return out;
    }
    if (s.shape == GroundShape::tunnel) return tunnel(document, edit, ground, height, s);
    return along_way(edit, ground, height, s);
}

Result<std::size_t> paint_steep(MapDocument& document, MapEdit& edit, double degrees, const std::string& texture) {
    if (texture.empty()) return wrong("this needs a texture.", "Choose one in Assets first.");
    Ground ground(document.content());
    const GroundHeight height(document.content());
    if (ground.pieces.empty()) return wrong("there is no ground in this map yet.", "Choose New in the Ground window and drag on the grid.");
    const double limit = std::tan(std::clamp(degrees, 1.0, 89.0) * std::numbers::pi / 180), d = ground.spacing / 2;
    std::size_t count = 0;
    bool full = false;
    ground.paint({{-1e9, -1e9, -1e9}, {1e9, 1e9, 1e9}}, texture, [&](Vec3 p) {
        const double here = height.at(p.x, p.y).value_or(p.z);
        const auto z = [&](double x, double y) { return height.at(p.x + x, p.y + y).value_or(here); };
        const bool steep = std::hypot(z(d, 0) - z(-d, 0), z(0, d) - z(0, -d)) / (2 * d) > limit;
        count += steep;
        return steep;
    }, full);
    if (auto s = ground.write(edit); !s) return s.error();
    return count;
}

Status refine_ground(MapDocument& document, MapEdit& edit) {
    Ground ground(document.content());
    if (ground.pieces.empty()) return wrong("there is no ground in this map yet.", "Choose New in the Ground window and drag on the grid.");
    std::size_t points = 0;
    for (const Ground::Piece& p : ground.pieces) points += p.patch.points.size() * 4;
    if (points > max_terrain_points * 2 || ground.spacing <= 16) return wrong("the ground is as fine as it can be.", "");
    for (const Ground::Piece& piece : ground.pieces) {
        const Patch& old = piece.patch;
        const auto blend = blend_of(old);
        // Every point of three gives five: the curve is cut in the middle.
        const int w = old.width * 2 - 1, h = old.height * 2 - 1;
        Patch all = old;
        all.width = w, all.height = h;
        all.points.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), {});
        std::vector<std::uint8_t> on(all.points.size());
        for (int i = 0; i + 2 < old.width; i += 2) {
            for (int j = 0; j + 2 < old.height; j += 2) {
                Curved c;
                for (int x = 0; x < 3; ++x) {
                    for (int y = 0; y < 3; ++y) {
                        const PatchPoint& p = old.at(i + x, j + y);
                        c.place[static_cast<std::size_t>(x)][static_cast<std::size_t>(y)] = p.position;
                        c.texture[static_cast<std::size_t>(x)][static_cast<std::size_t>(y)] = {p.s, p.t, 0};
                    }
                }
                for (const int qx : {0, 1}) {
                    for (const int qy : {0, 1}) {
                        const Curved q = c.part(qx * 0.5, qx * 0.5 + 0.5, qy * 0.5, qy * 0.5 + 0.5);
                        for (int x = 0; x < 3; ++x) {
                            for (int y = 0; y < 3; ++y) {
                                const int gx = i * 2 + qx * 2 + x, gy = j * 2 + qy * 2 + y;
                                const auto at = static_cast<std::size_t>(gx * h + gy);
                                const auto ux = static_cast<std::size_t>(x), uy = static_cast<std::size_t>(y);
                                all.points[at] = {q.place[ux][uy], q.texture[ux][uy].x, q.texture[ux][uy].y};
                                if (blend) on[at] = blend->on[static_cast<std::size_t>((gx / 2) * old.height + gy / 2)];
                            }
                        }
                    }
                }
            }
        }
        std::vector<Part> parts;
        for (int tx = 0; tx + 1 < w; tx += 8) {
            for (int ty = 0; ty + 1 < h; ty += 8) {
                Patch p = old;
                p.width = std::min(8, w - 1 - tx) + 1, p.height = std::min(8, h - 1 - ty) + 1;
                p.points.clear();
                std::optional<PatchBlend> own;
                if (blend) own = PatchBlend{blend->textures, {}};
                for (int x = 0; x < p.width; ++x) {
                    for (int y = 0; y < p.height; ++y) {
                        const auto at = static_cast<std::size_t>((tx + x) * h + ty + y);
                        p.points.push_back(all.points[at]);
                        if (own) own->on.push_back(on[at]);
                    }
                }
                set_blend(p, own);
                parts.emplace_back(std::move(p));
            }
        }
        if (const auto done = edit.replace(piece.id, std::move(parts)); !done) return done.error();
    }
    return {};
}

} // namespace spline
