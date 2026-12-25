#include "vfs/thumbnail.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "core/profile.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace fs = std::filesystem;

namespace spline {

Image draw_model(const Model& model, const std::function<const Image*(const std::string&)>& texture, int side) {
    Image out;
    out.width = out.height = side;
    out.has_alpha = true;
    const std::size_t count = static_cast<std::size_t>(side) * static_cast<std::size_t>(side);
    out.rgba.assign(count * 4, 0);
    if (model.bounds.empty()) return out;
    std::vector<float> depth(count, 1e30f);
    // Models face along x, so look back at them from there.
    const Vec3 ahead = normalized({-0.75, 0.5, -0.4}), right = normalized(cross(ahead, {0, 0, 1})), up = cross(right, ahead);
    const Vec3 center = model.bounds.center();
    const double radius = std::max(length(model.bounds.size()) / 2, 0.01), scale = side * 0.48 / radius;
    struct Corner {
        double x, y, z, u, v, light;
    };
    for (const Model::Surface& surface : model.surfaces) {
        const Image* image = texture(surface.shader);
        if (image && image->rgba.empty()) image = nullptr;
        for (std::size_t t = 0; t + 2 < surface.indices.size(); t += 3) {
            Corner c[3];
            for (std::size_t k = 0; k < 3; ++k) {
                const Model::Vertex& v = surface.vertices[surface.indices[t + k]];
                const Vec3 p = Vec3{v.position[0], v.position[1], v.position[2]} - center;
                const double facing = std::abs(dot({v.normal[0], v.normal[1], v.normal[2]}, normalized({0.5, -0.4, 0.8})));
                c[k] = {side / 2.0 + dot(p, right) * scale, side / 2.0 - dot(p, up) * scale, dot(p, ahead), v.uv[0], v.uv[1], 0.75 + 0.85 * facing};
            }
            const double area = (c[1].x - c[0].x) * (c[2].y - c[0].y) - (c[1].y - c[0].y) * (c[2].x - c[0].x);
            if (std::abs(area) < 1e-9) continue;
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({c[0].x, c[1].x, c[2].x})))), x1 = std::min(side - 1, static_cast<int>(std::ceil(std::max({c[0].x, c[1].x, c[2].x}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({c[0].y, c[1].y, c[2].y})))), y1 = std::min(side - 1, static_cast<int>(std::ceil(std::max({c[0].y, c[1].y, c[2].y}))));
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    const double px = x + 0.5, py = y + 0.5;
                    const double b = ((px - c[0].x) * (c[2].y - c[0].y) - (py - c[0].y) * (c[2].x - c[0].x)) / area;
                    const double d = ((c[1].x - c[0].x) * (py - c[0].y) - (c[1].y - c[0].y) * (px - c[0].x)) / area;
                    const double a = 1 - b - d;
                    if (a < 0 || b < 0 || d < 0) continue;
                    const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x);
                    const auto z = static_cast<float>(a * c[0].z + b * c[1].z + d * c[2].z);
                    if (z >= depth[at]) continue;
                    double color[3] = {170, 172, 178};
                    if (image) {
                        const double u = a * c[0].u + b * c[1].u + d * c[2].u, v = a * c[0].v + b * c[1].v + d * c[2].v;
                        const auto wrap = [](double value, int size) { return std::min(static_cast<int>((value - std::floor(value)) * size), size - 1); };
                        const std::uint8_t* pixel = image->rgba.data() + (static_cast<std::size_t>(wrap(v, image->height)) * static_cast<std::size_t>(image->width) + static_cast<std::size_t>(wrap(u, image->width))) * 4;
                        if (pixel[3] < 64 && image->has_alpha) continue;
                        for (int k = 0; k < 3; ++k) color[k] = pixel[k];
                    }
                    depth[at] = z;
                    const double light = a * c[0].light + b * c[1].light + d * c[2].light;
                    for (std::size_t k = 0; k < 3; ++k) out.rgba[at * 4 + k] = static_cast<std::uint8_t>(std::clamp(color[k] * light, 0.0, 255.0));
                    out.rgba[at * 4 + 3] = 255;
                }
            }
        }
    }
    return out;
}

Result<Image> make_thumbnail(const Vfs& vfs, const ShaderIndex& shaders, const std::string& name, const fs::path& cache) {
    SPLINE_ZONE("make_thumbnail");
    const bool is_model = name.ends_with(".md3") || name.ends_with(".mdc");
    std::string file = name;
    if (!is_model) file = shaders.picture(vfs, name);
    const auto refs = vfs.find_all(file);
    if (refs.empty()) return Error{ErrorCode::not_found, "there is no picture for this name.", name, ""};
    char key[32];
    // Models have another ending since their skins are used.
    std::snprintf(key, sizeof key, is_model ? "%016llxs.png" : "%016llx.png", static_cast<unsigned long long>(vfs.stamp(refs.front())));
    const fs::path stored = cache / key;
    if (!cache.empty()) {
        if (const auto bytes = read_file(stored, 1 << 20)) {
            if (auto image = decode_image(*bytes)) return image;
        }
    }
    const auto bytes = vfs.read(refs.front());
    if (!bytes) return bytes.error();
    Image small;
    if (is_model) {
        auto model = parse_model(*bytes);
        if (!model) return model.error();
        dress_model(vfs, name, *model);
        std::map<std::string, Image> images;
        small = draw_model(*model, [&](const std::string& shader) -> const Image* {
            const auto [it, inserted] = images.try_emplace(shader);
            if (inserted) {
                if (auto image = make_thumbnail(vfs, shaders, shader, {})) it->second = std::move(*image);
            }
            return &it->second;
        });
    } else {
        const auto image = decode_image(*bytes);
        if (!image) return image.error();
        small = shrink(*image, thumbnail_side);
    }
    if (!cache.empty()) {
        std::error_code ec;
        fs::create_directories(cache, ec);
        // A lost thumbnail is made again, so a failed save does not matter.
        static_cast<void>(save_file(stored, encode_png(small), {.backups = 0}));
    }
    return small;
}

} // namespace spline
