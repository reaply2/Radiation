#include "map/mesh.h"

#include "map/brush_geometry.h"
#include "map/terrain.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {
namespace {

std::int16_t pack(double v) { return static_cast<std::int16_t>(std::lround(std::clamp(v, -1.0, 1.0) * 32767)); }

MeshVertex make_vertex(Vec3 p, Vec3 n, double u, double v, bool in_pixels) {
    return {{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)},
            {pack(n.x), pack(n.y), pack(n.z)},
            static_cast<std::int16_t>(in_pixels ? 32767 : 0),
            {static_cast<float>(u), static_cast<float>(v)}};
}

// TextureAxisFromPlane in q3map2/map.cpp.
void quake_axes(Vec3 normal, Vec3& s, Vec3& t) {
    static constexpr Vec3 base[18] = {{0, 0, 1}, {1, 0, 0}, {0, -1, 0}, {0, 0, -1}, {1, 0, 0}, {0, -1, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, -1},
                                      {-1, 0, 0}, {0, 1, 0}, {0, 0, -1}, {0, 1, 0}, {1, 0, 0}, {0, 0, -1}, {0, -1, 0}, {1, 0, 0}, {0, 0, -1}};
    double best = 0;
    int axis = 0;
    for (int i = 0; i < 6; ++i) {
        const double d = dot(normal, base[i * 3]);
        if (d > best + 0.0001) {
            best = d;
            axis = i;
        }
    }
    s = base[axis * 3 + 1];
    t = base[axis * 3 + 2];
}

int main_axis(Vec3 v) { return v.x != 0 ? 0 : v.y != 0 ? 1 : 2; }
double usable_scale(double scale) { return scale == 0 ? 1 : scale; }

void brush_mesh(const Brush& brush, Mesh& mesh) {
    const BrushShape shape = build_shape(brush);
    if (!shape.usable()) return;
    mesh.bounds = shape.bounds;
    // Sides are grouped by texture without sorting the faces themselves.
    for (std::size_t i = 0; i < brush.faces.size(); ++i) {
        const ShaderId shader = brush.faces[i].shader;
        const bool seen = std::any_of(brush.faces.begin(), brush.faces.begin() + static_cast<std::ptrdiff_t>(i), [&](const Face& f) { return f.shader == shader; });
        if (seen) continue;
        const auto first = static_cast<std::uint32_t>(mesh.indices.size());
        for (std::size_t j = i; j < brush.faces.size(); ++j) {
            const Face& face = brush.faces[j];
            const std::vector<Vec3>& polygon = shape.sides[j];
            if (face.shader != shader || polygon.size() < 3) continue;
            const Vec3 normal = face.plane().normal;
            const TextureProjection map = texture_projection(face, brush.format);
            const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
            for (const Vec3& p : polygon) mesh.vertices.push_back(make_vertex(p, normal, dot(map.s, p) + map.s0, dot(map.t, p) + map.t0, map.in_pixels));
            // Sum of cross products points along the normal when counter-clockwise.
            Vec3 area;
            for (std::size_t k = 1; k + 1 < polygon.size(); ++k) area = area + cross(polygon[k] - polygon[0], polygon[k + 1] - polygon[0]);
            const bool flip = dot(area, normal) < 0;
            const auto size = static_cast<std::uint32_t>(polygon.size());
            for (std::uint32_t k = 1; k + 1 < size; ++k) {
                mesh.indices.push_back(base);
                mesh.indices.push_back(base + (flip ? k + 1 : k));
                mesh.indices.push_back(base + (flip ? k : k + 1));
            }
            for (std::uint32_t k = 0; k < size; ++k) {
                // Two sides share each edge. Drawing it once is enough.
                const Vec3 a = polygon[k], b = polygon[(k + 1) % size];
                if (a.x < b.x || (a.x == b.x && (a.y < b.y || (a.y == b.y && a.z < b.z)))) {
                    mesh.edges.push_back(base + k);
                    mesh.edges.push_back(base + (k + 1) % size);
                }
            }
        }
        const auto count = static_cast<std::uint32_t>(mesh.indices.size()) - first;
        if (count > 0) mesh.parts.push_back({shader, first, count});
    }
}

struct Sample {
    Vec3 position;
    double s = 0, t = 0;
    double on = 0; // of the second texture
};

Sample bezier(const Sample& a, const Sample& b, const Sample& c, double x) {
    const double u = (1 - x) * (1 - x), v = 2 * x * (1 - x), w = x * x;
    return {a.position * u + b.position * v + c.position * w, a.s * u + b.s * v + c.s * w, a.t * u + b.t * v + c.t * w, a.on * u + b.on * v + c.on * w};
}

void patch_mesh(const Patch& patch, Mesh& mesh, bool blends) {
    for (const PatchPoint& p : patch.points) mesh.bounds.add(p.position);
    if (patch.width < 3 || patch.height < 3 || patch.width % 2 == 0 || patch.height % 2 == 0) return;
    // Steps per curve from how far the middle point is off the straight line.
    const auto steps_for = [&](bool along_x) {
        double bend = 0;
        const int n = along_x ? patch.width : patch.height, m = along_x ? patch.height : patch.width;
        for (int i = 0; i + 2 < n; i += 2) {
            for (int j = 0; j < m; ++j) {
                const auto at = [&](int k) { return along_x ? patch.at(k, j).position : patch.at(j, k).position; };
                bend = std::max(bend, length(at(i) - at(i + 1) * 2 + at(i + 2)));
            }
        }
        return static_cast<int>(std::clamp(std::ceil(std::sqrt(bend / 8)), 1.0, 16.0)); // a damaged file can bend further than an int holds
    };
    const auto blend = blends && !patch.comments.empty() ? blend_of(patch) : std::nullopt;
    // Paint on a middle point would not be seen without a step there.
    const int sx = std::max(steps_for(true), blend ? 2 : 1), sy = std::max(steps_for(false), blend ? 2 : 1);
    const int columns = (patch.width - 1) / 2 * sx + 1, rows = (patch.height - 1) / 2 * sy + 1;
    std::vector<Sample> grid(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows));
    const auto cell = [&](int x, int y) -> Sample& { return grid[static_cast<std::size_t>(x) * static_cast<std::size_t>(rows) + static_cast<std::size_t>(y)]; };
    std::size_t layer = 0; // whose share the samples have
    const auto control = [&](int x, int y) {
        const PatchPoint& p = patch.at(x, y);
        return Sample{p.position, p.s, p.t, layer && blend->on[static_cast<std::size_t>(x) * static_cast<std::size_t>(patch.height) + static_cast<std::size_t>(y)] == layer ? 1.0 : 0.0};
    };
    const auto sample_all = [&] {
      for (int x = 0; x < columns; ++x) {
        const int px = std::min(x / sx * 2, patch.width - 3);
        const double fx = static_cast<double>(x - px / 2 * sx) / sx;
        for (int y = 0; y < rows; ++y) {
            const int py = std::min(y / sy * 2, patch.height - 3);
            const double fy = static_cast<double>(y - py / 2 * sy) / sy;
            Sample line[3];
            for (int i = 0; i < 3; ++i) line[i] = bezier(control(px + i, py), control(px + i, py + 1), control(px + i, py + 2), fy);
            cell(x, y) = bezier(line[0], line[1], line[2], fx);
        }
      }
    };
    sample_all();
    for (int x = 0; x < columns; ++x) {
        for (int y = 0; y < rows; ++y) {
            const Vec3 dx = cell(std::min(x + 1, columns - 1), y).position - cell(std::max(x - 1, 0), y).position;
            const Vec3 dy = cell(x, std::min(y + 1, rows - 1)).position - cell(x, std::max(y - 1, 0)).position;
            const Sample& s = cell(x, y);
            mesh.vertices.push_back(make_vertex(s.position, normalized(cross(dx, dy)), s.s, s.t, false));
        }
    }
    const auto index = [&](int x, int y) { return static_cast<std::uint32_t>(x * rows + y); };
    for (int x = 0; x + 1 < columns; ++x) {
        for (int y = 0; y + 1 < rows; ++y) {
            const std::uint32_t a = index(x, y), b = index(x + 1, y), c = index(x + 1, y + 1), d = index(x, y + 1);
            mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
        }
    }
    // Outline the control rows, which show the shape better than all triangles.
    for (int x = 0; x < columns; ++x) {
        for (int y = 0; y < rows; ++y) {
            if (x % sx == 0 && y + 1 < rows) mesh.edges.insert(mesh.edges.end(), {index(x, y), index(x, y + 1)});
            if (y % sy == 0 && x + 1 < columns) mesh.edges.insert(mesh.edges.end(), {index(x, y), index(x + 1, y)});
        }
    }
    mesh.parts.push_back({patch.shader, 0, static_cast<std::uint32_t>(mesh.indices.size())});
    if (!blend) return;
    // The same points again for each texture, a little higher, so that they win against the first one.
    const std::size_t points = mesh.vertices.size(), triangles = mesh.indices.size();
    for (layer = 1; layer <= blend->textures.size(); ++layer) {
        sample_all();
        const std::size_t begin = mesh.vertices.size(), first = mesh.indices.size();
        for (std::size_t i = 0; i < points; ++i) {
            MeshVertex v = mesh.vertices[i];
            for (std::size_t k = 0; k < 3; ++k) v.position[k] += static_cast<float>(v.normal[k]) / 32767 * 0.25f * static_cast<float>(layer);
            v.in_pixels = pack(-0.5 - grid[i].on / 2);
            mesh.vertices.push_back(v);
        }
        for (std::size_t i = 0; i < triangles; i += 3) {
            if (grid[mesh.indices[i]].on + grid[mesh.indices[i + 1]].on + grid[mesh.indices[i + 2]].on <= 0) continue;
            for (std::size_t k = 0; k < 3; ++k) mesh.indices.push_back(mesh.indices[i + k] + static_cast<std::uint32_t>(begin));
        }
        // Also when it is empty, because the order tells which texture it is.
        mesh.parts.push_back({blend_shader, static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(mesh.indices.size() - first)});
    }
}

} // namespace

void Mesh::clear() {
    vertices.clear();
    indices.clear();
    edges.clear();
    parts.clear();
    bounds = {};
}

TextureProjection texture_projection(const Face& face, FaceFormat format) {
    TextureProjection out;
    const auto& tex = face.tex;
    const Vec3 normal = face.plane().normal;
    if (format == FaceFormat::quake) {
        // QuakeTextureVecs in q3map2/map.cpp.
        Vec3 axes[2];
        quake_axes(normal, axes[0], axes[1]);
        const double angle = tex[2] * std::numbers::pi / 180, sine = std::sin(angle), cosine = std::cos(angle);
        const int sv = main_axis(axes[0]), tv = main_axis(axes[1]);
        for (Vec3& axis : axes) {
            const double s = cosine * axis[sv] - sine * axis[tv], t = sine * axis[sv] + cosine * axis[tv];
            axis[sv] = s;
            axis[tv] = t;
        }
        out.s = axes[0] * (1 / usable_scale(tex[3]));
        out.t = axes[1] * (1 / usable_scale(tex[4]));
        out.s0 = tex[0];
        out.t0 = tex[1];
    } else if (format == FaceFormat::valve220) {
        out.s = Vec3{tex[0], tex[1], tex[2]} * (1 / usable_scale(tex[9]));
        out.t = Vec3{tex[4], tex[5], tex[6]} * (1 / usable_scale(tex[10]));
        out.s0 = tex[3];
        out.t0 = tex[7];
    } else {
        // ComputeAxisBase in common/qmath.h of q3map2, then the matrix of the side.
        Vec3 x{0, 1, 0}, y{normal.z > 0 ? 1.0 : -1.0, 0, 0};
        if (std::abs(normal.x) > 1e-6 || std::abs(normal.y) > 1e-6) {
            const Vec3 right = normalized(cross(normal, {0, 0, 1}));
            x = right * -1;
            y = normalized(cross(normal, right));
        }
        out.s = x * tex[0] + y * tex[1];
        out.t = x * tex[3] + y * tex[4];
        out.s0 = tex[2];
        out.t0 = tex[5];
        out.in_pixels = false;
    }
    return out;
}

void build_mesh(const Primitive& primitive, Mesh& mesh, bool blends) {
    mesh.clear();
    if (const Brush* brush = primitive.brush()) brush_mesh(*brush, mesh);
    else if (const Patch* patch = primitive.patch()) patch_mesh(*patch, mesh, blends);
}

} // namespace spline
