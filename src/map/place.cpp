#include "map/place.h"

#include "map/building.h"
#include "map/solid.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <random>
#include <set>

namespace spline {
namespace {

constexpr double rad = std::numbers::pi / 180;
double soft(double x) { return x = std::clamp(x, 0.0, 1.0), x * x * (3 - 2 * x); }
double mix(double a, double b, double t) { return a + (b - a) * t; }
double eighth(double v) { return std::round(v * 8) / 8 + 0.0; }
Flat whole(Flat p) { return {std::round(p.x) + 0.0, std::round(p.y) + 0.0}; }
double gap(Flat a, Flat b) { return std::hypot(a.x - b.x, a.y - b.y); }
struct Near { double distance = 1e18, along = 0; };
Near near_line(Flat p, Flat a, Flat b) {
    const double dx = b.x - a.x, dy = b.y - a.y, d = dx * dx + dy * dy, t = d > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / d, 0.0, 1.0) : 0;
    return {std::hypot(p.x - a.x - dx * t, p.y - a.y - dy * t), t};
}
struct Box2 {
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    void add(Flat p) { x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y); }
    bool touches(const Box2& o, double more = 0) const { return x0 <= o.x1 + more && x1 >= o.x0 - more && y0 <= o.y1 + more && y1 >= o.y0 - more; }
    bool holds(Flat p, double more = 0) const { return p.x >= x0 - more && p.x <= x1 + more && p.y >= y0 - more && p.y <= y1 + more; }
};

// The heights at the points of the ground. Between them it is curved: the
// patches go through all of these points, and are of the second degree in pairs of cells.
struct Ground {
    int nx = 0, ny = 0; // points
    double x0 = 0, y0 = 0, step = 128;
    std::vector<double> z;
    std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(nx) + static_cast<std::size_t>(x); }
    Flat point(int x, int y) const { return {x0 + x * step, y0 + y * step}; }
    double at(Flat p) const {
        const double x = std::clamp((p.x - x0) / step, 0.0, nx - 1.0), y = std::clamp((p.y - y0) / step, 0.0, ny - 1.0);
        const int ix = std::min(static_cast<int>(x) / 2 * 2, nx - 3), iy = std::min(static_cast<int>(y) / 2 * 2, ny - 3);
        const auto weights = [](double t) { return std::array{(t - 1) * (t - 2) / 2, t * (2 - t), t * (t - 1) / 2}; };
        const auto wx = weights(x - ix), wy = weights(y - iy);
        double sum = 0;
        for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) sum += wx[static_cast<std::size_t>(i)] * wy[static_cast<std::size_t>(j)] * z[index(ix + i, iy + j)];
        return sum;
    }
    template <class F> void around(const Box2& b, double more, F&& f) const {
        const int ax = std::max(0, static_cast<int>(std::floor((b.x0 - more - x0) / step))), bx = std::min(nx - 1, static_cast<int>(std::ceil((b.x1 + more - x0) / step)));
        const int ay = std::max(0, static_cast<int>(std::floor((b.y0 - more - y0) / step))), by = std::min(ny - 1, static_cast<int>(std::ceil((b.y1 + more - y0) / step)));
        for (int y = ay; y <= by; ++y) for (int x = ax; x <= bx; ++x) f(x, y);
    }
};

using Part = std::variant<Brush, Patch, RawBlock>;

class Builder {
public:
    Builder(MapDocument& document, MapEdit& edit, const PlaceData& data, const PlaceSpec& spec) : document_(document), edit_(edit), data_(data), s_(spec), frame_(data, spec), format_(document.content().brush_format) {}
    Result<PlaceResult> run();

private:
    struct House {
        const PlaceThing* thing = nullptr;
        std::vector<Ring> shape; // whole units, the outside turns to the left
        Box2 box;
        double area = 0, far = 0;
        bool open = false;
    };
    struct Line { const PlaceThing* thing = nullptr; std::vector<Flat> points; Box2 box; };
    struct Spot { double s = 0, off = 0; };                     // along a bridge, and to its left
    struct Strip { double from, to; int kind; };                 // across it: 0 for cars, 1 rails, 2 feet
    struct Deck {
        std::vector<Flat> axis;
        double from = 0, to = 0, z0 = 0, z1 = 0, arch = 0, thick = 0; // along the axis, and heights of its top
        std::vector<Strip> strips;                               // from the right to the left, without gaps
        bool wood = false, feet = false;
        int layer = 0;
        Spot locate(Flat p) const;
        Flat point(double s, double off) const;
        bool covers(Flat p, double more) const;
        bool sharp(std::size_t i) const { // more than 50 degrees at this point of the axis
            const Flat a = axis[i - 1], m = axis[i], b = axis[i + 1];
            return ((m.x - a.x) * (b.x - m.x) + (m.y - a.y) * (b.y - m.y)) / (gap(a, m) * gap(m, b)) < 0.64;
        }
        std::vector<std::pair<double, double>> level;             // where a sharp bend is, it does not climb
        double climbed(double s) const { // from 0 to 1
            double flat = 0, before = 0;
            for (const auto& [a, b] : level) flat += b - a, before += std::clamp(s, a, b) - a;
            return (s - from - before) / std::max(to - from - flat, 1.0);
        }
        double height(double s) const { const double t = (s - from) / std::max(to - from, 1.0); return mix(z0, z1, climbed(s)) + arch * 4 * t * (1 - t); }
    };

    void heights();
    void collect();
    void level_roads();
    void lower_water();
    void level_open();
    Status ground();
    Status water();
    Status houses();
    Status house(House& h);
    bool walk_in(const House& h, double level, double top, ShaderId wall, std::vector<Part>& parts);
    void plan_bridges();
    double ground_at(Flat p) const;
    double wet_at(Flat p) const;
    Status bridges();
    Status barriers();
    Status plants();
    void choose_bases();

    std::vector<Flat> to_map(const std::vector<GeoPoint>& line) const {
        std::vector<Flat> out;
        for (const GeoPoint p : line) out.push_back(frame_.to_map(p));
        return out;
    }
    ShaderId shader(const std::string& name) { return edit_.shader(name.empty() ? s_.look.ground : name); }
    // Straight walls on a convex outline. The last list says which of its sides are seen.
    Brush prism(const Ring& r, double low, double high, ShaderId side, ShaderId top, ShaderId bottom, const std::vector<bool>& seen = {}) {
        Brush b;
        b.format = format_;
        const Vec3 up{r[0].x, r[0].y, high}, down{r[0].x, r[0].y, low};
        b.faces.push_back(make_face(up, up + Vec3{0, 64, 0}, up + Vec3{64, 0, 0}, top, format_));
        b.faces.push_back(make_face(down, down + Vec3{64, 0, 0}, down + Vec3{0, 64, 0}, bottom, format_));
        for (std::size_t i = 0; i < r.size(); ++i) {
            const Flat p = r[i], q = r[(i + 1) % r.size()];
            b.faces.push_back(make_face({p.x, p.y, low}, {p.x, p.y, high}, {q.x, q.y, low}, seen.empty() || seen[i] ? side : hidden_, format_));
        }
        for (Face& f : b.faces) f.flags[0] |= contents_detail;
        ++brushes_;
        return b;
    }
    std::optional<Brush> solid(std::vector<Vec3> points, ShaderId side, ShaderId top) {
        for (Vec3& p : points) p = {std::round(p.x) + 0.0, std::round(p.y) + 0.0, std::round(p.z) + 0.0};
        auto b = make_hull(points, side, format_);
        if (!b) return b;
        for (Face& f : b->faces) {
            const double z = f.plane().normal.z;
            f.shader = z < -0.5 ? hidden_ : z > 0.15 ? top : side;
            f.flags[0] |= contents_detail;
        }
        ++brushes_;
        return b;
    }
    // A picture on a wall. a and b are its lower corners as seen from outside, from left to right.
    Patch panel(Flat a, Flat b, double low, double high, const PlacePicture& picture) {
        Patch p;
        p.shader = edit_.shader(picture.texture);
        p.width = p.height = 3;
        for (int x = 0; x < 3; ++x) for (int y = 0; y < 3; ++y) p.points.push_back({{mix(a.x, b.x, x / 2.0), mix(a.y, b.y, x / 2.0), mix(low, high, y / 2.0)}, mix(picture.u0, picture.u1, x / 2.0), mix(picture.v1, picture.v0, y / 2.0)});
        return p;
    }
    // Along the road, how far it is and its number. For doors.
    double to_road(Flat p) const {
        double best = 1e18;
        for (const Line& r : roads_) if (r.box.holds(p, std::min(best, 4000.0))) for (std::size_t i = 0; i + 1 < r.points.size(); ++i) best = std::min(best, near_line(p, r.points[i], r.points[i + 1]).distance);
        return best;
    }
    const House* house_at(Flat p, const House* not_this = nullptr) const {
        const auto it = cells_.find({static_cast<int>(std::floor(p.x / 1024)), static_cast<int>(std::floor(p.y / 1024))});
        if (it == cells_.end()) return nullptr;
        for (const std::size_t i : it->second) if (const House& h = houses_[i]; &h != not_this && h.box.holds(p) && contains(h.shape, p)) return &h;
        return nullptr;
    }
    Status add(std::vector<Part> parts) { // one group for things that belong together
        if (parts.empty()) return {};
        const auto id = edit_.add_entity("func_group");
        if (!id) return id.error();
        const auto made = edit_.add_primitives(*id, std::move(parts));
        if (!made) return made.error();
        out_.objects.push_back(*id);
        return {};
    }

    MapDocument& document_;
    MapEdit& edit_;
    const PlaceData& data_;
    PlaceSpec s_;
    PlaceFrame frame_;
    FaceFormat format_;
    ShaderId hidden_{};
    PlaceResult out_;
    Ground g_;
    double base_ = 0; // metres above the sea at the middle
    double sea_ = 0;
    Box2 area_;
    std::vector<House> houses_;
    std::map<std::pair<int, int>, std::vector<std::size_t>> cells_;
    std::vector<Line> roads_, streams_, coasts_;
    struct Area { const PlaceThing* thing; std::vector<Ring> shape; Box2 box; };
    std::vector<Area> areas_, lakes_, bridge_areas_;
    std::vector<Deck> decks_;
    std::vector<double> wet_;           // the height of the water at each point, or NaN
    std::vector<std::uint8_t> paint_;   // what is painted at each point
    std::vector<std::string> paints_;
    double top_ = -1e18;
    std::size_t brushes_ = 0, panels_ = 0;
};

void Builder::heights() {
    const HeightField field(data_.heights);
    out_.flat = data_.heights.values.empty() || s_.relief <= 0;
    g_.z.assign(static_cast<std::size_t>(g_.nx) * static_cast<std::size_t>(g_.ny), 0);
    base_ = field.at(frame_.to_place({s_.middle.x, s_.middle.y})).value_or(0);
    double low = 1e9, high = -1e9;
    if (!data_.heights.values.empty()) {
        for (int y = 0; y < g_.ny; ++y) for (int x = 0; x < g_.nx; ++x) {
            const double m = field.at(frame_.to_place(g_.point(x, y))).value_or(base_);
            low = std::min(low, m), high = std::max(high, m);
            g_.z[g_.index(x, y)] = (m - base_) * s_.relief * s_.scale;
        }
        // Twice a mean of neighbours is close to a soft blur.
        const double cells = s_.smooth * s_.scale / g_.step;
        for (int pass = 0; pass < 2 && cells > 0.05; ++pass) {
            for (const bool rows : {true, false}) {
                const std::vector<double> from = g_.z;
                const int reach = static_cast<int>(std::ceil(cells));
                for (int y = 0; y < g_.ny; ++y) for (int x = 0; x < g_.nx; ++x) {
                    double sum = 0, all = 0;
                    for (int i = -reach; i <= reach; ++i) {
                        const double w = std::max(0.0, 1 - std::abs(i) / (cells + 1));
                        // At the edges the slope goes on, instead of becoming level.
                        const int n = rows ? x + i : y + i, last = rows ? g_.nx - 1 : g_.ny - 1, in = std::clamp(n, 0, last), mirror = std::clamp(2 * in - n, 0, last);
                        const auto v = [&](int k) { return from[rows ? g_.index(k, y) : g_.index(x, k)]; };
                        sum += w * (n == in ? v(in) : 2 * v(in) - v(mirror)), all += w;
                    }
                    g_.z[g_.index(x, y)] = sum / all;
                }
            }
        }
        out_.lowest = low, out_.highest = high;
    }
    for (double& z : g_.z) z += s_.middle.z;
    sea_ = s_.middle.z - base_ * s_.relief * s_.scale;
}

void Builder::collect() {
    const double tidy = std::max(s_.tidy * s_.scale, 1.0);
    std::vector<House> outlines, parts;
    for (const PlaceThing& t : data_.things) {
        if (t.lines.empty()) continue;
        if (t.area) {
            const bool building = t.kind == PlaceKind::building || t.kind == PlaceKind::building_part;
            if (building && (!s_.buildings || t.layer < 0)) continue;
            std::vector<Ring> shape;
            Box2 box;
            for (std::size_t i = 0; i < t.lines.size(); ++i) {
                Ring r = to_map(t.lines[i]);
                if (building) for (Flat& p : r) p = whole(p);
                r = simplified(r, building ? tidy : g_.step / 4);
                if (r.empty() && i == 0) break;
                if (r.empty() || (building && i > 0 && std::abs(area_of(r)) < 4 * s_.scale * s_.scale)) continue;
                if ((area_of(r) < 0) == (i == 0)) std::reverse(r.begin(), r.end());
                if (i == 0) for (const Flat p : r) box.add(p);
                shape.push_back(std::move(r));
            }
            if (shape.empty() || !box.touches(area_)) continue;
            if (building) {
                House h{&t, std::move(shape), box, 0, 0, false};
                h.area = area_of(h.shape[0]) / (s_.scale * s_.scale);
                if (h.area < 3) continue;
                h.far = std::hypot((box.x0 + box.x1) / 2 - s_.middle.x, (box.y0 + box.y1) / 2 - s_.middle.y);
                (t.kind == PlaceKind::building ? outlines : parts).push_back(std::move(h));
            } else if (t.kind == PlaceKind::water) lakes_.push_back({&t, std::move(shape), box});
            else if (t.kind == PlaceKind::bridge) bridge_areas_.push_back({&t, std::move(shape), box});
            else areas_.push_back({&t, std::move(shape), box});
        } else {
            Line l{&t, to_map(t.lines[0]), {}};
            for (const Flat p : l.points) l.box.add(p);
            if (!l.box.touches(area_)) continue;
            if (t.kind == PlaceKind::road || t.kind == PlaceKind::rail) roads_.push_back(std::move(l));
            else if (t.kind == PlaceKind::stream) streams_.push_back(std::move(l));
            else if (t.kind == PlaceKind::coast) coasts_.push_back(std::move(l));
        }
    }
    // Where a building is described by its parts, its outline is not built, see Simple 3D Buildings.
    for (const House& h : outlines) {
        double covered = 0;
        for (const House& p : parts) if (p.box.touches(h.box) && contains(h.shape[0], Flat{(p.box.x0 + p.box.x1) / 2, (p.box.y0 + p.box.y1) / 2})) covered += p.area;
        if (covered < h.area * 0.5) houses_.push_back(h);
    }
    houses_.insert(houses_.end(), parts.begin(), parts.end());
    std::stable_sort(houses_.begin(), houses_.end(), [](const House& a, const House& b) { return a.far < b.far; });
    const auto most = static_cast<std::size_t>(std::clamp(s_.most, 0, 5000));
    if (houses_.size() > most) out_.left_out = houses_.size() - most, houses_.resize(most);
    for (std::size_t i = 0; i < houses_.size(); ++i) {
        const Box2& b = houses_[i].box;
        const auto cell = [](double v) { return static_cast<int>(std::floor(std::clamp(v, -1e6, 1e6) / 1024)); };
        for (int x = cell(b.x0); x <= cell(b.x1); ++x) for (int y = cell(b.y0); y <= cell(b.y1); ++y) cells_[{x, y}].push_back(i);
    }
    int open = 0;
    for (House& h : houses_) {
        if (open >= s_.open) break;
        const PlaceThing& t = *h.thing;
        if (h.shape.size() != 1 || t.small || t.open_sides || t.min_height > 0 || t.min_level > 0 || h.area < 25 || h.area > 900 || !area_.holds({h.box.x0, h.box.y0}, -64) || !area_.holds({h.box.x1, h.box.y1}, -64)) continue;
        if (!inset(h.shape[0], 8)) continue;
        h.open = true, ++open;
    }
}

void Builder::level_roads() {
    paint_.assign(g_.z.size(), 0);
    paints_ = {""};
    const auto paint_as = [&](const std::string& texture) -> std::uint8_t {
        if (texture.empty() || texture == s_.look.ground) return 0;
        const auto it = std::find(paints_.begin(), paints_.end(), texture);
        if (it != paints_.end()) return static_cast<std::uint8_t>(it - paints_.begin());
        paints_.push_back(texture);
        return static_cast<std::uint8_t>(paints_.size() - 1);
    };
    // Areas first, large ones below small ones.
    std::vector<const Area*> order;
    for (const Area& a : areas_) order.push_back(&a);
    std::stable_sort(order.begin(), order.end(), [](const Area* a, const Area* b) { return std::abs(area_of(a->shape[0])) > std::abs(area_of(b->shape[0])); });
    for (const Area* a : order) {
        const PlaceKind k = a->thing->kind;
        const std::uint8_t p = paint_as(k == PlaceKind::field ? s_.look.field : k == PlaceKind::sand ? s_.look.sand : k == PlaceKind::paved ? s_.look.paved : std::string());
        g_.around(a->box, 0, [&](int x, int y) { if (contains(a->shape, g_.point(x, y))) paint_[g_.index(x, y)] = p; });
    }
    if (!s_.roads) return;
    std::vector<float> near(g_.z.size(), 1e9f), target(g_.z.size(), 0), painted(g_.z.size(), 1e9f);
    for (const bool foot : {true, false}) { // streets go over paths
        for (const Line& r : roads_) {
            const PlaceThing& t = *r.thing;
            if (t.foot != foot || t.bridge || t.tunnel) continue;
            const double half = t.width * s_.scale / 2;
            std::vector<Flat> way;
            for (std::size_t i = 0; i + 1 < r.points.size(); ++i) {
                const int n = std::clamp(static_cast<int>(gap(r.points[i], r.points[i + 1]) / (g_.step / 2)), 1, 400);
                for (int k = 0; k < n; ++k) way.push_back({mix(r.points[i].x, r.points[i + 1].x, double(k) / n), mix(r.points[i].y, r.points[i + 1].y, double(k) / n)});
            }
            way.push_back(r.points.back());
            std::vector<double> z;
            for (const Flat p : way) z.push_back(g_.at(p));
            const std::uint8_t p = paint_as(t.kind == PlaceKind::rail ? s_.look.rail : t.foot ? s_.look.path : s_.look.road);
            // A road that is narrower than the points are apart would be painted with gaps.
            const double paint_to = std::max(half, g_.step * 0.55);
            for (std::size_t i = 0; i + 1 < way.size(); ++i) {
                Box2 b;
                b.add(way[i]), b.add(way[i + 1]);
                g_.around(b, half + g_.step * 2.5, [&](int x, int y) {
                    const Near d = near_line(g_.point(x, y), way[i], way[i + 1]);
                    const std::size_t n = g_.index(x, y);
                    if (d.distance <= paint_to && (!foot || p) && d.distance < painted[n]) painted[n] = foot ? 1e9f : static_cast<float>(d.distance), paint_[n] = p;
                    if (!foot && d.distance - half < near[n]) near[n] = static_cast<float>(d.distance - half), target[n] = static_cast<float>(mix(z[i], z[i + 1], d.along));
                });
            }
        }
    }
    const std::vector<double> before = g_.z;
    for (std::size_t i = 0; i < g_.z.size(); ++i) if (near[i] < g_.step * 2.5) g_.z[i] = mix(static_cast<double>(target[i]), before[i], soft((near[i] - g_.step * 0.75) / (g_.step * 1.75)));
}

void Builder::lower_water() {
    wet_.assign(g_.z.size(), NAN);
    if (!s_.water || s_.look.water.empty()) return;
    const double deep = std::max(1.6 * s_.scale, 48.0);
    const std::vector<double> before = g_.z;
    const auto lower = [&](std::size_t i, double level, double depth) {
        if (std::isfinite(wet_[i]) && wet_[i] <= level) level = wet_[i];
        wet_[i] = level, g_.z[i] = std::min(g_.z[i], level - depth);
    };
    if (!coasts_.empty() && !out_.flat) {
        const double level = std::round(sea_);
        for (std::size_t i = 0; i < g_.z.size(); ++i) if (before[i] < sea_ + 0.15 * s_.scale) lower(i, level, deep);
    }
    for (const Area& a : lakes_) {
        std::vector<double> shore;
        for (const Flat p : a.shape[0]) if (area_.holds(p)) shore.push_back(g_.at(p));
        g_.around(a.box, 0, [&](int x, int y) { if (contains(a.shape, g_.point(x, y))) shore.push_back(before[g_.index(x, y)]); });
        if (shore.empty()) continue;
        std::sort(shore.begin(), shore.end());
        const double level = std::round(shore[shore.size() / 10]) - 8;
        bool any = false;
        g_.around(a.box, 0, [&](int x, int y) { if (contains(a.shape, g_.point(x, y))) lower(g_.index(x, y), level, deep), any = true; });
        if (!any) { // smaller than the ground is fine: the point beside its middle
            const int x = std::clamp(static_cast<int>(std::round(((a.box.x0 + a.box.x1) / 2 - g_.x0) / g_.step)), 0, g_.nx - 1), y = std::clamp(static_cast<int>(std::round(((a.box.y0 + a.box.y1) / 2 - g_.y0) / g_.step)), 0, g_.ny - 1);
            if (area_.holds(g_.point(x, y))) lower(g_.index(x, y), level, deep);
        }
    }
    const std::vector<double> lakes = wet_; // a wide river is drawn twice: its shores, and a line in its middle
    for (const Line& l : streams_) {
        if (l.thing->tunnel) continue;
        const double half = std::max(l.thing->width * s_.scale / 2, g_.step * 0.55), depth = std::clamp(l.thing->width * s_.scale * 0.25, 20.0, deep);
        for (std::size_t i = 0; i + 1 < l.points.size(); ++i) {
            const int n = std::clamp(static_cast<int>(gap(l.points[i], l.points[i + 1]) / (g_.step * 2)), 1, 200);
            for (int k = 0; k < n; ++k) {
                const Flat a{mix(l.points[i].x, l.points[i + 1].x, double(k) / n), mix(l.points[i].y, l.points[i + 1].y, double(k) / n)}, b{mix(l.points[i].x, l.points[i + 1].x, double(k + 1) / n), mix(l.points[i].y, l.points[i + 1].y, double(k + 1) / n)};
                Box2 box;
                box.add(a), box.add(b);
                double low = 1e18;
                g_.around(box, half, [&](int x, int y) { if (near_line(g_.point(x, y), a, b).distance <= half) low = std::min(low, before[g_.index(x, y)]); });
                if (low > 1e17) continue;
                // Rivers are level for a long way, and step down at a few places.
                const double drop = l.thing->width >= 5 ? 48 : 16, level = std::floor(low / drop) * drop - 8;
                g_.around(box, half, [&](int x, int y) { if (const double w = lakes[g_.index(x, y)]; !std::isfinite(w) && near_line(g_.point(x, y), a, b).distance <= half) lower(g_.index(x, y), level, depth); });
            }
        }
    }
    const std::string& stones = !s_.look.bed.empty() ? s_.look.bed : s_.look.steep.empty() ? s_.look.sand : s_.look.steep;
    std::uint8_t bed = 0;
    if (!stones.empty()) {
        const auto it = std::find(paints_.begin(), paints_.end(), stones);
        bed = static_cast<std::uint8_t>(it - paints_.begin());
        if (it == paints_.end()) paints_.push_back(stones);
    }
    // The bank beside the water is above it.
    for (int y = 0; y < g_.ny; ++y) for (int x = 0; x < g_.nx; ++x) {
        const std::size_t i = g_.index(x, y);
        if (std::isfinite(wet_[i])) { paint_[i] = bed; continue; }
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            if (x + dx < 0 || y + dy < 0 || x + dx >= g_.nx || y + dy >= g_.ny) continue;
            if (const double level = wet_[g_.index(x + dx, y + dy)]; std::isfinite(level)) g_.z[i] = std::max(g_.z[i], level + 8);
        }
    }
}

void Builder::level_open() {
    for (const House& h : houses_) {
        if (!h.open) continue;
        double level = -1e18;
        for (const Flat p : h.shape[0]) level = std::max(level, g_.at(p));
        g_.around(h.box, g_.step * 4, [&](int x, int y) {
            const Flat p = g_.point(x, y);
            double d = contains(h.shape[0], p) ? 0 : 1e18;
            for (std::size_t i = 0; i < h.shape[0].size() && d > 0; ++i) d = std::min(d, near_line(p, h.shape[0][i], h.shape[0][(i + 1) % h.shape[0].size()]).distance);
            const std::size_t i = g_.index(x, y);
            if (!std::isfinite(wet_[i])) g_.z[i] = mix(level, g_.z[i], soft((d - g_.step * 1.5) / (g_.step * 2)));
        });
    }
}

Status Builder::ground() {
    for (double& z : g_.z) z = eighth(z);
    const auto [low, high] = std::minmax_element(g_.z.begin(), g_.z.end());
    TerrainSpec t;
    t.x0 = g_.x0, t.y0 = g_.y0, t.x1 = g_.x0 + (g_.nx - 1) * g_.step, t.y1 = g_.y0 + (g_.ny - 1) * g_.step, t.spacing = g_.step, t.texture = s_.look.ground;
    // A curve can go a little below its points.
    t.z = std::floor((*low + terrain_depth - 128) / 8) * 8;
    t.sky = s_.look.sky, t.sky_height = std::ceil((std::max(*high, top_) - t.z + 640) / 64) * 64;
    auto made = add_terrain(document_, edit_, t);
    if (!made) return made.error();
    out_.objects.insert(out_.objects.begin(), made->begin(), made->end());
    std::vector<ObjectId> patches;
    for (const PrimitivePtr& p : document_.content().entities[document_.locate((*made)[0]).entity].primitives) if (p && p->patch()) patches.push_back(p->id);
    const auto number = [&](double v, double from) { return static_cast<int>(std::lround((v - from) / g_.step)); };
    const auto steep = [&](int x, int y) {
        const int a = std::max(x - 1, 0), b = std::min(x + 1, g_.nx - 1), c = std::max(y - 1, 0), d = std::min(y + 1, g_.ny - 1);
        return std::hypot((g_.z[g_.index(b, y)] - g_.z[g_.index(a, y)]) / ((b - a) * g_.step), (g_.z[g_.index(x, d)] - g_.z[g_.index(x, c)]) / ((d - c) * g_.step)) > 0.75; // 37 degrees
    };
    return edit_.change(patches, [&](Primitive& p) -> Status {
        auto* patch = std::get_if<Patch>(&p.data);
        if (!patch) return {};
        const int px = number(patch->points[0].position.x, g_.x0), py = number(patch->points[0].position.y, g_.y0);
        const auto z = [&](int x, int y) { return g_.z[g_.index(px + x, py + y)]; };
        const auto at = [&](int x, int y) -> PatchPoint& { return patch->points[static_cast<std::size_t>(x) * static_cast<std::size_t>(patch->height) + static_cast<std::size_t>(y)]; };
        // The middle point of a curve pulls it only halfway. This is where it must be for the curve to go through the real height.
        const auto column = [&](int x, int y) { return y % 2 ? 2 * z(x, y) - (z(x, y - 1) + z(x, y + 1)) / 2 : z(x, y); };
        for (int x = 0; x < patch->width; ++x) for (int y = 0; y < patch->height; ++y) at(x, y).position.z = eighth(x % 2 ? 2 * column(x, y) - (column(x - 1, y) + column(x + 1, y)) / 2 : column(x, y));
        std::set<std::uint8_t> used;
        for (int x = 0; x < patch->width; ++x) for (int y = 0; y < patch->height; ++y) if (const auto c = paint_[g_.index(px + x, py + y)]) used.insert(c);
        for (const std::uint8_t c : used) paint_blend(*patch, [&](Vec3 q) { return paint_[g_.index(number(q.x, g_.x0), number(q.y, g_.y0))] == c; }, paints_[c]);
        if (!s_.look.steep.empty()) paint_blend(*patch, [&](Vec3 q) { const int x = number(q.x, g_.x0), y = number(q.y, g_.y0); return !paint_[g_.index(x, y)] && steep(x, y); }, s_.look.steep);
        p.raw = {};
        return {};
    });
}

Status Builder::water() {
    // Boxes over all cells with water at a corner. The ground hides what reaches into the bank.
    const int cx = g_.nx - 1, cy = g_.ny - 1;
    std::vector<double> level(static_cast<std::size_t>(cx) * static_cast<std::size_t>(cy), NAN);
    const auto cell = [&](int x, int y) -> double& { return level[static_cast<std::size_t>(y) * static_cast<std::size_t>(cx) + static_cast<std::size_t>(x)]; };
    double lowest = 1e18;
    for (int y = 0; y < cy; ++y) for (int x = 0; x < cx; ++x) for (const auto& [dx, dy] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}}) {
        const std::size_t i = g_.index(x + dx, y + dy);
        if (std::isfinite(wet_[i])) cell(x, y) = std::fmin(cell(x, y), wet_[i]), lowest = std::min(lowest, g_.z[i]);
    }
    if (lowest > 1e17) return {};
    out_.wet = true;
    const ShaderId water = edit_.shader(s_.look.water);
    std::vector<Part> parts;
    for (int y = 0; y < cy; ++y) for (int x = 0; x < cx; ++x) {
        const double l = cell(x, y);
        if (!std::isfinite(l)) continue;
        int x1 = x + 1, y1 = y + 1;
        while (x1 < cx && cell(x1, y) == l) ++x1;
        const auto row = [&](int r) { for (int i = x; i < x1; ++i) if (cell(i, r) != l) return false; return true; };
        while (y1 < cy && row(y1)) ++y1;
        for (int j = y; j < y1; ++j) for (int i = x; i < x1; ++i) cell(i, j) = NAN;
        Brush b = make_box({g_.x0 + x * g_.step, g_.y0 + y * g_.step, std::floor(lowest) - 48}, {g_.x0 + x1 * g_.step, g_.y0 + y1 * g_.step, l}, water, format_);
        for (Face& f : b.faces) f.flags[0] |= contents_detail;
        parts.emplace_back(std::move(b)), ++brushes_;
    }
    // Water that a group holds would be the same, but as a part of the world the check of the editor knows it.
    auto made = edit_.add_primitives(document_.content().entities[0].id, std::move(parts));
    if (!made) return made.error();
    out_.objects.insert(out_.objects.end(), made->begin(), made->end());
    return {};
}

// Walls with a door and windows around a room, up to `top`. The storeys above are solid.
bool Builder::walk_in(const House& h, double level, double top, ShaderId wall, std::vector<Part>& parts) {
    const Ring& r = h.shape[0];
    const double thick = 8;
    auto in = inset(r, thick);
    if (!in) return false;
    for (Flat& p : *in) p = whole(p);
    // The door is in the side that is closest to a road.
    std::size_t front = 0;
    double best = 1e18;
    for (std::size_t i = 0; i < r.size(); ++i) {
        const Flat a = r[i], b = r[(i + 1) % r.size()];
        if (gap(a, b) < 96) continue;
        const Flat m{(a.x + b.x) / 2 + (b.y - a.y) / gap(a, b) * 24, (a.y + b.y) / 2 - (b.x - a.x) / gap(a, b) * 24};
        const double d = to_road(m) + (house_at(m, &h) ? 1e6 : 0) - gap(a, b) * 0.05;
        if (d < best) best = d, front = i;
    }
    if (best > 1e17) return false;
    const ShaderId inside = shader(s_.look.inside.empty() ? s_.look.walls.empty() ? "" : s_.look.walls[0] : s_.look.inside);
    const auto pieces = convex_parts({r});
    if (pieces.empty()) return false;
    const double door_high = std::min(level + 104, top - 8), sill = level + 40, lintel = std::min(level + 92, top - 8);
    for (std::size_t i = 0; i < r.size(); ++i) {
        const std::size_t j = (i + 1) % r.size();
        const Flat a = r[i], b = r[j], ia = (*in)[i], ib = (*in)[j];
        const double l = gap(a, b);
        const Flat u{(b.x - a.x) / l, (b.y - a.y) / l};
        struct Hole { double from, to; bool door; };
        std::vector<Hole> holes;
        const Flat outside{(a.x + b.x) / 2 + u.y * 24, (a.y + b.y) / 2 - u.x * 24};
        const bool free = !house_at(outside, &h);
        if (i == front) holes.push_back({std::round(l / 2 - 28), std::round(l / 2 + 28), true});
        const int windows = !free ? 0 : std::min(static_cast<int>((l - 64) / 160), 12);
        for (int k = 0; k < windows; ++k) {
            const double m = l * (k + 1) / (windows + 1);
            if (i == front && std::abs(m - l / 2) < 80) continue;
            holes.push_back({std::round(m - 24), std::round(m + 24), false});
        }
        std::sort(holes.begin(), holes.end(), [](const Hole& p, const Hole& q) { return p.from < q.from; });
        const auto outer = [&](double t) { return t <= 0 ? a : t >= l ? b : whole({a.x + u.x * t, a.y + u.y * t}); };
        const auto inner = [&](double t) { return t <= 0 ? ia : t >= l ? ib : whole({a.x + u.x * t - u.y * thick, a.y + u.y * t + u.x * thick}); };
        const auto piece = [&](double from, double to, double z0, double z1) {
            if (to - from < 1 || z1 - z0 < 1) return;
            // Outside, the end, inside, the other end. The ends beside a hole are seen.
            const Ring q = hull_of({outer(from), outer(to), inner(to), inner(from)});
            if (q.size() < 3) return;
            Brush brush = prism(q, z0, z1, inside, inside, inside);
            for (Face& f : brush.faces) if (const Vec3 n = f.plane().normal; std::abs(n.z) < 0.5 && n.x * u.y - n.y * u.x > 0.9) f.shader = wall;
            parts.emplace_back(std::move(brush));
        };
        double at = 0;
        for (const Hole& hole : holes) {
            piece(at, hole.from, level - 40, top);
            if (hole.door) piece(hole.from, hole.to, door_high, top);
            else piece(hole.from, hole.to, level - 40, sill), piece(hole.from, hole.to, lintel, top);
            at = hole.to;
        }
        piece(at, l, level - 40, top);
    }
    // The floor lies a little above the ground, which is level here.
    std::vector<Ring> floor = convex_parts({simplified(*in, 0)});
    for (const Ring& p : floor) parts.emplace_back(prism(p, level - 40, level + 2, hidden_, shader(s_.look.floor), hidden_));
    return !floor.empty();
}

Status Builder::house(House& h) {
    const std::uint32_t luck = static_cast<std::uint32_t>(std::abs(h.box.x0 * 7 + h.box.y0 * 13 + h.box.x1 * 3)) * 2654435761u >> 16;
    const PlaceThing& t = *h.thing;
    double low = 1e18, high = -1e18;
    for (const Flat p : h.shape[0]) if (area_.holds(p, g_.step)) low = std::min(low, g_.at(p)), high = std::max(high, g_.at(p));
    if (low > 1e17) low = high = g_.at({std::clamp((h.box.x0 + h.box.x1) / 2, area_.x0, area_.x1), std::clamp((h.box.y0 + h.box.y1) / 2, area_.y0, area_.y1)});
    if (h.open) low = high;
    // The roof: a tag, or what small houses usually have.
    const FlatBox box = smallest_box(h.shape[0]);
    const bool boxy = h.shape.size() == 1 && h.area > box.length * box.width / (s_.scale * s_.scale) * 0.85 && box.width > 1.5 * s_.scale;
    const double known = t.levels;
    bool pitched = t.roof.empty() ? s_.pitched && t.house && known <= 4 && h.area < 500 && t.height < 14 : t.roof != "flat" && t.roof != "skillion" && t.roof != "round" && t.roof != "dome" && t.roof != "onion";
    pitched &= boxy && t.kind != PlaceKind::building_part ? true : boxy && !t.roof.empty();
    double rise = !pitched ? 0 : t.roof_height > 0 ? t.roof_height : t.roof_levels > 0 ? t.roof_levels * s_.storey : std::min(box.width / s_.scale * 0.42, t.tall ? 9.0 : 4.5);
    // Where nothing is known, small ones are sheds, and neighbours are not all of the same height.
    const bool shed = t.small || (h.area < 18 && !t.tall);
    const double guess = (shed ? 0.85 : t.tall ? 3.5 : h.area < 45 ? 1 : s_.storeys) * s_.storey + (shed ? 0 : (static_cast<int>(luck % 5) - 2) * 0.2);
    double walls = t.height > 0 ? t.height - rise : t.levels > 0 ? t.levels * s_.storey : guess;
    if (walls < 2) rise = std::max(0.0, rise - (2 - walls)), walls = 2;
    const double bottom = t.min_height > 0 ? t.min_height : t.min_level > 0 ? t.min_level * s_.storey : t.open_sides ? std::max(walls - 0.3, 1.9) : 0;
    const double top = std::round(std::max(low + walls * s_.scale, h.open ? low + 144 : high + 1.5 * s_.scale));
    const double from = bottom > 0 ? std::round(low + bottom * s_.scale) : std::floor(low) - 32;
    if (top - from < 8) return {};
    top_ = std::max(top_, top + rise * s_.scale);

    const ShaderId wall = shader(s_.look.walls.empty() ? "" : s_.look.walls[luck % s_.look.walls.size()]), roof = shader(s_.look.roof), tiles = shader(s_.look.tiles.empty() ? s_.look.roof : s_.look.tiles);
    std::vector<Part> parts;
    double solid_from = from;
    const double storey = std::max(s_.storey * s_.scale, 120.0);
    ShaderId ceiling = bottom > 0 ? wall : hidden_;
    if (h.open) {
        const double first = top - low < storey * 1.6 ? top - 8 : std::round(low + storey);
        if (const std::size_t before = brushes_; walk_in(h, std::round(low), first, wall, parts)) solid_from = first, ceiling = shader(s_.look.inside.empty() ? s_.look.roof : s_.look.inside), ++out_.open;
        else parts.clear(), brushes_ = before, h.open = false;
    }
    std::vector<Ring> pieces = convex_parts(h.shape);
    if (pieces.empty()) pieces = {hull_of(h.shape[0])}; // an outline that crosses itself
    std::set<std::pair<std::pair<double, double>, std::pair<double, double>>> sides;
    for (Ring& p : pieces) {
        if (h.box.x0 < area_.x0 || h.box.x1 > area_.x1 || h.box.y0 < area_.y0 || h.box.y1 > area_.y1) p = clipped(p, area_.x0, area_.y0, area_.x1, area_.y1);
        else if (Ring clean = hull_of(p); clean.size() == p.size()) p = std::move(clean);
        for (std::size_t i = 0; i < p.size(); ++i) sides.insert({{p[i].x, p[i].y}, {p[(i + 1) % p.size()].x, p[(i + 1) % p.size()].y}});
    }
    bool any = false;
    for (const Ring& given : pieces) {
        const Ring p = hull_of(given); // without points on a straight side
        if (p.size() < 3 || area_of(p) < 4) continue;
        std::vector<bool> seen;
        for (std::size_t i = 0; i < p.size(); ++i) {
            const Flat a = p[i], b = p[(i + 1) % p.size()];
            const bool edge = (a.x == b.x && (a.x <= area_.x0 || a.x >= area_.x1)) || (a.y == b.y && (a.y <= area_.y0 || a.y >= area_.y1));
            seen.push_back(!edge && !sides.contains({{b.x, b.y}, {a.x, a.y}}));
        }
        parts.emplace_back(prism(p, solid_from, top, wall, pitched ? hidden_ : roof, ceiling, seen));
        any = true;
    }
    if (!any) return {};
    const bool uncut = h.box.x0 >= area_.x0 && h.box.x1 <= area_.x1 && h.box.y0 >= area_.y0 && h.box.y1 <= area_.y1;
    if (pitched && uncut) {
        Flat c[4];
        for (int i = 0; i < 4; ++i) c[i] = box.corners[i];
        if (h.shape[0].size() == 4) { // exactly on its walls, also when they are not quite square
            const std::size_t first = gap(h.shape[0][0], h.shape[0][1]) >= gap(h.shape[0][1], h.shape[0][2]) ? 0 : 1;
            for (std::size_t i = 0; i < 4; ++i) c[i] = h.shape[0][(first + i) % 4];
        }
        const Flat one{(c[3].x + c[0].x) / 2, (c[3].y + c[0].y) / 2}, two{(c[1].x + c[2].x) / 2, (c[1].y + c[2].y) / 2};
        const double in = t.roof == "pyramidal" ? 0.5 : t.roof == "hipped" || t.roof == "half-hipped" ? std::min(0.45, box.width / 2 / std::max(box.length, 1.0)) : 0;
        std::vector<Vec3> points;
        for (const Flat p : c) points.push_back({p.x, p.y, top});
        for (const double k : {in, 1 - in}) points.push_back({mix(one.x, two.x, k), mix(one.y, two.y, k), top + std::max(16.0, rise * s_.scale)});
        if (auto b = solid(points, wall, tiles)) parts.emplace_back(std::move(*b));
    } else if (pitched) for (Part& p : parts) if (auto* b = std::get_if<Brush>(&p)) if (b->faces[0].plane().dist >= top - 0.5) b->faces[0].shader = roof;
    // Houses of any other shape: the roof rises along all walls and is flat in the middle.
    if (!pitched && uncut && s_.pitched && t.house && !shed && !t.open_sides && t.roof.empty() && known <= 4 && t.height < 14 && h.area < 3000 && h.shape.size() == 1) {
        const Ring& r = h.shape[0];
        for (const double metres : {2.6, 1.7, 1.0}) {
            const auto in = inset(r, metres * s_.scale);
            if (!in) continue;
            Ring flat = *in;
            for (Flat& p : flat) p = whole(p);
            const auto middle = convex_parts({simplified(flat, 0)});
            if (middle.empty()) continue;
            const double up = std::round(top + metres * 0.8 * s_.scale);
            for (std::size_t i = 0; i < r.size(); ++i) {
                const std::size_t j = (i + 1) % r.size();
                const Flat a = r[i], b = r[j], c = flat[j], d = flat[i];
                if (auto brush = solid({{a.x, a.y, top}, {b.x, b.y, top}, {c.x, c.y, top}, {d.x, d.y, top}, {c.x, c.y, up}, {d.x, d.y, up}}, hidden_, tiles)) parts.emplace_back(std::move(*brush));
            }
            for (const Ring& p : middle) if (const Ring q = hull_of(p); q.size() >= 3) parts.emplace_back(prism(q, top, up, hidden_, roof, hidden_));
            top_ = std::max(top_, up);
            break;
        }
    }

    // ---- Windows and a door, painted on the walls that look outside
    if (s_.windows && !s_.look.windows.empty() && !t.small && bottom <= 0 && panels_ < 9000) {
        const PlacePicture& picture = s_.look.windows[luck / 7 % s_.look.windows.size()];
        const Ring& r = h.shape[0];
        const double wide = 1.1 * s_.scale, tall = 1.5 * s_.scale, apart = 3.4 * s_.scale;
        std::size_t front = r.size();
        double best = 1e18;
        const int storeys = std::clamp(static_cast<int>((top - low + 0.4 * s_.scale) / (s_.storey * s_.scale)), 1, 40);
        for (int pass = 0; pass < 2; ++pass) {
            for (std::size_t i = 0; i < r.size(); ++i) {
                const Flat a = r[i], b = r[(i + 1) % r.size()];
                const double l = gap(a, b);
                if (l < 2.2 * s_.scale) continue;
                const Flat u{(b.x - a.x) / l, (b.y - a.y) / l}, n{u.y, -u.x};
                const auto at = [&](double k) { return Flat{a.x + u.x * k + n.x, a.y + u.y * k + n.y}; };
                const Flat out{(a.x + b.x) / 2 + n.x * s_.scale, (a.y + b.y) / 2 + n.y * s_.scale};
                if (!area_.holds(a, -4) || !area_.holds(b, -4)) continue;
                if (pass == 0) {
                    if (const double d = to_road(out) - l * 0.05; d < best && !house_at(out, &h)) best = d, front = i;
                    continue;
                }
                const int count = std::min(static_cast<int>((l - 0.6 * s_.scale) / apart) + (l < apart + 0.6 * s_.scale), 60);
                for (int k = 0; k < count; ++k) {
                    const double m = l * (k + 0.5) / count;
                    const bool door = i == front && k == count / 2 && !h.open && !s_.look.doors.empty();
                    const Flat before{at(m).x + n.x * s_.scale * 0.5, at(m).y + n.y * s_.scale * 0.5};
                    const House* other = house_at(before, &h); // built against each other
                    for (int storey_at = h.open ? 1 : 0; storey_at < storeys && panels_ < 9000; ++storey_at) {
                        const double floor = low + storey_at * s_.storey * s_.scale, earth = g_.at(at(m));
                        if (other) break;
                        if (door && storey_at == 0) {
                            const double foot = std::max(floor, earth) - 2;
                            if (foot + 2.2 * s_.scale < top) parts.emplace_back(panel(at(m - 0.55 * s_.scale), at(m + 0.55 * s_.scale), foot, foot + 2.2 * s_.scale, s_.look.doors[luck % s_.look.doors.size()])), ++panels_;
                            continue;
                        }
                        const double sill = floor + 0.95 * s_.scale;
                        if (sill < earth + 0.4 * s_.scale || sill + tall > top - 4) continue;
                        parts.emplace_back(panel(at(m - wide / 2), at(m + wide / 2), sill, sill + tall, picture)), ++panels_;
                    }
                }
            }
        }
    }
    ++out_.buildings;
    if (auto st = add(std::move(parts)); !st) return st;
    if (!t.name.empty()) {
        std::string name; // the map format has no way to write a quote
        for (const char c : t.name) if (c != '"' && c != '\\' && static_cast<unsigned char>(c) >= 32) name += c;
        if (auto st = edit_.set_key(out_.objects.back(), "_name", name); !st) return st;
    }
    if (h.open) {
        const auto id = edit_.add_entity("light");
        if (!id) return id.error();
        const Vec3 c{(h.box.x0 + h.box.x1) / 2, (h.box.y0 + h.box.y1) / 2, std::round(low) + 88};
        Flat place{c.x, c.y};
        if (!contains(h.shape[0], place)) place = {(pieces[0][0].x + pieces[0][1].x + pieces[0][2].x) / 3, (pieces[0][0].y + pieces[0][1].y + pieces[0][2].y) / 3};
        place = whole(place);
        char origin[96];
        std::snprintf(origin, sizeof origin, "%.10g %.10g %.10g", place.x, place.y, c.z + 0.0);
        if (auto st = edit_.set_key(*id, "origin", origin); !st) return st;
        if (auto st = edit_.set_key(*id, "light", "220"); !st) return st;
        out_.objects.push_back(*id);
    }
    return {};
}

Status Builder::houses() {
    for (House& h : houses_) {
        if (brushes_ > max_place_brushes) { ++out_.left_out; continue; }
        if (auto st = house(h); !st) return st;
    }
    return {};
}

// ---- Bridges
//
// OpenStreetMap draws a line for every lane, track and path on a bridge, and
// often cuts them in the middle. Here, all lines that run beside each other or
// go on from each other become one deck from bank to bank. Its height comes
// from the ground at its two ends only, never from the river below it.

Builder::Spot Builder::Deck::locate(Flat p) const {
    Spot best;
    double distance = 1e18, before = 0;
    for (std::size_t i = 0; i + 1 < axis.size(); ++i) {
        const Flat a = axis[i], b = axis[i + 1];
        const double l = gap(a, b), x = ((p.x - a.x) * (b.x - a.x) + (p.y - a.y) * (b.y - a.y)) / l, off = ((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)) / l;
        const double in = std::clamp(x, i ? 0.0 : -1e18, i + 2 < axis.size() ? l : 1e18), d = std::hypot(x - in, off); // the first and the last piece go on
        if (d < distance) distance = d, best = {before + in, off};
        before += l;
    }
    return best;
}
Flat Builder::Deck::point(double s, double off) const {
    double before = 0;
    std::size_t i = 0;
    while (i + 2 < axis.size() && s > before + gap(axis[i], axis[i + 1])) before += gap(axis[i], axis[i + 1]), ++i;
    const auto corner = [&](std::size_t k) { // moved to the side, so that the pieces meet in a curve
        const auto across = [&](std::size_t n) { const double l = gap(axis[n], axis[n + 1]); return Flat{-(axis[n + 1].y - axis[n].y) / l, (axis[n + 1].x - axis[n].x) / l}; };
        const Flat u = across(k ? k - 1 : 0), v = across(std::min(k, axis.size() - 2));
        const double grow = off / std::max(0.5, 1 + u.x * v.x + u.y * v.y);
        return Flat{axis[k].x + (u.x + v.x) * grow, axis[k].y + (u.y + v.y) * grow};
    };
    const Flat a = corner(i), b = corner(i + 1);
    const double t = (s - before) / gap(axis[i], axis[i + 1]);
    return {mix(a.x, b.x, t), mix(a.y, b.y, t)};
}
bool Builder::Deck::covers(Flat p, double more) const {
    const Spot at = locate(p);
    return at.s > from - more && at.s < to + more && at.off > strips.front().from - more && at.off < strips.back().to + more;
}

// The ground, also beside the map, where a bridge may end.
double Builder::ground_at(Flat p) const {
    if (area_.holds(p) || data_.heights.values.empty()) return g_.at(p);
    const auto m = HeightField(data_.heights).at(frame_.to_place(p));
    return m ? s_.middle.z + (*m - base_) * s_.relief * s_.scale : g_.at(p);
}
double Builder::wet_at(Flat p) const { // the height of the water, or NaN
    if (!area_.holds(p)) return NAN;
    return wet_[g_.index(std::clamp(static_cast<int>(std::lround((p.x - g_.x0) / g_.step)), 0, g_.nx - 1), std::clamp(static_cast<int>(std::lround((p.y - g_.y0) / g_.step)), 0, g_.ny - 1))];
}

void Builder::plan_bridges() {
    if (!s_.roads) return;
    const double u = s_.scale;
    struct Way { const PlaceThing* thing; std::vector<Flat> points; double half, length; int kind; }; // 0 for cars, 1 rails, 2 feet
    std::vector<Way> ways;
    for (const Line& r : roads_) {
        const PlaceThing& t = *r.thing;
        if (!t.bridge || t.tunnel || ways.size() >= 600) continue;
        Way w{&t, {}, t.width * u / 2, 0, t.kind == PlaceKind::rail ? 1 : t.foot ? 2 : 0};
        for (const Flat p : r.points) if (w.points.empty() || gap(p, w.points.back()) > 0.25 * u) w.points.push_back(p);
        if (w.points.size() < 2) continue;
        for (std::size_t i = 0; i + 1 < w.points.size(); ++i) w.length += gap(w.points[i], w.points[i + 1]);
        ways.push_back(std::move(w));
    }
    const auto direction = [](Flat a, Flat b) { const double l = std::max(gap(a, b), 1e-9); return Flat{(b.x - a.x) / l, (b.y - a.y) / l}; };
    const auto dot = [](Flat a, Flat b) { return a.x * b.x + a.y * b.y; };
    // The end of b that goes on from the end of a: 0 its first point, 1 its last one, -1 none.
    const auto goes_on = [&](const std::vector<Flat>& a, const std::vector<Flat>& b) {
        const Flat out = direction(a[a.size() - 2], a.back());
        if (gap(a.back(), b.front()) < u && dot(out, direction(b[0], b[1])) > 0.77) return 0;
        if (gap(a.back(), b.back()) < u && dot(out, direction(b.back(), b[b.size() - 2])) > 0.77) return 1;
        return -1;
    };
    const auto turned = [](std::vector<Flat> p) { std::reverse(p.begin(), p.end()); return p; };
    const auto beside = [&](const Way& a, const Way& b) {
        const Way &s = a.length < b.length ? a : b, &l = a.length < b.length ? b : a;
        int near = 0;
        constexpr int samples = 9;
        for (int k = 0; k < samples; ++k) {
            double rest = s.length * (k + 0.5) / samples;
            std::size_t i = 0;
            while (i + 2 < s.points.size() && rest > gap(s.points[i], s.points[i + 1])) rest -= gap(s.points[i], s.points[i + 1]), ++i;
            const double t = std::min(rest / gap(s.points[i], s.points[i + 1]), 1.0);
            const Flat p{mix(s.points[i].x, s.points[i + 1].x, t), mix(s.points[i].y, s.points[i + 1].y, t)}, d = direction(s.points[i], s.points[i + 1]);
            for (std::size_t j = 0; j + 1 < l.points.size(); ++j) {
                const Near n = near_line(p, l.points[j], l.points[j + 1]);
                const bool past = (j == 0 && n.along <= 0) || (j + 2 == l.points.size() && n.along >= 1);
                if (!past && n.distance < a.half + b.half + 6 * u && std::abs(dot(d, direction(l.points[j], l.points[j + 1]))) > 0.975) { ++near; break; }
            }
        }
        return near * 2 > samples;
    };
    std::vector<std::size_t> group(ways.size());
    for (std::size_t i = 0; i < ways.size(); ++i) group[i] = i;
    const auto root = [&](std::size_t i) { while (group[i] != i) i = group[i] = group[group[i]]; return i; };
    for (std::size_t i = 0; i < ways.size(); ++i) for (std::size_t j = 0; j < i; ++j) {
        const Way &a = ways[i], &b = ways[j];
        if (a.thing->layer != b.thing->layer || root(i) == root(j)) continue;
        if (goes_on(a.points, b.points) >= 0 || goes_on(turned(a.points), b.points) >= 0 || beside(a, b)) group[root(i)] = root(j);
    }
    std::map<std::size_t, std::vector<const Way*>> groups;
    for (std::size_t i = 0; i < ways.size(); ++i) groups[root(i)].push_back(&ways[i]);
    for (auto& [id, all] : groups) {
        // The longest line, and what goes on from it, is the axis.
        std::stable_sort(all.begin(), all.end(), [](const Way* a, const Way* b) { return a->length > b->length; });
        Deck d;
        std::vector<Flat> axis = all[0]->points;
        std::set<const Way*> used{all[0]};
        for (int end = 0; end < 2; ++end, axis = turned(axis)) for (bool more = true; more;) {
            more = false;
            for (const Way* w : all) if (!used.contains(w)) if (const int from = goes_on(axis, w->points); from >= 0) {
                const std::vector<Flat> next = from ? turned(w->points) : w->points;
                axis.insert(axis.end(), next.begin() + 1, next.end()), used.insert(w), more = true;
                break;
            }
        }
        double bent = 0;
        for (const Flat p : axis) bent = std::max(bent, near_line(p, axis.front(), axis.back()).distance);
        if (bent < 1.2 * u && gap(axis.front(), axis.back()) > u) axis = {axis.front(), axis.back()};
        for (const Flat p : axis) if (d.axis.empty() || gap(p, d.axis.back()) > 0.8 * u) d.axis.push_back(p);
        if (d.axis.size() < 2) continue;
        // What lies side by side on it.
        d.from = 1e18, d.to = -1e18;
        bool only_feet = true;
        for (const Way* w : all) {
            double low = 1e18, high = -1e18;
            for (const Flat p : w->points) {
                const Spot at = d.locate(p);
                d.from = std::min(d.from, at.s), d.to = std::max(d.to, at.s), low = std::min(low, at.off), high = std::max(high, at.off);
            }
            const double middle = (low + high) / 2, half = std::max(w->half, std::min(w->half + (high - low) / 2, w->half * 1.5));
            d.strips.push_back({middle - half, middle + half, w->kind});
            only_feet &= w->kind == 2;
        }
        if (d.to - d.from < 1.5 * u) continue;
        std::sort(d.strips.begin(), d.strips.end(), [](const Strip& a, const Strip& b) { return a.from + a.to < b.from + b.to; });
        std::vector<Strip> strips;
        for (const Strip& s : d.strips) {
            if (strips.empty()) { strips.push_back(s); continue; }
            Strip& last = strips.back();
            if (s.kind == last.kind) last.from = std::min(last.from, s.from), last.to = std::max(last.to, s.to);
            else if (s.to <= last.to + 0.5 * u) continue; // a track in the middle of a lane
            else {
                const double edge = std::round(std::clamp((last.to + s.from) / 2, last.from + 0.5 * u, s.to - 0.5 * u));
                last.to = edge, strips.push_back({edge, s.to, s.kind});
            }
        }
        for (const Area& a : bridge_areas_) { // the outline of the real one, where somebody has drawn it
            if (!contains(a.shape, d.point((d.from + d.to) / 2, (strips.front().from + strips.back().to) / 2))) continue;
            double low = strips.front().from, high = strips.back().to;
            for (const Flat p : a.shape[0]) if (const Spot at = d.locate(p); at.s > d.from - 5 * u && at.s < d.to + 5 * u) low = std::min(low, at.off), high = std::max(high, at.off);
            strips.front().from = std::max(low, strips.front().from - 8 * u), strips.back().to = std::min(high, strips.back().to + 8 * u);
        }
        if (const double lack = 96 - (strips.back().to - strips.front().from); lack > 0) strips.front().from -= lack / 2, strips.back().to += lack / 2;
        strips.front().from = std::round(strips.front().from), strips.back().to = std::round(strips.back().to);
        d.strips = std::move(strips);
        d.wood = only_feet && d.strips.back().to - d.strips.front().from < 4 * u;
        d.feet = only_feet, d.layer = all[0]->thing->layer;
        Box2 box;
        for (const double s : {d.from, d.to}) for (const double off : {d.strips.front().from, d.strips.back().to}) box.add(d.point(s, off));
        for (const Flat p : d.axis) box.add(p);
        if (box.touches(area_)) decks_.push_back(std::move(d));
    }
    // Large ones first. Ramps and stairs that begin on them take their height.
    std::stable_sort(decks_.begin(), decks_.end(), [](const Deck& a, const Deck& b) { return (a.to - a.from) * (a.strips.back().to - a.strips.front().from) > (b.to - b.from) * (b.strips.back().to - b.strips.front().from); });
    const std::vector<double> natural = g_.z;
    for (std::size_t n = 0; n < decks_.size(); ++n) {
        Deck& d = decks_[n];
        const double middle = (d.strips.front().from + d.strips.back().to) / 2, half = (d.strips.back().to - d.strips.front().from) / 2;
        bool on_ground[2] = {true, true};
        double z[2] = {};
        for (int e = 0; e < 2; ++e) {
            const double out = e ? 1 : -1;
            double& s = e ? d.to : d.from;
            const Deck* on = nullptr;
            for (std::size_t k = 0; k < n && !on; ++k) if (decks_[k].covers(d.point(s, middle), 1.5 * u)) on = &decks_[k];
            if (on) {
                // It ends at the edge of the other one.
                const double begin = s, least = (d.to - d.from) * 0.7;
                while (std::abs(s - begin) < least && on->covers(d.point(s, middle), 0)) s -= out * 4;
                z[e] = on->height(std::clamp(on->locate(d.point(s, middle)).s, on->from, on->to)), on_ground[e] = false;
                continue;
            }
            const Flat tip = d.point(s, middle);
            bool road = false, house = false;
            for (const Line& r : roads_) if (!r.thing->bridge && !r.thing->tunnel && r.box.holds(tip, 2 * u)) for (std::size_t i = 0; i + 1 < r.points.size() && !road; ++i) road = near_line(tip, r.points[i], r.points[i + 1]).distance < 2 * u;
            for (const double x : {-2.0, 0.0, 2.0}) for (const double y : {-2.0, 0.0, 2.0}) house |= house_at({tip.x + x * u, tip.y + y * u}) != nullptr;
            if (d.feet && house && !road) { // from one house to another
                z[e] = ground_at(tip) + std::max(d.layer, 1) * 3.4 * u, on_ground[e] = false;
                continue;
            }
            // To the dry land, and a little onto it.
            for (int k = 0; k < 40 && std::isfinite(wet_at(d.point(s, middle))); ++k) s += out * 2 * u;
            s += out * std::min(g_.step * 0.6, 3 * u);
            for (const double more : {0.0, 4.0, 8.0}) if (const Flat p = d.point(s + out * more * u, middle); !std::isfinite(wet_at(p))) z[e] = more > 0 ? std::max(z[e], ground_at(p)) : ground_at(p);
        }
        const double length = std::max(d.to - d.from, 1.0);
        double before = 0;
        for (std::size_t i = 1; i + 1 < d.axis.size(); ++i) {
            before += gap(d.axis[i - 1], d.axis[i]);
            if (!d.sharp(i)) continue;
            const double a = std::max(before - half - u, d.from), b = std::min(before + half + u, d.to);
            if (b <= a) continue;
            if (!d.level.empty() && a <= d.level.back().second) d.level.back().second = b;
            else d.level.push_back({a, b});
        }
        double flat = 0;
        for (const auto& [a, b] : d.level) flat += b - a;
        if (flat > length * 0.6) d.level.clear(); // too short for that
        d.thick = std::round(std::clamp(length * 0.02, (d.feet ? 0.3 : 0.5) * u, 1.4 * u));
        // Above the water everywhere, by raising both ends if need be. Then an arch where ships or cars go below.
        const auto along = [&](double t) { return d.point(mix(d.from, d.to, t), middle); };
        const auto line = [&](double t) { return mix(z[0], z[1], d.climbed(mix(d.from, d.to, t))); };
        constexpr int samples = 60;
        double lift = 0;
        for (int k = 0; k <= samples; ++k) if (const double w = wet_at(along(double(k) / samples)); std::isfinite(w)) lift = std::max(lift, w + 0.4 * u + d.thick - line(double(k) / samples));
        for (int e = 0; e < 2; ++e) if (on_ground[e]) z[e] += lift;
        double arch = 0;
        const auto clear = [&](double t, double least) { if (t > 0.2 && t < 0.8) arch = std::max(arch, (least + d.thick - line(t)) / (4 * t * (1 - t))); };
        for (int k = 0; k <= samples; ++k) if (const double w = wet_at(along(double(k) / samples)); std::isfinite(w)) clear(double(k) / samples, w + (length > 40 * u ? 3 : 1) * u);
        for (const Line& r : roads_) {
            if (r.thing->bridge || r.thing->tunnel) continue;
            for (std::size_t i = 0; i + 1 < r.points.size(); ++i) {
                const int pieces = std::clamp(static_cast<int>(gap(r.points[i], r.points[i + 1]) / (2 * u)), 1, 300);
                for (int k = 0; k < pieces; ++k) if (const Flat p{mix(r.points[i].x, r.points[i + 1].x, double(k) / pieces), mix(r.points[i].y, r.points[i + 1].y, double(k) / pieces)}; area_.holds(p) && d.covers(p, 0)) clear((d.locate(p).s - d.from) / length, g_.at(p) + (r.thing->foot ? 2.6 : 4) * u);
            }
        }
        d.arch = std::min(arch, length * (d.feet ? 0.035 : 0.022));
        if (d.arch < 6) d.arch = 0;
        d.z0 = std::round(z[0]) + 1, d.z1 = std::round(z[1]) + 1;
        // The ground meets it at its ends and stays below it everywhere else.
        Box2 box;
        for (const Flat p : d.axis) box.add(p);
        for (const double s : {d.from, d.to}) for (const double off : {d.strips.front().from, d.strips.back().to}) box.add(d.point(s, off));
        const double reach = std::max(g_.step * 3, 12 * u);
        g_.around(box, reach + g_.step, [&](int x, int y) {
            const std::size_t i = g_.index(x, y);
            const Spot at = d.locate(g_.point(x, y));
            const double aside = std::max(0.0, std::abs(at.off - middle) - half);
            if (std::isfinite(wet_[i])) return;
            for (int e = 0; e < 2; ++e) {
                if (!on_ground[e]) continue;
                const double past = e ? at.s - d.to : d.from - at.s, level = (e ? d.z1 : d.z0) - 1;
                if (past < -g_.step) continue;
                const double far = std::hypot(std::max(past - g_.step * 0.5, 0.0), std::max(aside - g_.step * 0.5, 0.0)), wide = std::clamp(std::abs(level - natural[i]) * 6, g_.step * 1.5, reach);
                if (far < wide) g_.z[i] = mix(level, g_.z[i], soft(far / wide));
            }
            if (aside < g_.step * 0.8 && at.s > d.from && at.s < d.to) g_.z[i] = std::min(g_.z[i], d.height(at.s) - std::min(at.s - d.from, d.to - at.s) / g_.step * 6 - 1);
        });
    }
}

Status Builder::bridges() {
    const double u = s_.scale;
    const ShaderId stone = shader(s_.look.stone), wood = shader(s_.look.wood.empty() ? s_.look.stone : s_.look.wood), road = shader(s_.look.road), rail = shader(s_.look.rail.empty() ? s_.look.road : s_.look.rail);
    for (std::size_t n = 0; n < decks_.size() && brushes_ <= max_place_brushes; ++n) {
        const Deck& d = decks_[n];
        const double length = d.to - d.from, left = d.strips.front().from, right = d.strips.back().to;
        const ShaderId side = d.wood ? wood : stone;
        std::vector<Part> parts;
        // Between two places along it and across it, from `low` to `high` above the deck.
        const auto piece = [&](double s0, double s1, double from, double to, double low, double high, ShaderId above, bool level = false) {
            const Ring r = clipped(hull_of({d.point(s0, from), d.point(s1, from), d.point(s1, to), d.point(s0, to)}), area_.x0, area_.y0, area_.x1, area_.y1);
            if (r.size() < 3 || std::abs(area_of(r)) < 8) return;
            std::vector<Vec3> p;
            for (const Flat q : r) {
                const double z = d.height(std::clamp(d.locate(q).s, s0, s1));
                p.push_back({q.x, q.y, level ? low : z + low}), p.push_back({q.x, q.y, z + high});
            }
            if (auto brush = solid(p, side, above)) {
                for (Face& f : brush->faces) if (f.shader == hidden_) f.shader = side; // it is seen from below
                parts.emplace_back(std::move(*brush));
            }
            for (const Vec3& q : p) top_ = std::max(top_, q.z);
        };
        std::vector<double> cuts;
        const int pieces = std::clamp(static_cast<int>(std::ceil(length / ((d.arch > 0 ? 12 : 40) * u))), 1, 40);
        for (int k = 0; k <= pieces; ++k) cuts.push_back(mix(d.from, d.to, double(k) / pieces));
        for (const auto& [a, b] : d.level) cuts.push_back(a), cuts.push_back(b);
        double before = 0;
        for (std::size_t i = 0; i + 1 < d.axis.size(); ++i) if (before += gap(d.axis[i], d.axis[i + 1]); before > d.from + 8 && before < d.to - 8 && i + 2 < d.axis.size()) cuts.push_back(before);
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) { return b - a < 4; }), cuts.end());
        cuts.back() = d.to;
        for (std::size_t k = 0; k + 1 < cuts.size(); ++k) for (const Strip& s : d.strips) {
            const bool raised = s.kind == 2 && d.strips.size() > 1; // like beside a street
            piece(cuts[k], cuts[k + 1], s.from, s.to, -d.thick, raised ? 5 : 0, s.kind == 0 ? road : s.kind == 1 ? rail : side);
        }
        // A landing where a path turns back on itself. There, the pieces leave a gap at the outside.
        before = 0;
        for (std::size_t i = 1; i + 1 < d.axis.size(); ++i) {
            const Flat m = d.axis[i];
            before += gap(d.axis[i - 1], m);
            if (!d.sharp(i) || before < d.from || before > d.to) continue;
            const double z = d.height(before), wide = std::max(-left, right) / std::cos(std::numbers::pi / 8);
            Ring round;
            for (int k = 0; k < 8; ++k) round.push_back({m.x + std::cos(std::numbers::pi / 4 * k) * wide, m.y + std::sin(std::numbers::pi / 4 * k) * wide});
            round = clipped(round, area_.x0, area_.y0, area_.x1, area_.y1);
            if (round.size() < 3 || std::abs(area_of(round)) < 8) continue;
            std::vector<Vec3> p;
            for (const Flat q : round) p.push_back({q.x, q.y, z - d.thick}), p.push_back({q.x, q.y, z + 1});
            if (auto brush = solid(p, side, d.strips.size() > 1 || d.strips[0].kind == 2 ? side : d.strips[0].kind ? rail : road)) {
                for (Face& f : brush->faces) if (f.shader == hidden_) f.shader = side;
                parts.emplace_back(std::move(*brush));
            }
        }
        // A wall at both sides, open where another bridge begins.
        const double wide = d.wood ? 4 : 8;
        for (const bool second : {false, true}) {
            const double off = second ? right : left - wide, look = second ? right + 0.5 * u : left - 0.5 * u;
            double begin = d.from;
            const auto wall = [&](double to) {
                for (std::size_t k = 0; k + 1 < cuts.size(); ++k) if (const double a = std::max(begin, cuts[k]), b = std::min(to, cuts[k + 1]); b - a > 4) piece(a, b, off, off + wide, -d.thick, u, side);
            };
            const double step = 0.5 * u;
            for (double s = d.from; s < d.to; s += step) {
                const Spot own = d.locate(d.point(s, off + wide / 2)); // beside a sharp bend, a wall would cross the way
                bool open = std::abs(own.s - s) > u && own.off > left && own.off < right;
                for (std::size_t o = 0; o < decks_.size() && !open; ++o) open = o != n && decks_[o].covers(d.point(s, look), 4) && std::abs(decks_[o].height(std::clamp(decks_[o].locate(d.point(s, look)).s, decks_[o].from, decks_[o].to)) - d.height(s)) < u;
                if (open) { if (begin < s) wall(s); begin = s + step; }
            }
            if (begin < d.to) wall(d.to);
        }
        // Pillars, but not on a road, and the ends down to the ground.
        const auto pillar = [&](double s, double thick, double from, double to) {
            double low = 1e18;
            for (const double a : {s - thick / 2, s + thick / 2}) for (const double b : {from, (from + to) / 2, to}) low = std::min(low, g_.at(d.point(a, b)));
            low = std::floor(low) - 40;
            if (low > d.height(s) - d.thick - 16) return;
            piece(s - thick / 2, s + thick / 2, from, to, low, -d.thick / 2, side, true);
        };
        const int spans = static_cast<int>(length / ((d.wood ? 14 : 34) * u));
        const double thick = std::round((d.wood ? 0.4 : 1.8) * u);
        for (int k = 1; k <= spans; ++k) for (const double shift : {0.0, 4.0, -4.0, 8.0, -8.0}) {
            const double s = mix(d.from, d.to, double(k) / (spans + 1)) + shift * u;
            bool free = true;
            for (const Line& r : roads_) if (!r.thing->bridge && !r.thing->tunnel) for (std::size_t i = 0; i + 1 < r.points.size() && free; ++i) {
                const double l = gap(r.points[i], r.points[i + 1]);
                for (double m = 0; m <= l && free; m += 2 * u) if (const Flat p{mix(r.points[i].x, r.points[i + 1].x, l > 0 ? m / l : 0), mix(r.points[i].y, r.points[i + 1].y, l > 0 ? m / l : 0)}; r.box.holds(p) && d.covers(p, 0)) free = std::abs(d.locate(p).s - s) > r.thing->width * u / 2 + thick;
            }
            for (std::size_t o = 0; o < n && free; ++o) free = !decks_[o].covers(d.point(s, (left + right) / 2), thick);
            if (!free) continue;
            const double narrow = (right - left) * 0.12;
            pillar(s, thick, left + narrow, right - narrow);
            break;
        }
        if (length > 6 * u) pillar(d.from + thick / 2 + 1, thick, left, right), pillar(d.to - thick / 2 - 1, thick, left, right);
        if (parts.empty()) continue;
        if (auto st = add(std::move(parts)); !st) return st;
        ++out_.bridges;
        char size[120];
        std::snprintf(size, sizeof size, "%.0f m long, %.0f m wide", length / u, (right - left) / u);
        if (auto st = edit_.set_key(out_.objects.back(), "_bridge", size); !st) return st;
    }
    return {};
}

Status Builder::barriers() {
    if (!s_.barriers) return {};
    for (const PlaceThing& t : data_.things) {
        if ((t.kind != PlaceKind::wall && t.kind != PlaceKind::fence && t.kind != PlaceKind::hedge) || t.lines.empty()) continue;
        const std::vector<Flat> way = to_map(t.lines[0]);
        const double high = (t.height > 0 ? t.height : t.kind == PlaceKind::wall ? 1.8 : t.kind == PlaceKind::fence ? 1.2 : 1.5) * s_.scale, half = t.kind == PlaceKind::wall ? 6 : t.kind == PlaceKind::fence ? 2 : 14;
        const ShaderId look = shader(t.kind == PlaceKind::wall ? s_.look.stone : t.kind == PlaceKind::fence ? s_.look.wood : s_.look.hedge);
        std::vector<Part> parts;
        for (std::size_t i = 0; i + 1 < way.size(); ++i) {
            const double l = gap(way[i], way[i + 1]);
            if (l < 8) continue;
            const Flat side{-(way[i + 1].y - way[i].y) / l * half, (way[i + 1].x - way[i].x) / l * half};
            const int n = std::clamp(static_cast<int>(std::ceil(l / (g_.step * 2))), 1, 300);
            for (int k = 0; k < n && brushes_ <= max_place_brushes; ++k) {
                const Flat a{mix(way[i].x, way[i + 1].x, double(k) / n), mix(way[i].y, way[i + 1].y, double(k) / n)}, b{mix(way[i].x, way[i + 1].x, double(k + 1) / n), mix(way[i].y, way[i + 1].y, double(k + 1) / n)};
                if (!area_.holds(a, -half - 2) || !area_.holds(b, -half - 2)) continue;
                const double za = g_.at(a), zb = g_.at(b);
                std::vector<Vec3> p;
                for (const double sign : {-1.0, 1.0}) for (const auto& [q, z] : {std::pair{a, za}, {b, zb}}) p.push_back({q.x + side.x * sign, q.y + side.y * sign, z - 24}), p.push_back({q.x + side.x * sign, q.y + side.y * sign, z + high});
                if (auto brush = solid(p, look, look)) parts.emplace_back(std::move(*brush));
                top_ = std::max(top_, std::max(za, zb) + high);
            }
        }
        if (auto st = add(std::move(parts)); !st) return st;
    }
    return {};
}

Status Builder::plants() {
    std::vector<const LandPlant*> trees, low;
    for (const LandPlant& p : s_.plants) (p.place == LandPlant::Place::forest ? trees : low).push_back(&p);
    if (trees.empty() && low.empty()) return {};
    std::mt19937 engine(s_.seed * 97 + 5);
    const auto any = [&] { return engine() / 4294967295.0; };
    std::map<std::pair<int, int>, std::vector<std::pair<Flat, double>>> others;
    const auto close = [&](Flat p, double space) {
        const int x = static_cast<int>(std::floor(p.x / 512)), y = static_cast<int>(std::floor(p.y / 512));
        for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) if (const auto it = others.find({x + dx, y + dy}); it != others.end()) for (const auto& [q, o] : it->second) if (gap(p, q) < std::min(space, o)) return true;
        return false;
    };
    const auto put = [&](Flat p, const LandPlant& plant, double space) -> Status {
        if (!area_.holds(p, -48) || house_at(p) || close(p, space)) return {};
        const int nx = std::clamp(static_cast<int>(std::lround((p.x - g_.x0) / g_.step)), 0, g_.nx - 1), ny = std::clamp(static_cast<int>(std::lround((p.y - g_.y0) / g_.step)), 0, g_.ny - 1);
        if (std::isfinite(wet_[g_.index(nx, ny)])) return {};
        const auto id = edit_.add_entity("misc_model");
        if (!id) return id.error();
        char origin[96], angle[16], scale[16];
        std::snprintf(origin, sizeof origin, "%.10g %.10g %.10g", std::round(p.x) + 0.0, std::round(p.y) + 0.0, std::round(g_.at(p)) - 2 + 0.0);
        std::snprintf(angle, sizeof angle, "%d", static_cast<int>(any() * 360));
        std::snprintf(scale, sizeof scale, "%.3g", 0.8 + any() * 0.5);
        for (const auto& [key, value] : {std::pair<const char*, std::string>{"origin", origin}, {"angle", angle}, {"modelscale", scale}, {model_solid_key, "shape"}, {"model", plant.model}}) if (auto st = edit_.set_key(*id, key, value); !st) return st;
        others[{static_cast<int>(std::floor(p.x / 512)), static_cast<int>(std::floor(p.y / 512))}].push_back({p, space});
        out_.objects.push_back(*id), ++out_.trees;
        return {};
    };
    const auto pick = [&](const std::vector<const LandPlant*>& from) -> const LandPlant& { return *from[std::min(static_cast<std::size_t>(any() * static_cast<double>(from.size())), from.size() - 1)]; };
    if (!trees.empty()) for (const PlaceThing& t : data_.things) {
        if (out_.trees >= max_land_plants || t.lines.empty()) break;
        if (t.kind == PlaceKind::tree) { if (auto st = put(frame_.to_map(t.lines[0][0]), pick(trees), 24); !st) return st; }
        if (t.kind == PlaceKind::tree_row) {
            const std::vector<Flat> way = to_map(t.lines[0]);
            const double apart = std::max(8 * s_.scale, 96.0);
            for (std::size_t i = 0; i + 1 < way.size(); ++i) {
                const double l = gap(way[i], way[i + 1]);
                for (double k = apart / 2; k < std::min(l, 60000.0) && out_.trees < max_land_plants; k += apart) if (auto st = put({mix(way[i].x, way[i + 1].x, k / l), mix(way[i].y, way[i + 1].y, k / l)}, pick(trees), apart * 0.6); !st) return st;
            }
        }
    }
    if (s_.growth <= 0) return {};
    double all = 0;
    const auto weight = [&](const Area& a) {
        const Ring in = simplified(a.shape[0], 1);
        const double seen = std::max(0.0, std::min(a.box.x1, area_.x1) - std::max(a.box.x0, area_.x0)) * std::max(0.0, std::min(a.box.y1, area_.y1) - std::max(a.box.y0, area_.y0));
        const double size = std::min(seen, in.empty() ? 0 : std::abs(area_of(in)));
        return a.thing->kind == PlaceKind::wood ? size : a.thing->kind == PlaceKind::grass ? size * 0.12 : 0;
    };
    for (const Area& a : areas_) all += weight(a);
    if (all <= 0) return {};
    const double wanted = std::min(static_cast<double>(max_land_plants - std::min(out_.trees, max_land_plants)), all / (300.0 * 300.0) * s_.growth * 2);
    for (const Area& a : areas_) {
        const auto count = static_cast<std::size_t>(std::round(wanted * weight(a) / all));
        const bool wood = a.thing->kind == PlaceKind::wood;
        for (std::size_t tries = 0, begin = out_.trees; tries < count * 20 && out_.trees - begin < count && out_.trees < max_land_plants; ++tries) {
            const Flat p{mix(std::max(a.box.x0, area_.x0), std::min(a.box.x1, area_.x1), any()), mix(std::max(a.box.y0, area_.y0), std::min(a.box.y1, area_.y1), any())};
            const bool bush = trees.empty() || (!low.empty() && any() < (wood ? 0.35 : 0.6));
            const LandPlant& plant = pick(bush ? low : trees);
            if (!contains(a.shape, p) || to_road(p) < 3.5 * s_.scale) continue;
            if (auto st = put(p, plant, plant.space * 0.8); !st) return st;
        }
    }
    return {};
}

void Builder::choose_bases() {
    std::vector<Flat> places;
    for (const Line& r : roads_) if (!r.thing->bridge && !r.thing->tunnel) for (std::size_t i = 0; i + 1 < r.points.size(); ++i) {
        const int n = std::clamp(static_cast<int>(gap(r.points[i], r.points[i + 1]) / 256), 1, 200);
        for (int k = 0; k <= n; ++k) if (const Flat p{mix(r.points[i].x, r.points[i + 1].x, double(k) / n), mix(r.points[i].y, r.points[i + 1].y, double(k) / n)}; area_.holds(p, -384) && !house_at(p)) places.push_back(p);
    }
    if (places.size() < 2) places = {{mix(area_.x0, area_.x1, 0.12), s_.middle.y}, {mix(area_.x0, area_.x1, 0.88), s_.middle.y}};
    // The two that are farthest apart, by walking to the farthest one twice.
    Flat a = places[0], b = a;
    for (int i = 0; i < 4; ++i) {
        a = b;
        for (const Flat p : places) if (gap(p, a) > gap(b, a)) b = p;
    }
    if (a.x > b.x) std::swap(a, b);
    out_.bases = {Vec3{std::round(a.x / 8) * 8, std::round(a.y / 8) * 8, std::ceil(g_.at(a))}, Vec3{std::round(b.x / 8) * 8, std::round(b.y / 8) * 8, std::ceil(g_.at(b))}};
}

Result<PlaceResult> Builder::run() {
    hidden_ = edit_.shader(hidden_surface);
    g_.step = place_spacing(s_);
    const auto cells = [&](double metres) { return static_cast<int>(std::max(2.0, std::round(metres * s_.scale / g_.step / 2) * 2)); };
    const int cx = cells(s_.width), cy = cells(s_.depth);
    g_.nx = cx + 1, g_.ny = cy + 1;
    g_.x0 = std::round((s_.middle.x - cx * g_.step / 2) / 8) * 8, g_.y0 = std::round((s_.middle.y - cy * g_.step / 2) / 8) * 8;
    area_ = {g_.x0, g_.y0, g_.x0 + cx * g_.step, g_.y0 + cy * g_.step};
    out_.size_x = cx * g_.step, out_.size_y = cy * g_.step;
    heights();
    const auto [low, high] = std::minmax_element(g_.z.begin(), g_.z.end());
    if (*high - *low > 24000) return Error{ErrorCode::too_large, "the mountains are higher than a map can be.", "", "Choose a smaller area, a smaller size, or less height."};
    collect();
    level_roads();
    lower_water();
    level_open();
    plan_bridges();
    choose_bases();
    if (auto st = houses(); !st) return st.error();
    if (auto st = bridges(); !st) return st.error();
    if (auto st = barriers(); !st) return st.error();
    if (auto st = plants(); !st) return st.error();
    if (auto st = water(); !st) return st.error();
    if (auto st = ground(); !st) return st.error();
    // Where it is from. The licence of OpenStreetMap asks for its name.
    char where[120];
    std::snprintf(where, sizeof where, "%.5f %.5f", data_.middle.lat, data_.middle.lon);
    if (auto st = edit_.set_key(out_.objects[0], "_place", where); !st) return st.error();
    if (data_.from_osm) if (auto st = edit_.set_key(out_.objects[0], "_map_data", "(c) OpenStreetMap contributors, ODbL, openstreetmap.org/copyright"); !st) return st.error();
    out_.brushes = brushes_, out_.highest_top = top_;
    return out_;
}

} // namespace

PlaceFrame::PlaceFrame(const PlaceData& data, const PlaceSpec& s) : local_(data.middle), cos_(std::cos(s.turn * rad)), sin_(std::sin(s.turn * rad)), scale_(s.scale), east_(s.east), north_(s.north), middle_{s.middle.x, s.middle.y} {}
Flat PlaceFrame::to_map(GeoPoint p) const {
    const GeoXY m = local_.to_metres(p);
    const double x = (m.x - east_) * scale_, y = (m.y - north_) * scale_;
    return {middle_.x + x * cos_ - y * sin_, middle_.y + x * sin_ + y * cos_};
}
GeoPoint PlaceFrame::to_place(Flat p) const {
    const double x = (p.x - middle_.x) / scale_, y = (p.y - middle_.y) / scale_;
    return local_.to_degrees({x * cos_ + y * sin_ + east_, -x * sin_ + y * cos_ + north_});
}

double place_spacing(const PlaceSpec& s) {
    const double longest = std::max(s.width, s.depth) * s.scale;
    double step = s.spacing > 0 ? s.spacing : std::clamp(longest / 130, 64.0, 512.0);
    step = std::ceil(step / 8) * 8;
    while ((s.width * s.scale / step + 3) * (s.depth * s.scale / step + 3) > static_cast<double>(max_terrain_points)) step += 8;
    return step;
}
std::string place_problem(const PlaceSpec& s) {
    if (!(s.width >= 20 && s.depth >= 20 && s.scale >= 4 && s.scale <= 200) || !std::isfinite(s.width + s.depth + s.turn + s.east + s.north + s.relief + s.smooth + s.middle.x + s.middle.y + s.middle.z)) return "the size of the place is not possible.";
    if (std::max(s.width, s.depth) * s.scale > max_place_units) return "the map would be " + std::to_string(static_cast<int>(std::max(s.width, s.depth) * s.scale)) + " units long, and " + std::to_string(static_cast<int>(max_place_units)) + " is the most. Choose fewer metres, or a smaller size.";
    if (s.look.ground.empty()) return "a texture for the ground is missing.";
    if (s.relief < 0 || s.relief > 10 || s.smooth < 0 || s.smooth > 200 || !(s.storey >= 1 && s.storey <= 10) || !(s.storeys >= 0.5 && s.storeys <= 100) || s.tidy < 0) return "one of the numbers is not possible.";
    return {};
}
double straight_turn(const PlaceData& data) {
    // Directions that differ by 90 degrees count as one: as angles four times as large they are the same.
    const LocalFrame frame(data.middle);
    double x = 0, y = 0;
    for (const PlaceThing& t : data.things) {
        if (t.kind != PlaceKind::building || t.lines.empty()) continue;
        const auto& r = t.lines[0];
        for (std::size_t i = 0; i < r.size(); ++i) {
            const GeoXY a = frame.to_metres(r[i]), b = frame.to_metres(r[(i + 1) % r.size()]);
            const double l = std::hypot(b.x - a.x, b.y - a.y), angle = std::atan2(b.y - a.y, b.x - a.x) * 4, far = std::hypot(a.x, a.y);
            const double w = l * l / (1 + far / 200);
            x += std::cos(angle) * w, y += std::sin(angle) * w;
        }
    }
    return std::hypot(x, y) < 1 ? 0 : -std::atan2(y, x) / 4 / rad;
}

Result<PlaceResult> make_place(MapDocument& document, MapEdit& edit, const PlaceData& data, const PlaceSpec& spec) {
    if (const std::string problem = place_problem(spec); !problem.empty()) return Error{ErrorCode::invalid_argument, problem, "", ""};
    return Builder(document, edit, data, spec).run();
}

} // namespace spline
