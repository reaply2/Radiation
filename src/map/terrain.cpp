#include "map/terrain.h"

#include "core/platform.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace spline {
namespace {

constexpr std::string_view mark = "// blend ";

Brush box_of(const Aabb& box, ShaderId shader, FaceFormat format) {
    ShapeSpec s;
    s.box = box;
    s.shader = shader;
    s.format = format;
    auto made = make_shape(s);
    return made.empty() ? Brush{} : std::move(made[0]);
}

double falloff(double distance, double radius) {
    const double x = std::clamp(1 - distance / radius, 0.0, 1.0);
    return x * x * (3 - 2 * x);
}

std::uint64_t place_key(Vec3 p) {
    const auto part = [](double v) { return static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(std::clamp(v, -1e8, 1e8) * 8)))); };
    return part(p.x) << 32 | part(p.y);
}

} // namespace

bool is_terrain(const Entity& entity) { return entity.find(terrain_key) != nullptr; }

Result<std::vector<ObjectId>> add_terrain(MapDocument& document, MapEdit& edit, const TerrainSpec& s) {
    const double x0 = std::min(s.x0, s.x1), y0 = std::min(s.y0, s.y1), wide = std::abs(s.x1 - s.x0), deep = std::abs(s.y1 - s.y0);
    if (!(s.spacing >= 8) || !(s.repeat > 0) || !std::isfinite(wide + deep + s.z)) return Error{ErrorCode::invalid_argument, "the ground needs at least 8 units between its points.", "", ""};
    // A patch has an odd number of points, so the cells come in pairs.
    const auto cells_for = [&](double size) { return std::max(2.0, std::round(size / s.spacing / 2) * 2); };
    if ((cells_for(wide) + 1) * (cells_for(deep) + 1) > static_cast<double>(max_terrain_points)) return Error{ErrorCode::too_large, "the ground would have too many points.", "", "Choose a larger distance between the points, or a smaller area."};
    const int nx = static_cast<int>(cells_for(wide)), ny = static_cast<int>(cells_for(deep));
    const auto group = edit.add_entity("func_group");
    if (!group) return group.error();
    if (auto st = edit.set_key(*group, terrain_key, "1"); !st) return st.error();
    std::vector<std::variant<Brush, Patch, RawBlock>> parts;
    const ShaderId ground = edit.shader(s.texture), hidden = edit.shader(hidden_surface);
    // Eight cells each. The game builds a list of planes for every patch and
    // gives up on large ones (MAX_FACETS in cm_patch.h).
    constexpr int tile = 8;
    for (int tx = 0; tx < nx; tx += tile) {
        for (int ty = 0; ty < ny; ty += tile) {
            Patch p;
            p.shader = ground;
            p.width = std::min(tile, nx - tx) + 1, p.height = std::min(tile, ny - ty) + 1;
            for (int x = 0; x < p.width; ++x) {
                for (int y = 0; y < p.height; ++y) {
                    const Vec3 at{x0 + (tx + x) * s.spacing, y0 + (ty + y) * s.spacing, s.z};
                    p.points.push_back({at, at.x / s.repeat, -at.y / s.repeat});
                }
            }
            parts.emplace_back(std::move(p));
        }
    }
    const FaceFormat format = document.content().brush_format;
    const Aabb area{{x0, y0, s.z}, {x0 + nx * s.spacing, y0 + ny * s.spacing, s.z}};
    const double low = s.z - terrain_depth;
    if (s.closed) parts.emplace_back(box_of({{area.min.x, area.min.y, low - 16}, {area.max.x, area.max.y, low}}, hidden, format));
    if (const auto made = edit.add_primitives(*group, std::move(parts)); !made) return made.error();
    std::vector<ObjectId> out{*group};
    if (!s.sky.empty()) {
        const ShaderId sky = edit.shader(s.sky);
        const double top = s.z + s.sky_height, w = 16;
        std::vector<std::variant<Brush, Patch, RawBlock>> walls;
        const Vec3 a = area.min, b = area.max;
        for (const Aabb& wall : {Aabb{{a.x - w, a.y - w, low - w}, {a.x, b.y + w, top}}, Aabb{{b.x, a.y - w, low - w}, {b.x + w, b.y + w, top}}, Aabb{{a.x, a.y - w, low - w}, {b.x, a.y, top}}, Aabb{{a.x, b.y, low - w}, {b.x, b.y + w, top}}, Aabb{{a.x - w, a.y - w, top}, {b.x + w, b.y + w, top + w}}}) {
            // Sky only inside, as with rooms, so that one sees and clicks into it from outside.
            Brush brush = box_of(wall, hidden, format);
            const Vec3 middle{(a.x + b.x) / 2, (a.y + b.y) / 2, (low + top) / 2};
            for (Face& face : brush.faces) {
                if (const Plane plane = face.plane(); dot(plane.normal, middle) > plane.dist) face.shader = sky;
            }
            walls.emplace_back(std::move(brush));
        }
        const auto box = edit.add_entity("func_group");
        if (!box) return box.error();
        if (const auto made = edit.add_primitives(*box, std::move(walls)); !made) return made.error();
    }
    return out;
}

void sculpt(std::map<ObjectId, Patch>& patches, const SculptBrush& b) {
    if (!(b.radius > 0)) return;
    // For smoothing: the heights around each place, also across the edge between two patches.
    std::unordered_map<std::uint64_t, std::pair<double, int>> around;
    if (b.mode == SculptMode::smooth) {
        for (const auto& [id, p] : patches) {
            for (int x = 0; x < p.width; ++x) {
                for (int y = 0; y < p.height; ++y) {
                    const Vec3 at = p.at(x, y).position;
                    if (std::hypot(at.x - b.center.x, at.y - b.center.y) >= b.radius) continue;
                    auto& sum = around[place_key(at)];
                    for (const auto& [dx, dy] : {std::pair(1, 0), std::pair(-1, 0), std::pair(0, 1), std::pair(0, -1)}) {
                        if (x + dx < 0 || y + dy < 0 || x + dx >= p.width || y + dy >= p.height) continue;
                        sum.first += p.at(x + dx, y + dy).position.z;
                        ++sum.second;
                    }
                }
            }
        }
    }
    for (auto& [id, p] : patches) {
        for (PatchPoint& point : p.points) {
            Vec3& at = point.position;
            const double part = falloff(std::hypot(at.x - b.center.x, at.y - b.center.y), b.radius);
            if (part <= 0) continue;
            double z = at.z;
            switch (b.mode) {
            case SculptMode::raise: z += b.amount * part; break;
            case SculptMode::lower: z -= b.amount * part; break;
            case SculptMode::flatten: z += (b.center.z - z) * std::min(b.amount * part, 1.0); break;
            case SculptMode::smooth:
                if (const auto it = around.find(place_key(at)); it != around.end() && it->second.second > 0) z += (it->second.first / it->second.second - z) * std::min(b.amount * part, 1.0);
                break;
            }
            at.z = std::clamp(z, std::max(b.lowest, -65536.0), 65536.0);
        }
    }
}

std::optional<PatchBlend> blend_of(const Patch& patch) {
    for (const std::string& comment : patch.comments) {
        if (!comment.starts_with(mark)) continue;
        const std::string_view text = std::string_view(comment).substr(mark.size());
        const std::size_t space = text.rfind(' ');
        if (space == std::string_view::npos || space == 0 || text.size() - space - 1 != patch.points.size()) return std::nullopt;
        PatchBlend out{std::string(text.substr(0, space)), {}};
        for (const char c : text.substr(space + 1)) {
            if (c != '0' && c != '1') return std::nullopt;
            out.on.push_back(c == '1');
        }
        return out;
    }
    return std::nullopt;
}

void set_blend(Patch& patch, const std::optional<PatchBlend>& blend) {
    std::erase_if(patch.comments, [](const std::string& c) { return c.starts_with(mark); });
    if (!blend || std::find(blend->on.begin(), blend->on.end(), 1) == blend->on.end()) return;
    std::string text = std::string(mark) + blend->texture + " ";
    for (const std::uint8_t on : blend->on) text += on ? '1' : '0';
    patch.comments.push_back(std::move(text));
}

bool paint_blend(Patch& patch, Vec3 center, double radius, const std::string& texture, bool on) {
    std::optional<PatchBlend> blend = blend_of(patch);
    if (!blend) {
        if (!on) return true;
        blend = PatchBlend{texture, std::vector<std::uint8_t>(patch.points.size())};
    }
    bool touched = false;
    for (std::size_t i = 0; i < patch.points.size(); ++i) {
        const Vec3& p = patch.points[i].position;
        if (std::hypot(p.x - center.x, p.y - center.y) >= radius) continue;
        if (on && !iequals(blend->texture, texture)) return false;
        blend->on[i] = on;
        touched = true;
    }
    if (touched) set_blend(patch, blend);
    return true;
}

} // namespace spline
