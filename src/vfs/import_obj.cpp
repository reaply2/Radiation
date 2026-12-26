#include "vfs/import.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <unordered_map>

namespace spline {
namespace {

constexpr std::size_t max_numbers = 4'000'000, max_corners = 6'000'000;
// SHADER_MAX_VERTEXES in tr_local.h, and MD3_MAX_TRIANGLES in qfiles.h.
constexpr std::size_t most_vertices = 4000, most_triangles = 8000, most_surfaces = 32;
constexpr double reach = 511;       // positions are 16 bits in steps of 1/64
constexpr double metre = 39.37;     // a unit is about an inch: players are 72 high

std::string_view next_line(std::string_view& text) {
    const std::size_t end = std::min(text.find('\n'), text.size());
    std::string_view line = text.substr(0, end);
    text.remove_prefix(std::min(end + 1, text.size()));
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    return line;
}
std::string_view next_word(std::string_view& line) {
    const std::size_t from = std::min(line.find_first_not_of(" \t"), line.size());
    line.remove_prefix(from);
    const std::size_t end = std::min(line.find_first_of(" \t"), line.size());
    const std::string_view word = line.substr(0, end);
    line.remove_prefix(end);
    return word;
}
std::string_view rest_of(std::string_view line) {
    line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
    return line;
}
double number(std::string_view word) {
    if (word.starts_with('+')) word.remove_prefix(1);
    double v = 0;
    const auto r = std::from_chars(word.data(), word.data() + word.size(), v);
    return r.ec == std::errc() && std::isfinite(v) ? std::clamp(v, -1e9, 1e9) : 0;
}

struct Corner { std::int64_t v = -1, t = -1, n = -1; friend auto operator<=>(const Corner&, const Corner&) = default; };
// From 1, or from the end when negative.
std::int64_t index_of(std::string_view word, std::size_t count) {
    std::int64_t i = 0;
    const auto r = std::from_chars(word.data(), word.data() + word.size(), i);
    if (r.ec != std::errc() || i == 0) return -1;
    i = i > 0 ? i - 1 : static_cast<std::int64_t>(count) + i;
    return i >= 0 && i < static_cast<std::int64_t>(count) ? i : -1;
}

} // namespace

std::vector<ObjMaterial> parse_mtl(std::string_view text) {
    std::vector<ObjMaterial> out;
    while (!text.empty() && out.size() < 1000) {
        std::string_view line = next_line(text);
        const std::string word = ascii_lower(next_word(line));
        if (word == "newmtl") out.push_back({std::string(rest_of(line)), {}});
        else if (out.empty()) continue;
        else if (word == "map_kd") {
            // Options such as "-s 1 1 1" come before the name, which can have spaces.
            std::string_view name = rest_of(line);
            while (name.starts_with('-')) {
                const std::string option = ascii_lower(next_word(name));
                if (option == "-s" || option == "-o" || option == "-t") next_word(name), next_word(name), next_word(name);
                else if (option == "-mm") next_word(name), next_word(name);
                else next_word(name);
                name = rest_of(name);
            }
            out.back().picture = name;
        } else if (word == "kd") {
            for (float& c : out.back().color) c = static_cast<float>(std::clamp(number(next_word(line)), 0.0, 1.0));
        }
    }
    return out;
}

Result<Model> parse_obj(std::string_view text, std::vector<std::string>* notes) {
    const Error large{ErrorCode::too_large, "this model has too many points for the game.", "", "Reduce it in your 3D program first. A model of the game has some hundred up to a few thousand triangles."};
    std::vector<Vec3> points, normals;
    std::vector<std::array<float, 2>> uvs;
    struct Part { std::string material; std::vector<std::array<Corner, 3>> triangles; };
    std::vector<Part> parts;
    std::map<std::string, std::size_t, std::less<>> by_name;
    std::size_t part = SIZE_MAX, corners = 0;
    const auto use = [&](std::string name) {
        const auto [it, fresh] = by_name.try_emplace(name, parts.size());
        if (fresh) parts.push_back({std::move(name), {}});
        part = it->second;
    };
    std::vector<Corner> face;
    while (!text.empty()) {
        std::string_view line = next_line(text);
        const std::string_view word = next_word(line);
        if (word == "v" || word == "vn") {
            Vec3 p;
            for (int i = 0; i < 3; ++i) p[i] = number(next_word(line));
            (word == "v" ? points : normals).push_back({p.x, -p.z, p.y}); // Z is up in the game
        } else if (word == "vt") {
            const double u = number(next_word(line)), v = number(next_word(line));
            uvs.push_back({static_cast<float>(u), static_cast<float>(1 - v)});
        } else if (word == "usemtl") {
            use(std::string(rest_of(line)));
        } else if (word == "f") {
            face.clear();
            for (std::string_view w = next_word(line); !w.empty(); w = next_word(line)) {
                const std::size_t a = std::min(w.find('/'), w.size()), b = a < w.size() ? std::min(w.find('/', a + 1), w.size()) : w.size();
                Corner c;
                c.v = index_of(w.substr(0, a), points.size());
                if (a + 1 < b) c.t = index_of(w.substr(a + 1, b - a - 1), uvs.size());
                if (b + 1 < w.size()) c.n = index_of(w.substr(b + 1), normals.size());
                if (c.v < 0) return Error{ErrorCode::corrupt, "this model is damaged: a side uses a point that does not exist.", "", "Export the model again."};
                face.push_back(c);
            }
            if (part == SIZE_MAX) use("");
            for (std::size_t i = 2; i < face.size(); ++i) parts[part].triangles.push_back({face[0], face[i - 1], face[i]});
            corners += face.size();
        }
        if (points.size() > max_numbers || normals.size() > max_numbers || uvs.size() > max_numbers || corners > max_corners) return large;
    }
    if (corners == 0) return Error{ErrorCode::corrupt, "this model has no sides.", "", "Export it again with faces, not only with points."};

    Aabb box;
    for (const Part& p : parts) for (const auto& t : p.triangles) for (const Corner& c : t) box.add(points[static_cast<std::size_t>(c.v)]);
    const Vec3 size = box.size();
    const double largest = std::max({size.x, size.y, size.z});
    if (largest <= 0) return Error{ErrorCode::corrupt, "this model has no size.", "", "Export it again."};
    double scale = 1;
    if (largest < 20) {
        scale = metre;
        if (notes) notes->push_back("It is so small that its size was taken as metres. The key modelscale changes the size.");
    }
    if (largest * scale > reach * 2) {
        scale = reach * 2 / largest;
        if (notes) notes->push_back("It was larger than a model can be, so it became 1022 units large. The key modelscale changes the size.");
    }
    Vec3 middle;
    for (int i = 0; i < 3; ++i) if (std::max(std::abs(box.min[i]), std::abs(box.max[i])) * scale > reach) middle = box.center();
    // Without normals, each point gets the mean of the sides around it.
    std::vector<Vec3> smooth(points.size());
    for (const Part& p : parts) for (const auto& t : p.triangles) {
        const Vec3 a = points[static_cast<std::size_t>(t[0].v)], b = points[static_cast<std::size_t>(t[1].v)], c = points[static_cast<std::size_t>(t[2].v)];
        const Vec3 n = cross(b - a, c - a);
        for (const Corner& corner : t) smooth[static_cast<std::size_t>(corner.v)] = smooth[static_cast<std::size_t>(corner.v)] + n;
    }

    Model model;
    for (const Part& p : parts) {
        std::map<Corner, std::uint32_t> known;
        Model::Surface* s = nullptr;
        for (const auto& t : p.triangles) {
            if (!s || s->vertices.size() + 3 > most_vertices || s->indices.size() / 3 >= most_triangles) {
                if (model.surfaces.size() == most_surfaces) return large;
                model.surfaces.push_back({p.material, {}, {}, "part" + std::to_string(model.surfaces.size() + 1)});
                s = &model.surfaces.back();
                known.clear();
            }
            for (const Corner& c : t) {
                const auto [it, fresh] = known.try_emplace(c, static_cast<std::uint32_t>(s->vertices.size()));
                if (fresh) {
                    const Vec3 at = (points[static_cast<std::size_t>(c.v)] - middle) * scale;
                    Vec3 n = c.n >= 0 ? normals[static_cast<std::size_t>(c.n)] : smooth[static_cast<std::size_t>(c.v)];
                    const double l = length(n);
                    n = l > 1e-12 ? n * (1 / l) : Vec3{0, 0, 1};
                    Model::Vertex v{};
                    for (int i = 0; i < 3; ++i) v.position[static_cast<std::size_t>(i)] = static_cast<float>(at[i]), v.normal[static_cast<std::size_t>(i)] = static_cast<float>(n[i]);
                    if (c.t >= 0) v.uv = uvs[static_cast<std::size_t>(c.t)];
                    s->vertices.push_back(v);
                    model.bounds.add(at);
                }
                s->indices.push_back(it->second);
            }
        }
    }
    return model;
}

} // namespace spline
