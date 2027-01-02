// Makes the pictures of the manual with the real window, but hidden. They show
// simple textures and models of our own, never those of the game. Run it after
// the look of the editor has changed:
//   SPLINE_MANUAL=docs/manual spline_window_tests "[manual-pictures]"
#include "own_assets.h"
#include "place_data.h"
#include "map/solid.h"
#include "map/terrain.h"
#include "map/links.h"
#include "script/manual.h"
#include "script/templates.h"
#include "ui/maker.h"
#include "ui/theme.h"
#include "vfs/plants.h"
#include "vfs/model.h"
#include "vfs/pk3_writer.h"
#include "window.h"

#include <imgui_internal.h>
#include <libdeflate.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <chrono>
#include <numbers>
#include <thread>

namespace {

using nlohmann::json;
using Rgb = std::array<double, 3>;
constexpr int side = 256;

// 256 colours are enough for pictures of a window, and they make files that are
// a third as large.
std::string encode_small_png(const Image& image) {
    struct Bin { std::array<double, 3> sum{}; double count = 0; std::uint8_t color = 0; };
    std::vector<Bin> bins(1 << 18);
    const auto bin_of = [](const std::uint8_t* p) { return static_cast<std::size_t>((p[0] >> 2) << 12 | (p[1] >> 2) << 6 | p[2] >> 2); };
    const std::size_t pixels = image.rgba.size() / 4;
    for (std::size_t i = 0; i < pixels; ++i) {
        const std::uint8_t* p = image.rgba.data() + i * 4;
        Bin& b = bins[bin_of(p)];
        for (std::size_t c = 0; c < 3; ++c) b.sum[c] += p[c];
        ++b.count;
    }
    std::vector<Bin*> used;
    for (Bin& b : bins) if (b.count > 0) used.push_back(&b);
    struct Part { std::size_t first, last; std::size_t axis; double worth; }; // the axis that varies most
    const auto part = [&](std::size_t first, std::size_t last) {
        Part out{first, last, 0, -1};
        for (std::size_t c = 0; c < 3; ++c) {
            double n = 0, sum = 0, squares = 0;
            for (std::size_t i = first; i < last; ++i) {
                const double w = std::pow(used[i]->count, 0.75), v = used[i]->sum[c] / used[i]->count; // rare colours count for more
                n += w, sum += w * v, squares += w * v * v;
            }
            if (const double spread = squares - sum * sum / n; spread > out.worth) out.worth = spread, out.axis = c;
        }
        return out;
    };
    std::vector<Part> parts{part(0, used.size())};
    while (parts.size() < 256) {
        const auto most = std::max_element(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.worth < b.worth; });
        if (most->worth < 0.01 || most->last - most->first < 2) break;
        const Part old = *most;
        const auto value = [&](const Bin* b) { return b->sum[old.axis] / b->count; };
        std::sort(used.begin() + static_cast<std::ptrdiff_t>(old.first), used.begin() + static_cast<std::ptrdiff_t>(old.last), [&](const Bin* a, const Bin* b) { return value(a) < value(b); });
        double n = 0, sum = 0;
        for (std::size_t i = old.first; i < old.last; ++i) n += used[i]->count, sum += used[i]->sum[old.axis];
        std::size_t cut = old.first + 1;
        while (cut + 1 < old.last && value(used[cut]) < sum / n) ++cut;
        *most = part(old.first, cut);
        parts.push_back(part(cut, old.last));
    }
    std::string palette, rows, out("\x89PNG\r\n\x1a\n", 8);
    for (std::size_t k = 0; k < parts.size(); ++k) {
        std::array<double, 3> sum{};
        double n = 0;
        for (std::size_t i = parts[k].first; i < parts[k].last; ++i) {
            for (std::size_t c = 0; c < 3; ++c) sum[c] += used[i]->sum[c];
            n += used[i]->count, used[i]->color = static_cast<std::uint8_t>(k);
        }
        for (const double s : sum) palette += static_cast<char>(static_cast<std::uint8_t>(std::lround(s / n)));
    }
    for (std::size_t i = 0; i < pixels; ++i) {
        if (i % static_cast<std::size_t>(image.width) == 0) rows += '\0';
        rows += static_cast<char>(bins[bin_of(image.rgba.data() + i * 4)].color);
    }
    const auto number = [](std::uint32_t n) { return std::string{static_cast<char>(n >> 24), static_cast<char>(n >> 16), static_cast<char>(n >> 8), static_cast<char>(n)}; };
    const auto chunk = [&](std::string body, std::size_t size) { out += number(static_cast<std::uint32_t>(size)) + body + number(libdeflate_crc32(0, body.data(), body.size())); };
    chunk("IHDR" + number(static_cast<std::uint32_t>(image.width)) + number(static_cast<std::uint32_t>(image.height)) + std::string("\x08\x03\0\0\0", 5), 13);
    chunk("PLTE" + palette, palette.size());
    libdeflate_compressor* packer = libdeflate_alloc_compressor(12);
    std::string packed(libdeflate_zlib_compress_bound(packer, rows.size()), '\0');
    packed.resize(libdeflate_zlib_compress(packer, rows.data(), rows.size(), packed.data(), packed.size()));
    libdeflate_free_compressor(packer);
    chunk("IDAT" + packed, packed.size());
    chunk("IEND", 0);
    return out;
}

double noise(int x, int y, int cell, unsigned seed) { // smooth, and it repeats after the whole picture
    const auto dot_at = [&](int i, int j) {
        const int n = side / cell;
        unsigned h = static_cast<unsigned>(((i % n) + n) % n) * 73856093u ^ static_cast<unsigned>(((j % n) + n) % n) * 19349663u ^ seed * 83492791u;
        h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
        return (h & 1023) / 1023.0;
    };
    const double fx = static_cast<double>(x % cell) / cell, fy = static_cast<double>(y % cell) / cell;
    const double sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const int i = x / cell, j = y / cell;
    return std::lerp(std::lerp(dot_at(i, j), dot_at(i + 1, j), sx), std::lerp(dot_at(i, j + 1), dot_at(i + 1, j + 1), sx), sy);
}
double cloudy(int x, int y, unsigned seed) { return noise(x, y, 64, seed) * 0.45 + noise(x, y, 32, seed + 1) * 0.25 + noise(x, y, 8, seed + 2) * 0.18 + noise(x, y, 2, seed + 3) * 0.12; }

struct Dot {
    Rgb color;
    double alpha = 1;
};
std::string tga(const std::function<Dot(int, int)>& paint) {
    std::string out("\0\0\2\0\0\0\0\0\0\0\0\0\0\1\0\1\x20\x28", 18);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const Dot d = paint(x, y);
            for (const int i : {2, 1, 0}) out += static_cast<char>(std::lround(std::clamp(d.color[static_cast<std::size_t>(i)], 0.0, 255.0)));
            out += static_cast<char>(std::lround(std::clamp(d.alpha, 0.0, 1.0) * 255));
        }
    }
    return out;
}
Dot shade(Rgb c, double by) { return {{c[0] * by, c[1] * by, c[2] * by}}; }
std::string rough(Rgb c, unsigned seed, double depth = 0.45) { return tga([=](int x, int y) { return shade(c, 1 - depth / 2 + depth * cloudy(x, y, seed)); }); }
// Rows of stones, each a little different.
std::string stones(Rgb c, Rgb gap, int wide, int high, unsigned seed, double depth = 0.3) {
    return tga([=](int x, int y) {
        const int row = y / high, moved = (x + (row % 2) * wide / 2) % side, column = moved / wide;
        const int in_x = moved % wide, in_y = y % high, edge = std::min({in_x, in_y, wide - 1 - in_x, high - 1 - in_y});
        if (edge < 2) return shade(gap, 0.7 + 0.5 * cloudy(x, y, seed));
        const double own = 0.86 + 0.24 * noise((column * 37 + row * 91) % side, (row * 53) % side, 2, seed);
        return shade(c, own * (1 - depth / 2 + depth * cloudy(x, y, seed + 9)) * (edge < 4 ? (in_y < 4 || in_x < 4 ? 1.12 : 0.85) : 1));
    });
}
std::string planks(Rgb c, unsigned seed) {
    return tga([=](int x, int y) {
        const int board = x / 32, in = x % 32;
        return shade(c, (in < 2 ? 0.45 : 1) * (0.8 + 0.12 * (board * 5 % 4)) * (0.8 + 0.3 * noise(x, (y / 8 + board * 17) % side, 4, seed) + 0.15 * noise(x, y, 2, seed)));
    });
}
std::string leaves(Rgb c, unsigned seed, double full) {
    return tga([=](int x, int y) {
        const double dx = (x - 128) / 128.0, dy = (y - 128) / 128.0, away = std::sqrt(dx * dx + dy * dy);
        const double n = noise(x, y, 16, seed) * 0.6 + noise(x, y, 8, seed + 4) * 0.4;
        Dot d = shade(c, 0.55 + 0.75 * noise(x, y, 8, seed + 7));
        d.alpha = n > 0.38 + std::max(0.0, away - full) * 1.6 ? 1 : 0;
        return d;
    });
}
std::string blades(Rgb c, unsigned seed) { // grass that stands on the lower edge
    return tga([=](int x, int y) {
        double best = 0;
        for (int i = 0; i < 26; ++i) {
            const double foot = noise(i * 9 % side, 3, 2, seed) * 210 + 23, lean = (noise(i * 7 % side, 40, 2, seed) - 0.5) * 90, high = 110 + 130 * noise(i * 5 % side, 90, 2, seed);
            const double up = (side - y) / high;
            if (up > 1 || up < 0) continue;
            if (std::abs(x - foot - lean * up * up) < 5 * (1 - up) + 0.8) best = std::max(best, 0.55 + 0.6 * up);
        }
        Dot d = shade(c, best > 0 ? best : 0.6);
        d.alpha = best > 0 ? 1 : 0;
        return d;
    });
}

Model::Surface& part(Model& m, const std::string& shader) {
    for (Model::Surface& s : m.surfaces) if (s.shader == shader) return s;
    m.surfaces.push_back({});
    m.surfaces.back().shader = m.surfaces.back().name = shader;
    return m.surfaces.back();
}
void add_box(Model& m, const std::string& shader, Vec3 a, Vec3 b) {
    Model::Surface& s = part(m, shader);
    const double low[3] = {a.x, a.y, a.z}, high[3] = {b.x, b.y, b.z};
    for (std::size_t axis = 0; axis < 3; ++axis) for (const bool top : {false, true}) {
        const std::size_t u = (axis + 1) % 3, v = (axis + 2) % 3;
        const auto first = static_cast<std::uint32_t>(s.vertices.size());
        for (const auto& [cu, cv] : {std::pair(0, 0), std::pair(1, 0), std::pair(1, 1), std::pair(0, 1)}) {
            Model::Vertex p{};
            p.position[axis] = static_cast<float>(top ? high[axis] : low[axis]);
            p.position[u] = static_cast<float>(cu ? high[u] : low[u]), p.position[v] = static_cast<float>(cv ? high[v] : low[v]);
            p.normal[axis] = top ? 1.0f : -1.0f;
            p.uv = {static_cast<float>(cu), static_cast<float>(cv)};
            s.vertices.push_back(p);
        }
        if (top) for (const std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) s.indices.push_back(first + i);
        else for (const std::uint32_t i : {0u, 2u, 1u, 0u, 3u, 2u}) s.indices.push_back(first + i);
    }
    m.bounds.min = {std::min(m.bounds.min.x, a.x), std::min(m.bounds.min.y, a.y), std::min(m.bounds.min.z, a.z)};
    m.bounds.max = {std::max(m.bounds.max.x, b.x), std::max(m.bounds.max.y, b.y), std::max(m.bounds.max.z, b.z)};
}
std::string sound() { // a short tone
    std::string out = "RIFF";
    const auto i32 = [&](std::uint32_t v) { out.append(reinterpret_cast<const char*>(&v), 4); };
    const auto i16 = [&](std::uint16_t v) { out.append(reinterpret_cast<const char*>(&v), 2); };
    constexpr std::uint32_t count = 22050;
    i32(36 + count * 2), out += "WAVEfmt ", i32(16), i16(1), i16(1), i32(22050), i32(44100), i16(2), i16(16), out += "data", i32(count * 2);
    for (std::uint32_t i = 0; i < count; ++i) i16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::sin(i * 0.12) * 9000 * (1 - i / static_cast<double>(count)))));
    return out;
}

// A small game of our own. The names are those that the editor offers first.
void own_game(const TempDir& dir) {
    Pk3Writer pak;
    REQUIRE(pak.add("read.me", "Nothing of the real game is here."));
    dir.write("game/etmain/pak0.pk3", pak.finish());
    for (const char* later : {"pak1", "pak2"}) {
        Pk3Writer patch;
        REQUIRE(patch.add(std::string(later) + ".txt", "Nothing of the real game is here either."));
        dir.write(std::string("game/etmain/") + later + ".pk3", patch.finish());
    }
    const std::string etmain = "game/etmain/";
    const auto texture = [&](const std::string& name, const std::string& data) { dir.write(etmain + "textures/" + name + ".tga", data); };
    texture("egypt_walls_sd/stucco03", rough({205, 184, 146}, 11));
    texture("egypt_walls_sd/stucco02", rough({186, 172, 148}, 23));
    texture("egypt_walls_sd/roughbrick01", stones({176, 104, 72}, {120, 108, 96}, 64, 32, 5));
    texture("egypt_walls_sd/bigblock02", stones({172, 158, 130}, {92, 84, 70}, 128, 64, 7));
    texture("egypt_floor_sd/floor_c06", stones({150, 140, 124}, {86, 80, 72}, 64, 64, 9, 0.2));
    texture("egypt_floor_sd/tiles_blue", stones({92, 122, 142}, {58, 66, 72}, 32, 32, 13, 0.2));
    texture("wood_sd/planks_01", planks({150, 104, 62}, 3));
    texture("wood_sd/planks_dark", planks({92, 62, 40}, 4));
    texture("metal_sd/plate_01", stones({122, 128, 134}, {70, 74, 80}, 128, 128, 15, 0.16));
    texture("metal_sd/rust_01", rough({140, 86, 52}, 31, 0.7));
    texture("concrete_sd/concrete_01", rough({150, 150, 146}, 41, 0.3));
    texture("concrete_sd/concrete_dark", rough({96, 98, 100}, 43, 0.35));
    texture("temperate_sd/grass_dense1", rough({88, 116, 52}, 51, 0.8));
    texture("temperate_sd/rock_ugly_brown", rough({128, 106, 82}, 61, 0.9));
    texture("temperate_sd/rock_grayvar", rough({132, 130, 124}, 63, 0.9));
    texture("temperate_sd/dirt3", rough({128, 98, 64}, 71, 0.6));
    texture("temperate_sd/road_gravel", rough({148, 138, 122}, 73, 0.6));
    texture("snow_sd/snow_01", rough({224, 230, 238}, 81, 0.16));
    texture("snow_sd/bigrock_rounded_faint", rough({190, 196, 204}, 83, 0.4));
    texture("liquids_sd/siwa_water", rough({62, 104, 124}, 141, 0.35));
    texture("skies/evening", tga([](int x, int y) { return shade({120, 150, 190}, 0.85 + 0.4 * cloudy(x, y, 91)); }));
    texture("skies/noon", tga([](int x, int y) { return shade({140, 178, 220}, 0.85 + 0.35 * cloudy(x, y, 95)); }));
    texture("lights_sd/lamp_warm", tga([](int x, int y) { return shade({255, 226, 160}, 1.1 - std::hypot(x - 128, y - 128) / 300); }));
    const auto tool = [&](const std::string& name, Rgb c) {
        texture("common/" + name, tga([=](int x, int y) { return ((x + y) / 32) % 2 ? shade(c, 1) : shade(c, 0.75); }));
        return "textures/common/" + name + "\n{\n";
    };
    std::string s;
    s += tool("caulk", {230, 70, 200}) + "\tsurfaceparm nodraw\n\tsurfaceparm nomarks\n}\n";
    s += tool("clip", {220, 160, 60}) + "\tqer_trans 0.4\n\tsurfaceparm nodraw\n\tsurfaceparm playerclip\n\tsurfaceparm nolightmap\n\tsurfaceparm nonsolid\n\tsurfaceparm trans\n}\n";
    s += tool("clipweap", {220, 120, 60}) + "\tqer_trans 0.4\n\tsurfaceparm nodraw\n\tsurfaceparm nolightmap\n\tsurfaceparm trans\n}\n";
    s += tool("trigger", {90, 200, 90}) + "\tqer_trans 0.4\n\tsurfaceparm nodraw\n\tsurfaceparm nolightmap\n\tsurfaceparm nonsolid\n\tsurfaceparm trans\n}\n";
    s += tool("origin", {240, 170, 60}) + "\tqer_trans 0.6\n\tsurfaceparm nodraw\n\tsurfaceparm nonsolid\n\tsurfaceparm origin\n}\n";
    s += tool("hint", {240, 220, 60}) + "\tqer_trans 0.3\n\tsurfaceparm nodraw\n\tsurfaceparm nonsolid\n\tsurfaceparm structural\n\tsurfaceparm trans\n\tsurfaceparm hint\n}\n";
    for (const auto& [name, sun] : {std::pair("evening", "1 0.62 0.36 180 215 28"), std::pair("noon", "1 0.95 0.85 150 60 62")}) {
        s += "textures/skies/" + std::string(name) + "_sky\n{\n\tqer_editorimage textures/skies/" + name + ".tga\n\tsurfaceparm sky\n\tsurfaceparm noimpact\n\tsurfaceparm nolightmap\n\tq3map_sun " + sun + "\n\tq3map_surfacelight 70\n\tskyparms - 512 -\n\t{\n\t\tmap textures/skies/" + name + ".tga\n\t\ttcMod scale 2 2\n\t\ttcMod scroll 0.02 0\n\t}\n}\n";
    }
    s += "textures/liquids_sd/siwa_water\n{\n\tqer_trans 0.7\n\tsurfaceparm trans\n\tsurfaceparm nonsolid\n\tsurfaceparm water\n\tcull disable\n\t{\n\t\tmap textures/liquids_sd/siwa_water.tga\n\t\tblendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA\n\t}\n}\n";
    s += "textures/lights_sd/lamp_warm\n{\n\tq3map_surfacelight 6000\n\tsurfaceparm nomarks\n\t{\n\t\tmap textures/lights_sd/lamp_warm.tga\n\t}\n}\n";
    // The plants show the pictures of the game. Here they get our own.
    const std::string trees = "models/mapobjects/tree_temperate_sd/", desert = "models/mapobjects/tree_desert_sd/", small = "models/mapobjects/plants_sd/";
    const auto leaf = [&](const std::string& name, const std::string& data) {
        dir.write(etmain + name + ".tga", data);
        s += name + "\n{\n\tcull none\n\tsurfaceparm alphashadow\n\tsurfaceparm trans\n\tsurfaceparm nomarks\n\t{\n\t\tmap " + name + ".tga\n\t\talphaFunc GE128\n\t\trgbGen vertex\n\t}\n}\n";
    };
    leaf(trees + "leaves_temperate1", leaves({86, 122, 48}, 101, 0.55));
    leaf(trees + "leaves_temperate2", leaves({108, 140, 58}, 103, 0.55));
    leaf(trees + "leaves_temperate3", leaves({70, 108, 52}, 105, 0.5));
    leaf(desert + "palm_leaf1", leaves({118, 140, 66}, 107, 0.5));
    leaf("models/mapobjects/trees_sd/winterbranch01", leaves({168, 186, 190}, 109, 0.5));
    for (const char* n : {"deadbranch1", "deadbranch2", "deadbranch3"}) leaf(small + n, leaves({112, 92, 70}, 111, 0.1));
    leaf(small + "bush_desert1", leaves({142, 140, 80}, 113, 0.5));
    leaf(small + "bush_desert2", leaves({154, 146, 88}, 115, 0.5));
    leaf(small + "bush_snow1", leaves({190, 204, 208}, 117, 0.5));
    leaf(small + "grass_green1", blades({122, 156, 66}, 119));
    leaf(small + "grass_dry3", blades({186, 168, 96}, 121));
    leaf(small + "catail1", blades({128, 150, 84}, 123));
    leaf(small + "catail2", blades({142, 128, 74}, 125));
    leaf("models/foliage/grassfoliage2", blades({110, 148, 58}, 127));
    leaf("models/foliage/grassfoliage3", blades({126, 160, 70}, 129));
    dir.write(etmain + trees + "trunk_temperate.tga", planks({116, 92, 68}, 131));
    dir.write(etmain + desert + "palm_trunk.tga", stones({150, 122, 86}, {96, 78, 56}, 256, 32, 133));
    dir.write(etmain + "models/mapobjects/logs_sd/trunk_snow.tga", planks({128, 116, 104}, 135));
    dir.write(etmain + "textures/own/red_glow.tga", planks({235, 40, 30}, 137));
    // Models: boxes in the shape of what they stand for.
    const std::string wood = "textures/wood_sd/planks_01", dark = "textures/wood_sd/planks_dark", metal = "textures/metal_sd/plate_01", rust = "textures/metal_sd/rust_01";
    const auto model = [&](const std::string& name, const std::function<void(Model&)>& build) {
        Model m;
        m.bounds = {{1e9, 1e9, 1e9}, {-1e9, -1e9, -1e9}};
        build(m);
        dir.write(etmain + name, write_model(m));
    };
    const auto tank = [&](bool broken) {
        return [=](Model& m) {
            const std::string hull = broken ? rust : metal;
            for (const double y : {-46.0, 30.0}) add_box(m, dark, {-80, y, 0}, {80, y + 16, 26});
            add_box(m, hull, {-72, -30, 10}, {72, 30, 38});
            add_box(m, hull, {-30, -24, 38}, {26, 24, 60});
            add_box(m, hull, {26, -4, 46}, {broken ? 60.0 : 96.0, 4, 54});
        };
    };
    model("models/mapobjects/tanks_sd/churchhill.md3", tank(false));
    model("models/mapobjects/blitz_sd/blitzbody.md3", [&](Model& m) {
        add_box(m, dark, {0, -20, 26}, {276, 20, 36});
        add_box(m, wood, {0, -54, 38}, {162, 54, 44});
        for (const double y : {-54.0, 50.0}) add_box(m, wood, {0, y, 44}, {162, y + 4, 68});
        add_box(m, wood, {0, -54, 44}, {4, 54, 68});
        add_box(m, wood, {158, -54, 44}, {162, 54, 78});
        add_box(m, metal, {166, -48, 36}, {222, 48, 78});
        for (const double x : {166.0, 216.0}) for (const double y : {-48.0, 42.0}) add_box(m, metal, {x, y, 78}, {x + 6, y + 6, 102});
        add_box(m, metal, {164, -50, 102}, {224, 50, 108});
        add_box(m, metal, {222, -34, 36}, {276, 34, 74});
        for (const double y : {-54.0, 34.0}) add_box(m, metal, {212, y, 44}, {272, y + 20, 48});
        add_box(m, dark, {276, -50, 28}, {282, 50, 38});
    });
    for (const char* wheels : {"models/mapobjects/blitz_sd/blitzwheelsb.md3", "models/mapobjects/blitz_sd/blitzwheelsf.md3"}) model(wheels, [&](Model& m) {
        for (const double y : {-52.0, 40.0}) add_box(m, rust, {-9, y, -21}, {9, y + 12, 21}), add_box(m, rust, {-21, y, -9}, {21, y + 12, 9}), add_box(m, rust, {-16, y, -16}, {16, y + 12, 16});
        add_box(m, dark, {-3, -40, -3}, {3, 40, 3});
    });
    // A machine gun with its sandbags, cabinets, and the case of a command post, closed and open
    model("models/mapobjects/weapons/mg42b.md3", [&](Model& m) {
        add_box(m, dark, {-3, -3, 0}, {3, 3, 40});
        add_box(m, dark, {-20, -14, 0}, {20, -10, 4}), add_box(m, dark, {-20, 10, 0}, {20, 14, 4}), add_box(m, dark, {-4, -14, 0}, {4, 14, 5});
    });
    model("models/multiplayer/mg42/mg42.md3", [&](Model& m) {
        add_box(m, metal, {-14, -3, -4}, {14, 3, 4}), add_box(m, metal, {14, -1.5, -1}, {38, 1.5, 2}), add_box(m, dark, {-35, -2, -6}, {-14, 2, 2}), add_box(m, wood, {-6, 3, -4}, {6, 9, 3});
    });
    model("models/mapobjects/miltary_trim/sandbag1_45.md3", [&](Model& m) {
        for (int row = 0; row < 3; ++row) for (int i = 0; i < 4; ++i) {
            const double x = -56 + i * 27 + (row % 2) * 4, z = row * 11;
            add_box(m, wood, {x, -10 + std::abs(i - 1.5) * 6, z}, {x + 25, 8 + std::abs(i - 1.5) * 6, z + 10});
        }
    });
    for (const char* cabinet : {"stand_health", "stand_ammo"}) model(std::string("models/mapobjects/supplystands/") + cabinet + ".md3", [&](Model& m) {
        const bool health = std::string(cabinet) == "stand_health";
        add_box(m, health ? wood : metal, {-6, -18, 0}, {7, 18, 58});
        for (const double z : {8.0, 24.0, 40.0}) add_box(m, health ? rust : dark, {7, -12, z}, {9, 12, z + 10});
    });
    for (const char* kind : {"neutralclosed", "axisclosed", "alliedclosed"}) model(std::string("models/mapobjects/radios_sd/compost") + kind + ".md3", [&](Model& m) {
        add_box(m, wood, {-28, -12, 0}, {28, 12, 66}), add_box(m, dark, {-1, -13, 2}, {1, -12, 64}), add_box(m, metal, {-6, -14, 30}, {6, -12, 38});
    });
    for (const char* kind : {"axisopened", "alliedopened"}) model(std::string("models/mapobjects/radios_sd/compost") + kind + ".md3", [&](Model& m) {
        add_box(m, wood, {-28, 6, 0}, {28, 12, 66}), add_box(m, wood, {-28, -10, 0}, {28, 6, 24});
        add_box(m, metal, {-22, -8, 24}, {4, 6, 46}), add_box(m, dark, {8, -6, 24}, {22, 6, 38});
        add_box(m, dark, {-44, -12, 0}, {-28, -8, 66}), add_box(m, dark, {28, -12, 0}, {44, -8, 66});
    });
    model("models/mapobjects/tanks_sd/churchhill.md3", tank(false));
    model("models/mapobjects/tanks_sd/churchhill_broken.md3", tank(true));
    model("models/mapobjects/tank_sm/churchhill_broken.md3", tank(true));
    model("models/mapobjects/cmarker/cmarker_crates.md3", [&](Model& m) { add_box(m, wood, {-24, -16, 0}, {8, 16, 24}), add_box(m, dark, {10, -12, 0}, {30, 10, 18}), add_box(m, wood, {-14, -10, 24}, {6, 10, 40}); });
    model("models/mapobjects/blitz_sd/blitzbody_damaged.MD3", [&](Model& m) { add_box(m, rust, {0, -54, 38}, {276, 54, 74}); });
    model("models/mapobjects/miltary_trim/dragon_teeth_wils.md3", [&](Model& m) {
        for (int i = 0; i < 4; ++i) add_box(m, "textures/metal_sd/plate_01", {-30.0 + i * 5, -34.0 + i * 5, -10.0 + i * 14}, {30.0 - i * 5, 34.0 - i * 5, 4.0 + i * 14});
    });
    model("models/mapobjects/goldbox_sd/goldbox.md3", [&](Model& m) { add_box(m, "textures/lights_sd/lamp_warm", {-11, -28, 0}, {11, 29, 14}), add_box(m, dark, {-12, -29, 0}, {12, -24, 16}), add_box(m, dark, {-12, 25, 0}, {12, 30, 16}); });
    model("models/mapobjects/goldbox_sd/goldbox_trans_red.md3", [&](Model& m) { add_box(m, "textures/own/red_glow", {-11, -28, 0}, {11, 29, 21}); });
    model("models/multiplayer/secretdocs/secretdocs.md3", [&](Model& m) { add_box(m, dark, {-10, -7, 0}, {10, 7, 4}); });
    model("models/multiplayer/flagpole/flag_waypoint.md3", [&](Model& m) { add_box(m, metal, {-2, -2, 0}, {2, 2, 128}), add_box(m, "textures/lights_sd/lamp_warm", {2, -1, 88}, {50, 1, 122}); });
    model("models/multiplayer/mg42/mg42base.md3", [&](Model& m) { add_box(m, metal, {-16, -2, 0}, {20, 2, 6}); });
    for (const char* m : {"models/mapobjects/crates_sd/crate_large.md3", "models/multiplayer/supplies/healthsupplies.md3"}) model(m, [&](Model& k) { add_box(k, wood, {-24, -24, 0}, {24, 24, 48}); });
    model("models/furniture/chair/chair_wood.md3", [&](Model& m) {
        for (const double x : {-10.0, 8.0}) for (const double y : {-10.0, 8.0}) add_box(m, dark, {x, y, 0}, {x + 2, y + 2, 18});
        add_box(m, wood, {-11, -11, 18}, {11, 11, 20}), add_box(m, wood, {-11, 9, 20}, {11, 11, 42});
    });
    model("models/furniture/table/table_wood.md3", [&](Model& m) {
        for (const double x : {-30.0, 27.0}) for (const double y : {-18.0, 15.0}) add_box(m, dark, {x, y, 0}, {x + 3, y + 3, 30});
        add_box(m, wood, {-34, -22, 30}, {34, 22, 33});
    });
    model("models/mapobjects/barrel_sd/barrel_rust.md3", [&](Model& m) { add_box(m, rust, {-13, -13, 0}, {13, 13, 38}); });
    const std::string beep = sound();
    for (const char* n : {"world/alarm_01", "world/metal", "world/wind_01", "world/generator_01", "music/allies_win", "music/axis_win", "music/menu_server", "movers/doors/default_door_open", "movers/doors/default_door_start"}) dir.write(etmain + "sound/" + n + ".wav", beep);
    dir.write(etmain + "scripts/own.shader", s);
    std::string list;
    for (const char* n : {"own"}) list += std::string(n) + "\n";
    dir.write(etmain + "scripts/shaderlist.txt", list);
    dir.write("a.map", "{\n\"classname\" \"worldspawn\"\n}\n");
}

std::string pictures_folder() {
    const char* folder = std::getenv("SPLINE_MANUAL");
    if (!folder) SKIP("SPLINE_MANUAL is not set. It is the folder docs/manual.");
    return std::string(folder) + "/pictures/";
}

// The paths of the person who makes the pictures are nobody's business.
struct NeutralFolder {
    std::filesystem::path folder = "C:/Users/Public/ET";
    NeutralFolder() {
#ifdef _WIN32
        std::error_code ec;
        REQUIRE(std::filesystem::create_directory(folder, ec)); // it must be new, because it is removed again
        old = std::getenv("TMP") ? std::getenv("TMP") : "";
        _putenv_s("TMP", "C:\\Users\\Public\\ET");
#endif
    }
    ~NeutralFolder() {
#ifdef _WIN32
        _putenv_s("TMP", old.c_str());
        std::error_code ec;
        std::filesystem::remove_all(folder, ec);
#endif
    }
    NeutralFolder(const NeutralFolder&) = delete;
    NeutralFolder& operator=(const NeutralFolder&) = delete;
    std::string old;
};

struct Book : NeutralFolder, Window {
    std::string folder;
    explicit Book(int width = 1500, int height = 900) : Window(own_game, width, height), folder(pictures_folder()) {
        Editor& editor = app->editor();
        editor.settings.brightness = 1.3;
        editor.settings.texture = editor.settings.solid_texture = "egypt_walls_sd/stucco03";
        editor.settings.profiles[0].home_path = dir / "home";
        app->workbench().setup().find = [] { return std::vector<FoundGame>{}; };
        ImGui::SetWindowFocus("Inspector");
    }
    Editor& editor() { return app->editor(); }
    Workbench& bench() { return app->workbench(); }
    ScriptPanel& panel() { return app->workbench().script(); }

    void save(const std::string& name, ImVec2 low = {}, ImVec2 high = {}) {
        for (int i = 0; i < 3; ++i) app->draw_frame(1, 0.016f);
        const Image all = app->picture();
        const int x0 = std::clamp(static_cast<int>(low.x), 0, all.width - 1), y0 = std::clamp(static_cast<int>(low.y), 0, all.height - 1);
        const int x1 = high.x > 0 ? std::clamp(static_cast<int>(high.x), x0 + 1, all.width) : all.width, y1 = high.y > 0 ? std::clamp(static_cast<int>(high.y), y0 + 1, all.height) : all.height;
        Image part;
        part.width = x1 - x0, part.height = y1 - y0;
        for (int y = y0; y < y1; ++y) {
            const auto* from = all.rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(all.width) + static_cast<std::size_t>(x0)) * 4;
            part.rgba.insert(part.rgba.end(), from, from + static_cast<std::size_t>(part.width) * 4);
        }
        std::error_code ec;
        const auto file = path_from_utf8(folder + name + ".png");
        std::filesystem::create_directories(file.parent_path(), ec);
        const Status s = save_file(file, encode_small_png(part), {.backups = 0});
        CHECK(s);
    }
    void window(const std::string& name, const char* title, float around = 0) {
        for (int i = 0; i < 2; ++i) app->draw_frame(1, 0.016f);
        ImGuiWindow* found = nullptr;
        for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
            const std::string_view n = w->Name;
            if (w->WasActive && (n == title || n.ends_with("###" + std::string(title)))) found = w;
        }
        INFO(title);
        REQUIRE(found);
        save(name, {found->Pos.x - around, found->Pos.y - around}, {found->Pos.x + found->Size.x + around, found->Pos.y + found->Size.y + around});
    }
};

} // namespace

TEST_CASE("Pictures of every node for the manual", "[.][manual-pictures][nodes]") {
    Book w(1500, 760);
    Editor& editor = w.editor();
    REQUIRE(editor.open_practice());
    w.bench().show_script();
    script_settle(w);
    const char* only = std::getenv("SPLINE_ONLY");
    const auto show = [&](const Lesson& lesson, bool tell) {
        auto graph = lesson_end(lesson, *editor.script.catalogue);
        REQUIRE(graph);
        editor.script.document().replace(*graph);
        editor.script.changed();
        w.panel().forget_test();
        w.panel().hide_bottom();
        script_settle(w);
        const std::string wanted = tell ? "trigger#action" : lesson.node == "cvar" ? "branch" : lesson.node;
        NodeId chosen = 0;
        for (const auto& n : editor.script.graph().nodes) if (!chosen && manual_key(*n, *editor.script.catalogue) == wanted) chosen = n->id;
        INFO(lesson.id);
        CHECK(chosen);
        w.panel().frame_all();
        w.app->settle(0.1);
        if (chosen) w.panel().select(chosen);
        w.app->settle(0.1);
        w.window("nodes/" + lesson.id + (tell ? "_tell" : ""), "Script");
    };
    for (const Lesson& lesson : editor.lessons->all()) {
        if (lesson.node.empty() || (only && lesson.id.find(only) == std::string::npos)) continue;
        show(lesson, false);
        if (lesson.node == "trigger") show(lesson, true);
    }
    // Everything that this small game does not have.
    for (const auto& m : editor.missing()) std::printf("missing: %s\n", m.name.c_str());
}

namespace {

// Two rooms with a door and a window, and some things in them.
struct Demo : Book {
    using Book::Book;
    ObjectId crate = 0, chair = 0, table = 0, lamp = 0, column = 0;

    ObjectId shape(const char* label, ShapeSpec spec, const Surfaces& surfaces) {
        ObjectId id = 0;
        REQUIRE(editor().edit(label, [&](MapEdit& e) -> Status {
            const auto made = add_shape(editor().document(), e, spec, surfaces);
            if (!made) return made.error();
            id = (*made)[0];
            return {};
        }));
        return id;
    }
    ObjectId block(const char* label, Aabb box, const std::string& texture) {
        ShapeSpec spec;
        spec.box = box;
        return shape(label, spec, {texture, texture, texture});
    }
    ObjectId thing(const char* classname, Vec3 at, const std::vector<std::pair<std::string, std::string>>& keys = {}) {
        ObjectId id = 0;
        REQUIRE(editor().edit(classname, [&](MapEdit& e) -> Status {
            const auto made = add_point_entity(e, *editor().catalogue, classname, at);
            if (!made) return made.error();
            id = *made;
            for (const auto& [key, value] : keys) if (auto s = e.set_key(id, key, value); !s) return s;
            return {};
        }));
        return id;
    }
    ObjectId model(const std::string& name, Vec3 at, int angle = 0) { return thing("misc_model", at, {{"model", name}, {"angle", std::to_string(angle)}, {model_solid_key, "shape"}}); }
    void rooms() {
        ShapeSpec spec;
        spec.kind = ShapeKind::room;
        spec.box = {{0, 0, 0}, {512, 384, 192}};
        shape("Room", spec, {"egypt_walls_sd/stucco03", "egypt_floor_sd/floor_c06", "egypt_walls_sd/stucco02"});
        spec.box = {{528, 0, 0}, {912, 384, 192}};
        shape("Room", spec, {"egypt_walls_sd/roughbrick01", "wood_sd/planks_01", "concrete_sd/concrete_01"});
        app->settle(5);
        look({250, 190, 90}, 0, -5);
        run("tool.opening");
        click(at({512, 192, 50}));
        run("edit.deselect");
        run("edit.deselect");
    }
    void furnish() {
        crate = block("Crate", {{40, 300, 0}, {104, 364, 64}}, "wood_sd/planks_01");
        block("Crate", {{56, 316, 64}, {104, 364, 112}}, "wood_sd/planks_dark");
        ShapeSpec spec;
        spec.kind = ShapeKind::cylinder, spec.box = {{400, 60, 0}, {448, 108, 192}}, spec.sides = 16;
        column = shape("Column", spec, {"egypt_walls_sd/bigblock02", "egypt_walls_sd/bigblock02", "egypt_walls_sd/bigblock02"});
        table = model("models/furniture/table/table_wood.md3", {240, 200, 0});
        chair = model("models/furniture/chair/chair_wood.md3", {240, 158, 0}, 180);
        model("models/furniture/chair/chair_wood.md3", {240, 244, 0});
        model("models/mapobjects/barrel_sd/barrel_rust.md3", {860, 330, 0});
        model("models/mapobjects/barrel_sd/barrel_rust.md3", {826, 342, 0});
        lamp = thing("light", {240, 200, 150}, {{"light", "300"}, {"_color", "1 0.85 0.6"}});
        thing("light", {720, 190, 150}, {{"light", "300"}, {"_color", "0.75 0.85 1"}});
        thing("team_CTF_bluespawn", {90, 90, 32}, {{"angle", "45"}});
        thing("team_CTF_redspawn", {830, 90, 32}, {{"angle", "135"}});
        editor().select({});
        app->settle(20);
    }
    void above() { look({-190, -330, 560}, 48, -36); }
    void inside() { look({40, 40, 110}, 38, -12); }
    void rest() { // until nothing moves any more
        if (!tools().dragging() && !editor().live_active()) script_settle(*this); // nothing is checked before the mouse is let go
        for (int i = 0; i < 3; ++i) app->draw_frame(1, 0.016f);
        SDL_Delay(120);
        app->settle(tools().dragging() || editor().live_active() ? 0.3 : 20);
    }
    void shot(const std::string& name) { rest(), save(name); }
    void map(const std::string& name) { rest(), window(name, "Map"); }
};

} // namespace

TEST_CASE("Pictures of building for the manual", "[.][manual-pictures][build]") {
    Demo w;
    Editor& editor = w.editor();
    editor.new_map();
    w.app->settle(5);
    w.shot("window-empty");
    w.look({-420, -420, 520}, 45, -42);
    w.run("tool.room");
    w.start_drag(w.at({0, 0, 0}), w.at({384, 256, 0}));
    w.map("room-drag");
    w.mouse(w.at({384, 256, 0}), SDL_BUTTON_LEFT, false);
    w.map("room-done");
    editor.new_map();
    w.app->settle(5);
    w.rooms();
    w.furnish();
    w.above();
    w.shot("window");
    w.map("look-inside");
    editor.settings.look_inside = false;
    w.map("look-outside");
    editor.settings.look_inside = true;
    editor.settings.four_views = true;
    editor.select({w.table});
    w.run("view.frame_all");
    w.map("four-views");
    editor.settings.four_views = false;
    // Select, move, turn
    w.look({330, 210, 150}, 150, -24);
    w.run("tool.blocker");
    editor.settings.blocker_height = 96;
    w.drag(w.at({80, 200, 0}), w.at({180, 250, 0}));
    w.shot("invisible-block");
    w.run("edit.undo");
    w.run("tool.select");
    w.look({140, 60, 130}, 62, -28);
    editor.select({w.table});
    w.map("select-arrows");
    w.run("tool.rotate");
    w.map("rotate");
    w.run("tool.select");
    w.look({330, 210, 150}, 150, -24);
    editor.select({w.crate});
    w.map("select-dots");
    // Faces
    w.run("tool.faces");
    const ImVec2 front = w.at({104, 330, 30});
    w.click(front);
    w.map("faces");
    editor.select({});
    w.run("tool.points");
    editor.select({w.crate});
    w.map("corners");
    w.run("tool.select");
    // A line across the crate
    w.run("tool.cut");
    w.drag(w.at({104, 300, 30}), w.at({40, 300, 50}));
    w.map("cut");
    w.run("edit.deselect"), w.run("edit.deselect"), w.run("edit.deselect");
    editor.settings.texture = "egypt_walls_sd/roughbrick01";
    w.look({120, 200, 100}, 0, -4);
    w.run("tool.paint");
    w.click(w.at({512, 330, 150}));
    w.map("paint");
    w.run("edit.undo");
    w.run("edit.deselect");
    // Openings
    w.look({150, 330, 110}, -50, -6);
    w.run("tool.opening");
    w.mouse(w.at({512, 192, 50}));
    w.look({120, 200, 100}, 0, -4);
    w.start_drag(w.at({512, 300, 64}), w.at({512, 364, 128}));
    w.map("door-drag");
    w.mouse(w.at({512, 364, 128}), SDL_BUTTON_LEFT, false);
    w.map("door-window");
    w.run("edit.undo");
    w.run("edit.deselect"), w.run("edit.deselect");
    // Stairs and others
    w.look({300, 20, 170}, 110, -30);
    w.run("tool.stairs");
    w.start_drag(w.at({120, 200, 0}), w.at({300, 290, 0}));
    w.map("stairs-drag");
    w.mouse(w.at({300, 290, 0}), SDL_BUTTON_LEFT, false);
    w.map("stairs");
    const auto keep_stairs = editor.selection();
    REQUIRE(editor.edit("Higher", [&](MapEdit& e) { return resize(editor.document(), e, keep_stairs, 2, true, 64, true); }));
    w.map("stairs-higher");
    REQUIRE(editor.edit("Railing", [&](MapEdit& e) -> Status {
        auto found = find_stairs(editor.document(), keep_stairs);
        if (found.empty()) return Error{ErrorCode::not_found, "no stairs", "", ""};
        found[0].stairs.railing = true;
        return change_stairs(editor.document(), e, found[0].entity, found[0].stairs);
    }));
    w.map("stairs-railing");
    editor.new_map();
    w.app->settle(5);
    w.block("Floor", {{-512, -512, -16}, {1024, 512, 0}}, "egypt_floor_sd/floor_c06");
    w.look({260, 210, 190}, 215, -27);
    w.run("tool.spiral");
    editor.settings.block_height = 160;
    w.drag(w.at({0, 0, 0}), w.at({192, 192, 0}));
    w.map("spiral");
    const auto spiral = editor.selection();
    REQUIRE(editor.edit("Higher", [&](MapEdit& e) { return resize(editor.document(), e, spiral, 2, true, 160, true); }));
    w.look({400, 330, 300}, 215, -20);
    w.map("spiral-higher");
    // A fence over a ramp
    editor.new_map();
    w.app->settle(5);
    w.block("Floor", {{-512, -512, -16}, {1024, 512, 0}}, "egypt_floor_sd/floor_c06");
    {
        ShapeSpec ramp;
        ramp.kind = ShapeKind::ramp, ramp.box = {{100, -200, 0}, {420, 260, 96}}, ramp.heading = Heading::east;
        w.shape("Ramp", ramp, {"egypt_floor_sd/floor_c06", "", ""});
    }
    editor.select({});
    editor.settings.texture = "egypt_walls_sd/roughbrick01";
    w.look({160, -430, 260}, 90, -30);
    w.run("tool.fence");
    w.click(w.at({-80, -120, 0})), w.click(w.at({404, -120, 92})), w.mouse(w.at({404, 120, 92}));
    w.map("fence-draw");
    w.click(w.at({404, 120, 92}));
    REQUIRE(w.bench().views().tools().confirm());
    editor.select({});
    w.map("fence");
    // One of planks, even and uneven
    editor.new_map();
    w.app->settle(5);
    w.block("Floor", {{-512, -512, -16}, {512, 512, 0}}, "egypt_floor_sd/floor_c06");
    REQUIRE(editor.edit("Fences", [&](MapEdit& e) -> Status {
        for (const bool uneven : {false, true}) {
            Fence f = usual_fence(FenceKind::planks);
            f.random = uneven, f.random_height = 6, f.random_missing = 12;
            f.corners = {{-200, uneven ? -60.0 : 80.0, 0}, {200, uneven ? -60.0 : 80.0, 0}};
            if (const auto made = add_fence(editor.document(), e, f, "wood_sd/planks_01"); !made) return made.error();
        }
        return {};
    }));
    w.look({30, -215, 120}, 94, -20);
    w.map("fence-random");
    // Each kind on painted hills
    editor.new_map();
    w.app->settle(5);
    w.block("Post", {{-520, -520, 0}, {-512, -512, 8}}, "egypt_floor_sd/floor_c06");
    REQUIRE(editor.edit("Hills", [&](MapEdit& e) -> Status {
        TerrainSpec spec;
        spec.x0 = spec.y0 = -512, spec.x1 = spec.y1 = 512, spec.texture = "egypt_floor_sd/floor_c06";
        const auto made = add_terrain(editor.document(), e, spec);
        if (!made) return made.error();
        std::vector<ObjectId> patches;
        for (const PrimitivePtr& p : editor.document().content().entities[editor.document().locate(made->front()).entity].primitives) if (p->patch()) patches.push_back(p->id);
        return e.change(patches, [&](Primitive& p) -> Status {
            for (PatchPoint& q : std::get<Patch>(p.data).points) q.position.z = 50 * std::sin(q.position.x / 75) + q.position.y * 0.3;
            return {};
        });
    }));
    REQUIRE(editor.edit("Fences", [&](MapEdit& e) -> Status {
        const auto ground = ground_of(editor.document().content());
        for (std::size_t i = 0; i < std::size(fence_kinds); ++i) {
            Fence f = usual_fence(fence_kinds[i]);
            const double y = 210 - 130 * static_cast<double>(i);
            f.corners = {{-300, y, ground(-300, y, 0).value_or(0)}, {300, y, ground(300, y, 0).value_or(0)}};
            if (const auto made = add_fence(editor.document(), e, f, i == 2 ? "egypt_walls_sd/roughbrick01" : "wood_sd/planks_01"); !made) return made.error();
        }
        return {};
    }));
    w.look({60, -600, 330}, 95, -28);
    w.map("fence-hills");
    // A base and cabinets in a room, and its balance
    editor.new_map();
    w.app->settle(5);
    {
        ShapeSpec room;
        room.kind = ShapeKind::room, room.wall = 16, room.box = {{-1000, -400, 0}, {1000, 400, 256}};
        w.shape("Room", room, {"egypt_walls_sd/stucco03", "egypt_floor_sd/floor_c06", "egypt_walls_sd/stucco02"});
    }
    w.block("Wall", {{-300, -400, 0}, {-284, 200, 256}}, "egypt_walls_sd/roughbrick01");
    w.block("Wall", {{284, -200, 0}, {300, 400, 256}}, "egypt_walls_sd/roughbrick01");
    editor.select({});
    auto& quick = w.bench().views().tools().quick;
    for (const bool axis : {true, false}) {
        w.look({axis ? 750.0 : -750.0, -390, 230}, 90, -32);
        w.run("tool.base");
        quick.base.axis = axis;
        w.click(w.at({axis ? 750.0 : -750.0, -20, 0}));
        for (int i = 0; i < 100 && quick.busy(); ++i) w.app->settle(0.1);
        editor.select({});
        if (!axis) w.map("team-base");
    }
    // A base with everything
    {
        const auto before = editor.document().history().state();
        const BaseSpec usual = quick.base;
        editor.select({});
        w.look({0, -390, 250}, 90, -32);
        w.run("tool.base");
        quick.base.axis = true, quick.base.cabinets = true, quick.base.post = true, quick.base.nests = 2;
        w.click(w.at({0, 40, 0}));
        for (int i = 0; i < 100 && quick.busy(); ++i) w.app->settle(0.1);
        w.rest();
        editor.select({});
        w.map("team-base-with");
        quick.base = usual;
        while (editor.document().history().state() != before && editor.document().history().can_undo()) w.run("edit.undo");
    }
    // A command post at a wall, and guns
    w.look({-700, 60, 170}, 90, -18);
    w.run("tool.command_post");
    quick.post.who = Builders::both;
    w.mouse(w.at({-700, 400, 60}));
    w.map("command-post");
    w.look({-130, -330, 210}, 62, -32);
    w.run("tool.mg_nest");
    w.start_drag(w.at({0, -80, 0}), w.at({80, 120, 0}));
    w.map("mg42-nest-1");
    w.mouse(w.at({80, 120, 0}), SDL_BUTTON_LEFT, false);
    w.rest();
    w.run("edit.undo");
    w.run("tool.mg_nest");
    quick.nest.ready = false;
    w.drag(w.at({0, -80, 0}), w.at({80, 120, 0}));
    w.rest();
    editor.select({});
    w.map("mg42-nest-2");
    w.run("edit.undo");
    editor.select({});
    w.look({-450, -190, 100}, -90, -14);
    w.run("tool.supplies");
    w.mouse(w.at({-450, -400, 50}));
    w.map("cabinets");
    w.run("tool.select");
    REQUIRE(editor.edit("Gold", [&](MapEdit& e) -> Status {
        const auto id = add_point_entity(e, *editor.catalogue, "team_CTF_redflag", {-500, 300, 24}, 0);
        if (!id) return id.error();
        return e.set_key(*id, "targetname", "gold_bars");
    }));
    editor.select({});
    w.look({0, -390, 250}, 90, -25);
    w.run("view.balance");
    for (int i = 0; i < 200 && w.bench().maker().checking(); ++i) w.app->settle(0.1);
    w.map("balance");
    w.bench().maker().close();
    editor.new_map();
    w.app->settle(5);
    w.block("Floor", {{-512, -512, -16}, {1024, 512, 0}}, "egypt_floor_sd/floor_c06");
    const Surfaces wall{"egypt_walls_sd/bigblock02", "egypt_walls_sd/bigblock02", "egypt_walls_sd/bigblock02"};
    int at = 0;
    for (const ShapeKind kind : {ShapeKind::block, ShapeKind::ramp, ShapeKind::stairs, ShapeKind::cylinder, ShapeKind::cone, ShapeKind::arch}) {
        ShapeSpec spec;
        spec.kind = kind;
        spec.box = {{at * 190.0 - 400, 0, 0}, {at * 190.0 - 272, kind == ShapeKind::arch ? 32.0 : 128.0, 128}};
        spec.heading = kind == ShapeKind::arch ? Heading::north : Heading::east;
        w.shape("Shape", spec, wall);
        ++at;
    }
    editor.select({});
    w.look({75, -430, 230}, 90, -22);
    w.map("shapes");
    const std::size_t shapes = editor.document().history().position();
    editor.go_to_step(1);
    at = 0;
    for (const CurveKind kind : {CurveKind::sheet, CurveKind::pipe, CurveKind::quarter, CurveKind::end_cap, CurveKind::cone}) {
        REQUIRE(editor.edit("Curve", [&](MapEdit& e) -> Status {
            Patch p = make_curve(kind, {{at * 220.0 - 400, 0, 0}, {at * 220.0 - 272, 128, 128}}, Heading::east, e.shader("egypt_walls_sd/bigblock02"));
            const auto id = e.add_primitive(editor.document().content().entities[0].id, std::move(p));
            return id ? Status() : Status(id.error());
        }));
        ++at;
    }
    static_cast<void>(shapes);
    w.map("curves");
    editor.new_map();
    w.app->settle(5);
    w.block("Floor", {{-512, -512, -16}, {1024, 512, 0}}, "egypt_floor_sd/floor_c06");
    const ObjectId post = w.block("Post", {{-300, 0, 0}, {-268, 32, 96}}, "wood_sd/planks_01");
    editor.select({post});
    w.look({-420, -330, 260}, 58, -30);
    w.run("edit.repeat");
    w.shot("repeat");
}

TEST_CASE("Pictures of the landscape for the manual", "[.][manual-pictures][land]") {
    Demo w(1500, 1060);
    Editor& editor = w.editor();
    w.rest();
TerrainTool& tool = w.tools().terrain;
    const auto fresh = [&](double size, Vec3 from, double yaw, double pitch) {
        w.run("edit.deselect"), w.run("edit.deselect"), w.run("edit.deselect");
        editor.new_map();
        w.app->settle(5);
        editor.settings.texture = "temperate_sd/grass_dense1";
        REQUIRE(editor.edit("Ground", [&](MapEdit& e) -> Status {
            TerrainSpec spec;
            spec.x1 = spec.y1 = size, spec.texture = editor.settings.texture, spec.sky = "skies/noon_sky", spec.sky_height = 2400;
            const auto made = add_terrain(editor.document(), e, spec);
            return made ? Status() : Status(made.error());
        }));
        w.app->settle(5);
        w.look(from, yaw, pitch);
        w.run("tool.terrain");
    };
    const auto height = [&](double x, double y) { return Vec3{x, y, GroundHeight(editor.document().content()).at(x, y).value_or(0)}; };
    const auto stroke = [&](Vec3 at, int frames) {
        w.mouse(w.at(at));
        w.mouse(w.at(at), SDL_BUTTON_LEFT, true);
        for (int i = 0; i < frames; ++i) w.app->draw_frame(1, 0.05f), SDL_Delay(12);
    };
    const auto let_go = [&](Vec3 at) { w.mouse(w.at(at), SDL_BUTTON_LEFT, false); };
    editor.new_map();
    w.look({-900, -900, 1000}, 45, -40);
    w.run("tool.terrain");
    tool.mode = GroundMode::create;
    w.start_drag(w.at({-400, -400, 0}), w.at({700, 600, 0}));
    w.map("ground-new");
    w.run("edit.deselect");
    fresh(2048, {-250, -350, 900}, 45, -33);
    tool.mode = GroundMode::raise, tool.radius = 380, tool.strength = 420;
    stroke({900, 900, 0}, 36);
    w.map("ground-raise");
    let_go({900, 900, 0});
    stroke({1500, 700, 0}, 24), let_go({1500, 700, 0});
    stroke({500, 1500, 0}, 26), let_go({500, 1500, 0});
    editor.settings.texture = "temperate_sd/dirt3";
    tool.mode = GroundMode::paint, tool.radius = 170;
    for (int i = 0; i < 12; ++i) {
        const Vec3 p = height(250 + i * 90, 260 + i * 25 + 60 * std::sin(i * 0.8));
        stroke(p, 2);
        if (i < 11) let_go(p);
        else w.map("ground-paint"), let_go(p);
    }
    editor.settings.texture = "temperate_sd/rock_ugly_brown";
    REQUIRE(editor.edit("Steep", [&](MapEdit& e) -> Status {
        const auto n = paint_steep(editor.document(), e, 22, editor.settings.texture);
        return n ? Status() : Status(n.error());
    }));
    tool.mode = GroundMode::paint;
    w.mouse({5, 5});
    w.map("ground-steep");
    struct Try { GroundShape shape; const char* name; double width, height; std::vector<std::pair<double, double>> points; };
    const std::vector<Try> tries{
        {GroundShape::hill, "hill", 1100, 380, {{1000, 1050}}}, {GroundShape::plateau, "plateau", 1000, 260, {{1000, 1050}}}, {GroundShape::crater, "crater", 1000, 240, {{1000, 900}}}, {GroundShape::rough, "rough", 1500, 170, {{1000, 1000}}},
        {GroundShape::road, "road", 220, 0, {{200, 350}, {900, 700}, {1200, 1300}, {1850, 1600}}}, {GroundShape::ditch, "ditch", 200, 130, {{200, 350}, {900, 700}, {1200, 1300}, {1850, 1600}}}, {GroundShape::ridge, "ridge", 200, 190, {{200, 600}, {900, 800}, {1300, 1300}, {1850, 1600}}},
        {GroundShape::hole, "hole", 420, 200, {{900, 800}}}};
    for (const Try& t : tries) {
        fresh(2048, {-60, -160, 950}, 47, -40);
        if (t.shape == GroundShape::road) {
            REQUIRE(editor.edit("Rough", [&](MapEdit& e) -> Status {
                GroundSpec spec;
                spec.shape = GroundShape::rough, spec.points = {{1024, 1024, 0}}, spec.width = 2000, spec.height = 150;
                const auto made = add_ground_shape(editor.document(), e, spec);
                return made ? Status() : Status(made.error());
            }));
            w.app->settle(5);
        }
        tool.mode = GroundMode::shape, tool.shape = t.shape;
        GroundSpec& s = tool.settings();
        s.width = t.width;
        if (t.height > 0) s.height = t.height;
        s.wall = "egypt_walls_sd/bigblock02", s.floor = "temperate_sd/dirt3";
        s.paint = t.shape == GroundShape::road ? "temperate_sd/road_gravel" : t.shape == GroundShape::rough || t.shape == GroundShape::hole ? "" : t.shape == GroundShape::crater || t.shape == GroundShape::ditch ? "temperate_sd/dirt3" : "temperate_sd/rock_ugly_brown";
        w.app->settle(0.1);
        for (const auto& [x, y] : t.points) w.click(w.at(height(x, y)));
        if (follows_path(t.shape)) w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
        INFO(t.name);
        CHECK(tool.placed());
        w.mouse({5, 5});
        w.map(std::string("shape-") + t.name);
        tool.cancel();
    }
    // Tunnels: through a mountain, below the ground, and inside.
    for (const bool above : {true, false}) {
        fresh(4096, {2048, 2048, 3000}, 90, -89);
        tool.mode = GroundMode::shape, tool.shape = GroundShape::tunnel;
        GroundSpec& s = tool.settings();
        s = GroundSpec{};
        s.shape = GroundShape::tunnel, s.above = above, s.width = 288, s.height = 208, s.wall = "egypt_walls_sd/bigblock02", s.floor = "temperate_sd/road_gravel", s.paint = "temperate_sd/dirt3", s.rock_paint = "temperate_sd/rock_ugly_brown";
        if (!above) s.deeper = 200;
        w.app->settle(0.1);
        w.click(w.at({900, 1900, 0}));
        w.click(w.at({2100, 2350, 0}));
        w.click(w.at({3200, 2100, 0}));
        if (above) w.mouse({5, 5}), w.map("tunnel-way");
        w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
        INFO(above);
        CHECK(tool.placed());
        w.mouse({5, 5});
        w.look(above ? Vec3{0, 1500, 480} : Vec3{250, 1350, 520}, above ? 21 : 38, above ? -10 : -24);
        w.map(above ? "tunnel-mountain" : "tunnel-below");
        if (above) {
            tool.cancel();
            w.run("tool.select");
            w.look({940, 1915, 90}, 20, 0);
            w.map("tunnel-inside");
            w.run("tool.terrain");
        }
        tool.cancel();
    }
    // Plants: one of each kind, then a forest.
    fresh(3072, {1500, -520, 700}, 90, -28);
    REQUIRE(editor.edit("Each", [&](MapEdit& e) -> Status {
        int i = 0;
        for (const Plant& p : plants()) {
            const auto id = e.add_entity("misc_model");
            const std::string origin = std::to_string(350 + (i % 8) * 330) + " " + std::to_string(250 + (i / 8) * 330) + " 0";
            for (const auto& [key, value] : {std::pair<const char*, std::string>{"origin", origin}, {model_solid_key, "shape"}, {"model", std::string(plant_folder) + p.file + ".md3"}}) if (auto s = e.set_key(*id, key, value); !s) return s;
            ++i;
        }
        return {};
    }));
    w.run("tool.select");
    editor.select({});
    w.map("plants");
    fresh(3072, {1536, 1500, 2600}, 90, -89);
    for (const auto& [x, y, wide, high] : {std::array{2200.0, 2300.0, 1700.0, 520.0}, std::array{700.0, 2500.0, 1300.0, 300.0}}) {
        REQUIRE(editor.edit("Hill", [&](MapEdit& e) -> Status {
            GroundSpec spec;
            spec.points = {{x, y, 0}}, spec.width = wide, spec.height = high;
            const auto made = add_ground_shape(editor.document(), e, spec);
            return made ? Status() : Status(made.error());
        }));
    }
    REQUIRE(editor.edit("Road", [&](MapEdit& e) -> Status {
        GroundSpec spec;
        spec.shape = GroundShape::road, spec.width = 200, spec.paint = "temperate_sd/road_gravel";
        for (const auto& [x, y] : {std::pair(300.0, 200.0), std::pair(1300.0, 1000.0), std::pair(1400.0, 1900.0), std::pair(900.0, 2900.0)}) spec.points.push_back(height(x, y));
        const auto made = add_ground_shape(editor.document(), e, spec);
        return made ? Status() : Status(made.error());
    }));
    REQUIRE(editor.edit("Steep", [&](MapEdit& e) -> Status {
        const auto n = paint_steep(editor.document(), e, 30, "temperate_sd/rock_ugly_brown");
        return n ? Status() : Status(n.error());
    }));
    w.app->settle(10);
    tool.mode = GroundMode::scatter, tool.radius = 420;
    const auto spread = [&](std::initializer_list<const char*> names, std::initializer_list<std::pair<double, double>> places) {
        tool.models.clear();
        for (const char* name : names) tool.models.push_back("models/spline/" + std::string(name) + ".md3");
        for (const auto& [x, y] : places) {
            const ImVec2 there = w.at(height(x, y));
            w.mouse(there), w.mouse(there, SDL_BUTTON_LEFT, true);
            w.app->settle(3);
            w.mouse(there, SDL_BUTTON_LEFT, false);
        }
    };
    spread({"oak_1", "beech_1", "ash_1", "bush_1", "bush_2"}, {{2100, 900}, {2600, 1300}, {600, 1400}, {500, 2100}, {1900, 2700}, {2500, 500}});
    spread({"grass_1", "grass_2"}, {{1800, 600}, {900, 1500}, {1000, 500}});
    spread({"rock_1", "rock_2"}, {{1900, 1700}});
    w.look({700, -260, 420}, 62, -12);
    w.map("scatter");
    w.run("tool.select");
    w.look({420, 60, 150}, 45, 0);
    w.map("landscape");
}

TEST_CASE("Pictures of things in the map for the manual", "[.][manual-pictures][things]") {
    Demo w;
    Editor& editor = w.editor();
    editor.new_map();
    w.app->settle(5);
    w.rooms();
    w.furnish();
    w.look({250, -20, 230}, 74, -30);
    w.run("place.allies");
    w.mouse(w.at({150, 150, 0}));
    w.map("spawn-place");
    w.run("edit.deselect");
    w.look({20, 230, 120}, -32, -24);
    editor.select({});
    w.map("spawn-arrow");
    editor.settings.view_mode = "lit";
    w.inside();
    w.map("lit");
    editor.settings.view_mode = "wireframe";
    w.above();
    w.map("wireframe");
    editor.settings.view_mode = "flat";
    w.map("flat");
    editor.settings.view_mode = "overdraw";
    w.map("overdraw");
    editor.settings.view_mode = "textured";
    w.look({240, 60, 70}, 90, -16);
    editor.select({w.chair});
    w.shot("collision");
    editor.select({w.lamp});
    w.inside();
    w.shot("inspector-light");
    // A door with a button, and the line between them.
    const ObjectId leaf = w.block("Leaf", {{514, 160, 0}, {526, 224, 112}}, "wood_sd/planks_dark"), knob = w.block("Knob", {{504, 240, 40}, {512, 256, 56}}, "metal_sd/plate_01");
    editor.select({leaf});
    editor.make_entity("func_door");
    const ObjectId door = editor.selection().empty() ? 0 : editor.whole(editor.selection()[0]);
    editor.select({knob});
    editor.make_entity("func_button");
    const ObjectId button = editor.selection().empty() ? 0 : editor.whole(editor.selection()[0]);
    editor.select({button, door});
    editor.connect_selection();
    w.look({300, 130, 110}, 20, -12);
    w.rest();
    editor.select({door});
    w.shot("connect");
    editor.select({});
    // Groups
    std::vector<ObjectId> some;
    for (const Entity& e : editor.document().content().entities) if (e.classname() == "misc_model" && some.size() < 3) some.push_back(e.id);
    editor.select(some);
    editor.group();
    w.look({240, 20, 130}, 90, -28);
    w.shot("groups");
    // Ways to go
    editor.new_map();
    w.app->settle(5);
    w.block("Floor", {{-512, -512, -16}, {1024, 512, 0}}, "concrete_sd/concrete_01");
    w.look({200, -760, 620}, 90, -38);
    w.run("tool.path");
    for (const Vec3 p : {Vec3{-300, -200, 0}, Vec3{0, 150, 0}, Vec3{350, 100, 0}, Vec3{500, -200, 0}, Vec3{850, 0, 0}}) w.click(w.at(p));
    w.map("path-draw");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    w.map("path");
    // Buildable, step by step
    editor.new_map();
    w.app->settle(5);
    w.block("Bank", {{-512, -300, -256}, {-96, 400, 0}}, "egypt_walls_sd/bigblock02");
    w.block("Bank", {{96, -300, -256}, {512, 400, 0}}, "egypt_walls_sd/bigblock02");
    w.block("River", {{-96, -300, -256}, {96, 400, -200}}, "egypt_floor_sd/tiles_blue");
    w.block("Planks", {{-112, 0, 0}, {112, 96, 12}}, "wood_sd/planks_01");
    editor.select({});
    w.look({-420, -330, 300}, 48, -30);
    w.run("tool.site");
    w.mouse(w.at({-60, 40, 12}));
    w.map("site-1");
    w.click(w.at({-60, 40, 12}));
    w.mouse(w.at({-240, 40, 0}));
    w.map("site-2");
    w.click(w.at({-240, 40, 0}));
    w.shot("site-3");
    // The ready-made objectives, each with its script
    for (const char* id : {"dynamite", "documents", "bridge", "command_post", "flag"}) {
        editor.new_map();
        w.app->settle(5);
        w.block("Floor", {{-640, -512, -16}, {640, 512, 0}}, "concrete_sd/concrete_01");
        TemplateOptions options;
        options.id = id;
        options.name = std::string(id) == "dynamite" ? "Old Wall" : std::string(id) == "documents" ? "Secret Documents" : std::string(id) == "bridge" ? "Bridge" : std::string(id) == "command_post" ? "Command Post" : std::string(id) == "flag" ? "Forward Flag" : "Truck";
        options.place = {0, 0, 0};
        options.texture = std::string(id) == "dynamite" ? "egypt_walls_sd/roughbrick01" : std::string(id) == "vehicle" ? "metal_sd/plate_01" : "wood_sd/planks_01";
        options.extent = editor.extent();
        INFO(id);
        REQUIRE(editor.add_objective(options));
        w.look({-350, -320, 290}, 43, -31);
        w.rest();
        editor.select({});
        w.map(std::string("objective-") + id);
        w.bench().show_script();
        w.rest();
        w.panel().frame_all();
        w.rest();
        w.window(std::string("objective-") + id + "-script", "Script");
        w.bench().actions().run("tool.select");
        ImGui::SetWindowFocus("Map");
    }
    // The truck, from the first click to a way that is changed later
    editor.new_map();
    w.app->settle(5);
    w.block("Floor", {{-1100, -900, -16}, {1300, 1100, 0}}, "temperate_sd/dirt3");
    editor.select({});
    w.look({-700, -900, 900}, 52, -38);
    w.run("tool.vehicle");
    w.click(w.at({-560, -240, 0}));
    w.click(w.at({360, -240, 0}));
    w.click(w.at({480, 640, 0}));
    w.mouse(w.at({900, 720, 0}));
    w.shot("vehicle-draw");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    w.rest();
    w.look({-800, -620, 300}, 38, -22);
    editor.select({});
    w.rest();
    w.map("objective-vehicle");
    const auto truck = [&] { for (const Entity& e : editor.document().content().entities) if (e.find("_vehicle")) return e.id; return ObjectId{0}; }();
    REQUIRE(truck);
    editor.select({truck});
    w.rest();
    w.window("vehicle-inspector", "Inspector");
    w.tools().change_vehicle(*find_vehicle(editor.document().content(), truck));
    w.look({-700, -900, 900}, 52, -38);
    w.drag(w.at({360, -240, 0}), w.at({560, -400, 0}));
    w.map("vehicle-change");
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    // A roadblock and gold for it
    editor.select({});
    w.run("tool.roadblock");
    w.mouse(w.at({140, -200, 0}));
    w.shot("roadblock-draw");
    w.click(w.at({140, -200, 0}));
    w.rest();
    w.run("tool.cargo");
    w.mouse(w.at({-300, 500, 0}));
    w.shot("gold-draw");
    w.click(w.at({-300, 500, 0}));
    w.rest();
    editor.select({});
    w.look({-250, -620, 260}, 50, -24);
    w.rest();
    w.map("roadblock");
    w.look({-790, -330, 230}, 25, -33);
    w.rest();
    w.map("gold-truck");
    editor.select({truck});
    w.rest();
    w.window("vehicle-settings", "Inspector");
    editor.select({});
    w.look({-700, -900, 900}, 52, -38);
    w.bench().show_script();
    w.rest();
    for (const auto& n : editor.script.graph().nodes) if (n->kind == NodeKind::event && n->block == "roadblock_1" && n->name == "built") w.panel().show_node(n->id);
    w.rest();
    w.window("roadblock-script", "Script");
    for (const auto& n : editor.script.graph().nodes) if (n->kind == NodeKind::event && n->block == "truck_1" && !n->args.empty() && n->args[0] == "drive") w.panel().show_node(n->id);
    w.rest();
    w.window("objective-vehicle-script", "Script");
    w.bench().actions().run("tool.select");
    ImGui::SetWindowFocus("Map");
    w.run("script.objective");
    w.shot("objective-window");
}

TEST_CASE("Pictures of the panels for the manual", "[.][manual-pictures][panels]") {
    Demo w;
    Editor& editor = w.editor();
    Workbench& bench = w.bench();
    editor.new_map();
    w.rest();
    w.rooms();
    w.furnish();
    w.inside();
    const auto front = [&](const char* name) { ImGui::SetWindowFocus(name), w.app->settle(0.1); };
    // Assets
    AssetBrowser& browser = bench.browser();
    editor.library = w.dir / "data";
    write_own_assets(w.dir);
    browser.show_imported();
    w.rest();
    w.window("import-empty", "Assets");
    editor.import_assets({w.dir / "mine"});
    w.rest();
    browser.choose("models/imported/crate/crate.md3", AssetKind::model);
    w.rest();
    w.window("import-assets", "Assets");
    editor.remove_imported_asset("textures/imported/mine/blue_bricks.tga", "textures/imported/mine/blue_bricks");
    w.rest();
    editor.library.clear();
    editor.mount();
    w.rest();
    browser.set_kind(AssetKind::texture);
    w.rest();
    w.window("assets-all", "Assets");
    browser.set_folder("textures/egypt_walls_sd");
    w.rest();
    w.window("assets-folder", "Assets");
    browser.set_folder("");
    browser.set_kind(AssetKind::model);
    w.rest();
    w.window("assets-models", "Assets");
    browser.set_kind(AssetKind::sound);
    if (const auto& list = *editor.asset_list; true) if (const auto one = std::find_if(list.begin(), list.end(), [](const AssetItem& i) { return i.kind == AssetKind::sound; }); one != list.end()) browser.choose(one->name, AssetKind::sound);
    w.rest();
    w.window("assets-sounds", "Assets");
    browser.set_kind(AssetKind::texture);
    browser.set_search("wood");
    w.rest();
    w.window("assets-search", "Assets");
    browser.set_search("");
    // Inspector of a brush, a spawn point and the world
    editor.select({w.crate});
    front("Inspector");
    w.shot("inspector-brush");
    editor.select({});
    front("History");
    w.rest();
    w.window("history", "History");
    front("Outliner");
    w.rest();
    w.window("outliner", "Outliner");
    // Something is wrong on purpose
    w.model("models/mapobjects/not_there.md3", {120, 120, 0});
    w.block("Twice", {{40, 300, 0}, {104, 364, 64}}, "missing_sd/not_there");
    REQUIRE(editor.edit("No solid", [&](MapEdit& e) { return e.set_key(w.table, "_solid", ""); }));
    front("Problems");
    w.shot("problems");
    for (int i = 0; i < 3; ++i) editor.undo();
    front("Compile");
    w.rest();
    w.window("compile-options", "Compile");
    std::filesystem::create_directories(w.dir / "maps");
    editor.save(w.dir / "maps/two_rooms.map", true);
    REQUIRE(w.app->settle(20));
    w.run("play.compile");
    CHECK(w.app->settle(120));
    for (const std::string& line : bench.play().log()) if (line.find("WARN") != std::string::npos || line.find("rror") != std::string::npos) std::printf("%s\n", line.c_str());
    INFO(bench.play().verdict());
    CHECK(bench.play().good());
    w.shot("compiled");
    editor.settings.view_mode = "lightmap";
    editor.select({});
    w.map("lightmap");
    editor.settings.view_mode = "game";
    w.map("game");
    w.run("play.portals");
    editor.settings.view_mode = "textured";
    w.above();
    w.map("portals");
    w.run("play.portals");
    // A hole in the wall
    const auto wall = std::find_if(editor.document().content().entities[0].primitives.begin(), editor.document().content().entities[0].primitives.end(), [&](const PrimitivePtr&) { return true; });
    static_cast<void>(wall);
    w.look({250, 190, 90}, 180, -5);
    w.run("tool.opening");
    w.click(w.at({0, 192, 50}));
    w.run("edit.deselect"), w.run("edit.deselect");
    editor.save({}, true);
    w.app->settle(20);
    w.run("play.compile");
    w.app->settle(120);
    INFO(bench.play().verdict());
    w.look({-420, -260, 420}, 36, -28);
    w.shot("leak");
    editor.undo();
    editor.save({}, true);
    w.app->settle(20);
    // The sky
    REQUIRE(editor.edit("Sky", [&](MapEdit& e) -> Status {
        for (const Entity& entity : std::vector<Entity>(editor.document().content().entities)) {
            for (const PrimitivePtr& p : entity.primitives) {
                if (!p->brush()) continue;
                const Aabb box = editor.scene().objects()[*editor.scene().find(p->id)].bounds;
                if (box.min.z < 190) continue;
                for (std::uint32_t f = 0; f < p->brush()->faces.size(); ++f) if (auto s = e.set_face_shader(p->id, f, "skies/evening_sky"); !s) return s;
            }
        }
        return {};
    }));
    editor.save({}, true);
    w.app->settle(20);
    w.inside();
    bench.sky().shown = true;
    bench.sky().compile();
    w.app->settle(120);
    editor.settings.view_mode = "game";
    w.shot("sky-window");
    bench.sky().shown = false;
    {
        const std::filesystem::path map = editor.path();
        REQUIRE(save_file(map.parent_path() / (path_to_utf8(map.stem()) + ".objdata"), "wm_mapdescription axis \"The Allies want the documents in the old house.*Hold them off until the time is over.\"\nwm_objective_axis_desc 1 \"Do not let the Allies blow up the gate.\"\nwm_objective_axis_desc 2 \"Guard the documents on the upper floor.\"\n"));
        REQUIRE(editor.script.edit("Objectives", [](Graph& g) {
            add_script_text(g, "game_manager\n{\n\tspawn\n\t{\n\t\twm_number_of_objectives 2\n\t\t// 1: The gate\n\t\twm_objective_status 1 0 0\n\t\t// 2: The documents\n\t\twm_objective_status 2 0 0\n\t}\n}\n");
            return Status{};
        }));
    }
    w.run("file.release");
    bench.release().make_loading_picture();
    w.app->settle(120);
    bench.release().make_command_map();
    w.app->settle(120);
    w.shot("release");
    bench.release().make_radar();
    w.app->settle(20);
    w.window("release-window", "Release");
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
}

TEST_CASE("Pictures of the windows and the settings for the manual", "[.][manual-pictures][windows]") {
    const auto each = [](const char* name, const char* window, const std::function<void(Demo&)>& open) {
        Demo w(1500, 1080);
        w.editor().new_map();
        w.rest();
        w.rooms();
        w.furnish();
        w.above();
        open(w);
        w.rest();
        if (window) w.window(name, window);
        else w.shot(name);
        return w.editor().settings.text_size;
    };
    each("first-map", nullptr, [](Demo& w) { w.run("help.first_map"); });
    each("preferences", "Preferences", [](Demo& w) { w.run("edit.preferences"); });
    each("map-format", "Map format", [](Demo& w) { w.run("file.format"); });
    each("shortcuts", "Keyboard shortcuts", [](Demo& w) { w.run("edit.shortcuts"); });
    each("palette", nullptr, [](Demo& w) { w.run("edit.palette"); });
    each("setup", nullptr, [](Demo& w) { w.bench().setup().open(); });
    each("high-contrast", nullptr, [](Demo& w) { w.editor().settings.high_contrast = true, apply_theme(20, 1, {true, true, true}); });
    each("context-menu", nullptr, [](Demo& w) {
        w.editor().select({w.crate});
        w.look({330, 210, 150}, 150, -24);
        const ImVec2 at = w.at({104, 330, 40});
        w.mouse(at), w.mouse(at, SDL_BUTTON_RIGHT, true), w.mouse(at, SDL_BUTTON_RIGHT, false);
    });
    each("things-list", nullptr, [](Demo& w) { w.click({83, 1015}); });
    Demo w;
    json list = json::array();
    for (const Action& a : w.bench().actions().all()) list.push_back({{"id", a.id}, {"name", a.name}, {"help", a.help}, {"keys", key_text(a.keys)}});
    CHECK(save_file(path_from_utf8(std::string(std::getenv("SPLINE_MANUAL")) + "/commands.json"), list.dump(1) + "\n", {.backups = 0}));
}

TEST_CASE("Pictures of the script window for the manual", "[.][manual-pictures][script]") {
    Demo w(1500, 1080);
    Editor& editor = w.editor();
    ScriptPanel& panel = w.panel();
    REQUIRE(editor.open_practice());
    w.rest();
    w.look({250, -760, 420}, 90, -30);
    w.map("practice");
    w.bench().show_script();
    w.rest();
    w.shot("script-empty");
    const auto write = [&](const char* text) {
        editor.script.clear();
        REQUIRE(editor.script.edit("Script", [&](Graph& g) {
            add_script_text(g, text);
            return Status{};
        }));
        panel.forget_test(), panel.hide_bottom();
        w.rest();
    };
    const auto node = [&](std::string_view name) {
        for (const auto& n : editor.script.graph().nodes) if (n->name == name) return n->id;
        return NodeId{0};
    };
    write("mat\n{\n\tactivate\n\t{\n\t\ttrigger gate open\n\t}\n}\n\ngate\n{\n\ttrigger open\n\t{\n\t\tgotomarker gate_open 60 wait\n\t\tplaysound sound/world/alarm_01.wav\n\t\twm_announce \"^3The gate ^7is open!\"\n\t\twait 5000\n\t\tgotomarker gate_closed 60 wait\n\t}\n}\n");
    w.shot("script-window");
    REQUIRE(editor.script.edit("Groups", [&](Graph& g) {
        std::vector<NodeId> events;
        for (const auto& n : g.nodes) if (n->kind == NodeKind::event) events.push_back(n->id);
        for (const NodeId e : events) add_group(g, connected_nodes(g, e), g.find(e)->block == "gate" ? "The gate opens" : "The button");
        return Status{};
    }));
    NodeId big = 0;
    for (const auto& n : editor.script.graph().nodes) if (n->text == "The gate opens") big = n->id;
    w.rest();
    panel.frame_all();
    panel.select(big);
    w.shot("script-groups");
    panel.set_all_open(false);
    w.rest();
    panel.frame_all();
    w.shot("script-groups-closed");
    editor.script.undo(), editor.script.undo();
    w.rest();
    panel.show_node(node("wm_announce"));
    w.shot("script-colors");
    panel.show_node(node("gotomarker"));
    w.rest();
    w.window("script-settings", "Script");
    panel.open_search("");
    w.rest();
    w.window("script-list", "Script");
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    panel.open_search("wait 2 s, then announce The gate opens, then trigger gate open");
    w.rest();
    w.window("script-sentence", "Script");
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    panel.open_ideas();
    w.rest();
    w.window("script-ideas", "Script");
    ImGui::ClosePopupsOverWindow(nullptr, false);
    w.rest();
    panel.test_run({{1000, "mat", "activate", ""}});
    panel.show_tab(1);
    w.shot("test-run");
    panel.forget_test(), panel.hide_bottom();
    panel.set_view(ScriptPanel::View::both);
    w.app->settle(1);
    panel.show_node(node("wm_announce"));
    w.app->settle(1);
    w.rest();
    w.window("script-text", "Script");
    panel.set_view(ScriptPanel::View::text);
    w.app->settle(1);
    TextView& text = panel.text_view();
    ScriptText& typed = editor.script.text;
    const auto at_end = [&](std::string_view word) {
        text.go_to_line(typed.buffer.line_of(typed.buffer.text().find(word)));
        text.take_keys();
        w.rest();
        w.key(SDLK_END, SDL_SCANCODE_END);
    };
    at_end("wm_announce");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    typed.edit([](TextBuffer& b, TextCaret& c) { for (const char* s : {"p", "l", "a", "y"}) type_text(b, c, s); });
    w.rest();
    text.open_offers();
    w.rest();
    w.shot("script-text-suggest");
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    typed.edit([](TextBuffer& b, TextCaret& c) { for (const char* s : {"s", "u", "o", "n", "d", " ", "s", "o", "u", "n", "d", "/", "w", "o", "r", "l", "d", "/", "a", "l", "a", "r", "m", "_", "0", "1", ".", "w", "a", "v"}) type_text(b, c, s); });
    w.app->settle(1);
    at_end("wait 5000");
    for (int i = 0; i < 40; ++i) w.app->settle(0.05), SDL_Delay(20);
    w.window("script-text-mistake", "Script");
    panel.set_view(ScriptPanel::View::nodes);
    w.rest();
    write("mat\n{\n\tactivate\n\t{\n\t\ttrigger gate opne\n\t\twm_anounce \"Hello\"\n\t\twait\n\t}\n}\n\ngate\n{\n\ttrigger open\n\t{\n\t\tgotomarker gate_opened 60 wait\n\t}\n}\n");
    panel.show_tab(2);
    w.shot("script-problems");
    // Numbers, a decision and a function
    editor.script.clear();
    REQUIRE(editor.script.edit("Numbers", [&](Graph& g) {
        add_script_text(g, "radar\n{\n\tdeath\n\t{\n\t\twait 500\n\t}\n}\n");
        g.variables.push_back({"radars_gone", "", 0, "How many of the two are destroyed"});
        const auto add = [&](NodeKind kind, const char* name, std::vector<std::string> args, float x, float y) {
            GraphNode n;
            n.kind = kind, n.name = name, n.args = std::move(args), n.x = x, n.y = y;
            return g.add(std::move(n));
        };
        NodeId wait = 0;
        for (const auto& n : g.nodes) if (n->name == "wait") wait = n->id;
        const GraphNode at = *g.find(wait);
        const NodeId count = add(NodeKind::action, "globalaccum", {"$radars_gone", "inc", "1"}, at.x, at.y + 90), check = add(NodeKind::flow, "branch", {"$radars_gone", "==", "2"}, at.x, at.y + 180);
        const NodeId both = add(NodeKind::action, "wm_announce", {"^2Both radars are destroyed!"}, at.x - 150, at.y + 290), one = add(NodeKind::action, "wm_announce", {"One radar is left."}, at.x + 190, at.y + 290);
        for (const GraphWire& wire : {GraphWire{wait, count, 0, 0}, GraphWire{count, check, 0, 0}, GraphWire{check, both, 0, 0}, GraphWire{check, one, 1, 0}}) if (auto s = g.connect(wire); !s) return s;
        return Status{};
    }));
    panel.hide_bottom();
    w.rest();
    panel.frame_all();
    w.rest();
    panel.select(node("branch"));
    w.rest();
    w.window("variables", "Script");
    // Two scripts of one thing that cut each other short
    write("gate\n{\n\ttrigger open\n\t{\n\t\tgotomarker gate_open 30 wait\n\t\twait 4000\n\t\tgotomarker gate_closed 30 wait\n\t}\n\ttrigger alarm\n\t{\n\t\twait 1000\n\t\tplaysound sound/world/alarm_01.wav\n\t}\n}\n");
    panel.test_run({{0, "gate", "trigger", "open"}, {2000, "gate", "trigger", "alarm"}});
    panel.show_tab(1);
    w.shot("cut-short");
    // A lesson
    w.bench().show_learn();
    w.bench().learn().start(*editor.lessons->find(editor.lessons->all()[0].id));
    w.rest();
    w.shot("lesson");
    w.run("help.learn");
    w.shot("lessons");
}

TEST_CASE("Pictures of the bots for the manual", "[.][manual-pictures][bots]") {
    Demo w(1700, 1060);
    Editor& editor = w.editor();
    editor.new_map();
    w.rest();
    w.rooms();
    w.furnish();
    editor.settings.texture = "egypt_walls_sd/roughbrick01";
    TemplateOptions options;
    options.id = "dynamite", options.name = "Old Wall", options.place = {720, 260, 0}, options.texture = "egypt_walls_sd/bigblock02", options.extent = editor.extent();
    REQUIRE(editor.add_objective(options));
    w.rest();
    editor.select({});
    w.run("bots.generate");
    w.app->settle(30);
    w.bench().show_bots();
    w.run("tool.bots");
    BotPanel& panel = w.bench().bots();
    panel.show_tab(0);
    w.above();
    w.look({-60, -40, 330}, 38, -35), w.shot("bots-waypoints");
    REQUIRE(editor.bots.edit("Add", [&](BotData& d) {
        for (const Suggestion& s : editor.bots.checked().suggestions) d.goals.goals.push_back(std::make_shared<const BotGoal>(s.goal));
        return Status{};
    }));
    const char* names[] = {"", "bots-goals", "bots-reactions", "bots-routes", "bots-checks"};
    for (int tab = 1; tab < 5; ++tab) {
        panel.show_tab(tab);
        w.app->settle(0.1);
        w.rest();
        w.window(names[tab], "Bots");
    }
}

TEST_CASE("Pictures of what nodes do in the map, for the manual", "[.][manual-pictures][effects]") {
    Demo w(1700, 1000);
    Editor& editor = w.editor();
    REQUIRE(editor.open_practice());
    // Colours that tell the things apart.
    w.rest();
    const auto named = [&](std::string_view name, const char* key = "targetname") -> const Entity* {
        for (const Entity& e : editor.document().content().entities) if (const std::string* v = e.find(key); v && *v == name) return &e;
        return nullptr;
    };
    const auto place = [&](std::string_view name) {
        const Entity* e = named(name);
        REQUIRE(e);
        const std::vector one{e->id};
        if (e->primitives.empty()) {
            Vec3 at;
            const std::string* text = e->find("origin");
            REQUIRE(text);
            REQUIRE(std::sscanf(text->c_str(), "%lf %lf %lf", &at.x, &at.y, &at.z) == 3);
            return at;
        }
        const Aabb b = bounds_of(editor.document(), one); return (b.min + b.max) * 0.5;
    };
    editor.settings.tool_surfaces = false;
    const auto half = [&] { // the middle of the 3D view
        for (int i = 0; i < 3; ++i) w.app->draw_frame(1, 0.016f);
        SDL_Delay(120);
        w.app->settle(10);
        w.app->draw_frame(1, 0.016f);
        const Image all = w.app->picture();
        const ImVec2 middle = w.middle();
        Image part;
        part.width = 520, part.height = 400;
        const int x0 = static_cast<int>(middle.x) - part.width / 2, y0 = static_cast<int>(middle.y) - part.height / 2;
        for (int y = 0; y < part.height; ++y) {
            const auto* from = all.rgba.data() + (static_cast<std::size_t>(y0 + y) * static_cast<std::size_t>(all.width) + static_cast<std::size_t>(x0)) * 4;
            part.rgba.insert(part.rgba.end(), from, from + static_cast<std::size_t>(part.width) * 4);
        }
        return part;
    };
    struct Effect { const char* key; const char* at; Vec3 from; double yaw, pitch; std::function<Status(MapEdit&, const Entity&)> change; };
    const auto move = [](Vec3 by) { return [=](MapEdit& e, const Entity& t) { return e.transform(std::vector{t.id}, Transform::move(by), true); }; };
    const auto turn = [&](double degrees) { return [=, &editor](MapEdit& e, const Entity& t) { const Aabb b = bounds_of(editor.document(), std::vector{t.id}); return e.transform(std::vector{t.id}, Transform::rotate({0, 0, 1}, degrees, (b.min + b.max) * 0.5), true); }; };
    const auto gone = [](MapEdit& e, const Entity& t) { return e.remove(std::vector{t.id}); };
    const Vec3 to_gate = place("gate_open") - place("gate_closed"), away = place("truck_path3") - place("truck_path1");
    const std::vector<Effect> effects{
        {"gotomarker", "gate", {-230, -230, 130}, 45, -20, move(to_gate)}, {"setspeed", "gate", {-230, -230, 130}, 45, -20, move({0, 0, 80})},
        {"setposition", "gate", {-230, -230, 130}, 45, -20, move(to_gate)}, {"faceangles", "gate", {-230, -230, 130}, 45, -20, turn(90)}, {"setrotation", "gate", {-230, -230, 130}, 45, -20, turn(40)},
        {"remove", "gate", {-230, -230, 130}, 45, -20, gone}, {"setmodelfrombrushmodel", "gate", {-230, -230, 130}, 45, -20, {}},
        {"followspline", "truck", {-150, -560, 330}, 60, -26, move(away)}, {"followpath", "truck", {-150, -560, 330}, 60, -26, move(away)},
        {"setstate", "crate", {-170, -190, 120}, 48, -22, gone}, {"delete", "crate", {-170, -190, 120}, 48, -22, gone}, {"kill", "generator", {-150, -200, 110}, 52, -18, gone}, {"alertentity", "radar", {-150, -200, 110}, 52, -18, gone},
        {"construct", "bridge", {-260, -280, 200}, 48, -26, {}},
    };
    for (const Effect& effect : effects) {
        INFO(effect.key);
        const Vec3 middle = place(effect.at);
        w.look(middle + effect.from, effect.yaw, effect.pitch);
        Image before = half();
        const bool swapped = std::string_view(effect.key) == "construct";
        REQUIRE(editor.edit("Effect", [&](MapEdit& e) -> Status {
            const Entity thing = *named(effect.at);
            if (swapped) return e.remove(std::vector{thing.id});
            if (effect.change) return effect.change(e, thing);
            // The gate looks like the thing called shape.
            const Vec3 by = middle - place("shape");
            if (auto s = e.remove(std::vector{thing.id}); !s) return s;
            return e.transform(std::vector{named("shape")->id}, Transform::move(by), true);
        }));
        Image after = half();
        editor.undo();
        if (swapped) std::swap(before, after);
        Image both;
        both.width = before.width * 2 + 12, both.height = before.height;
        for (int y = 0; y < both.height; ++y) {
            const auto row = [&](const Image& i) { both.rgba.insert(both.rgba.end(), i.rgba.begin() + y * i.width * 4, i.rgba.begin() + (y + 1) * i.width * 4); };
            row(before);
            both.rgba.insert(both.rgba.end(), 12 * 4, 255);
            row(after);
        }
        const auto file = path_from_utf8(w.folder + "effects/" + manual_page(effect.key) + ".png");
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        CHECK(save_file(file, encode_small_png(both), {.backups = 0}));
    }
}

TEST_CASE("Pictures of the windows that do a lot in one step, for the manual", "[.][manual-pictures][make]") {
    Demo w(1500, 1060);
    Editor& editor = w.editor();
    Maker& maker = w.bench().maker();
    using Page = Maker::Page;
    w.rest();
    const auto fresh = [&] {
        maker.close();
        w.run("edit.deselect"), w.run("edit.deselect");
        editor.new_map();
        editor.script.clear();
        w.app->settle(5);
    };
    const auto box = [&](Vec3 a, Vec3 b, const char* texture) { return w.block("Block", {a, b}, texture); };
    const auto show = [&](const char* name) {
        w.app->settle(20);
        w.map(name);
    };

    // A wall with a hole
    fresh();
    box({-400, -600, -16}, {700, 500, 0}, "egypt_floor_sd/floor_c06");
    const ObjectId wall = box({-300, 0, 0}, {420, 32, 256}, "egypt_walls_sd/roughbrick01");
    w.look({-150, -480, 190}, 72, -10);
    editor.select({wall});
    maker.open(Page::breaking);
    maker.breaking.by = BreakBy::dynamite, maker.breaking.stuff = BreakStuff::brick, maker.breaking.hole = true, maker.breaking.rubble = true, maker.breaking.width = 150, maker.breaking.height = 140;
    maker.breaking.place = Vec3{190, 16, 60};
    maker.objective = true, maker.objective_name = "Bunker Wall", maker.change();
    show("break");
    maker.objective = false, maker.change();
    w.app->settle(10);
    REQUIRE(maker.keep());
    editor.select({});
    show("break-done");

    // Behaviour and scale
    fresh();
    box({-400, -400, -16}, {600, 600, 0}, "egypt_floor_sd/floor_c06");
    const ObjectId platform = box({120, 60, 0}, {280, 220, 16}, "metal_sd/plate_01");
    w.look({-260, -300, 260}, 45, -22);
    editor.select({platform});
    maker.open(Page::behaviour);
    show("behaviour");
    maker.open(Page::scale);
    maker.factor = {1.5, 1.5, 1.5}, maker.change();
    show("scale");

    // One half becomes both
    fresh();
    box({-900, -450, -16}, {0, 450, 0}, "temperate_sd/dirt3");
    box({-760, 60, 0}, {-460, 300, 150}, "egypt_walls_sd/roughbrick01");
    box({-780, 40, 150}, {-440, 320, 166}, "metal_sd/plate_01");
    box({-330, -380, 0}, {-180, -40, 64}, "temperate_sd/rock_grayvar");
    box({-230, 200, 0}, {-60, 232, 110}, "egypt_walls_sd/roughbrick01");
    REQUIRE(editor.edit("Spawns", [&](MapEdit& e) -> Status {
        for (const double y : {-250.0, -170.0, -90.0}) if (auto made = add_point_entity(e, *editor.catalogue, "team_CTF_redspawn", {-700, y, 32}); !made) return made.error();
        return {};
    }));
    w.look({-290, -1180, 860}, 90, -40);
    w.run("edit.deselect");
    maker.open(Page::symmetry);
    show("symmetry");
    maker.close();

    // Balls and rocks
    fresh();
    box({-400, -400, -16}, {700, 700, 0}, "temperate_sd/dirt3");
    unsigned seed = 0;
    for (const auto& [kind, at, size, texture] : {std::tuple{ShapeKind::ball, Vec3{0, 200, 0}, 128.0, "metal_sd/plate_01"}, std::tuple{ShapeKind::rock, Vec3{190, 120, 0}, 144.0, "temperate_sd/rock_ugly_brown"}, std::tuple{ShapeKind::rock, Vec3{330, 330, 0}, 200.0, "temperate_sd/rock_grayvar"}, std::tuple{ShapeKind::rock, Vec3{190, 10, 0}, 64.0, "temperate_sd/rock_ugly_brown"}}) {
        ShapeSpec s;
        s.kind = kind, s.box = {at, at + Vec3{size, size, size * (kind == ShapeKind::ball ? 1 : 0.7)}}, s.sides = 12, s.seed = ++seed;
        w.shape("Ball", s, {texture, texture, texture});
    }
    w.look({-120, -260, 210}, 55, -18);
    show("balls");

    // A real place, which is made up here
    fresh();
    maker.open(Page::place);
    maker.place.set(town(0.3));
    w.app->settle(10);
    w.look({-1500, -4300, 2300}, 62, -24);
    show("real-place");
    REQUIRE(maker.keep());
    w.look({500, -900, 420}, 75, -8);
    show("real-place-street");

    // Landscapes
    for (const auto& [name, theme, kind, wet] : {std::tuple{"land-hills", 0, LandKind::hills, false}, std::tuple{"land-coast", 0, LandKind::coast, true}}) {
        fresh();
        maker.theme = theme, maker.land.ground.clear(), maker.land.water = wet ? "x" : "";
        maker.open(Page::landscape);
        maker.land.kind = kind, maker.change();
        w.app->settle(10);
        w.look({-3300, -5200, 3300}, 50, -28);
        show(name);
    }
    fresh();
    maker.theme = 0, maker.land.ground.clear(), maker.land.water.clear(), maker.land.plants.clear();
    maker.open(Page::landscape);
    maker.land.kind = LandKind::hills, maker.change();
    w.app->settle(10);
    REQUIRE(maker.keep());
    // A plan on it
    maker.open(Page::plan);
    maker.plan.stages = {{"bridge", "River Bridge", {}, {}, true}, {"dynamite", "Main Gate", {}, {}, true}, {"documents", "Secret Plans", {}, {}, false}};
    maker.change();
    w.app->settle(10);
    w.look({-1500, -2300, 1500}, 60, -28);
    show("plan");
    REQUIRE(maker.keep());
    editor.select({});
    w.bench().show_script();
    w.rest();
    w.panel().frame_all();
    w.shot("plan-script");
    ImGui::SetWindowFocus("Map");
    w.rest();
    maker.open(Page::numbers);
    show("numbers");
    maker.open(Page::kinds);
    show("kinds");

    // Ground that fits a building
    fresh();
    REQUIRE(editor.edit("Ground", [&](MapEdit& e) -> Status {
        TerrainSpec spec;
        spec.x1 = spec.y1 = 2048, spec.texture = "temperate_sd/grass_dense1", spec.sky = "skies/noon_sky", spec.sky_height = 2400;
        if (auto made = add_terrain(editor.document(), e, spec); !made) return made.error();
        GroundSpec rough;
        rough.shape = GroundShape::rough, rough.points = {{1024, 1024, 0}}, rough.width = 1900, rough.height = 260;
        const auto made = add_ground_shape(editor.document(), e, rough);
        return made ? Status() : Status(made.error());
    }));
    const ObjectId house = box({820, 820, 60}, {1180, 1120, 300}, "egypt_walls_sd/stucco03");
    w.look({250, 60, 620}, 52, -22);
    editor.select({house});
    show("fit-before");
    maker.fit_ground_to_selection();
    editor.select({});
    show("fit-after");

    // Names, in the map and the script
    fresh();
    w.rooms();
    w.furnish();
    w.above();
    const ObjectId button = box({300, 368, 40}, {332, 384, 72}, "metal_sd/rust_01");
    REQUIRE(editor.edit("Button", [&](MapEdit& e) -> Status {
        const auto made = make_entity(editor.document(), e, std::vector<ObjectId>{button}, "func_button");
        return made ? e.set_key(*made, "targetname", "gate_button") : Status(made.error());
    }));
    w.thing("target_relay", {200, 100, 60}, {{"targetname", "main_gate"}});
    maker.replace = ReplaceSpec{}, maker.replace.find = "stucco", maker.replace.with = "egypt_walls_sd/roughbrick01";
    maker.open(Page::replace);
    show("replace");
    maker.open(Page::recipes);
    maker.recipe = "countdown", maker.answers = {"gate_button", "main_gate", "10", "The gate opens in # seconds"};
    show("recipes");
    REQUIRE(maker.add_recipe_now());
    maker.rename("main_gate");
    maker.new_name = "north_gate";
    ImGui::SetWindowFocus("Map");
    show("rename");
    maker.close();
    w.bench().show_script();
    w.panel().hide_bottom();
    w.rest();
    w.shot("recipe-script");
    w.panel().find("gate");
    w.rest();
    w.shot("script-find");
}

// Its map is painted by us, so nothing comes from a server.
TEST_CASE("Pictures of the World tab for the manual", "[.][manual-pictures][world]") {
    Book w(1500, 900);
    WorldPanel& world = w.bench().world();
    PlacePanel& place = w.bench().maker().place;
    const TempDir kept;
    place.cache = kept.path();
    world.web = painted_web(city());
    w.run("window.world");
    place.spec.width = 220, place.spec.depth = 160, place.spec.turn = -11.5;
    world.go({5.5, 47.25}, 17.2, "Little town, Nowhere");
    w.editor().settings.world_saved = {{"The old mill", 5.5031, 47.2509, 17}};
    for (int i = 0; i < 1000 && (i < 5 || world.loading()); ++i) w.app->settle(1), std::this_thread::sleep_for(std::chrono::milliseconds(10));
    w.window("world", "World");
}
