#include "map/solid.h"

#include "core/platform.h"
#include "core/profile.h"
#include "map/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <unordered_map>

namespace spline {
namespace {

constexpr int directions = 13; // and their opposites: the axes, the edges and the corners of a cube
constexpr int cells = 22;      // along the longest side
constexpr std::size_t most_parts = 12;

const std::array<Vec3, directions>& ways() {
    static const std::array<Vec3, directions> list = [] {
        std::array<Vec3, directions> out{Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}, Vec3{1, 1, 0}, Vec3{1, -1, 0}, Vec3{1, 0, 1}, Vec3{1, 0, -1}, Vec3{0, 1, 1}, Vec3{0, 1, -1}, Vec3{1, 1, 1}, Vec3{1, 1, -1}, Vec3{1, -1, 1}, Vec3{-1, 1, 1}};
        for (Vec3& v : out) v = normalized(v);
        return out;
    }();
    return list;
}

// How far something reaches in each direction. Two of them join cheaply.
struct Reach {
    std::array<double, directions> low, high;
    Reach() { low.fill(1e30), high.fill(-1e30); }
    void add(Vec3 p) {
        for (std::size_t i = 0; i < directions; ++i) {
            const double d = dot(ways()[i], p);
            low[i] = std::min(low[i], d), high[i] = std::max(high[i], d);
        }
    }
    void add(const Reach& o) {
        for (std::size_t i = 0; i < directions; ++i) low[i] = std::min(low[i], o.low[i]), high[i] = std::max(high[i], o.high[i]);
    }
    // About right is enough to compare.
    double volume() const {
        const double box = std::max(high[0] - low[0], 1.0) * std::max(high[1] - low[1], 1.0) * std::max(high[2] - low[2], 1.0);
        constexpr int n = 9;
        int inside = 0;
        for (int x = 0; x < n; ++x) for (int y = 0; y < n; ++y) for (int z = 0; z < n; ++z) {
            const Vec3 p{low[0] + (high[0] - low[0]) * (x + 0.5) / n, low[1] + (high[1] - low[1]) * (y + 0.5) / n, low[2] + (high[2] - low[2]) * (z + 0.5) / n};
            bool in = true;
            for (std::size_t i = 3; in && i < directions; ++i) {
                const double d = dot(ways()[i], p);
                in = d >= low[i] && d <= high[i];
            }
            inside += in;
        }
        return box * inside / (n * n * n);
    }
};

struct Cell {
    std::array<int, 3> at;
    Reach reach;
};
struct Part {
    std::vector<int> cells;
    Reach reach;
    double volume = 0;
};

class Shaper {
public:
    std::vector<Cell> list;

    std::vector<Part> split(const std::vector<int>& chosen) {
        // Cells that touch, also over an edge or a corner, belong together.
        if (grid_.empty()) grid_.assign(side * side * side, -1);
        for (const int c : chosen) grid_[place(list[static_cast<std::size_t>(c)].at)] = c;
        std::vector<Part> out;
        std::vector<int> open;
        for (const int start : chosen) {
            if (grid_[place(list[static_cast<std::size_t>(start)].at)] < 0) continue;
            Part part;
            open = {start};
            grid_[place(list[static_cast<std::size_t>(start)].at)] = -1;
            while (!open.empty()) {
                const int c = open.back();
                open.pop_back();
                part.cells.push_back(c);
                part.reach.add(list[static_cast<std::size_t>(c)].reach);
                const auto at = list[static_cast<std::size_t>(c)].at;
                for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) for (int z = -1; z <= 1; ++z) {
                    int& near = grid_[place({at[0] + x, at[1] + y, at[2] + z})];
                    if (near >= 0) open.push_back(near), near = -1;
                }
            }
            part.volume = part.reach.volume();
            out.push_back(std::move(part));
        }
        return out;
    }

    // The cut in two that leaves the least air, or nothing when none is worth it.
    std::pair<double, std::vector<Part>> best_cut(const Part& part) {
        std::pair<double, std::vector<Part>> best{0, {}};
        std::array<int, 3> low{1000, 1000, 1000}, high{-1, -1, -1};
        for (const int c : part.cells) {
            for (std::size_t a = 0; a < 3; ++a) low[a] = std::min(low[a], list[static_cast<std::size_t>(c)].at[a]), high[a] = std::max(high[a], list[static_cast<std::size_t>(c)].at[a]);
        }
        std::vector<int> below, above;
        for (std::size_t a = 0; a < 3; ++a) {
            for (int at = low[a] + 1; at <= high[a]; ++at) {
                below.clear(), above.clear();
                for (const int c : part.cells) (list[static_cast<std::size_t>(c)].at[a] < at ? below : above).push_back(c);
                std::vector<Part> parts = split(below);
                for (Part& p : split(above)) parts.push_back(std::move(p));
                double left = 0;
                for (const Part& p : parts) left += p.volume;
                if (parts.size() <= 6 && part.volume - left > best.first) best = {part.volume - left, std::move(parts)};
            }
        }
        return best;
    }

private:
    static constexpr std::size_t side = cells + 4;
    static std::size_t place(std::array<int, 3> at) { return (static_cast<std::size_t>(at[0] + 1) * side + static_cast<std::size_t>(at[1] + 1)) * side + static_cast<std::size_t>(at[2] + 1); }
    std::vector<int> grid_;
};

std::optional<Brush> to_brush(Reach r, bool box_only, ShaderId shader) {
    for (std::size_t i = 0; i < 3; ++i) {
        // Thinner ones get lost between the steps of the game.
        if (const double thin = 1 - (r.high[i] - r.low[i]); thin > 0) r.low[i] -= thin / 2, r.high[i] += thin / 2;
    }
    Brush brush = make_box({r.low[0], r.low[1], r.low[2]}, {r.high[0], r.high[1], r.high[2]}, shader);
    if (box_only) return brush;
    const double size = std::max({r.high[0] - r.low[0], r.high[1] - r.low[1], r.high[2] - r.low[2]});
    for (std::size_t i = 3; i < directions; ++i) {
        for (const double sign : {1.0, -1.0}) {
            const Plane plane{ways()[i] * sign, sign > 0 ? r.high[i] : -r.low[i]};
            // Sides that only take off a crumb make the map slower for nothing.
            double farthest = -1e30;
            for (int c = 0; c < 8; ++c) farthest = std::max(farthest, plane.distance_to({c & 1 ? r.high[0] : r.low[0], c & 2 ? r.high[1] : r.low[1], c & 4 ? r.high[2] : r.low[2]}));
            if (farthest < std::max(0.75, size * 0.04)) continue;
            if (auto less = cut(brush, plane, shader)) brush = std::move(*less);
        }
    }
    return brush;
}

} // namespace

std::string model_file(const Vfs& vfs, const std::string& name) {
    const std::string base = name.substr(0, name.rfind('.'));
    // R_RegisterModel in tr_model.c tries .mdc before .md3 whatever the name says.
    for (const char* extension : {".mdc", ".md3"}) {
        if (vfs.contains(base + extension)) return base + extension;
    }
    return vfs.contains(name) ? name : std::string();
}

Solidity solidity_of(const Entity& entity) {
    const std::string* text = entity.find(model_solid_key);
    if (!text || !iequals(entity.classname(), "misc_model")) return Solidity::none;
    return iequals(*text, "shape") || *text == "1" ? Solidity::shape : iequals(*text, "box") ? Solidity::box : Solidity::none;
}

bool is_soft(const ShaderIndex* shaders, std::string_view shader) {
    const ShaderIndex::Entry* entry = shaders ? shaders->find(shader) : nullptr;
    if (!entry) return false;
    if (ascii_lower(entry->def.text).find("nonsolid") != std::string::npos) return true;
    const std::string name = ascii_lower(shader);
    const bool leaves = std::any_of(entry->def.stages.begin(), entry->def.stages.end(), [](const ShaderStage& s) { return s.alpha_above >= 0; });
    if (!leaves) return false;
    for (const char* word : {"leaf", "leaves", "bush", "grass", "branch", "plant", "shrub", "foliage", "palm", "catail"}) {
        if (name.find(word) != std::string::npos) return true;
    }
    return false;
}

std::vector<Brush> solid_parts(const Model& model, Vec3 scale, bool one_box, const std::vector<bool>& soft, ShaderId shader) {
    std::vector<std::array<Vec3, 3>> triangles;
    Aabb box;
    for (std::size_t s = 0; s < model.surfaces.size(); ++s) {
        if (s < soft.size() && soft[s]) continue;
        const Model::Surface& surface = model.surfaces[s];
        for (std::size_t i = 0; i + 2 < surface.indices.size(); i += 3) {
            std::array<Vec3, 3> t;
            bool good = true;
            for (std::size_t k = 0; k < 3; ++k) {
                const auto& p = surface.vertices[surface.indices[i + k]].position;
                t[k] = {static_cast<double>(p[0]) * scale.x, static_cast<double>(p[1]) * scale.y, static_cast<double>(p[2]) * scale.z};
                good = good && std::isfinite(t[k].x + t[k].y + t[k].z) && std::abs(t[k].x) < 1e5 && std::abs(t[k].y) < 1e5 && std::abs(t[k].z) < 1e5;
            }
            if (!good) continue;
            for (const Vec3& p : t) box.add(p);
            triangles.push_back(t);
        }
    }
    std::vector<Brush> out;
    if (triangles.empty()) return out;
    const Vec3 size = box.max - box.min;
    const double longest = std::max({size.x, size.y, size.z}), cell = longest / cells;
    if (one_box || longest < 4) {
        Reach all;
        for (const auto& t : triangles) for (const Vec3& p : t) all.add(p);
        if (auto brush = to_brush(all, true, shader)) out.push_back(std::move(*brush));
        return out;
    }
    // The surface of the model, as cells that know how far it reaches in them.
    Shaper shaper;
    std::map<std::array<int, 3>, std::size_t> known;
    for (const auto& t : triangles) {
        const double edge = std::max({length(t[1] - t[0]), length(t[2] - t[0]), length(t[2] - t[1])});
        const int steps = std::clamp(static_cast<int>(std::ceil(edge / (cell * 0.7))), 1, 2 * cells);
        for (int i = 0; i <= steps; ++i) {
            for (int k = 0; i + k <= steps; ++k) {
                const Vec3 p = t[0] + (t[1] - t[0]) * (static_cast<double>(i) / steps) + (t[2] - t[0]) * (static_cast<double>(k) / steps);
                std::array<int, 3> at;
                for (int a = 0; a < 3; ++a) at[static_cast<std::size_t>(a)] = std::clamp(static_cast<int>((p[a] - box.min[a]) / cell), 0, cells - 1);
                const auto [it, fresh] = known.try_emplace(at, shaper.list.size());
                if (fresh) shaper.list.push_back({at, {}});
                shaper.list[it->second].reach.add(p);
            }
        }
    }
    std::vector<int> all(shaper.list.size());
    for (std::size_t i = 0; i < all.size(); ++i) all[i] = static_cast<int>(i);
    std::vector<Part> parts = shaper.split(all);
    std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.volume > b.volume; });
    if (parts.size() > most_parts) {
        // Many loose pieces, such as a heap of stones. The small ones join the largest solid.
        for (std::size_t i = most_parts; i < parts.size(); ++i) {
            parts[most_parts - 1].cells.insert(parts[most_parts - 1].cells.end(), parts[i].cells.begin(), parts[i].cells.end());
            parts[most_parts - 1].reach.add(parts[i].reach);
        }
        parts.resize(most_parts);
        parts.back().volume = parts.back().reach.volume();
    }
    double whole = 0;
    for (const Part& p : parts) whole += p.volume;
    using Cut = std::pair<double, std::vector<Part>>;
    std::vector<Cut> cuts;
    for (const Part& p : parts) cuts.push_back(shaper.best_cut(p));
    while (parts.size() < most_parts) {
        std::size_t best = SIZE_MAX;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (cuts[i].second.empty() || cuts[i].first < whole * 0.04 || cuts[i].first < parts[i].volume * 0.12 || parts.size() + cuts[i].second.size() - 1 > most_parts) continue;
            if (best == SIZE_MAX || cuts[i].first > cuts[best].first) best = i;
        }
        if (best == SIZE_MAX) break;
        std::vector<Part> pieces = std::move(cuts[best].second);
        parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(best));
        cuts.erase(cuts.begin() + static_cast<std::ptrdiff_t>(best));
        for (Part& p : pieces) {
            cuts.push_back(shaper.best_cut(p));
            parts.push_back(std::move(p));
        }
    }
    for (const Part& p : parts) {
        if (auto brush = to_brush(p.reach, false, shader)) out.push_back(std::move(*brush));
    }
    return out;
}

bool has_solids(const MapContent& map) {
    return std::any_of(map.entities.begin(), map.entities.end(), [](const Entity& e) { return solidity_of(e) != Solidity::none; });
}

std::size_t add_solids(MapContent& map, const Vfs& vfs, const ShaderIndex& shaders, std::vector<std::string>* notes) {
    SPLINE_ZONE("add_solids");
    if (map.entities.empty()) return 0;
    std::unordered_map<std::string, std::vector<Brush>> made; // by model, scale and kind
    std::unordered_map<std::string, std::shared_ptr<Model>> models;
    std::size_t count = 0;
    std::vector<std::pair<std::size_t, PrimitivePtr>> fresh;
    for (std::size_t i = 1; i < map.entities.size(); ++i) {
        const Entity& e = map.entities[i];
        const Solidity kind = solidity_of(e);
        const std::string* name = e.find("model");
        if (kind == Solidity::none || !name) continue;
        Transform place = entity_transform(e);
        Vec3 scale;
        for (std::size_t a = 0; a < 3; ++a) {
            scale[static_cast<int>(a)] = length(place.column(a));
            const double s = scale[static_cast<int>(a)] > 1e-6 ? 1 / scale[static_cast<int>(a)] : 0;
            for (auto& row : place.rows) row[a] *= s;
        }
        if (std::min({scale.x, scale.y, scale.z}) <= 1e-6) continue;
        const std::string key = ascii_lower(*name) + (kind == Solidity::box ? " box " : " ") + std::to_string(scale.x) + " " + std::to_string(scale.y) + " " + std::to_string(scale.z);
        const auto [it, first] = made.try_emplace(key);
        if (first) {
            auto& model = models[ascii_lower(*name)];
            if (!model) {
                model = std::make_shared<Model>();
                const std::string file = model_file(vfs, *name);
                const auto bytes = file.empty() ? Result<std::string>(Error{ErrorCode::not_found, "there is no such file.", *name, ""}) : vfs.read(file);
                if (auto read = bytes ? parse_model(*bytes) : Result<Model>(bytes.error())) *model = std::move(*read);
                else if (notes) notes->push_back("The model " + *name + " could not be read, so players walk through it.");
            }
            std::vector<bool> soft;
            std::string stuff;
            for (const Model::Surface& s : model->surfaces) {
                soft.push_back(is_soft(&shaders, s.shader));
                if (const ShaderIndex::Entry* entry = shaders.find(s.shader); entry && !soft.back()) stuff += ascii_lower(entry->def.text);
            }
            // Bullets sound and spark as on the material.
            const char* shader = stuff.find("metalsteps") != std::string::npos ? "common/clipweap_metal" : stuff.find("woodsteps") != std::string::npos ? "common/clipweap_wood" : "common/clipweap";
            if (!shaders.find(std::string("textures/") + shader)) shader = "common/clipweap";
            it->second = solid_parts(*model, scale, kind == Solidity::box, soft, map.shaders.intern(shader));
        }
        if (it->second.empty()) continue;
        // A model may belong to something that moves (InsertModel in q3map2 looks at the same key).
        std::size_t owner = 0;
        const std::string* target = e.find("_target");
        if (!target) target = e.find("target");
        for (std::size_t k = 1; target && k < map.entities.size(); ++k) {
            if (const std::string* called = map.entities[k].find("targetname"); called && *called == *target && !map.entities[k].primitives.empty()) owner = k;
        }
        for (const Brush& part : it->second) {
            auto p = std::make_shared<Primitive>();
            p->id = map.next_id++;
            Brush brush = part;
            transform(brush, place, false);
            if (brush.format != map.brush_format) {
                // q3map2 reads all blocks in one format. Nobody sees the textures of these.
                for (Face& f : brush.faces) f.tex = make_face(f.points[0], f.points[1], f.points[2], f.shader, map.brush_format).tex;
                brush.format = map.brush_format;
            }
            for (Face& f : brush.faces) f.flags[0] |= contents_detail, f.has_flags = true;
            p->data = std::move(brush);
            fresh.emplace_back(owner, std::move(p));
        }
        ++count;
    }
    for (auto& [owner, p] : fresh) map.entities[owner].primitives.push_back(std::move(p));
    return count;
}

} // namespace spline
