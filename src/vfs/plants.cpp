#include "vfs/plants.h"

#include "core/platform.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace spline {
namespace {

constexpr double pi = std::numbers::pi;
using G = Plant::Group;

#define TEMPERATE "models/mapobjects/tree_temperate_sd/"
#define DESERT "models/mapobjects/tree_desert_sd/"
#define PLANTS "models/mapobjects/plants_sd/"
constexpr const char* bark = TEMPERATE "trunk_temperate";
constexpr const char* leaves[] = {TEMPERATE "leaves_temperate1", TEMPERATE "leaves_temperate2", TEMPERATE "leaves_temperate3"};
constexpr const char* snowy_bark = "models/mapobjects/logs_sd/trunk_snow";

constexpr const char* of_oak[] = {TEMPERATE "trunk_temperate.tga", TEMPERATE "leaves_temperate1.tga"};
constexpr const char* of_beech[] = {TEMPERATE "trunk_temperate.tga", TEMPERATE "leaves_temperate2.tga"};
constexpr const char* of_ash[] = {TEMPERATE "trunk_temperate.tga", TEMPERATE "leaves_temperate3.tga"};
constexpr const char* of_palm[] = {DESERT "palm_trunk.tga", DESERT "palm_leaf1.tga"};
constexpr const char* of_fir[] = {"models/mapobjects/logs_sd/trunk_snow.tga", "models/mapobjects/trees_sd/winterbranch01.tga"};
constexpr const char* of_bare[] = {TEMPERATE "trunk_temperate.tga", PLANTS "deadbranch1.tga", PLANTS "deadbranch2.tga", PLANTS "deadbranch3.tga"};
constexpr const char* of_bush1[] = {TEMPERATE "leaves_temperate1.tga"};
constexpr const char* of_bush2[] = {TEMPERATE "leaves_temperate2.tga"};
constexpr const char* of_bush3[] = {TEMPERATE "leaves_temperate3.tga"};
constexpr const char* of_desert1[] = {PLANTS "bush_desert1.tga"};
constexpr const char* of_desert2[] = {PLANTS "bush_desert2.tga"};
constexpr const char* of_snow[] = {PLANTS "bush_snow1.tga"};
constexpr const char* of_green[] = {PLANTS "grass_green1.tga"};
constexpr const char* of_dry[] = {PLANTS "grass_dry3.tga"};
constexpr const char* of_tuft[] = {"models/foliage/grassfoliage2.tga", "models/foliage/grassfoliage3.tga"};
constexpr const char* of_reed[] = {PLANTS "catail1.tga", PLANTS "catail2.tga"};
constexpr const char* of_rock[] = {"textures/temperate_sd/rock_grayvar.tga"};
constexpr const char* of_white[] = {"textures/snow_sd/bigrock_rounded_faint.tga"};
constexpr const char* of_log[] = {TEMPERATE "trunk_temperate.tga"};

constexpr Plant all[] = {
    {"oak_1", "Oak", G::trees, 200, of_oak},
    {"oak_2", "Large oak", G::trees, 280, of_oak},
    {"beech_1", "Beech", G::trees, 190, of_beech},
    {"beech_2", "Tall beech", G::trees, 200, of_beech},
    {"ash_1", "Ash", G::trees, 190, of_ash},
    {"young_tree", "Young tree", G::trees, 110, of_beech},
    {"palm_1", "Palm", G::dry, 170, of_palm},
    {"palm_2", "Leaning palm", G::dry, 190, of_palm},
    {"palm_3", "Small palm", G::dry, 130, of_palm},
    {"desert_bush_1", "Desert bush", G::dry, 100, of_desert1},
    {"desert_bush_2", "Tall desert bush", G::dry, 90, of_desert2},
    {"dry_grass", "Dry grass", G::dry, 50, of_dry},
    {"fir_1", "Snowy fir", G::snow, 170, of_fir},
    {"fir_2", "Tall snowy fir", G::snow, 200, of_fir},
    {"snow_bush", "Snowy bush", G::snow, 110, of_snow},
    {"dead_tree_1", "Bare tree", G::snow, 150, of_bare},
    {"dead_tree_2", "Bare tree, crooked", G::snow, 150, of_bare},
    {"dead_tree_3", "Large bare tree", G::snow, 180, of_bare},
    {"bush_1", "Bush", G::bushes, 90, of_bush1},
    {"bush_2", "Thick bush", G::bushes, 90, of_bush2},
    {"bush_3", "Low bush", G::bushes, 80, of_bush3},
    {"hedge", "Hedge", G::bushes, 130, of_bush2},
    {"grass_1", "Tall grass", G::grass, 50, of_green},
    {"grass_2", "Grass tufts", G::grass, 60, of_tuft},
    {"reeds", "Reeds", G::grass, 60, of_reed},
    {"rock_1", "Stone", G::rocks, 90, of_rock},
    {"rock_2", "Rock", G::rocks, 170, of_rock},
    {"rock_3", "Boulder", G::rocks, 300, of_rock},
    {"rock_flat", "Flat rock", G::rocks, 200, of_rock},
    {"snow_rock_1", "Snowy stone", G::snow, 90, of_white},
    {"snow_rock_2", "Snowy boulder", G::snow, 260, of_white},
    {"log", "Fallen trunk", G::rocks, 160, of_log},
};

// The same numbers with every compiler.
struct Dice {
    std::uint64_t state;
    double next() { // from 0 to 1
        std::uint64_t z = state += 0x9e3779b97f4a7c15ull;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ z >> 27) * 0x94d049bb133111ebull;
        return static_cast<double>((z ^ z >> 31) >> 11) * 0x1p-53;
    }
    double range(double low, double high) { return low + (high - low) * next(); }
};

struct Builder {
    Model model;
    std::map<std::string, std::size_t> by_shader;

    Model::Surface& surface(const std::string& shader) {
        const auto [it, fresh] = by_shader.try_emplace(shader, model.surfaces.size());
        if (fresh) {
            model.surfaces.emplace_back();
            model.surfaces.back().shader = shader;
            model.surfaces.back().name = "part" + std::to_string(it->second + 1);
        }
        return model.surfaces[it->second];
    }
    std::uint32_t point(Model::Surface& s, Vec3 p, Vec3 n, double u, double v) {
        const Vec3 m = normalized(n);
        s.vertices.push_back({{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}, {static_cast<float>(m.x), static_cast<float>(m.y), static_cast<float>(m.z)}, {static_cast<float>(u), static_cast<float>(v)}});
        model.bounds.add(p);
        return static_cast<std::uint32_t>(s.vertices.size() - 1);
    }
    // A picture that stands on the middle of its lower side. Its light comes from
    // the direction `out`, so that a crown looks round and not like many boards.
    void card(const std::string& shader, Vec3 foot, Vec3 up, Vec3 side, double width, double height, Vec3 out, bool mirrored = false) {
        Model::Surface& s = surface(shader);
        const Vec3 w = normalized(side) * (width / 2), h = normalized(up) * height;
        const double l = mirrored ? 1 : 0, r = 1 - l;
        const std::uint32_t a = point(s, foot - w, out, l, 1), b = point(s, foot + w, out, r, 1), c = point(s, foot + w + h, out + Vec3{0, 0, 0.6}, r, 0), d = point(s, foot - w + h, out + Vec3{0, 0, 0.6}, l, 0);
        s.indices.insert(s.indices.end(), {a, b, c, a, c, d});
    }
    // Round, thinner towards its end.
    void tube(const std::string& shader, const std::vector<Vec3>& way, double from, double to, int sides, double around, double along, bool closed = false) {
        Model::Surface& s = surface(shader);
        std::vector<std::uint32_t> before;
        double v = 0;
        for (std::size_t i = 0; i < way.size(); ++i) {
            const Vec3 d = normalized(way[std::min(i + 1, way.size() - 1)] - way[i ? i - 1 : 0]);
            const Vec3 x = normalized(cross(std::abs(d.x) < 0.8 ? Vec3{1, 0, 0} : Vec3{0, 1, 0}, d)), y = cross(d, x);
            const double r = from + (to - from) * static_cast<double>(i) / static_cast<double>(way.size() - 1);
            if (i) v += length(way[i] - way[i - 1]) / along;
            std::vector<std::uint32_t> ring;
            for (int k = 0; k <= sides; ++k) {
                const double a = k * 2 * pi / sides;
                const Vec3 n = x * std::cos(a) + y * std::sin(a);
                ring.push_back(point(s, way[i] + n * r, n, around * k / sides, v));
            }
            for (std::size_t k = 0; i && k < static_cast<std::size_t>(sides); ++k) s.indices.insert(s.indices.end(), {before[k], before[k + 1], ring[k + 1], before[k], ring[k + 1], ring[k]});
            if (closed && (i == 0 || i + 1 == way.size())) {
                const Vec3 n = i ? d : d * -1.0;
                const std::uint32_t middle = point(s, way[i], n, 0.5, 0.5);
                std::vector<std::uint32_t> rim;
                for (int k = 0; k <= sides; ++k) {
                    const double a = k * 2 * pi / sides;
                    rim.push_back(point(s, way[i] + (x * std::cos(a) + y * std::sin(a)) * r, n, 0.5 + std::cos(a) * 0.2, 0.5 + std::sin(a) * 0.2));
                }
                for (std::size_t k = 0; k < static_cast<std::size_t>(sides); ++k) {
                    if (i) s.indices.insert(s.indices.end(), {middle, rim[k], rim[k + 1]});
                    else s.indices.insert(s.indices.end(), {middle, rim[k + 1], rim[k]});
                }
            }
            before = std::move(ring);
        }
    }
};

Vec3 round_of(double angle) { return {std::cos(angle), std::sin(angle), 0}; }

// Trunk, branches, and a crown of pictures with leaves.
void leafy(Builder& b, Dice& dice, const char* leaf, double height, double trunk, double crown, int clusters, double first) {
    std::vector<Vec3> way{{0, 0, -12}};
    const Vec3 lean = round_of(dice.range(0, 2 * pi)) * (height * 0.04);
    const double top = height * 0.72;
    for (int i = 1; i <= 5; ++i) {
        const double t = i / 5.0;
        way.push_back(lean * (t * t) + Vec3{dice.range(-1, 1) * trunk * 0.4, dice.range(-1, 1) * trunk * 0.4, top * t});
    }
    b.tube(bark, way, trunk, trunk * 0.35, 8, 2, 128);
    const auto on_trunk = [&](double t) {
        const double f = std::clamp(t, 0.0, 0.999) * 5;
        const auto i = static_cast<std::size_t>(f);
        return way[i] + (way[i + 1] - way[i]) * (f - static_cast<double>(i));
    };
    const double low = height * first, middle = (low + height) / 2, half = (height - low) / 2;
    const Vec3 heart = lean + Vec3{0, 0, middle};
    for (int i = 0; i < 6; ++i) {
        const double turn = i * 2 * pi / 6 + dice.range(-0.4, 0.4), t = 0.5 + 0.08 * i;
        const Vec3 from = on_trunk(t), to = Vec3{heart.x, heart.y, 0} + round_of(turn) * (crown * dice.range(0.55, 0.8)) + Vec3{0, 0, from.z + half * dice.range(0.3, 0.7)};
        b.tube(bark, {from, (from + to) * 0.5 + Vec3{0, 0, half * 0.08}, to}, trunk * 0.3, trunk * 0.08, 5, 1, 96);
    }
    // Spread evenly over the crown, each growing outward.
    for (int i = 0; i < clusters; ++i) {
        const double z = 1 - 2 * (i + 0.5) / clusters, turn = i * 2.399963 + dice.range(-0.3, 0.3), flat = std::sqrt(std::max(0.0, 1 - z * z));
        const Vec3 out{std::cos(turn) * flat, std::sin(turn) * flat, z};
        const double size = crown * dice.range(0.8, 1.05);
        const Vec3 up = normalized(out + Vec3{0, 0, 0.55}), side = normalized(cross(up, Vec3{std::sin(turn * 3), std::cos(turn * 3), 0.3}));
        const Vec3 foot = heart + Vec3{out.x * crown * 0.3, out.y * crown * 0.3, out.z * half * 0.42 - half * 0.1};
        b.card(leaf, foot, up, side, size, size, out, i % 2 == 1);
        b.card(leaf, foot, up, cross(up, side), size, size, out, i % 2 == 0);
    }
}

void palm(Builder& b, Dice& dice, double height, double lean, int count, double leaf) {
    std::vector<Vec3> way{{0, 0, -12}};
    for (int i = 1; i <= 6; ++i) {
        const double t = i / 6.0;
        way.push_back({lean * t * t, 0, height * t});
    }
    b.tube(DESERT "palm_trunk", way, 9, 6, 8, 1, 192);
    Model::Surface& s = b.surface(DESERT "palm_leaf1");
    const Vec3 top = way.back() - Vec3{0, 0, 3};
    for (int i = 0; i < count; ++i) {
        // Rises, bends over and hangs. The picture has its stem on the right.
        const double turn = i * 2 * pi / count + dice.range(-0.2, 0.2), rise = i % 2 ? dice.range(0.5, 0.8) : dice.range(0.1, 0.35), long_ = leaf * dice.range(0.85, 1.1);
        const Vec3 out = round_of(turn), side{-out.y, out.x, 0};
        std::uint32_t last[3] = {};
        for (int k = 0; k <= 4; ++k) {
            const double t = k / 4.0, w = leaf * 0.24;
            const Vec3 p = top + out * (long_ * t * (1 - 0.18 * t)) + Vec3{0, 0, long_ * (rise * t - (rise + 0.55) * t * t)};
            const Vec3 n = normalized(out * (0.6 * t) + Vec3{0, 0, 1});
            const std::uint32_t now[3] = {b.point(s, p - side * w - Vec3{0, 0, w * 0.45}, n - side * 0.4, 1 - t, 1), b.point(s, p, n, 1 - t, 0.5), b.point(s, p + side * w - Vec3{0, 0, w * 0.45}, n + side * 0.4, 1 - t, 0)};
            for (int j = 0; k && j < 2; ++j) s.indices.insert(s.indices.end(), {last[j], now[j], now[j + 1], last[j], now[j + 1], last[j + 1]});
            std::copy(now, now + 3, last);
        }
    }
}

void fir(Builder& b, Dice& dice, double height, double width) {
    b.tube(snowy_bark, {{0, 0, -12}, {0, 0, height * 0.5}, {0, 0, height * 0.97}}, height * 0.028, 1, 7, 1, 128);
    const int layers = static_cast<int>(height / 26);
    Model::Surface& s = b.surface("models/mapobjects/trees_sd/winterbranch01");
    for (int i = 0; i < layers; ++i) {
        const double t = static_cast<double>(i) / layers, z = height * (0.14 + 0.82 * t), reach = width * (1 - t * 0.86);
        const int branches = t < 0.6 ? 7 : 5;
        for (int k = 0; k < branches; ++k) {
            const double turn = (k + i * 0.5) * 2 * pi / branches + dice.range(-0.15, 0.15), w = reach * 0.42;
            const Vec3 out = round_of(turn), side{-out.y, out.x, 0};
            const Vec3 from{0, 0, z}, to = from + out * (reach * dice.range(0.9, 1.1)) - Vec3{0, 0, reach * (0.32 - 0.2 * t)};
            const Vec3 droop{0, 0, w * 0.5}, n = out * 0.7 + Vec3{0, 0, 1};
            const std::uint32_t p[6] = {b.point(s, from - side * w - droop, n - side * 0.4, 0, 1), b.point(s, from, n, 0, 0.5), b.point(s, from + side * w - droop, n + side * 0.4, 0, 0),
                                        b.point(s, to - side * w - droop, n - side * 0.4, 1, 1), b.point(s, to, n, 1, 0.5), b.point(s, to + side * w - droop, n + side * 0.4, 1, 0)};
            s.indices.insert(s.indices.end(), {p[0], p[3], p[4], p[0], p[4], p[1], p[1], p[4], p[5], p[1], p[5], p[2]});
        }
    }
}

// Pictures of the whole plant that stand across each other.
void crossed(Builder& b, Dice& dice, const std::string& shader, int cards, double width, double height, double spread, double low = -2, double tilt = 0.12) {
    for (int i = 0; i < cards; ++i) {
        const double turn = i * pi / cards + dice.range(-0.15, 0.15);
        const Vec3 side = round_of(turn), out{-side.y, side.x, 0};
        const double size = dice.range(0.88, 1.08);
        b.card(shader, round_of(dice.range(0, 2 * pi)) * (spread * std::sqrt(dice.next())) + Vec3{0, 0, low}, Vec3{0, 0, 1} + out * dice.range(-tilt, tilt), side, width * size, height * size, out * 0.3 + Vec3{0, 0, 1}, i % 2 == 1);
    }
}

void bare(Builder& b, Dice& dice, const char* picture, double size, double trunk) {
    crossed(b, dice, std::string(PLANTS) + picture, 3, size, size, 0, -4, 0);
    b.tube(bark, {{0, 0, -12}, {0, 0, size * 0.14}, {0, 0, size * 0.3}}, trunk, trunk * 0.6, 7, 1, 96);
}

void rock(Builder& b, Dice& dice, const char* shader, Vec3 size, double rough) {
    // A ball of triangles, pushed in and out by a few soft waves.
    const double g = (1 + std::sqrt(5.0)) / 2;
    std::vector<Vec3> points{{-1, g, 0}, {1, g, 0}, {-1, -g, 0}, {1, -g, 0}, {0, -1, g}, {0, 1, g}, {0, -1, -g}, {0, 1, -g}, {g, 0, -1}, {g, 0, 1}, {-g, 0, -1}, {-g, 0, 1}};
    for (Vec3& p : points) p = normalized(p);
    std::vector<std::array<std::size_t, 3>> faces{{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                                                  {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    for (int round = 0; round < 2; ++round) {
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> middles;
        const auto middle = [&](std::size_t x, std::size_t y) {
            const auto [it, fresh] = middles.try_emplace(std::minmax(x, y), points.size());
            if (fresh) points.push_back(normalized(points[x] + points[y]));
            return it->second;
        };
        std::vector<std::array<std::size_t, 3>> finer;
        for (const auto& [x, y, z] : faces) {
            const std::size_t p = middle(x, y), q = middle(y, z), r = middle(z, x);
            finer.insert(finer.end(), {{x, p, r}, {y, q, p}, {z, r, q}, {p, q, r}});
        }
        faces = std::move(finer);
    }
    // Flat sides, as if pieces had broken off.
    std::vector<std::pair<Vec3, double>> cuts;
    for (int i = 0; i < 9; ++i) cuts.push_back({normalized(Vec3{dice.range(-1, 1), dice.range(-1, 1), dice.range(-0.5, 1)}), dice.range(1 - rough, 0.98)});
    const Vec3 phase{dice.range(0, 6), dice.range(0, 6), dice.range(0, 6)};
    for (Vec3& p : points) {
        const double wave = std::sin(p.x * 3.1 + phase.x) + std::sin(p.y * 3.7 + phase.y) + std::sin(p.z * 4.3 + phase.z);
        p = p * (1 + wave * rough * 0.14);
        for (const auto& [n, d] : cuts) if (const double over = dot(p, n) - d; over > 0) p = p - n * over;
        p = {p.x * size.x, p.y * size.y, (p.z + 0.45) * size.z};
    }
    std::vector<Vec3> normals(points.size());
    for (const auto& f : faces) {
        const Vec3 n = cross(points[f[1]] - points[f[0]], points[f[2]] - points[f[0]]);
        for (const std::size_t i : f) normals[i] = normals[i] + n;
    }
    // The picture comes from the direction that a side looks to.
    Model::Surface& s = b.surface(shader);
    for (const auto& f : faces) {
        const Vec3 n = cross(points[f[1]] - points[f[0]], points[f[2]] - points[f[0]]);
        const double x = std::abs(n.x), y = std::abs(n.y), z = std::abs(n.z);
        for (const std::size_t i : f) {
            const Vec3 p = points[i] * (1.0 / 128);
            s.indices.push_back(b.point(s, points[i], normalized(normals[i]) + normalized(n), z >= x && z >= y ? p.x : x >= y ? p.y : p.x, z >= x && z >= y ? p.y : -p.z));
        }
    }
}

} // namespace

std::span<const Plant> plants() { return all; }

const char* to_string(Plant::Group group) {
    switch (group) {
    case G::trees: return "Trees";
    case G::dry: return "Desert";
    case G::snow: return "Winter";
    case G::bushes: return "Bushes";
    case G::grass: return "Grass";
    case G::rocks: return "Rocks";
    }
    return "";
}

const Plant* find_plant(std::string_view file) {
    if (!file.starts_with(plant_folder) || !file.ends_with(".md3")) return nullptr;
    const std::string_view name = file.substr(plant_folder.size(), file.size() - plant_folder.size() - 4);
    const auto it = std::find_if(std::begin(all), std::end(all), [&](const Plant& p) { return name == p.file; });
    return it == std::end(all) ? nullptr : &*it;
}

Model make_plant(const Plant& plant) {
    Builder b;
    Dice dice{hash64(plant.file)};
    const std::string_view f = plant.file;
    if (f == "oak_1") leafy(b, dice, leaves[0], 300, 12, 115, 26, 0.32);
    else if (f == "oak_2") leafy(b, dice, leaves[0], 400, 18, 170, 34, 0.28);
    else if (f == "beech_1") leafy(b, dice, leaves[1], 290, 11, 105, 26, 0.3);
    else if (f == "beech_2") leafy(b, dice, leaves[1], 430, 14, 120, 32, 0.38);
    else if (f == "ash_1") leafy(b, dice, leaves[2], 330, 11, 115, 28, 0.35);
    else if (f == "young_tree") leafy(b, dice, leaves[1], 150, 5, 52, 14, 0.3);
    else if (f == "palm_1") palm(b, dice, 260, 25, 13, 130);
    else if (f == "palm_2") palm(b, dice, 240, 95, 12, 130);
    else if (f == "palm_3") palm(b, dice, 120, 12, 11, 105);
    else if (f == "desert_bush_1") crossed(b, dice, PLANTS "bush_desert1", 4, 110, 100, 6);
    else if (f == "desert_bush_2") crossed(b, dice, PLANTS "bush_desert2", 4, 110, 115, 5);
    else if (f == "dry_grass") crossed(b, dice, PLANTS "grass_dry3", 4, 52, 42, 8);
    else if (f == "fir_1") fir(b, dice, 260, 95);
    else if (f == "fir_2") fir(b, dice, 420, 125);
    else if (f == "snow_bush") crossed(b, dice, PLANTS "bush_snow1", 4, 110, 85, 6, -4);
    else if (f == "dead_tree_1") bare(b, dice, "deadbranch1", 250, 6);
    else if (f == "dead_tree_2") bare(b, dice, "deadbranch2", 230, 5);
    else if (f == "dead_tree_3") bare(b, dice, "deadbranch3", 330, 9);
    else if (f == "bush_1") crossed(b, dice, leaves[0], 6, 88, 74, 14, -8, 0.3);
    else if (f == "bush_2") crossed(b, dice, leaves[1], 6, 84, 80, 14, -8, 0.3);
    else if (f == "bush_3") crossed(b, dice, leaves[2], 6, 80, 50, 18, -6, 0.3);
    else if (f == "hedge") {
        for (int i = -2; i <= 2; ++i) {
            for (int k = 0; k < 3; ++k) {
                const double turn = k * pi / 3 + dice.range(-0.2, 0.2);
                b.card(leaves[1], {i * 26.0, dice.range(-5, 5), -8}, {dice.range(-0.1, 0.1), dice.range(-0.15, 0.15), 1}, round_of(turn), 62, dice.range(58, 68), {0, 0, 1}, k == 1);
            }
        }
    } else if (f == "grass_1") crossed(b, dice, PLANTS "grass_green1", 5, 46, 44, 12);
    else if (f == "grass_2") {
        crossed(b, dice, "models/foliage/grassfoliage2", 4, 48, 26, 22);
        crossed(b, dice, "models/foliage/grassfoliage3", 4, 44, 24, 24);
    } else if (f == "reeds") {
        crossed(b, dice, PLANTS "catail1", 4, 20, 78, 16);
        crossed(b, dice, PLANTS "catail2", 9, 12, 62, 22);
    } else if (f == "rock_1") rock(b, dice, "textures/temperate_sd/rock_grayvar", {30, 24, 20}, 0.35);
    else if (f == "rock_2") rock(b, dice, "textures/temperate_sd/rock_grayvar", {66, 52, 48}, 0.4);
    else if (f == "rock_3") rock(b, dice, "textures/temperate_sd/rock_grayvar", {130, 105, 110}, 0.42);
    else if (f == "rock_flat") rock(b, dice, "textures/temperate_sd/rock_grayvar", {110, 80, 28}, 0.4);
    else if (f == "snow_rock_1") rock(b, dice, "textures/snow_sd/bigrock_rounded_faint", {34, 27, 22}, 0.35);
    else if (f == "snow_rock_2") rock(b, dice, "textures/snow_sd/bigrock_rounded_faint", {115, 90, 85}, 0.4);
    else if (f == "log") b.tube(bark, {{-85, 3, 11}, {-20, 0, 12}, {40, -3, 11}, {85, 2, 10}}, 14, 11, 9, 2, 128, true);
    return std::move(b.model);
}

} // namespace spline
