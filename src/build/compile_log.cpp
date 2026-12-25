#include "build/compile_log.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace spline {
namespace {

constexpr std::size_t max_items = 500, max_line = 4096;

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= ' ') text.remove_prefix(1);
    while (!text.empty() && static_cast<unsigned char>(text.back()) <= ' ') text.remove_suffix(1);
    return text;
}

// The number after `word`, such as 12 in "Entity 12, Brush 3".
int number_after(std::string_view text, std::string_view word) {
    const std::size_t at = text.find(word);
    if (at == std::string_view::npos) return -1;
    int value = -1;
    std::from_chars(text.data() + at + word.size(), text.data() + text.size(), value);
    return std::max(value, -1);
}

bool read_numbers(std::string_view text, double (&out)[3]) {
    const std::string copy(text.substr(0, 200)); // strtod needs an end
    const char* at = copy.c_str();
    for (double& value : out) {
        char* end = nullptr;
        value = std::strtod(at, &end);
        if (end == at || !std::isfinite(value) || std::fabs(value) > 1e6) return false;
        at = end;
    }
    return true;
}

// What xml_Point in inout.cpp adds: "message (1 2 3)".
std::optional<Vec3> point_in(std::string_view text) {
    const std::size_t open = text.rfind('(');
    double v[3];
    if (open == std::string_view::npos || !text.ends_with(')') || !read_numbers(text.substr(open + 1), v)) return std::nullopt;
    return Vec3{v[0], v[1], v[2]};
}

// How far a stage is when this step begins and ends. Steps that are not here
// are short. The names are printed by the functions of the same name in q3map2.
struct StepSpan {
    std::string_view name;
    float from, to;
};
constexpr StepSpan spans[] = {
    {"BSP", 0, 0.3f},           {"BasePortalVis", 0, 0.1f},         {"CreatePassages", 0.1f, 0.3f},          {"PassageFlow", 0.3f, 0.6f},
    {"PassagePortalFlow", 0.3f, 1}, {"PortalFlow", 0.1f, 1},        {"TraceGrid", 0, 0.1f},                  {"MapRawLightmap", 0.1f, 0.15f},
    {"DirtyRawLightmap", 0.15f, 0.3f}, {"FloodlightRawLightmap", 0.15f, 0.3f}, {"IlluminateRawLightmap", 0.3f, 0.9f}, {"IlluminateVertexes", 0.9f, 0.97f},
};

struct Advice {
    std::string_view part, hint;
};
constexpr Advice advice[] = {
    {"Couldn't find image for shader", "Choose another texture, or put the missing picture in the game folder."},
    {"upright side has a texture for ground", "It gets no light and looks smeared. Paint walls and cliffs with a usual texture, or build the ground with the Ground tool."},
    {"Mixed detail and structural", "Use Structural or Detail on the whole block."},
    {"duplicate plane", "Two sides of this block lie on each other. Delete it and build it again."},
    {"mirrored plane", "Two sides of this block lie on each other. Delete it and build it again."},
    {"degenerate p", "This shape has no size in one direction. Delete it and build it again."},
    {"areaportals only allowed in world", "Take the area portal out of its group."},
    {"MAX_BUILD_SIDES", "Split this block into simpler ones."},
    {"malformed structural brush", "Delete this block and build it again."},
    {"MAX_MAP_VISIBILITY", "The map has too many parts to see through. Make small things detail."},
    {"MAX_MAP_LIGHTING", "The map has too much light data. Raise _lightmapscale on large surfaces."},
    {"MAX_LIGHTMAP", "The map has too much light data."},
};

} // namespace

void CompileLog::begin_stage() {
    finish();
    progress_ = step_from_ = 0;
    step_to_ = 0.05f;
    step_.clear();
}

void CompileLog::add(std::string_view text) {
    for (const char c : text) {
        if (c == '\n' || line_.size() >= max_line) {
            line(line_);
            line_.clear();
            if (c == '\n') continue;
        }
        if (c == '\r') continue;
        line_ += c;
        // Threads print "0...1...2" on one line while they work.
        if (c == '.' && line_.size() >= 2 && line_.size() < 60 && line_.find_first_not_of("0123456789.") == std::string::npos) {
            std::size_t at = line_.size();
            while (at > 0 && line_[at - 1] == '.') --at;
            if (at > 0) progress_ = std::max(progress_, step_from_ + (step_to_ - step_from_) * static_cast<float>(line_[at - 1] - '0') / 10.0f);
        }
    }
}

void CompileLog::finish() {
    if (!line_.empty()) line(line_);
    line_.clear();
    error_follows_ = false;
}

void CompileLog::item(Severity severity, std::string text, std::string hint) {
    if (items_.size() >= max_items) return;
    LogItem out{severity, std::move(text), std::move(hint), -1, -1, std::nullopt, 0};
    // "Entity 3, Brush 7: message" from xml_Select in inout.cpp.
    if (out.text.starts_with("Entity ")) {
        out.entity = number_after(out.text, "Entity ");
        out.brush = number_after(out.text, "Brush ");
        if (const std::size_t colon = out.text.find(": "); out.brush >= 0 && colon != std::string::npos) out.text.erase(0, colon + 2);
    } else if (out.text.starts_with("entity#")) {
        out.entity = number_after(out.text, "entity#");
    } else {
        out.point = point_in(out.text);
    }
    if (out.hint.empty()) {
        for (const Advice& a : advice) {
            if (out.text.find(a.part) != std::string::npos) out.hint = a.hint;
        }
    }
    const bool known = std::any_of(items_.begin(), items_.end(), [&](const LogItem& i) { return i.text == out.text && i.entity == out.entity && i.brush == out.brush; });
    if (!known) items_.push_back(std::move(out));
}

void CompileLog::line(std::string_view raw) {
    const std::string_view text = trimmed(raw);
    if (text.empty()) return;
    if (error_follows_) {
        error_follows_ = false;
        failed_ = true;
        item(Severity::error, std::string(text));
        return;
    }
    if (text.find("************ ERROR ************") != std::string_view::npos) {
        error_follows_ = true;
    } else if (text.starts_with("--- ") && text.ends_with(" ---")) {
        step_ = std::string(text.substr(4, text.size() - 8));
        step_.resize(std::min(step_.find(" ("), step_.size()));
        for (const StepSpan& span : spans) {
            if (span.name == step_) step_from_ = span.from, step_to_ = span.to, progress_ = std::max(progress_, span.from);
        }
    } else if (text.find("******* leaked *******") != std::string_view::npos) {
        leaked_ = true;
    } else if (text.starts_with("WARNING: Unknown q3map_* directive")) {
        // A slip in the shader files of the game itself. A mapper can do nothing about it.
    } else if (text.ends_with("WARNING: plane[lm->axisNum] == 0")) {
        // Shaders with "q3map_lightmapAxis z" light everything from above (MapTriangle in light_ydnar.cpp).
        item(Severity::warning, "An upright side has a texture for ground, such as textures/battery/terrain_1to3.");
    } else if (text.starts_with("WARNING: ")) {
        item(Severity::warning, std::string(text.substr(9)));
    } else if (text.starts_with("Entity ") && text.find(", Brush ") != std::string_view::npos) {
        if (text.find("Entity leaked") == std::string_view::npos) {
            item(Severity::warning, std::string(text));
        } else {
            item(Severity::error, std::string(text));
            if (!items_.empty() && items_.back().text == "Entity leaked") {
                items_.back().text = "The map has a hole. The outside can be reached from here.";
                items_.back().hint = "Follow the red line to the hole and close it with a structural block.";
                items_.back().brush = -1;
            }
        }
    }
}

void locate(std::vector<LogItem>& items, const MapContent& map) {
    for (LogItem& item : items) {
        if (item.entity < 0 || static_cast<std::size_t>(item.entity) >= map.entities.size()) continue;
        const Entity& entity = map.entities[static_cast<std::size_t>(item.entity)];
        if (item.brush >= 0 && static_cast<std::size_t>(item.brush) < entity.primitives.size()) item.object = entity.primitives[static_cast<std::size_t>(item.brush)]->id;
        else if (item.entity > 0) item.object = entity.id;
    }
}

std::vector<Vec3> read_leak_line(std::string_view text) {
    std::vector<Vec3> out;
    while (!text.empty() && out.size() < 100000) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        double v[3];
        if (read_numbers(text.substr(0, end), v)) out.push_back({v[0], v[1], v[2]});
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

} // namespace spline
