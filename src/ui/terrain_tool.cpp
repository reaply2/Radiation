#include "ui/terrain_tool.h"

#include "ui/theme.h"
#include "ui/tools.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {
namespace {
constexpr const char* names[] = {"New", "Raise", "Lower", "Smooth", "Flatten", "Paint", "Erase paint"};
constexpr const char* helps[] = {"Drag on the grid to lay out new ground.", "Hold the button to pull the ground up. Shift lowers.", "Hold the button to press the ground down. Shift raises.", "Takes off the edges.",
                                 "Brings everything to the height where you began.", "Paints the second texture over the ground. It is the one you chose in Assets.", "Brings the first texture back."};
} // namespace

std::optional<Vec3> TerrainTool::ground(const PaneInput& pane) const {
    if (pane.view.kind != ViewKind::perspective && pane.view.kind != ViewKind::top) return std::nullopt;
    const Ray ray = pane.view.ray(pane.x, pane.y);
    for (const Hit& hit : editor_.scene().pick(ray)) {
        const SceneObject& object = editor_.scene().objects()[hit.object];
        if (!object.primitive || !object.primitive->patch()) continue;
        const auto at = editor_.document().locate(object.entity);
        if (at.found() && is_terrain(editor_.document().content().entities[at.entity])) return ray.origin + ray.direction * hit.distance;
    }
    return std::nullopt;
}

std::optional<Vec3> TerrainTool::flat_place(const PaneInput& pane) const {
    if (pane.view.kind != ViewKind::perspective && pane.view.kind != ViewKind::top) return std::nullopt;
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const double height = pressed_ ? start_.z : 0;
    Vec3 at = ray.origin;
    if (pane.view.kind == ViewKind::perspective) {
        const double distance = std::abs(ray.direction.z) < 1e-4 ? -1 : (height - ray.origin.z) / ray.direction.z;
        if (distance < 0 || distance > 32768) return std::nullopt;
        at = ray.origin + ray.direction * distance;
    }
    const double grid = std::max(editor_.settings.grid_size, 8.0);
    return Vec3{std::round(at.x / grid) * grid, std::round(at.y / grid) * grid, height};
}

std::string TerrainTool::sky_texture() const {
    if (!editor_.assets) return {};
    std::string best;
    for (const auto& [name, entry] : editor_.assets->shaders.entries()) {
        if (!entry.def.sky || !name.starts_with("textures/")) continue;
        // Any will do, but always the same one, and a real sky before the portal to one.
        const auto rank = [](const std::string& n) { return std::pair(!n.starts_with("textures/skies"), n); };
        if (best.empty() || rank(name) < rank(best)) best = name;
    }
    return best.empty() ? best : best.substr(9);
}

void TerrainTool::stroke(Vec3 at, double seconds) {
    const MapContent& map = editor_.document().content();
    std::string refused;
    for (const ObjectId id : editor_.touching({{at.x - radius, at.y - radius, -1e6}, {at.x + radius, at.y + radius, 1e6}})) {
        if (work_.contains(id)) continue;
        const auto place = editor_.document().locate(id);
        if (!place.found() || !place.is_primitive()) continue;
        const Entity& entity = map.entities[place.entity];
        const Patch* patch = entity.primitives[place.primitive]->patch();
        if (!patch || !is_terrain(entity)) continue;
        work_[id] = *patch;
        // Ground below its own floor would be out of sight.
        double lowest = -65536;
        for (const PrimitivePtr& p : entity.primitives) {
            if (!p->brush()) continue;
            if (const auto slot = editor_.scene().find(p->id)) lowest = std::max(lowest, editor_.scene().objects()[*slot].bounds.max.z + 1);
        }
        lowest_[id] = lowest;
    }
    if (work_.empty()) return;
    if (mode == GroundMode::paint || mode == GroundMode::erase) {
        for (auto& [id, patch] : work_) {
            if (!paint_blend(patch, at, radius, editor_.settings.texture, mode == GroundMode::paint)) refused = blend_of(patch)->texture;
        }
    } else {
        SculptBrush brush;
        const bool other = ImGui::GetIO().KeyShift;
        brush.mode = mode == GroundMode::smooth ? SculptMode::smooth : mode == GroundMode::flatten ? SculptMode::flatten : (mode == GroundMode::raise) != other ? SculptMode::raise : SculptMode::lower;
        brush.center = at;
        if (mode == GroundMode::flatten) brush.center.z = level_;
        brush.radius = radius;
        brush.amount = mode == GroundMode::smooth || mode == GroundMode::flatten ? std::min(strength / 128 * 4 * seconds, 1.0) : strength * seconds;
        brush.lowest = -1e9;
        for (const auto& [id, low] : lowest_) brush.lowest = std::max(brush.lowest, low);
        sculpt(work_, brush);
    }
    std::vector<ObjectId> ids;
    for (const auto& [id, patch] : work_) ids.push_back(id);
    editor_.live(mode == GroundMode::paint || mode == GroundMode::erase ? "Paint ground" : "Shape ground", [&](MapEdit& e) {
        if (mode == GroundMode::paint) e.shader(editor_.settings.texture);
        return e.change(ids, [&](Primitive& p) -> Status {
            Patch fresh = work_[p.id];
            for (PatchPoint& point : fresh.points) point.position.z = std::round(point.position.z * 8) / 8; // short numbers in the file
            p.data = std::move(fresh);
            p.raw = {};
            return {};
        });
    });
    if (!refused.empty() && !refused_) {
        refused_ = true;
        editor_.report(Severity::info, "A part of this ground blends with " + refused + " already. Each piece of 8 by 8 cells can have one second texture. Erase the paint there first.");
    }
}

void TerrainTool::input(const PaneInput& pane) {
    const ImGuiIO& io = ImGui::GetIO();
    if (pane.hovered && !io.KeyAlt && !pressed_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const auto at = mode == GroundMode::create ? flat_place(pane) : ground(pane);
        if (!at) {
            editor_.report(Severity::info, pane.view.kind != ViewKind::perspective && pane.view.kind != ViewKind::top ? "Use the 3D view or the view from above for the ground." : "There is no ground here. Choose New above the map and drag to lay some out.");
            return;
        }
        pressed_ = true;
        refused_ = false;
        pane_ = pane.number;
        start_ = now_ = *at;
        level_ = at->z;
        work_.clear();
        lowest_.clear();
    }
    if (!pressed_ || pane.number != pane_) return;
    const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (mode == GroundMode::create) {
        if (const auto at = flat_place(pane)) now_ = *at;
        if (down) return;
        pressed_ = false;
        TerrainSpec spec;
        spec.x0 = start_.x, spec.y0 = start_.y, spec.x1 = now_.x, spec.y1 = now_.y, spec.z = start_.z;
        // A click makes a good size to begin with.
        if (std::abs(spec.x1 - spec.x0) < spacing || std::abs(spec.y1 - spec.y0) < spacing) spec.x0 = start_.x - 1024, spec.x1 = start_.x + 1024, spec.y0 = start_.y - 1024, spec.y1 = start_.y + 1024;
        spec.spacing = spacing;
        spec.texture = editor_.settings.texture;
        if (sky) spec.sky = sky_texture();
        std::vector<ObjectId> made;
        if (editor_.edit("Add ground", [&](MapEdit& e) -> Status {
                auto ids = add_terrain(editor_.document(), e, spec);
                if (!ids) return ids.error();
                made = std::move(*ids);
                if (editor_.active_layer > 0) return e.set_layer(made, editor_.active_layer);
                return {};
            })) {
            editor_.select({});
            mode = GroundMode::raise;
            if (sky && spec.sky.empty()) editor_.report(Severity::info, "There is no sky texture, so the ground has no sky around it yet. Set up your game folder first, or build a box around it.");
        }
        return;
    }
    if (down) {
        // While the button is down the mouse may leave the ground.
        if (const auto at = ground(pane)) now_ = *at, stroke(now_, std::min(io.DeltaTime, 0.05f));
        return;
    }
    pressed_ = false;
    work_.clear();
    editor_.finish_live();
}

bool TerrainTool::cancel() {
    if (!pressed_) return false;
    pressed_ = false;
    work_.clear();
    editor_.cancel_live();
    return true;
}

void TerrainTool::draw(const PaneInput& pane, ImDrawList* list) {
    const ImU32 color = ImGui::GetColorU32(colors::selected);
    if (mode == GroundMode::create) {
        if (!pressed_) return;
        const Vec3 c[4] = {start_, {now_.x, start_.y, start_.z}, now_, {start_.x, now_.y, start_.z}};
        for (std::size_t i = 0; i < 4; ++i) draw_map_line(pane, list, c[i], c[(i + 1) % 4], color, 2);
        return;
    }
    if (!pane.hovered && !(pressed_ && pane.number == pane_)) return;
    const auto at = ground(pane);
    if (!at) return;
    constexpr int steps = 48;
    const auto point = [&](int i, double r) {
        const double a = i * 2 * std::numbers::pi / steps;
        return *at + Vec3{std::cos(a) * r, std::sin(a) * r, 4};
    };
    for (int i = 0; i < steps; ++i) {
        draw_map_line(pane, list, point(i, radius), point(i + 1, radius), color, 2);
        if (mode != GroundMode::paint && mode != GroundMode::erase) draw_map_line(pane, list, point(i, radius / 2), point(i + 1, radius / 2), color, 1);
    }
}

std::string TerrainTool::hint() const {
    if (mode == GroundMode::create) return "Drag on the grid for the size of the ground, or click for a large piece";
    return std::string(helps[static_cast<std::size_t>(mode)]);
}

void TerrainTool::draw_options(const std::function<void(const std::string&, float)>& draw_texture) {
    const float unit = ImGui::GetFontSize();
    for (int i = 0; i < 7; ++i) {
        ImGui::SameLine(0, i == 0 ? unit : -1);
        const bool on = mode == static_cast<GroundMode>(i);
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        if (ImGui::Button(names[i])) mode = static_cast<GroundMode>(i);
        if (on) ImGui::PopStyleColor();
        tooltip(helps[i]);
    }
    const auto slider = [&](const char* name, double& value, float low, float high, const char* help) {
        auto v = static_cast<float>(value);
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 8);
        if (ImGui::SliderFloat((std::string("##") + name).c_str(), &v, low, high, (std::string(name) + " %.0f").c_str(), ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) value = v;
        tooltip(help);
    };
    if (mode == GroundMode::create) {
        slider("Points every", spacing, 16, 256, "Units between two points that you can move. Smaller gives finer ground, and more work for the game.");
        spacing = std::round(spacing / 8) * 8;
        ImGui::SameLine();
        ImGui::Checkbox("Sky around it", &sky);
        tooltip("Also makes a box of sky, which closes the map.");
    } else {
        slider("Size", radius, 32, 2048, "Of the brush, in units.");
        if (mode != GroundMode::paint && mode != GroundMode::erase) slider("Strength", strength, 8, 1024, "How fast the ground moves.");
    }
    if ((mode == GroundMode::paint || mode == GroundMode::create) && draw_texture) {
        ImGui::SameLine(0, unit);
        draw_texture(editor_.settings.texture, ImGui::GetFrameHeight());
        tooltip((editor_.settings.texture + "\nChoose another one in Assets.").c_str());
    }
}

} // namespace spline
