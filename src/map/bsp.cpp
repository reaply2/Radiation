#include "map/bsp.h"

#include "map/tokenizer.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>

namespace spline {
namespace {

// Numbers of the lumps in qfiles.h.
enum Lump { entities = 0, shaders = 1, planes = 2, nodes = 3, leafs = 4, leaf_surfaces = 5, models = 7, draw_verts = 10, draw_indexes = 11, surfaces = 13, lightmaps = 14, light_grid = 15, visibility = 16 };
constexpr std::size_t max_vertices = 8'000'000, max_indices = 24'000'000;

class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    std::int32_t number(std::size_t at) const { return read<std::int32_t>(at); }
    float real(std::size_t at) const {
        const auto v = read<float>(at);
        return std::isfinite(v) ? std::clamp(v, -1e6f, 1e6f) : 0.0f;
    }
    std::uint32_t bits(std::size_t at) const { return read<std::uint32_t>(at); }

private:
    template <class T> T read(std::size_t at) const {
        T v{};
        if (at + sizeof(T) <= data_.size()) std::memcpy(&v, data_.data() + at, sizeof(T));
        return v;
    }
    std::string_view data_;
};

BspVertex blend(const BspVertex& a, const BspVertex& b, const BspVertex& c, float t) {
    const float u = (1 - t) * (1 - t), v = 2 * t * (1 - t), w = t * t;
    BspVertex out{};
    for (int i = 0; i < 3; ++i) out.position[i] = a.position[i] * u + b.position[i] * v + c.position[i] * w, out.light[i] = a.light[i] * u + b.light[i] * v + c.light[i] * w;
    for (int i = 0; i < 2; ++i) out.st[i] = a.st[i] * u + b.st[i] * v + c.st[i] * w;
    out.light[2] = a.light[2];
    for (unsigned s = 0; s < 32; s += 8) out.color |= static_cast<std::uint32_t>(static_cast<float>(a.color >> s & 255) * u + static_cast<float>(b.color >> s & 255) * v + static_cast<float>(c.color >> s & 255) * w) << s;
    return out;
}

} // namespace

Result<BspMap> parse_bsp(std::string_view data) {
    const Reader in(data);
    const auto broken = [](const char* what) { return Error{ErrorCode::corrupt, std::string("the compiled map is broken: ") + what, "", "Compile it again."}; };
    if (data.size() < 144 || data.substr(0, 4) != "IBSP" || in.number(4) != 47) return broken("it does not begin like a map of this game.");
    struct Part {
        std::size_t from = 0, count = 0, record = 1;
        std::size_t at(std::size_t i) const { return from + i * record; }
    };
    bool ok = true;
    const auto lump = [&](Lump index, std::size_t record) -> Part {
        const std::int64_t from = in.number(8 + index * 8u), size = in.number(12 + index * 8u);
        if (from < 0 || size < 0 || from + size > static_cast<std::int64_t>(data.size())) {
            ok = false;
            return {0, 0, record};
        }
        return {static_cast<std::size_t>(from), static_cast<std::size_t>(size) / record, record};
    };
    const Part shader = lump(shaders, 72), plane = lump(planes, 16), node = lump(nodes, 36), leaf = lump(leafs, 48), leaf_surface = lump(leaf_surfaces, 4), model = lump(models, 40), vertex = lump(draw_verts, 44), index = lump(draw_indexes, 4), surface = lump(surfaces, 104), light = lump(lightmaps, 128 * 128 * 3), text = lump(entities, 1), vis = lump(visibility, 1), grid = lump(light_grid, 1);
    if (!ok) return broken("a part lies outside the file.");

    BspMap out;
    const auto read_three = [](const std::string& from, float (&to)[3]) {
        const char *at = from.data(), *const end = at + from.size();
        for (float& v : to) {
            while (at < end && *at == ' ') ++at;
            float n = 0;
            const auto read = std::from_chars(at, end, n);
            if (read.ec == std::errc() && n >= 8 && n < 65536) v = n;
            at = read.ptr;
        }
    };
    // Doors are kept around their own origin.
    std::map<std::size_t, Vec3> moved;
    {
        Tokenizer words(data.substr(text.from, text.count));
        Token t;
        std::string key;
        std::size_t number = 0;
        Vec3 origin;
        bool has_key = false;
        while (words.next(t) == Tokenizer::Status::token) {
            if (t.text == "{") number = 0, origin = {}, has_key = false;
            else if (t.text == "}") {
                if (number > 0) moved[number] = origin;
            } else if (!has_key) key = std::string(t.text), has_key = true;
            else {
                has_key = false;
                const std::string value(t.text);
                if (key == "gridsize" && out.shaders.empty()) read_three(value, out.grid_size);
                if (key == "model" && value.size() > 1 && value[0] == '*') std::from_chars(value.data() + 1, value.data() + value.size(), number);
                if (key == "origin") {
                    const char* at = value.data();
                    for (double* v : {&origin.x, &origin.y, &origin.z}) {
                        while (at < value.data() + value.size() && *at == ' ') ++at;
                        const auto read = std::from_chars(at, value.data() + value.size(), *v);
                        at = read.ptr;
                        if (!std::isfinite(*v)) *v = 0;
                    }
                }
            }
        }
    }
    std::vector<Vec3> shift(surface.count);
    out.surfaces.resize(surface.count);
    for (std::size_t m = 1; m < model.count; ++m) {
        const std::int64_t first = in.number(model.at(m) + 24), count = in.number(model.at(m) + 28);
        const auto it = moved.find(m);
        for (std::int64_t s = std::max<std::int64_t>(first, 0); s < std::min(first + count, static_cast<std::int64_t>(surface.count)); ++s) {
            out.surfaces[static_cast<std::size_t>(s)].moves = true;
            if (it != moved.end()) shift[static_cast<std::size_t>(s)] = it->second;
        }
    }
    for (std::size_t i = 0; i < shader.count; ++i) {
        const std::string_view name = data.substr(shader.at(i), 64);
        out.shaders.emplace_back(name.substr(0, name.find('\0')));
    }
    out.light_count = static_cast<int>(std::min<std::size_t>(light.count, 2048));
    out.lights.resize(static_cast<std::size_t>(out.light_count) * light.record);
    if (!out.lights.empty()) std::memcpy(out.lights.data(), data.data() + light.from, out.lights.size());

    for (std::size_t s = 0; s < surface.count; ++s) {
        const std::size_t at = surface.at(s);
        const std::int64_t shader_number = in.number(at), type = in.number(at + 8), first_vertex = in.number(at + 12), vertices = in.number(at + 16), first_index = in.number(at + 20), count = in.number(at + 24), lightmap = in.number(at + 28);
        BspSurface& made = out.surfaces[s];
        made.first = static_cast<std::uint32_t>(out.indices.size());
        if (shader_number < 0 || shader_number >= static_cast<std::int64_t>(shader.count)) continue;
        constexpr std::int32_t sky = 0x4, no_draw = 0x80; // surfaceflags.h
        const std::int32_t kind = in.number(shader.at(static_cast<std::size_t>(shader_number)) + 64);
        made.sky = (kind & sky) != 0, made.curved = type == 2, made.shader = static_cast<std::uint32_t>(shader_number);
        if ((kind & no_draw) && !made.sky) continue;
        if (first_vertex < 0 || vertices <= 0 || first_vertex + vertices > static_cast<std::int64_t>(vertex.count)) continue;
        const auto read = [&](std::int64_t i) {
            const std::size_t v = vertex.at(static_cast<std::size_t>(first_vertex + i));
            BspVertex b{};
            const double add[3] = {shift[s].x, shift[s].y, shift[s].z};
            for (std::size_t k = 0; k < 3; ++k) b.position[k] = in.real(v + k * 4) + static_cast<float>(add[k]);
            b.light[0] = in.real(v + 20), b.light[1] = in.real(v + 24);
            b.light[2] = lightmap >= 0 && lightmap < out.light_count ? static_cast<float>(lightmap) : -1.0f;
            b.color = in.bits(v + 40);
            b.st[0] = in.real(v + 12), b.st[1] = in.real(v + 16);
            return b;
        };
        const std::size_t base = out.vertices.size();
        if (base + static_cast<std::size_t>(vertices) > max_vertices || out.indices.size() > max_indices) return Error{ErrorCode::too_large, "the compiled map has too many surfaces to show.", "", ""};
        if (type == 1 || type == 3) { // flat, or triangles
            if (first_index < 0 || count < 0 || first_index + count > static_cast<std::int64_t>(index.count)) continue;
            if (out.indices.size() + static_cast<std::size_t>(count) > max_indices) return Error{ErrorCode::too_large, "the compiled map has too many surfaces to show.", "", ""};
            for (std::int64_t i = 0; i < vertices; ++i) out.vertices.push_back(read(i));
            for (std::int64_t i = 0; i + 2 < count; i += 3) {
                std::array<std::int64_t, 3> corner{};
                for (std::size_t k = 0; k < 3; ++k) corner[k] = in.number(index.at(static_cast<std::size_t>(first_index + i) + k));
                if (std::any_of(corner.begin(), corner.end(), [&](std::int64_t c) { return c < 0 || c >= vertices; })) continue;
                for (const std::int64_t c : corner) out.indices.push_back(static_cast<std::uint32_t>(base + static_cast<std::size_t>(c)));
            }
        } else if (type == 2) { // a patch, drawn with a fixed number of steps
            const std::int64_t wide = in.number(at + 96), high = in.number(at + 100);
            if (wide < 3 || high < 3 || wide > 65 || high > 65 || wide % 2 == 0 || high % 2 == 0 || wide * high > vertices) continue;
            constexpr int steps = 4;
            const auto columns = static_cast<std::size_t>((wide - 1) / 2 * steps + 1), rows = static_cast<std::size_t>((high - 1) / 2 * steps + 1);
            if (base + columns * rows > max_vertices) return Error{ErrorCode::too_large, "the compiled map has too many surfaces to show.", "", ""};
            for (std::size_t y = 0; y < rows; ++y) {
                const auto py = static_cast<std::int64_t>(std::min(y / steps, static_cast<std::size_t>((high - 1) / 2 - 1))) * 2;
                const float ty = static_cast<float>(y - static_cast<std::size_t>(py / 2) * steps) / steps;
                for (std::size_t x = 0; x < columns; ++x) {
                    const auto px = static_cast<std::int64_t>(std::min(x / steps, static_cast<std::size_t>((wide - 1) / 2 - 1))) * 2;
                    const float tx = static_cast<float>(x - static_cast<std::size_t>(px / 2) * steps) / steps;
                    std::array<BspVertex, 3> line{};
                    for (std::int64_t k = 0; k < 3; ++k) line[static_cast<std::size_t>(k)] = blend(read((py + k) * wide + px), read((py + k) * wide + px + 1), read((py + k) * wide + px + 2), tx);
                    out.vertices.push_back(blend(line[0], line[1], line[2], ty));
                }
            }
            for (std::size_t y = 0; y + 1 < rows; ++y) {
                for (std::size_t x = 0; x + 1 < columns; ++x) {
                    const auto a = static_cast<std::uint32_t>(base + y * columns + x), b = a + 1, c = a + static_cast<std::uint32_t>(columns), d = c + 1;
                    for (const std::uint32_t i : {a, c, b, b, c, d}) out.indices.push_back(i);
                }
            }
        }
        made.count = static_cast<std::uint32_t>(out.indices.size() - made.first);
    }

    for (std::size_t i = 0; i < node.count; ++i) {
        BspMap::Node n{};
        const std::int32_t p = in.number(node.at(i));
        if (p < 0 || static_cast<std::size_t>(p) >= plane.count) return broken("a node has no plane.");
        for (std::size_t k = 0; k < 4; ++k) n.plane[k] = in.real(plane.at(static_cast<std::size_t>(p)) + k * 4);
        for (std::size_t k = 0; k < 2; ++k) n.child[k] = in.number(node.at(i) + 4 + k * 4);
        out.nodes.push_back(n);
    }
    for (std::size_t i = 0; i < leaf_surface.count; ++i) out.leaf_surfaces.push_back(in.bits(leaf_surface.at(i)));
    for (std::size_t i = 0; i < leaf.count; ++i) {
        const std::int64_t first = in.number(leaf.at(i) + 32), count = in.number(leaf.at(i) + 36);
        const bool fits = first >= 0 && count >= 0 && first + count <= static_cast<std::int64_t>(out.leaf_surfaces.size());
        out.leaves.push_back({in.number(leaf.at(i)), fits ? static_cast<std::uint32_t>(first) : 0, fits ? static_cast<std::uint32_t>(count) : 0});
    }
    if (model.count > 0 && grid.count > 0) {
        std::size_t points = 1;
        for (std::size_t k = 0; k < 3; ++k) {
            const float low = in.real(model.at(0) + k * 4), high = in.real(model.at(0) + 12 + k * 4), size = out.grid_size[k];
            out.grid_origin[k] = size * std::ceil(low / size);
            out.grid_count[k] = static_cast<int>((size * std::floor(high / size) - out.grid_origin[k]) / size) + 1;
            points = out.grid_count[k] > 0 && points < 100'000'000 ? points * static_cast<std::size_t>(out.grid_count[k]) : 0;
        }
        if (points > 0 && points * 8 == grid.count) {
            out.grid.resize(grid.count);
            std::memcpy(out.grid.data(), data.data() + grid.from, grid.count);
        }
    }
    // R_LoadVisibility in tr_bsp.c: two numbers, then a row of bits for each cluster.
    if (vis.count > 8) {
        const std::int64_t clusters = in.number(vis.from), bytes = in.number(vis.from + 4);
        if (clusters > 0 && bytes > 0 && clusters < 1 << 20 && bytes * 8 >= clusters && clusters * bytes <= static_cast<std::int64_t>(vis.count) - 8) {
            out.clusters = static_cast<int>(clusters), out.cluster_bytes = static_cast<int>(bytes);
            out.vis.resize(static_cast<std::size_t>(clusters * bytes));
            std::memcpy(out.vis.data(), data.data() + vis.from + 8, out.vis.size());
        }
    }
    return out;
}

int BspMap::cluster_at(Vec3 place) const {
    if (nodes.empty()) return -1;
    std::int32_t at = 0;
    for (std::size_t steps = 0; at >= 0; ++steps) {
        if (static_cast<std::size_t>(at) >= nodes.size() || steps > nodes.size()) return -1;
        const Node& n = nodes[static_cast<std::size_t>(at)];
        at = n.child[n.plane[0] * place.x + n.plane[1] * place.y + n.plane[2] * place.z - n.plane[3] >= 0 ? 0 : 1];
    }
    const auto leaf = static_cast<std::size_t>(-(static_cast<std::int64_t>(at) + 1));
    return leaf < leaves.size() ? leaves[leaf].cluster : -1;
}

bool BspMap::sees(int from, int to) const {
    if (from < 0 || to < 0 || from >= clusters || to >= clusters) return clusters == 0;
    return vis[static_cast<std::size_t>(from) * static_cast<std::size_t>(cluster_bytes) + static_cast<std::size_t>(to / 8)] >> (to % 8) & 1;
}

// R_SetupEntityLightingGrid in tr_light.c, without the direction.
float BspMap::light_at(Vec3 place) const {
    if (grid.empty()) return 0.7f;
    std::size_t at[3];
    double part[3];
    for (int k = 0; k < 3; ++k) {
        const double v = std::clamp((place[k] - static_cast<double>(grid_origin[k])) / static_cast<double>(grid_size[k]), 0.0, static_cast<double>(grid_count[k] - 1));
        at[k] = static_cast<std::size_t>(v);
        part[k] = v - static_cast<double>(at[k]);
    }
    double sum = 0, total = 0;
    for (std::size_t corner = 0; corner < 8; ++corner) {
        double factor = 1;
        std::size_t to[3];
        for (std::size_t k = 0; k < 3; ++k) {
            const bool next = (corner >> k & 1) != 0;
            factor *= next ? part[k] : 1 - part[k];
            to[k] = std::min(at[k] + (next ? 1u : 0u), static_cast<std::size_t>(grid_count[k] - 1));
        }
        const std::uint8_t* light = grid.data() + ((to[2] * static_cast<std::size_t>(grid_count[1]) + to[1]) * static_cast<std::size_t>(grid_count[0]) + to[0]) * 8;
        const double ambient = light[0] + light[1] + light[2], directed = light[3] + light[4] + light[5];
        if (ambient <= 0) continue; // in a wall
        sum += factor * (std::min(ambient * 4 / 765, 1.0) + std::min(directed * 4 / 765, 1.0) * 0.5);
        total += factor;
    }
    return total > 0.01 ? static_cast<float>(std::min(sum / total, 1.0)) : 0.3f;
}

std::vector<std::uint32_t> BspMap::visible_indices(int cluster) const {
    const bool all = cluster < 0 || clusters == 0;
    std::vector<bool> shown(surfaces.size());
    for (std::size_t s = 0; s < surfaces.size(); ++s) shown[s] = all || surfaces[s].moves;
    for (const Leaf& leaf : leaves) {
        if (all || leaf.cluster < 0 || !sees(cluster, leaf.cluster)) continue;
        for (std::uint32_t i = leaf.first; i < leaf.first + leaf.count; ++i) {
            if (leaf_surfaces[i] < shown.size()) shown[leaf_surfaces[i]] = true;
        }
    }
    std::vector<std::uint32_t> out;
    for (std::size_t s = 0; s < surfaces.size(); ++s) {
        if (shown[s] && !surfaces[s].sky) out.insert(out.end(), indices.begin() + surfaces[s].first, indices.begin() + surfaces[s].first + surfaces[s].count);
    }
    return out;
}

Result<std::vector<BspPortal>> parse_portals(std::string_view text) {
    // WritePortalFile in prtfile.cpp: PRT1, three counts, then one portal each
    // line: points, two clusters, flags, and the points in brackets.
    const char *at = text.data(), *const end = text.data() + text.size();
    const auto skip = [&] {
        while (at < end && (static_cast<unsigned char>(*at) <= ' ' || *at == '(' || *at == ')')) ++at;
    };
    const auto number = [&](auto& value) {
        skip();
        const auto read = std::from_chars(at, end, value);
        if (read.ec != std::errc()) return false;
        at = read.ptr;
        return true;
    };
    const Error bad{ErrorCode::corrupt, "the file with the portals is broken.", "", "Compile the map again."};
    if (!text.starts_with("PRT1")) return bad;
    at += 4;
    int clusters = 0, portals = 0, faces = 0;
    if (!number(clusters) || !number(portals) || !number(faces) || portals < 0 || portals > 1'000'000) return bad;
    std::vector<BspPortal> out;
    for (int i = 0; i < portals; ++i) {
        BspPortal p;
        int points = 0, flags = 0;
        if (!number(points) || !number(p.clusters[0]) || !number(p.clusters[1]) || !number(flags) || points < 3 || points > 256) return bad;
        for (int k = 0; k < points; ++k) {
            Vec3 v;
            if (!number(v.x) || !number(v.y) || !number(v.z) || !std::isfinite(v.x + v.y + v.z)) return bad;
            p.points.push_back(v);
        }
        out.push_back(std::move(p));
    }
    return out;
}

} // namespace spline
