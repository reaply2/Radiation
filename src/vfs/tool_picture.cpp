#include "vfs/tool_picture.h"

#include "core/platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace spline {
namespace {

using Color = std::array<double, 3>;

// Lines on a 10 by 10 grid.
constexpr const char* person = "5 0.8 6 1.4 6 2.6 5 3.2 4 2.6 4 1.4 5 0.8,5 3.2 5 6.2,2.8 4.6 7.2 4.6,3 9.4 5 6.2 7 9.4";
constexpr const char* bullet = "3.4 9.2 3.4 4 4 2 5 0.8 6 2 6.6 4 6.6 9.2 3.4 9.2,3.4 7.4 6.6 7.4,3.4 4 6.6 4";
constexpr const char* grenade = "3 4.6 5 3.8 7 4.6 7.8 6.6 6.8 8.8 5 9.4 3.2 8.8 2.2 6.6 3 4.6,4 4 4 2.2 6 2.2 6 4,6 2.2 8 3.6 8 5";
constexpr const char* cross = "2 2 8 8,8 2 2 8";
constexpr const char* aim = "5 1 5 9,1 5 9 5,5 3 7 5 5 7 3 5 5 3";
constexpr const char* flash = "6 0.8 3 5.4 5 5.4 4 9.2 7.4 4.2 5.4 4.2 6 0.8";
constexpr const char* portal = "2 9 2 1.4 8 1.4 8 9,5 1.4 5 9,0.8 9 9.2 9";
constexpr const char* rungs = "3 0.8 3 9.2,7 0.8 7 9.2,3 2.4 7 2.4,3 4.2 7 4.2,3 6 7 6,3 7.8 7 7.8";
constexpr const char* split = "1.4 1.4 8.6 1.4 8.6 8.6 1.4 8.6 1.4 1.4,1.4 5 3.4 5,4.2 5 5.8 5,6.6 5 8.6 5";
constexpr const char* waves = "1 3 3 2 5 3 7 4 9 3,1 5.4 3 4.4 5 5.4 7 6.4 9 5.4,1 7.8 3 6.8 5 7.8 7 8.8 9 7.8";
constexpr const char* frame = "1.6 3.4 1.6 1.6 3.4 1.6,6.6 1.6 8.4 1.6 8.4 3.4,8.4 6.6 8.4 8.4 6.6 8.4,3.4 8.4 1.6 8.4 1.6 6.6";

struct Sign {
    Color color;
    std::array<const char*, 2> icons{};
};

Sign sign_of(std::string_view name, std::string_view text) {
    const auto has = [&](std::string_view word) { return name.find(word) != std::string_view::npos; };
    const auto parm = [&](std::string_view word) { return text.find(word) != std::string_view::npos; };
    if (has("clipshot")) return {{214, 72, 84}, {bullet}};
    if (has("clipmonster") || has("donotenter") || has("ai_no")) return {{132, 140, 92}, {person, cross}};
    if (has("clipmissile") || has("clip_metal")) return {{206, 160, 44}, {person, grenade}};
    if (has("clipweap")) return {{226, 112, 46}, {person, bullet}};
    if (has("common/clip") || parm("playerclip")) return {{138, 104, 220}, {person}};
    if (has("caulk")) return {{116, 108, 122}, {cross}};
    if (has("trigger") || parm("trigger")) return {{76, 170, 92}, {flash}};
    if (has("origin") || parm("origin")) return {{222, 146, 40}, {aim}};
    if (has("portal") || parm("portal")) return {{52, 164, 176}, {portal}};
    if (has("ladder") || parm("ladder")) return {{166, 128, 78}, {rungs}};
    if (has("hint") || has("skip")) return {{70, 138, 214}, {split}};
    if (has("slick") || has("water") || has("cushion")) return {{92, 168, 208}, {waves}};
    return {{124, 130, 140}, {frame}};
}

void draw(Image& out, const char* icon, double left, double top, double size, const Color& color) {
    const double unit = size / 10, half = size * 0.038;
    double x0 = 0, y0 = 0;
    bool first = true;
    for (const char* p = icon; *p;) {
        char* next = nullptr;
        const double x = left + std::strtod(p, &next) * unit, y = top + std::strtod(next, &next) * unit;
        if (!first) {
            const int xa = std::max(0, static_cast<int>(std::min(x0, x) - half - 1)), xb = std::min(out.width - 1, static_cast<int>(std::max(x0, x) + half + 1));
            const int ya = std::max(0, static_cast<int>(std::min(y0, y) - half - 1)), yb = std::min(out.height - 1, static_cast<int>(std::max(y0, y) + half + 1));
            const double dx = x - x0, dy = y - y0, squared = std::max(dx * dx + dy * dy, 1e-9);
            for (int py = ya; py <= yb; ++py) {
                for (int px = xa; px <= xb; ++px) {
                    const double t = std::clamp(((px + 0.5 - x0) * dx + (py + 0.5 - y0) * dy) / squared, 0.0, 1.0);
                    const double cover = std::clamp(half + 0.5 - std::hypot(px + 0.5 - x0 - dx * t, py + 0.5 - y0 - dy * t), 0.0, 1.0);
                    std::uint8_t* pixel = out.rgba.data() + (static_cast<std::size_t>(py) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(px)) * 4;
                    for (std::size_t k = 0; k < 3; ++k) pixel[k] = static_cast<std::uint8_t>(pixel[k] + (color[k] - pixel[k]) * cover);
                }
            }
        }
        x0 = x, y0 = y, first = false;
        p = next;
        if (*p == ',') ++p, first = true;
    }
}

} // namespace

std::optional<Image> tool_picture(std::string_view name, const ShaderDef* shader, int side) {
    const std::string lower = ascii_lower(name), text = shader ? ascii_lower(shader->text) : std::string();
    const bool sky = shader && shader->sky, fog = shader && shader->fog;
    if (!sky && !fog && !(shader && shader->nodraw) && lower.find("common/") == std::string::npos) return std::nullopt;
    Image out;
    out.width = out.height = side = std::clamp(side, 16, 1024);
    out.rgba.resize(static_cast<std::size_t>(side) * static_cast<std::size_t>(side) * 4, 255);
    const Sign sign = sign_of(lower, text);
    const Color mist = fog ? Color{shader->fog_color[0] * 255, shader->fog_color[1] * 255, shader->fog_color[2] * 255} : Color{};
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const double down = (y + 0.5) / side;
            Color c = sign.color;
            // The stripes meet at the edges, so the picture repeats on a wall.
            const double light = sky || fog ? 1 : ((x + y) * 8 / side) % 2 ? 1 : 0.82;
            if (sky) c = {70 + 120 * down, 118 + 90 * down, 190 + 40 * down};
            else if (fog) for (std::size_t k = 0; k < 3; ++k) c[k] = mist[k] + (200 - mist[k]) * 0.35 * (1 - down);
            std::uint8_t* pixel = out.rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)) * 4;
            for (std::size_t k = 0; k < 3; ++k) pixel[k] = static_cast<std::uint8_t>(std::clamp(c[k] * light, 0.0, 255.0));
        }
    }
    const Color white{250, 250, 250}, dark{24, 24, 28};
    const auto put = [&](const char* icon, double left, double top, double size) {
        draw(out, icon, left + side * 0.012, top + side * 0.012, size, dark);
        draw(out, icon, left, top, size, white);
    };
    if (sky || fog) {
        put(waves, side * 0.25, side * 0.25, side * 0.5);
    } else if (!sign.icons[1]) {
        put(sign.icons[0], side * 0.2, side * 0.2, side * 0.6);
    } else {
        double left = side * 0.03;
        for (const char* icon : sign.icons) put(icon, left, side * 0.26, side * 0.48), left += side * 0.46;
    }
    return out;
}

} // namespace spline
