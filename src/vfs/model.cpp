#include "vfs/model.h"

#include "core/platform.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <numbers>

namespace spline {
namespace {

// MD3_MAX_VERTS and MD3_MAX_TRIANGLES from qfiles.h. It names 32 surfaces too, but
// the game does not look at that, and secretdocs.md3 of ET: Legacy has 38.
constexpr std::int32_t max_surfaces = 1024, max_vertices = 4096, max_triangles = 8192;
constexpr double position_scale = 1.0 / 64; // MD3_XYZ_SCALE

struct Reader {
    std::string_view data;

    bool has(std::int64_t at, std::int64_t size) const {
        return at >= 0 && size >= 0 && at <= static_cast<std::int64_t>(data.size()) && size <= static_cast<std::int64_t>(data.size()) - at;
    }
    template <class T>
    T get(std::int64_t at) const { // the caller has checked the range
        T value;
        std::memcpy(&value, data.data() + at, sizeof(T));
        return value;
    }
};
static_assert(std::endian::native == std::endian::little);

Error damaged() { return {ErrorCode::corrupt, "the model file is damaged.", "", "Export the model again."}; }

} // namespace

Result<Model> parse_model(std::string_view data) {
    const Reader file{data};
    if (!file.has(0, 112)) return damaged();
    const auto magic = data.substr(0, 4);
    const bool mdc = magic == "IDPC";
    if (!mdc && magic != "IDP3") return Error{ErrorCode::unsupported, "only MD3 and MDC models can be shown so far.", "", ""};
    if (file.get<std::int32_t>(4) != (mdc ? 2 : 15)) return Error{ErrorCode::unsupported, "the model has an unknown version.", "", ""};

    // Both headers start the same: ident, version, name[64], flags, frames,
    // tags, surfaces, skins. Then MDC has one more offset before the surfaces.
    const auto surfaces = file.get<std::int32_t>(84);
    std::int64_t at = file.get<std::int32_t>(mdc ? 104 : 100);
    if (surfaces < 0 || surfaces > max_surfaces) return damaged();

    Model model;
    for (std::int32_t s = 0; s < surfaces; ++s) {
        const std::int64_t header = mdc ? 124 : 108;
        if (!file.has(at, header)) return damaged();
        // ident, name[64], flags, frames (MDC: packed, whole), shaders, verts, triangles, offsets
        const std::int64_t fields = at + (mdc ? 80 : 76);
        const auto field = [&](int i) { return file.get<std::int32_t>(fields + i * 4); };
        const std::int32_t shader_count = field(0), vertices = field(1), triangles = field(2);
        const std::int64_t triangle_at = at + field(3), shader_at = at + field(4), uv_at = at + field(5), vertex_at = at + field(6);
        const std::int32_t next = file.get<std::int32_t>(at + header - 4);
        if (vertices < 0 || vertices > max_vertices || triangles < 0 || triangles > max_triangles || shader_count < 0) return damaged();
        if (!file.has(triangle_at, std::int64_t{triangles} * 12) || !file.has(uv_at, std::int64_t{vertices} * 8) || !file.has(vertex_at, std::int64_t{vertices} * 8)) return damaged();

        Model::Surface surface;
        const std::string_view called = data.substr(static_cast<std::size_t>(at + 4), 64);
        surface.name = called.substr(0, called.find('\0'));
        if (shader_count > 0) {
            if (!file.has(shader_at, 64)) return damaged();
            const std::string_view name = data.substr(static_cast<std::size_t>(shader_at), 64);
            surface.shader = name.substr(0, name.find('\0'));
        }
        surface.vertices.resize(static_cast<std::size_t>(vertices));
        for (std::int32_t v = 0; v < vertices; ++v) {
            Model::Vertex& out = surface.vertices[static_cast<std::size_t>(v)];
            Vec3 p;
            for (int i = 0; i < 3; ++i) {
                p[i] = file.get<std::int16_t>(vertex_at + v * 8 + i * 2) * position_scale;
                out.position[static_cast<std::size_t>(i)] = static_cast<float>(p[i]);
            }
            model.bounds.add(p);
            // Two angles, as in LerpMeshVertexes in tr_surface.c.
            const auto packed = file.get<std::uint16_t>(vertex_at + v * 8 + 6);
            const double latitude = (packed >> 8 & 255) * std::numbers::pi / 128, longitude = (packed & 255) * std::numbers::pi / 128;
            out.normal = {static_cast<float>(std::cos(latitude) * std::sin(longitude)), static_cast<float>(std::sin(latitude) * std::sin(longitude)), static_cast<float>(std::cos(longitude))};
            for (int i = 0; i < 2; ++i) {
                const float value = file.get<float>(uv_at + v * 8 + i * 4);
                out.uv[static_cast<std::size_t>(i)] = std::isfinite(value) ? value : 0;
            }
        }
        surface.indices.reserve(static_cast<std::size_t>(triangles) * 3);
        for (std::int32_t t = 0; t < triangles; ++t) {
            std::uint32_t corner[3];
            for (int i = 0; i < 3; ++i) corner[i] = file.get<std::uint32_t>(triangle_at + t * 12 + i * 4);
            if (std::max({corner[0], corner[1], corner[2]}) >= static_cast<std::uint32_t>(vertices)) return damaged();
            // The file has them clockwise.
            surface.indices.insert(surface.indices.end(), {corner[0], corner[2], corner[1]});
        }
        model.surfaces.push_back(std::move(surface));
        if (next < header) return damaged();
        at += next;
    }
    return model;
}

// Lines of "surface,texture", see RE_RegisterSkin in tr_image.c.
void wear_skin(Model& model, std::string_view skin) {
    while (!skin.empty()) {
        const std::string_view line = skin.substr(0, skin.find_first_of("\r\n"));
        skin.remove_prefix(std::min(line.size() + 1, skin.size()));
        const auto trim = [](std::string_view s) {
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '"')) s.remove_prefix(1);
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '"')) s.remove_suffix(1);
            return s;
        };
        const auto comma = line.find(',');
        if (comma == std::string_view::npos) continue;
        const std::string_view surface = trim(line.substr(0, comma)), texture = trim(line.substr(comma + 1));
        if (surface.empty() || texture.empty()) continue;
        for (Model::Surface& s : model.surfaces) if (iequals(s.name, surface)) s.shader = texture;
    }
}

void dress_model(const Vfs& vfs, std::string_view name, Model& model) {
    const auto bare = [](const Model& m) { return std::count_if(m.surfaces.begin(), m.surfaces.end(), [](const Model::Surface& s) { return s.shader.empty(); }); };
    if (bare(model) == 0) return;
    const auto slash = name.find_last_of("/\\");
    if (slash == std::string_view::npos) return;
    Model best = model;
    for (const std::string_view file : vfs.list(normalize_asset_name(name.substr(0, slash + 1)), ".skin")) {
        const auto text = vfs.read(file);
        if (!text || text->size() > 64 * 1024) continue;
        Model tried = model;
        wear_skin(tried, *text);
        if (bare(tried) < bare(best)) best = std::move(tried);
    }
    model = std::move(best);
}

} // namespace spline
