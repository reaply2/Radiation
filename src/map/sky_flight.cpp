#include "map/sky_flight.h"

#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/bsp.h"
#include "map/tokenizer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace spline {
namespace {

constexpr int size = SkyHeights::size;
constexpr float none = SkyHeights::none;

bool two_numbers(const std::string& text, double& a, double& b) {
    return std::sscanf(text.c_str(), "%lf %lf", &a, &b) == 2 && std::isfinite(a) && std::isfinite(b); // as G_SpawnVector2D
}

std::optional<MapArea> area_from(const std::string* mins, const std::string* maxs) {
    MapArea out;
    if (!mins || !maxs || !two_numbers(*mins, out.left, out.top) || !two_numbers(*maxs, out.right, out.bottom)) return std::nullopt;
    return out;
}

// One solid thing on a vertical line.
struct Span {
    float low, high;
    bool sky;   // its lower side
    bool water; // only for the ground
};

} // namespace

MapArea area_around(const Aabb& box) {
    const Vec3 middle = box.center();
    const double half = std::ceil(std::max(box.max.x - box.min.x, box.max.y - box.min.y) * 1.04 / 2 / 64) * 64, x = std::round(middle.x / 64) * 64, y = std::round(middle.y / 64) * 64;
    return {x - half, y + half, x + half, y - half};
}

MapAreaKeys keys_of(const MapArea& a) {
    const auto pair = [](double x, double y) { return std::to_string(static_cast<long>(x)) + " " + std::to_string(static_cast<long>(y)); };
    return {pair(a.left, a.top), pair(a.right, a.bottom)};
}

std::optional<MapArea> area_of(const Entity& world) { return area_from(world.find("mapcoordsmins"), world.find("mapcoordsmaxs")); }

Aabb solid_bounds(const MapContent& map) {
    Aabb out;
    for (const Entity& e : map.entities) {
        for (const PrimitivePtr& p : e.primitives) {
            if (const Brush* b = p->brush()) {
                const BrushShape shape = build_shape(*b);
                if (shape.usable()) out.add(shape.bounds.min), out.add(shape.bounds.max);
            } else if (const Patch* patch = p->patch()) {
                for (const auto& point : patch->points) out.add(point.position);
            }
        }
    }
    return out;
}

bool add_map_area(MapContent& map) {
    if (map.entities.empty()) return false;
    Entity& world = map.entities[0];
    if (const auto now = area_of(world); now && now->valid()) return false;
    const Aabb box = solid_bounds(map);
    if (box.empty()) return false;
    std::erase_if(world.keys, [](const KeyValue& kv) { return iequals(kv.key, "mapcoordsmins") || iequals(kv.key, "mapcoordsmaxs"); });
    const MapAreaKeys keys = keys_of(area_around(box));
    for (const auto& [key, value] : {std::pair("mapcoordsmins", keys.mins), std::pair("mapcoordsmaxs", keys.maxs)}) {
        KeyValue kv;
        kv.key = key, kv.value = value;
        world.keys.push_back(std::move(kv));
    }
    return true;
}

// The same questions as CG_GenerateTracemap in bg_tracemap.c asks with traces.
Result<SkyHeights> read_sky_heights(std::string_view data) {
    const auto parsed = parse_bsp(data);
    if (!parsed) return parsed.error();
    const auto number = [&](std::size_t at) {
        std::int32_t v = 0;
        if (at + 4 <= data.size()) std::memcpy(&v, data.data() + at, 4);
        return static_cast<std::int64_t>(v);
    };
    struct Lump {
        std::size_t from = 0, record = 1;
        std::int64_t count = 0;
        std::size_t at(std::int64_t i) const { return from + static_cast<std::size_t>(i) * record; }
        bool has(std::int64_t i) const { return i >= 0 && i < count; }
    };
    const auto lump = [&](std::size_t index, std::size_t record) -> Lump {
        const std::int64_t from = number(8 + index * 8), bytes = number(12 + index * 8);
        if (from < 0 || bytes < 0 || from + bytes > static_cast<std::int64_t>(data.size())) return {0, record, 0};
        return {static_cast<std::size_t>(from), record, bytes / static_cast<std::int64_t>(record)};
    };
    const Lump text = lump(0, 1), shaders = lump(1, 72), planes = lump(2, 16), models = lump(7, 40), brushes = lump(8, 12), sides = lump(9, 8);

    // Only the first entity counts.
    std::string mins, maxs;
    {
        Tokenizer words(data.substr(text.from, static_cast<std::size_t>(text.count)));
        Token t;
        std::string key;
        bool has_key = false;
        while (words.next(t) == Tokenizer::Status::token && t.text != "}") {
            if (t.text == "{" && !has_key) continue;
            if (!has_key) {
                key = std::string(t.text), has_key = true;
                continue;
            }
            has_key = false;
            if (iequals(key, "mapcoordsmins")) mins = std::string(t.text);
            else if (iequals(key, "mapcoordsmaxs")) maxs = std::string(t.text);
        }
    }
    const auto area = area_from(&mins, &maxs);
    if (!area || !area->valid()) return Error{ErrorCode::not_found, "the compiled map does not say how large its area is.", "", "Give the worldspawn mapcoordsmins and mapcoordsmaxs, or remove both."};
    const double step_x = (area->right - area->left) / size, step_y = (area->bottom - area->top) / size;

    constexpr std::int64_t surface_sky = 0x4, contents_solid = 0x1, contents_liquid = 0x8 | 0x10 | 0x20; // surfaceflags.h
    const auto surface = [&](std::int64_t shader) { return shaders.has(shader) ? number(shaders.at(shader) + 64) : 0; };
    const auto contents = [&](std::int64_t shader) { return shaders.has(shader) ? number(shaders.at(shader) + 68) : 0; };
    std::vector<std::vector<Span>> columns(static_cast<std::size_t>(size) * size);
    // Rows go down, along y.
    const auto range = [](double a, double b, int& first, int& last) {
        if (a > b) std::swap(a, b);
        first = static_cast<int>(std::ceil(std::clamp(a, -1.0, size + 1.0) - 1e-6)), last = static_cast<int>(std::floor(std::clamp(b, -1.0, size + 1.0) + 1e-6));
        first = std::max(first, 0), last = std::min(last, size - 1);
    };
    struct Side {
        double x, y, z, d;
        bool sky;
    };
    std::vector<Side> of_brush;
    // The brushes of the world. Doors and the like are not there for the game either.
    const std::int64_t first_brush = models.count > 0 ? number(models.at(0) + 32) : 0, brush_count = models.count > 0 ? number(models.at(0) + 36) : 0;
    std::size_t work = 0;
    for (std::int64_t b = std::max<std::int64_t>(first_brush, 0); b < std::min(first_brush + brush_count, brushes.count); ++b) {
        const std::int64_t first = number(brushes.at(b)), count = number(brushes.at(b) + 4), kind = contents(number(brushes.at(b) + 8));
        const bool solid = (kind & contents_solid) != 0;
        if ((!solid && !(kind & contents_liquid)) || count < 4 || count > 1024 || !sides.has(first) || !sides.has(first + count - 1)) continue;
        of_brush.clear();
        double low_x = area->left, high_x = area->right, low_y = area->bottom, high_y = area->top;
        for (std::int64_t s = first; s < first + count; ++s) {
            const std::int64_t plane = number(sides.at(s));
            if (!planes.has(plane)) continue;
            float p[4];
            std::memcpy(p, data.data() + planes.at(plane), 16);
            if (!std::all_of(p, p + 4, [](float v) { return std::isfinite(v); })) continue;
            if (p[0] > 0.9999f) high_x = std::min<double>(high_x, p[3]);
            else if (p[0] < -0.9999f) low_x = std::max<double>(low_x, -p[3]);
            else if (p[1] > 0.9999f) high_y = std::min<double>(high_y, p[3]);
            else if (p[1] < -0.9999f) low_y = std::max<double>(low_y, -p[3]);
            else of_brush.push_back({p[0], p[1], p[2], p[3], (surface(number(sides.at(s) + 4)) & surface_sky) != 0});
        }
        if (low_x > high_x || low_y > high_y) continue;
        int x0, x1, y0, y1;
        range((low_x - area->left) / step_x, (high_x - area->left) / step_x, x0, x1);
        range((low_y - area->top) / step_y, (high_y - area->top) / step_y, y0, y1);
        for (int j = y0; j <= y1; ++j) {
            const double y = area->top + j * step_y;
            for (int i = x0; i <= x1; ++i) {
                const double x = area->left + i * step_x;
                double low = -65536, high = 65536;
                bool sky = false, inside = true;
                for (const Side& s : of_brush) {
                    const double rest = s.d - s.x * x - s.y * y;
                    if (s.z > 1e-6) high = std::min(high, rest / s.z);
                    else if (s.z < -1e-6) {
                        if (rest / s.z > low) low = rest / s.z, sky = s.sky;
                    } else if (rest < 0) inside = false;
                }
                if (inside && low < high) columns[static_cast<std::size_t>(j * size + i)].push_back({static_cast<float>(low), static_cast<float>(high), sky, !solid});
                if (++work > 400'000'000) return Error{ErrorCode::too_large, "the compiled map is too large to measure its sky.", "", ""};
            }
        }
    }
    // Curves and ground of patches. They have no thickness.
    for (const BspSurface& s : parsed->surfaces) {
        if (!s.curved || s.moves || s.sky || !(contents(s.shader) & contents_solid)) continue;
        for (std::uint32_t t = s.first; t + 2 < s.first + s.count; t += 3) {
            const float* p[3];
            for (std::uint32_t k = 0; k < 3; ++k) p[k] = parsed->vertices[parsed->indices[t + k]].position;
            const double ax = p[1][0] - p[0][0], ay = p[1][1] - p[0][1], bx = p[2][0] - p[0][0], by = p[2][1] - p[0][1], whole = ax * by - ay * bx;
            if (std::abs(whole) < 1e-6) continue;
            int x0, x1, y0, y1;
            range((std::min({p[0][0], p[1][0], p[2][0]}) - area->left) / step_x, (std::max({p[0][0], p[1][0], p[2][0]}) - area->left) / step_x, x0, x1);
            range((std::min({p[0][1], p[1][1], p[2][1]}) - area->top) / step_y, (std::max({p[0][1], p[1][1], p[2][1]}) - area->top) / step_y, y0, y1);
            for (int j = y0; j <= y1; ++j) {
                for (int i = x0; i <= x1; ++i) {
                    const double x = area->left + i * step_x - p[0][0], y = area->top + j * step_y - p[0][1];
                    const double u = (x * by - y * bx) / whole, v = (ax * y - ay * x) / whole;
                    if (u < -1e-6 || v < -1e-6 || u + v > 1 + 1e-6) continue;
                    const auto z = static_cast<float>(p[0][2] + u * (p[1][2] - p[0][2]) + v * (p[2][2] - p[0][2]));
                    columns[static_cast<std::size_t>(j * size + i)].push_back({z - 1, z, false, false});
                    if (++work > 400'000'000) return Error{ErrorCode::too_large, "the compiled map is too large to measure its sky.", "", ""};
                }
            }
        }
    }

    SkyHeights out;
    for (auto* v : {&out.sky, &out.ground, &out.sky_ground}) v->assign(columns.size(), none);
    for (std::size_t c = 0; c < columns.size(); ++c) {
        auto& spans = columns[c];
        if (spans.empty()) continue;
        std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.high > b.high; });
        // The highest sky counts, and the ground is what a shell meets first below it.
        const auto roof = std::max_element(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return (a.sky ? a.low : -none) < (b.sky ? b.low : -none); });
        const float sky = roof->sky ? roof->low : none, top = spans[0].high;
        float at = sky;
        std::size_t i = 0;
        if (sky == none) {
            // Below a ceiling: through what is on top to the first free place.
            at = spans[0].low;
            while (++i < spans.size() && spans[i].high >= at - 0.05f) at = std::min(at, spans[i].low);
        } else while (i < spans.size() && (spans[i].sky || spans[i].high > sky + 0.05f)) ++i;
        // The ground can be missing, when it is a part of something that breaks.
        if (i < spans.size()) out.ground[c] = out.sky_ground[c] = spans[i].high;
        else if (sky == none) continue;
        // A shell above the sky looks up, and only sky or nothing may be there.
        // Something in the same height as the sky is beside it, not above.
        for (const Span& s : spans) {
            if (sky == none || s.sky || s.water || s.low <= sky + 0.05f) continue;
            if (out.covered++ == 0) out.cover = {area->left + static_cast<double>(c % size) * step_x, area->top + static_cast<double>(c / size) * step_y, s.low};
            break;
        }
        out.sky[c] = sky;
        if (sky == none) out.sky_ground[c] = top;
        else ++out.open;
    }
    return out;
}

std::string write_tracemap(const SkyHeights& h) {
    // Heights become one byte, 1 to 255, between two numbers in the first pixels. The game
    // gives back low + byte * (high - low) / 254 (BG_LoadTraceMap). For the sky that must never be too
    // high, or a shell of the original game comes back inside of the sky and explodes there.
    struct Scale {
        int low = 0, high = 1;
        std::uint8_t byte(float v) const {
            if (v == none) return 0;
            const double steps = std::floor((static_cast<double>(v) - low) * 254 / (high - low) + 1e-6);
            return static_cast<std::uint8_t>(std::clamp(steps, 1.0, 255.0));
        }
    };
    const auto scale_of = [](const std::vector<float>& all) {
        float low = none, high = -none;
        for (const float v : all) if (v != none) low = std::min(low, v), high = std::max(high, v);
        if (low == none) return Scale{};
        Scale s{static_cast<int>(std::floor(low)), static_cast<int>(std::ceil(high))};
        s.low -= (s.high - s.low) / 253 + 1;
        return s;
    };
    const Scale sky = scale_of(h.sky), ground = scale_of(h.ground), sky_ground = scale_of(h.sky_ground);
    std::string out("\0\0\2\0\0\0\0\0\0\0\0\0\0\1\0\1\x20\0", 18);
    out.reserve(18 + static_cast<std::size_t>(size) * size * 4 + 26);
    // The file begins with the last row.
    for (int i = 0; i < size; ++i) {
        for (int j = 0; j < size; ++j) {
            if (i == 0 && j < 6) {
                const int numbers[6] = {ground.low, ground.high, sky_ground.low, sky_ground.high, sky.low, sky.high};
                const auto n = static_cast<std::uint32_t>(numbers[j]);
                for (unsigned shift = 0; shift < 32; shift += 8) out += static_cast<char>(n >> shift & 255);
                continue;
            }
            const std::size_t c = static_cast<std::size_t>((size - 1 - i) * size + j);
            for (const std::uint8_t b : {sky.byte(h.sky[c]), sky_ground.byte(h.sky_ground[c]), ground.byte(h.ground[c]), static_cast<std::uint8_t>(h.ground[c] == none ? 0 : 255)}) out += static_cast<char>(b);
        }
    }
    out.append(8, '\0');
    out.append("TRUEVISION-XFILE.\0", 18);
    return out;
}

} // namespace spline
