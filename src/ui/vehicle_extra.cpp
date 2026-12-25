#include "ui/vehicle_extra.h"

#include "core/platform.h"
#include "map/scene.h"
#include "script/vehicle.h"
#include "ui/theme.h"
#include "ui/tools.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {

std::optional<Vec3> ground_under(const Editor& editor, const PaneInput& pane, double level, double above) {
    const Ray ray = pane.view.ray(pane.x, pane.y);
    std::optional<Vec3> at;
    if (pane.flat()) {
        if (std::abs(pane.view.forward.z) < 0.5) return std::nullopt; // from the side nobody can tell where on the ground it is
        at = Vec3{ray.origin.x, ray.origin.y, level};
        if (const auto z = editor.road_floor()(at->x, at->y, above)) at->z = *z;
    } else {
        for (const Hit& hit : editor.visible_hits(ray)) {
            if (!editor.can_drive_on(editor.scene().objects()[hit.object])) continue;
            at = ray.origin + ray.direction * hit.distance;
            break;
        }
        if (!at && std::abs(ray.direction.z) > 1e-3) {
            const double away = (level - ray.origin.z) / ray.direction.z;
            if (away > 0 && away < 32768) at = ray.origin + ray.direction * away;
        }
    }
    if (at) at->x = std::round(at->x / 8) * 8, at->y = std::round(at->y / 8) * 8;
    return at;
}

void VehicleExtra::start(What what) {
    what_ = what;
    base_.clear();
    spot_for_.reset();
    if (ways().empty()) editor_.report(Severity::info, "There is no truck or tank yet. Make one with the button Truck first.");
    // The one that is selected is meant.
    if (!editor_.selection().empty()) if (const auto v = find_vehicle(editor_.document().content(), editor_.selection()[0])) base_ = v->base;
}

const std::vector<VehicleExtra::Way>& VehicleExtra::ways() const {
    const std::pair now{editor_.document_version, editor_.document().history().state()};
    if (read_ == now) return ways_;
    read_ = now;
    ways_.clear(), spot_ = {}, spot_for_.reset();
    const MapContent& map = editor_.document().content();
    for (const Entity& e : map.entities) {
        if (!e.find("_vehicle") || ways_.size() >= 32) continue;
        auto v = find_vehicle(map, e.id);
        if (!v || v->body != e.id) continue;
        auto route = plan_route(v->corners, *v->kind, editor_.road_floor());
        if (route) ways_.push_back({std::move(*v), std::move(*route)});
    }
    return ways_;
}

const VehicleExtra::Way* VehicleExtra::chosen() const {
    const Way* first = nullptr;
    for (const Way& w : ways()) {
        if (w.vehicle.base == base_) return &w;
        if (!first || (first->vehicle.kind->cargo.empty() && !w.vehicle.kind->cargo.empty())) first = &w;
    }
    return first;
}

const VehicleExtra::Spot& VehicleExtra::spot(Vec3 mouse) const {
    const auto& all = ways();
    if (spot_for_ && length(*spot_for_ - mouse) < 0.5) return spot_;
    spot_for_ = mouse, spot_ = {};
    double best = 1e18;
    for (const Way& w : all) {
        for (std::size_t i = 1; i < w.route.points.size(); ++i) {
            const Vec3 a = w.route.points[i - 1].at, d = w.route.points[i].at - a;
            const double size = dot(d, d), t = size < 1e-9 ? 0 : std::clamp(dot(mouse - a, d) / size, 0.0, 1.0);
            const Vec3 p = a + d * t;
            if (const double away = length(mouse - p); away < best) best = away, spot_.way = &w, spot_.at = p, spot_.yaw = std::atan2(d.y, d.x) * 180 / std::numbers::pi;
        }
    }
    if (!spot_.way) return spot_;
    const Vec3 places[]{spot_.at};
    const auto route = plan_route(spot_.way->vehicle.corners, *spot_.way->vehicle.kind, editor_.road_floor(), places);
    if (route) spot_.at = route->blocks[0].at, spot_.yaw = route->blocks[0].yaw;
    else spot_.problem = route.error().message;
    for (const Roadblock& b : spot_.way->vehicle.blocks) if (length(b.at - spot_.at) < 192) spot_.problem = "another roadblock is too close.";
    return spot_;
}

void VehicleExtra::input(const PaneInput& pane) {
    if (!pane.hovered || ImGui::GetIO().KeyAlt || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
    if (ways().empty()) {
        editor_.report(Severity::warning, "There is no truck or tank yet. Make one with the button Truck first.");
        return;
    }
    const auto at = ground_under(editor_, pane, ways()[0].route.points[0].at.z, 65536);
    if (!at) {
        editor_.report(Severity::info, pane.flat() ? "Click in the 3D view or in the view from above." : "Click on the ground.");
        return;
    }
    if (what_ == What::roadblock) {
        const Spot s = spot(*at);
        if (!s.problem.empty()) {
            editor_.report(Severity::warning, "It cannot stand here: " + s.problem);
            return;
        }
        const Vehicle v = s.way->vehicle;
        RoadblockSpec spec;
        const MapContent& map = editor_.document().content();
        for (int i = 1;; ++i) {
            spec.base = "roadblock_" + std::to_string(i);
            if (std::none_of(map.entities.begin(), map.entities.end(), [&](const Entity& e) { const std::string* t = e.find("targetname"); return t && iequals(*t, spec.base); })) break;
        }
        spec.name = block_name, spec.at = s.at, spec.width = width, spec.other_side = other_side_;
        std::vector<ObjectId> made;
        if (!editor_.edit_vehicle("Roadblock for " + v.base, [&](const VehicleWork& w) -> Status {
                const auto r = block_vehicle(w, v, spec);
                if (!r) return r.error();
                made = r->objects;
                return {};
            })) return;
        editor_.select(made);
        editor_.report(Severity::info, std::string(v.allies ? "The Axis" : "The Allies") + " can build this roadblock now, and the other team destroys it with dynamite. Click for another one, or press Escape.");
        return;
    }
    const Way* way = chosen();
    if (way->vehicle.kind->cargo.empty()) {
        editor_.report(Severity::warning, std::string("The ") + way->vehicle.kind->name + " has no room for this. Only the truck can carry something.");
        return;
    }
    const Vehicle v = way->vehicle;
    if (!editor_.edit_vehicle("Load for " + v.base, [&](const VehicleWork& w) { return load_vehicle(w, v, crates, *at, crate_name); })) return;
    if (const auto now = find_vehicle(editor_.document().content(), v.body)) editor_.select(now->crate_objects);
    editor_.report(Severity::info, std::string(v.allies ? "The Allies" : "The Axis") + " steal it here and bring it to the truck, which does not leave before all of it is in.");
    if (on_done) on_done();
}

void VehicleExtra::draw(const PaneInput& pane, ImDrawList* list) {
    const ImU32 orange = ImGui::GetColorU32(colors::selected), bad = ImGui::GetColorU32(colors::warning), red = IM_COL32(235, 70, 60, 255);
    const Vec3 lift{0, 0, 6};
    const auto box = [&](Vec3 at, double yaw, const Aabb& b, ImU32 color) {
        const double c = std::cos(yaw * std::numbers::pi / 180), s = std::sin(yaw * std::numbers::pi / 180);
        const auto corner = [&](int i) {
            const Vec3 p{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
            return at + Vec3{p.x * c - p.y * s, p.x * s + p.y * c, p.z};
        };
        for (int i = 0; i < 8; ++i) for (int bit = 1; bit < 8; bit <<= 1) if (!(i & bit)) draw_map_line(pane, list, corner(i), corner(i | bit), color, 2);
    };
    const Way* mine = what_ == What::cargo ? chosen() : nullptr;
    for (const Way& w : ways()) {
        if (mine && mine != &w) continue;
        for (std::size_t i = 0; i + 1 < w.route.points.size(); ++i) {
            draw_map_line(pane, list, w.route.points[i].at + lift, w.route.points[i + 1].at + lift, IM_COL32(20, 22, 26, 200), 6);
            draw_map_line(pane, list, w.route.points[i].at + lift, w.route.points[i + 1].at + lift, orange, 3);
        }
        for (const Roadblock& b : w.vehicle.blocks) box(b.at, b.yaw, {{-24, -b.width / 2, 0}, {24, b.width / 2, 48}}, red);
    }
    if (!pane.hovered || ways().empty()) return;
    const auto at = ground_under(editor_, pane, ways()[0].route.points[0].at.z, 65536);
    if (!at) return;
    if (what_ == What::cargo) {
        box(*at, 0, {{-28, -28, 0}, {28, 28, 24}}, orange);
        if (mine) draw_map_line(pane, list, *at + lift, mine->route.points[0].at + lift, orange, 1.5f);
        return;
    }
    const Spot& s = spot(*at);
    if (!s.way) return;
    const ImU32 color = s.problem.empty() ? orange : bad;
    box(s.at, s.yaw, {{-24, -width / 2, 0}, {24, width / 2, 48}}, color);
    const double side = (width / 2 + 72) * (other_side_ ? -1 : 1);
    box(s.at, s.yaw, {{-32, side - 32, 0}, {32, side + 32, 48}}, color); // the crates
    if (length(*at - s.at) > 48) draw_map_line(pane, list, *at + lift, s.at + lift, color, 1);
}

std::string VehicleExtra::hint() const {
    if (ways().empty()) return "Make a truck or a tank first, with the button Truck";
    if (what_ == What::cargo) return "Click where the " + crate_name + " lies. The truck waits until all of it is in";
    if (spot_for_ && !spot_.problem.empty()) return "Not here: " + spot_.problem;
    return "Click on the way of the vehicle, where the defenders can build a roadblock";
}

void VehicleExtra::draw_options() {
    const float unit = ImGui::GetFontSize();
    ImGui::SameLine(0, unit);
    if (what_ == What::roadblock) {
        auto w = static_cast<float>(width);
        ImGui::SetNextItemWidth(unit * 9);
        if (ImGui::SliderFloat("Width", &w, 96, 640, "%.0f", ImGuiSliderFlags_AlwaysClamp)) width = std::round(w / 8) * 8;
        tooltip("As wide as the street, so that the vehicle cannot pass beside it.");
        ImGui::SameLine(0, unit);
        ImGui::Checkbox("Crates on the other side", &other_side_);
        tooltip("Engineers build beside the crates. Put them where there is room.");
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 9);
        ImGui::InputTextWithHint("Name for players", "Roadblock", &block_name);
    } else {
        const Way* mine = chosen();
        if (ways().size() > 1 && mine) {
            ImGui::SetNextItemWidth(unit * 9);
            if (ImGui::BeginCombo("For", mine->vehicle.base.c_str())) {
                for (const Way& w : ways()) if (ImGui::Selectable(w.vehicle.base.c_str(), &w == mine)) base_ = w.vehicle.base;
                ImGui::EndCombo();
            }
            ImGui::SameLine(0, unit);
        }
        ImGui::TextUnformatted("How many");
        ImGui::SameLine();
        ImGui::RadioButton("1", &crates, 1);
        ImGui::SameLine();
        ImGui::RadioButton("2", &crates, 2);
        tooltip("One player carries one at a time. The truck has room for two, and a red block shows each that is missing.");
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 9);
        ImGui::InputTextWithHint("Name for players", "Gold Crate", &crate_name);
    }
    ImGui::SameLine(0, unit);
    if (ImGui::Button("Done") && on_done) on_done();
}

} // namespace spline
