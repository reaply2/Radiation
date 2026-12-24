#include "map/sky.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace spline {
namespace {

constexpr std::string_view key_start = "_sky_light_";

std::vector<std::string_view> words_of(std::string_view line) {
    std::vector<std::string_view> out;
    for (std::size_t i = 0; i < line.size();) {
        while (i < line.size() && static_cast<unsigned char>(line[i]) <= ' ') ++i;
        const std::size_t begin = i;
        while (i < line.size() && static_cast<unsigned char>(line[i]) > ' ') ++i;
        if (i > begin) out.push_back(line.substr(begin, i - begin));
    }
    return out;
}

double number(std::string_view word, double otherwise = 0) {
    if (word.starts_with('+')) word.remove_prefix(1);
    double v = otherwise;
    std::from_chars(word.data(), word.data() + word.size(), v);
    return std::isfinite(v) ? std::clamp(v, -1e6, 1e6) : otherwise;
}

std::string text_of(double v) {
    char out[40];
    std::snprintf(out, sizeof out, "%.6g", v + 0.0);
    return out;
}

// Lines outside of the stages, without their comments.
template <class Use> void each_line(std::string_view shader, const Use& use) {
    int depth = 0;
    for (std::size_t at = 0; at < shader.size();) {
        const std::size_t end = std::min(shader.find('\n', at), shader.size());
        const std::string_view line = shader.substr(at, end - at);
        const std::string_view code = line.substr(0, line.find("//"));
        use(line, depth == 1 ? words_of(code) : std::vector<std::string_view>());
        for (const char c : code) depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        at = end + 1;
    }
}

bool is_sun(std::string_view word) { return iequals(word, "q3map_sun") || iequals(word, "q3map_sunExt") || iequals(word, "sun"); }

struct Sun {
    std::array<double, 3> color{};
    double amount = 0, direction = 0, height = 0, softness = 0;
};
Sun sun_of(const std::vector<std::string_view>& w) {
    const auto at = [&](std::size_t i) { return i < w.size() ? number(w[i]) : 0; };
    return {{at(1), at(2), at(3)}, at(4), at(5), at(6), iequals(w[0], "q3map_sunExt") ? at(7) : 0};
}

} // namespace

SkyShader read_sky(std::string texture, std::string_view shader) {
    SkyShader out;
    SkyLight& l = out.light;
    l.texture = std::move(texture);
    each_line(shader, [&](std::string_view, const std::vector<std::string_view>& w) {
        if (w.empty()) return;
        if (is_sun(w[0])) {
            const Sun s = sun_of(w);
            ++out.suns;
            if (l.sun && s.amount <= l.sun_amount) return;
            l.sun = true, l.sun_color = s.color, l.sun_amount = s.amount, l.direction = s.direction, l.height = s.height, l.softness = s.softness;
        } else if (iequals(w[0], "q3map_skylight") && w.size() > 1) l.sky = number(w[1]);
        else if (iequals(w[0], "q3map_surfacelight") && w.size() > 1) l.glow = number(w[1]);
        else if (iequals(w[0], "q3map_lightRGB") && w.size() > 3) l.own_color = true, l.sky_color = {number(w[1]), number(w[2]), number(w[3])};
    });
    l.other_suns = out.suns > 1;
    return out;
}

std::string change_sky(std::string_view shader, const SkyLight& l) {
    const SkyShader old = read_sky(l.texture, shader);
    std::string out;
    bool main_seen = false, begun = false;
    each_line(shader, [&](std::string_view line, const std::vector<std::string_view>& w) {
        if (!w.empty()) {
            if (is_sun(w[0])) {
                const Sun s = sun_of(w);
                const bool main = !main_seen && s.amount == old.light.sun_amount && s.direction == old.light.direction && s.height == old.light.height;
                main_seen = main_seen || main;
                if (main || !l.other_suns) return;
            }
            if (iequals(w[0], "q3map_skylight") || iequals(w[0], "q3map_surfacelight")) return;
            if (iequals(w[0], "q3map_lightRGB")) return;
        }
        const std::size_t open = begun ? std::string_view::npos : line.find('{');
        if (open == std::string_view::npos) {
            out += line, out += '\n';
            return;
        }
        begun = true;
        out += line.substr(0, open + 1), out += '\n';
        const auto color = [](const std::array<double, 3>& c) { return text_of(c[0]) + " " + text_of(c[1]) + " " + text_of(c[2]); };
        if (l.sun && l.sun_amount > 0) {
            // The original game only knows the short form, and looks there for the place of the sun it draws.
            out += (l.softness > 0 ? "\tq3map_sunExt " : "\tq3map_sun ") + color(l.sun_color) + " " + text_of(l.sun_amount) + " " + text_of(l.direction) + " " + text_of(l.height);
            if (l.softness > 0) out += " " + text_of(l.softness) + " 16";
            out += "\n";
        }
        if (l.own_color) out += "\tq3map_lightRGB " + color(l.sky_color) + "\n";
        // Horizon from 0 to 90, and the colour of the sky box only when none is given.
        if (l.sky > 0) out += "\tq3map_skylight " + text_of(l.sky) + (l.own_color ? " 3 0 90 0\n" : " 3\n");
        if (l.glow > 0) out += "\tq3map_surfacelight " + text_of(l.glow) + "\n";
        if (const std::string_view rest = line.substr(open + 1); !words_of(rest).empty()) out += rest, out += '\n';
    });
    return out;
}

std::vector<SkyLight> sky_lights(const MapContent& map) {
    std::vector<SkyLight> out;
    if (map.entities.empty()) return out;
    for (const KeyValue& kv : map.entities[0].keys) {
        if (!kv.key.starts_with(key_start)) continue;
        const auto w = words_of(kv.value);
        if (w.size() < 16) continue;
        const auto at = [&](std::size_t i) { return number(w[i]); };
        SkyLight l;
        l.texture = std::string(w[0]);
        l.sun = at(1) != 0, l.sun_color = {at(2), at(3), at(4)}, l.sun_amount = at(5), l.direction = at(6), l.height = at(7), l.softness = at(8), l.other_suns = at(9) != 0;
        l.sky = at(10), l.own_color = at(11) != 0, l.sky_color = {at(12), at(13), at(14)}, l.glow = at(15);
        if (std::none_of(out.begin(), out.end(), [&](const SkyLight& o) { return iequals(o.texture, l.texture); })) out.push_back(std::move(l));
    }
    return out;
}

Status set_sky_light(MapEdit& edit, const SkyLight& l) {
    if (l.texture.empty() || l.texture.find_first_of(" \t\"") != std::string::npos) return Error{ErrorCode::invalid_argument, "this sky has a name with spaces, so its light cannot be changed.", l.texture, ""};
    const Entity& world = edit.document().content().entities.front();
    std::string key;
    for (const KeyValue& kv : world.keys) {
        const auto w = kv.key.starts_with(key_start) ? words_of(kv.value) : std::vector<std::string_view>();
        if (!w.empty() && iequals(w[0], l.texture)) key = kv.key;
    }
    for (int n = 1; key.empty(); ++n) {
        if (const std::string name = std::string(key_start) + std::to_string(n); !world.find(name)) key = name;
    }
    std::string value = l.texture;
    for (const double v : {l.sun ? 1.0 : 0.0, l.sun_color[0], l.sun_color[1], l.sun_color[2], l.sun_amount, l.direction, l.height, l.softness, l.other_suns ? 1.0 : 0.0, l.sky, l.own_color ? 1.0 : 0.0, l.sky_color[0], l.sky_color[1], l.sky_color[2], l.glow}) value += " " + text_of(v);
    return edit.set_key(world.id, key, value);
}

Status reset_sky_light(MapEdit& edit, std::string_view texture) {
    const Entity& world = edit.document().content().entities.front();
    std::vector<std::string> keys;
    for (const KeyValue& kv : world.keys) {
        const auto w = kv.key.starts_with(key_start) ? words_of(kv.value) : std::vector<std::string_view>();
        if (!w.empty() && iequals(w[0], texture)) keys.push_back(kv.key);
    }
    for (const std::string& key : keys) {
        if (auto s = edit.remove_key(world.id, key); !s) return s;
    }
    return {};
}

Vec3 sun_way(double direction, double height) {
    const double a = direction * std::numbers::pi / 180, b = height * std::numbers::pi / 180;
    return {std::cos(a) * std::cos(b), std::sin(a) * std::cos(b), std::sin(b)};
}

} // namespace spline
