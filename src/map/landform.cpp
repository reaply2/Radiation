#include "map/landform.h"

#include "map/solid.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

namespace spline {
namespace {

Error wrong(std::string what, std::string hint) { return Error{ErrorCode::invalid_argument, std::move(what), "", std::move(hint)}; }
double soft(double x) { return x = std::clamp(x, 0.0, 1.0), x * x * (3 - 2 * x); }
double soft(double from, double to, double x) { return soft((x - from) / (to - from)); }
double mix(double a, double b, double t) { return a + (b - a) * t; }
double eighth(double v) { return std::round(v * 8) / 8 + 0.0; }

double hash(int x, int y, unsigned seed) {
    std::uint32_t h = seed * 374761393u + static_cast<std::uint32_t>(x) * 668265263u + static_cast<std::uint32_t>(y) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return h / 4294967295.0;
}
double noise(double x, double y, unsigned seed) { // from 0 to 1
    const double fx = std::floor(x), fy = std::floor(y), u = soft(x - fx), v = soft(y - fy);
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    return mix(mix(hash(ix, iy, seed), hash(ix + 1, iy, seed), u), mix(hash(ix, iy + 1, seed), hash(ix + 1, iy + 1, seed), u), v);
}
double layers(double x, double y, unsigned seed, int count, double keep) {
    double sum = 0, size = 1, all = 0;
    for (int i = 0; i < count; ++i) sum += noise(x, y, seed + static_cast<unsigned>(i) * 101) * size, all += size, size *= keep, x *= 2.03, y *= 2.03;
    return sum / all;
}
double ridges(double x, double y, unsigned seed, int count, double keep) {
    double sum = 0, size = 1, all = 0;
    for (int i = 0; i < count; ++i) {
        const double r = 1 - std::abs(noise(x, y, seed + static_cast<unsigned>(i) * 101) * 2 - 1);
        sum += r * r * size, all += size, size *= keep, x *= 2.03, y *= 2.03;
    }
    return sum / all;
}

struct Grid {
    int nx = 0, ny = 0;
    std::vector<double> z;
    double& at(int x, int y) { return z[static_cast<std::size_t>(y) * static_cast<std::size_t>(nx) + static_cast<std::size_t>(x)]; }
    double at(int x, int y) const { return z[static_cast<std::size_t>(y) * static_cast<std::size_t>(nx) + static_cast<std::size_t>(x)]; }
    double sample(double x, double y) const {
        x = std::clamp(x, 0.0, nx - 1.001), y = std::clamp(y, 0.0, ny - 1.001);
        const int ix = static_cast<int>(x), iy = static_cast<int>(y);
        const double u = x - ix, v = y - iy;
        return mix(mix(at(ix, iy), at(ix + 1, iy), u), mix(at(ix, iy + 1), at(ix + 1, iy + 1), u), v);
    }
};

// Drops of rain run down, take soil along where they are fast and leave it
// where they slow down. All in cells, with heights in cells too.
void rain(Grid& g, double strength, unsigned seed) {
    std::mt19937 engine(seed * 31 + 7);
    const auto any = [&] { return engine() / 4294967295.0; };
    const int drops = static_cast<int>(g.nx * g.ny * 1.2 * strength);
    for (int i = 0; i < drops; ++i) {
        double x = any() * (g.nx - 2), y = any() * (g.ny - 2), dx = 0, dy = 0, speed = 1, water = 1, soil = 0;
        for (int step = 0; step < 48; ++step) {
            const int ix = static_cast<int>(x), iy = static_cast<int>(y);
            const double u = x - ix, v = y - iy;
            const double a = g.at(ix, iy), b = g.at(ix + 1, iy), c = g.at(ix, iy + 1), d = g.at(ix + 1, iy + 1);
            const double sx = mix(b - a, d - c, v), sy = mix(c - a, d - b, u), here = mix(mix(a, b, u), mix(c, d, u), v);
            dx = dx * 0.1 - sx * 0.9, dy = dy * 0.1 - sy * 0.9;
            const double far = std::hypot(dx, dy);
            if (far < 1e-6) break;
            dx /= far, dy /= far;
            const double x2 = x + dx, y2 = y + dy;
            if (x2 < 0 || y2 < 0 || x2 >= g.nx - 1.001 || y2 >= g.ny - 1.001) break;
            const double fall = g.sample(x2, y2) - here;
            const double carry = std::max(-fall, 0.01) * speed * water * 4;
            double change = 0; // of the ground
            if (soil > carry || fall > 0) change = fall > 0 ? std::min(fall, soil) : (soil - carry) * 0.3;
            else change = -std::min((carry - soil) * 0.25, -fall);
            soil -= change;
            g.at(ix, iy) += change * (1 - u) * (1 - v), g.at(ix + 1, iy) += change * u * (1 - v);
            g.at(ix, iy + 1) += change * (1 - u) * v, g.at(ix + 1, iy + 1) += change * u * v;
            speed = std::sqrt(std::max(0.0, speed * speed - fall * 4)), water *= 0.97;
            x = x2, y = y2;
        }
    }
    // Stones roll off what is too steep, which also takes out single spikes.
    for (int round = 0; round < 3; ++round) {
        const Grid old = g;
        for (int y = 1; y + 1 < g.ny; ++y) {
            for (int x = 1; x + 1 < g.nx; ++x) {
                const double around = (old.at(x - 1, y) + old.at(x + 1, y) + old.at(x, y - 1) + old.at(x, y + 1)) / 4, over = old.at(x, y) - around;
                if (std::abs(over) > 0.25) g.at(x, y) -= (over - std::copysign(0.25, over)) * 0.6;
            }
        }
    }
}

// The way swings from side to side, and ends in the middle of both ends.
struct Route {
    double swing, turn, half;
    unsigned seed;
    double y(double x) const { // x from -1 to 1, gives units
        return swing * (noise(x * 2.2 + 40, 0.5, seed + 900) * 2 - 1) * soft(1.0, 0.55, std::abs(x)) + turn * std::sin(x * std::numbers::pi) * 0.5;
    }
};
Route route_of(const LandSpec& s) {
    return {s.depth * 0.22, s.depth * 0.18 * (hash(3, 5, s.seed) * 2 - 1), s.width / 2, s.seed};
}
constexpr double base_at = 0.63;     // of the way from the middle to the end
constexpr double base_size = 0.055;  // of the width

} // namespace

const char* to_string(LandKind kind) {
    switch (kind) {
    case LandKind::hills: return "Hills";
    case LandKind::valley: return "Valley";
    case LandKind::mountains: return "Mountains";
    case LandKind::dunes: return "Dunes";
    case LandKind::coast: return "Coast";
    case LandKind::islands: return "Islands";
    }
    return "";
}

double HeightPicture::at(double x, double y) const {
    if (width < 1 || height < 1 || values.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) return 0;
    x = std::clamp(x, 0.0, 1.0) * (width - 1), y = std::clamp(y, 0.0, 1.0) * (height - 1);
    const int ix = std::min(static_cast<int>(x), std::max(width - 2, 0)), iy = std::min(static_cast<int>(y), std::max(height - 2, 0));
    const auto v = [&](int a, int b) { return static_cast<double>(values[static_cast<std::size_t>(std::min(b, height - 1)) * static_cast<std::size_t>(width) + static_cast<std::size_t>(std::min(a, width - 1))]); };
    return mix(mix(v(ix, iy), v(ix + 1, iy), x - ix), mix(v(ix, iy + 1), v(ix + 1, iy + 1), x - ix), y - iy);
}

std::vector<double> land_heights(const LandSpec& s, int columns, int rows) {
    Grid g{columns, rows, std::vector<double>(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows))};
    const double cell_x = s.width / (columns - 1), cell_y = s.depth / (rows - 1), size = 3200; // of the largest hills
    const double keep = 0.32 + 0.28 * std::clamp(s.detail, 0.0, 1.0);
    const bool from_picture = !s.picture.values.empty();
    const Route route = route_of(s);
    for (int j = 0; j < rows; ++j) {
        for (int i = 0; i < columns; ++i) {
            const double px = i * cell_x - s.width / 2, py = j * cell_y - s.depth / 2, nx = px / size, ny = py / size;
            const double across = py / (s.depth / 2), along = px / (s.width / 2);
            double h = 0;
            if (from_picture) {
                // Pictures have only 256 steps, so each point takes the average of its surroundings.
                double sum = 0;
                for (int b = -2; b <= 2; ++b) for (int a = -2; a <= 2; ++a) sum += s.picture.at((i + a * 0.4) / (columns - 1.0), 1 - (j + b * 0.4) / (rows - 1.0));
                h = sum / 25;
            } else {
                const double bend = layers(nx * 1.3 + 9, ny * 1.3, s.seed + 50, 3, 0.5) - 0.5;
                switch (s.kind) {
                case LandKind::hills: h = layers(nx + bend * 0.6, ny - bend * 0.6, s.seed, 5, keep); h = soft(0.2, 0.85, h); break;
                case LandKind::valley: {
                    const double away = std::abs(across - route.y(std::clamp(along, -1.0, 1.0)) / (s.depth / 2) * 0.8);
                    h = soft(0.08, 0.75, away) * 0.75 + layers(nx, ny, s.seed, 5, keep) * 0.3 * soft(0.05, 0.4, away);
                    break;
                }
                case LandKind::mountains: h = ridges(nx * 0.9 + bend * 0.5, ny * 0.9 + bend * 0.5, s.seed, 5, keep * 0.9); h = std::pow(h, 1.25); break;
                case LandKind::dunes: {
                    const double wave = nx * 2.4 + bend * 2.5 + layers(nx * 0.7, ny * 0.7, s.seed, 2, 0.5) * 2, f = wave - std::floor(wave);
                    h = (f < 0.72 ? soft(f / 0.72) : soft((1 - f) / 0.28)) * (0.35 + 0.5 * layers(nx, ny, s.seed + 9, 3, 0.5)) + layers(nx * 0.8, ny * 0.8, s.seed, 3, keep) * 0.3;
                    break;
                }
                case LandKind::coast: h = soft(-0.75, 0.5, across + bend * 0.7) * 0.7 + layers(nx, ny, s.seed, 5, keep) * 0.35 * soft(-0.45, 0.3, across + bend * 0.7); break;
                case LandKind::islands: h = soft(0.42, 0.72, layers(nx * 1.25 + bend * 0.5, ny * 1.25, s.seed, 5, keep)); break;
                }
            }
            g.at(i, j) = h * s.relief / std::max(cell_x, 1.0);
        }
    }
    if (s.weather > 0 && !from_picture) rain(g, std::clamp(s.weather, 0.0, 1.0), s.seed);
    for (double& z : g.z) z *= std::max(cell_x, 1.0);

    double way_top = 0; // the edges must be higher than where players walk
    // The way and the bases lie where the ground is on average, so that they fit in.
    if (s.way) {
        const auto ground = [&](double x, double y) { return g.sample((x + s.width / 2) / cell_x, (y + s.depth / 2) / cell_y); };
        const int parts = 64;
        std::vector<double> level(parts + 1);
        const auto spot = [&](int k) { return mix(-base_at, base_at, k / static_cast<double>(parts)); };
        for (int k = 0; k <= parts; ++k) level[static_cast<std::size_t>(k)] = ground(spot(k) * s.width / 2, route.y(spot(k)));
        for (int round = 0; round < 60; ++round) {
            for (int k = 1; k < parts; ++k) level[static_cast<std::size_t>(k)] = (level[static_cast<std::size_t>(k) - 1] + level[static_cast<std::size_t>(k) + 1] + level[static_cast<std::size_t>(k)]) / 3;
        }
        if (s.kind == LandKind::islands || s.kind == LandKind::coast || (!s.water.empty() && s.kind != LandKind::valley)) for (double& l : level) l = std::max(l, s.relief * 0.3);
        else if (!s.water.empty()) for (double& l : level) l = std::max(l, s.relief * 0.16);
        way_top = *std::max_element(level.begin(), level.end());
        const Grid before = g;
        for (int j = 0; j < rows; ++j) {
            for (int i = 0; i < columns; ++i) {
                const double x = i * cell_x - s.width / 2, y = j * cell_y - s.depth / 2;
                double best = 1e30, z = 0;
                for (int k = 0; k < parts; ++k) {
                    const Vec3 a{spot(k) * s.width / 2, route.y(spot(k)), 0}, b{spot(k + 1) * s.width / 2, route.y(spot(k + 1)), 0};
                    const double t = std::clamp(((x - a.x) * (b.x - a.x) + (y - a.y) * (b.y - a.y)) / std::max(1e-9, dot(b - a, b - a)), 0.0, 1.0);
                    const double d = std::hypot(x - mix(a.x, b.x, t), y - mix(a.y, b.y, t));
                    if (d < best) best = d, z = mix(level[static_cast<std::size_t>(k)], level[static_cast<std::size_t>(k) + 1], t);
                }
                double w = 1 - soft(s.way_width * 0.55, s.way_width * 0.55 + std::max(s.way_width * 1.5, 3 * cell_x), best);
                for (const int end : {-1, 1}) {
                    const double r = std::hypot(x - end * base_at * s.width / 2, y - route.y(end * base_at)), big = s.width * base_size;
                    const double e = 1 - soft(big + cell_x * 1.5, big * 2 + 4 * cell_x, r);
                    if (e > 0 && e >= w) w = e, z = level[end < 0 ? 0 : static_cast<std::size_t>(parts)];
                }
                g.at(i, j) = mix(before.at(i, j), z, w);
            }
        }
    }
    if (s.closed) {
        const double wall = std::max(640.0, s.relief * 0.6 + 384) + way_top, reach = std::clamp(std::min(s.width, s.depth) * 0.07, 3 * cell_x, 1400.0);
        for (int j = 0; j < rows; ++j) {
            for (int i = 0; i < columns; ++i) {
                const double x = i * cell_x, y = j * cell_y, edge = std::min({x, y, s.width - x, s.depth - y});
                const double bumps = layers(x / 700, y / 700, s.seed + 300, 3, 0.5);
                const double t = 1 - std::clamp(edge / (reach * (0.75 + bumps * 0.5)), 0.0, 1.0);
                if (t <= 0) continue;
                // Straight and not soft, so that no part of it can be climbed.
                g.at(i, j) = std::max(g.at(i, j), mix(g.at(i, j), g.at(i, j) * 0.5 + wall * (0.8 + bumps * 0.4), std::pow(t, 0.8)));
            }
        }
    }
    return std::move(g.z);
}

Result<LandResult> make_landscape(MapDocument& document, MapEdit& edit, const LandSpec& s) {
    if (s.ground.empty()) return wrong("the landscape needs a texture for the ground.", "Choose one first.");
    if (!(s.spacing >= 16) || !(s.width >= 1024) || !(s.depth >= 1024) || s.width > 32768 || s.depth > 32768 || !is_finite(s.middle)) return wrong("this size does not work.", "Choose between 1024 and 32768 units.");
    // Whole tiles of the ground, so its points are where the heights are.
    const auto cells = [&](double size) { return std::max(8.0, std::round(size / s.spacing / 2) * 2); };
    LandSpec spec = s;
    spec.width = cells(s.width) * s.spacing, spec.depth = cells(s.depth) * s.spacing;
    const int columns = static_cast<int>(cells(s.width)) + 1, rows = static_cast<int>(cells(s.depth)) + 1;
    if (static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows) > max_terrain_points) return Error{ErrorCode::too_large, "the landscape would have too many points.", "", "Choose a smaller size, or a larger distance between the points."};
    const double x0 = std::round((s.middle.x - spec.width / 2) / 8) * 8, y0 = std::round((s.middle.y - spec.depth / 2) / 8) * 8;
    Grid g{columns, rows, land_heights(spec, columns, rows)};
    const Route route = route_of(spec);
    const auto grid_at = [&](double x, double y) { return g.sample((x - x0) / s.spacing, (y - y0) / s.spacing); };
    const Vec3 middle{x0 + spec.width / 2, y0 + spec.depth / 2, 0};
    // Everything moves so that the first base is at the wanted height.
    const double down = spec.way ? grid_at(middle.x - base_at * spec.width / 2, middle.y + route.y(-base_at)) : *std::min_element(g.z.begin(), g.z.end());
    for (double& z : g.z) z = eighth(z - down + s.middle.z);
    const auto [low, high] = std::minmax_element(g.z.begin(), g.z.end());
    const double lowest = *low, highest = *high;

    LandResult out;
    TerrainSpec t;
    t.x0 = x0, t.y0 = y0, t.x1 = x0 + spec.width, t.y1 = y0 + spec.depth, t.spacing = s.spacing, t.texture = s.ground;
    t.z = std::floor((lowest + terrain_depth - 64) / 8) * 8; // the hidden floor stays 64 below the lowest place
    t.sky = s.sky, t.sky_height = std::ceil((highest - t.z + 1024) / 64) * 64;
    auto made = add_terrain(document, edit, t);
    if (!made) return made.error();
    out.objects = std::move(*made);

    const double band = spec.relief;
    const double sea = s.middle.z - down + (s.kind == LandKind::valley ? 0.075 : s.kind == LandKind::islands || s.kind == LandKind::coast ? 0.2 : 0.14) * band;
    const auto slope = [&](double x, double y) {
        const double e = s.spacing * 0.75;
        return std::atan(std::hypot(grid_at(x + e, y) - grid_at(x - e, y), grid_at(x, y + e) - grid_at(x, y - e)) / (2 * e)) * 180 / std::numbers::pi;
    };
    const auto off_way = [&](double x, double y) { // units to the edge of the way or a base. Below 0 on it
        const double along = (x - middle.x) / (spec.width / 2);
        double d = std::abs(along) <= base_at ? std::abs(y - middle.y - route.y(along)) * 0.85 - spec.way_width / 2 : 1e9;
        for (const int end : {-1, 1}) d = std::min(d, std::hypot(x - middle.x - end * base_at * spec.width / 2, y - middle.y - route.y(end * base_at)) - spec.width * base_size);
        return d;
    };
    const bool wet = !s.water.empty() && lowest < sea - 8;
    std::vector<ObjectId> patches;
    for (const PrimitivePtr& p : document.content().entities[document.locate(out.objects[0]).entity].primitives) if (p && p->patch()) patches.push_back(p->id);
    if (auto st = edit.change(patches, [&](Primitive& p) -> Status {
            auto* patch = std::get_if<Patch>(&p.data);
            if (!patch) return {};
            for (PatchPoint& q : patch->points) q.position.z = eighth(grid_at(q.position.x, q.position.y));
            // Later ones go over earlier ones.
            if (!s.high.empty()) paint_blend(*patch, [&](Vec3 q) { return q.z > s.middle.z - down + band * (0.78 + 0.12 * noise(q.x / 500, q.y / 500, s.seed + 70)); }, s.high);
            if (!s.low.empty()) paint_blend(*patch, [&](Vec3 q) { return wet ? q.z < sea + 20 + 24 * noise(q.x / 300, q.y / 300, s.seed + 71) : q.z < s.middle.z - down + band * 0.12; }, s.low);
            if (!s.path.empty() && s.way) paint_blend(*patch, [&](Vec3 q) { return off_way(q.x, q.y) < (noise(q.x / 180, q.y / 180, s.seed + 72) - 0.6) * 90; }, s.path);
            if (!s.steep.empty()) paint_blend(*patch, [&](Vec3 q) { return slope(q.x, q.y) > s.steep_from + 6 * (noise(q.x / 260, q.y / 260, s.seed + 73) - 0.5); }, s.steep);
            p.raw = {};
            return {};
        }); !st) return st.error();

    if (wet) {
        const ShaderId water = edit.shader(s.water);
        Brush pool = make_box({t.x0, t.y0, std::floor(lowest) - 8}, {t.x1, t.y1, std::round(sea)}, water, document.content().brush_format);
        for (Face& f : pool.faces) f.flags[0] |= contents_detail;
        const auto id = edit.add_primitive(document.content().entities[0].id, std::move(pool));
        if (!id) return id.error();
        out.objects.push_back(*id);
        out.wet = true, out.water_level = std::round(sea);
    }
    const GroundHeight surface(document.content()); // between the points it is curved
    for (int i = 0; i < 2; ++i) {
        const double x = middle.x + (i ? 1 : -1) * base_at * spec.width / 2, y = middle.y + route.y(i ? base_at : -base_at);
        out.bases[static_cast<std::size_t>(i)] = {std::round(x / 8) * 8, std::round(y / 8) * 8, std::ceil(surface.at(x, y).value_or(grid_at(x, y)))};
    }

    // ---- Plants. Forests stand together, and the way stays free.
    if (s.growth > 0 && !s.plants.empty()) {
        std::mt19937 engine(s.seed * 97 + 5);
        const auto any = [&] { return engine() / 4294967295.0; };
        struct Other { double x, y, space; };
        std::vector<Other> others;
        const std::size_t wanted = std::min<std::size_t>(max_land_plants, static_cast<std::size_t>(spec.width * spec.depth / (520.0 * 520.0) * s.growth * 2.2));
        for (std::size_t tries = 0; tries < wanted * 30 && others.size() < wanted; ++tries) {
            const double x = x0 + any() * spec.width, y = y0 + any() * spec.depth, pick = any(), chance = any();
            const LandPlant& plant = s.plants[std::min(static_cast<std::size_t>(pick * static_cast<double>(s.plants.size())), s.plants.size() - 1)];
            const double edge = std::min({x - x0, y - y0, x0 + spec.width - x, y0 + spec.depth - y});
            const double z = surface.at(x, y).value_or(grid_at(x, y)), steep = slope(x, y), wood = layers(x / 1500, y / 1500, s.seed + 400, 3, 0.5);
            if (edge < 96 || (s.way && off_way(x, y) < 48) || (wet && z < sea + 6)) continue;
            double likely = 0;
            switch (plant.place) {
            case LandPlant::Place::forest: likely = steep < 30 ? soft(0.42, 0.62, wood) : 0; break;
            case LandPlant::Place::meadow: likely = steep < 26 ? 0.25 + 0.5 * soft(0.6, 0.4, wood) : 0; break;
            case LandPlant::Place::rocky: likely = steep < 42 ? 0.06 + 0.5 * soft(16, 34, steep) : 0; break;
            case LandPlant::Place::shore: likely = wet && z < sea + 60 && steep < 26 ? 1 : 0; break;
            }
            if (chance > likely) continue;
            if (std::any_of(others.begin(), others.end(), [&](const Other& o) { return std::hypot(o.x - x, o.y - y) < std::min(o.space, plant.space) * 0.9; })) continue;
            const auto id = edit.add_entity("misc_model");
            if (!id) return id.error();
            char origin[96], angle[16], scale[16];
            std::snprintf(origin, sizeof origin, "%.10g %.10g %.10g", std::round(x) + 0.0, std::round(y) + 0.0, std::round(z) - 2 + 0.0);
            std::snprintf(angle, sizeof angle, "%d", static_cast<int>(any() * 360));
            std::snprintf(scale, sizeof scale, "%.3g", 0.8 + any() * 0.5);
            for (const auto& [key, value] : {std::pair<const char*, std::string>{"origin", origin}, {"angle", angle}, {"modelscale", scale}, {model_solid_key, "shape"}, {"model", plant.model}}) {
                if (auto st = edit.set_key(*id, key, value); !st) return st.error();
            }
            others.push_back({x, y, plant.space});
            out.objects.push_back(*id);
        }
        out.plants = others.size();
    }
    return out;
}

Status fit_ground(MapDocument& document, MapEdit& edit, std::span<const ObjectId> objects, double edge) {
    const Aabb box = bounds_of(document, objects);
    if (box.empty()) return wrong("there is nothing that the ground could fit.", "Select a building first.");
    for (const ObjectId id : objects) {
        const auto at = document.locate(id);
        if (at.found() && is_terrain(document.content().entities[at.entity])) return wrong("the ground itself is selected.", "Select the building that stands on it.");
    }
    std::vector<ObjectId> patches;
    double spacing = 0;
    const double level = eighth(box.min.z);
    for (const Entity& e : document.content().entities) {
        if (!is_terrain(e)) continue;
        for (const PrimitivePtr& p : e.primitives) {
            const Patch* patch = p ? p->patch() : nullptr;
            if (!patch || patch->width < 3 || patch->height < 3) continue;
            Aabb area;
            for (const PatchPoint& q : patch->points) area.add(q.position);
            spacing = std::max(spacing, std::max(area.size().x / (patch->width - 1), area.size().y / (patch->height - 1)));
            const double more = std::max(edge, 16.0) + spacing * 2;
            if (area.max.x >= box.min.x - more && area.min.x <= box.max.x + more && area.max.y >= box.min.y - more && area.min.y <= box.max.y + more) patches.push_back(p->id);
        }
    }
    if (patches.empty()) return wrong("there is no ground below it.", "Make some in the Ground window first.");
    // The ground is curved between its points, so two more rows are level. Otherwise it would bend inside of the walls.
    const double rim = spacing * 2;
    return edit.change(patches, [&](Primitive& p) -> Status {
        auto* patch = std::get_if<Patch>(&p.data);
        for (PatchPoint& q : patch->points) {
            const double dx = std::max({box.min.x - rim - q.position.x, 0.0, q.position.x - box.max.x - rim}), dy = std::max({box.min.y - rim - q.position.y, 0.0, q.position.y - box.max.y - rim});
            const double w = 1 - soft(std::hypot(dx, dy) / std::max(edge, 16.0));
            if (w > 0) q.position.z = eighth(mix(q.position.z, level, w));
        }
        p.raw = {};
        return {};
    });
}

Result<HeightPicture> ground_picture(const MapContent& map, int longest_side, double& lowest, double& highest) {
    const GroundHeight ground(map);
    Aabb area;
    for (const Entity& e : map.entities) {
        if (!is_terrain(e)) continue;
        for (const PrimitivePtr& p : e.primitives) if (p && p->patch()) for (const PatchPoint& q : p->patch()->points) area.add(q.position);
    }
    if (ground.empty() || area.empty()) return wrong("the map has no ground.", "Make some in the Ground window first.");
    HeightPicture out;
    const Vec3 size = area.size();
    const double longest = std::max({size.x, size.y, 1.0});
    longest_side = std::clamp(longest_side, 2, 2048);
    out.width = std::max(2, static_cast<int>(std::round(size.x / longest * longest_side))), out.height = std::max(2, static_cast<int>(std::round(size.y / longest * longest_side)));
    lowest = area.min.z, highest = area.max.z;
    out.values.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height));
    for (int y = 0; y < out.height; ++y) {
        for (int x = 0; x < out.width; ++x) {
            const double px = mix(area.min.x + 0.5, area.max.x - 0.5, x / (out.width - 1.0)), py = mix(area.max.y - 0.5, area.min.y + 0.5, y / (out.height - 1.0));
            const double z = ground.at(px, py).value_or(lowest);
            out.values[static_cast<std::size_t>(y) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(x)] = static_cast<float>(highest > lowest ? (z - lowest) / (highest - lowest) : 0);
        }
    }
    return out;
}

} // namespace spline
