#include "ui/vehicle_tool.h"

#include "map/scene.h"
#include "script/vehicle.h"
#include "ui/theme.h"
#include "ui/tools.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {

VehicleTool::VehicleTool(Editor& editor) : editor_(editor) {
    options.id = "vehicle", options.name = last_name_ = "Truck";
}

const VehicleKind& VehicleTool::kind() const {
    if (changing_) return *changing_->kind;
    const VehicleKind* k = find_vehicle_kind(options.vehicle);
    return k ? *k : vehicle_kinds().front();
}

void VehicleTool::change(const Vehicle& vehicle) {
    changing_ = vehicle;
    corners_ = vehicle.corners;
    before_.clear();
    drag_ = -1;
    if (const auto drive = find_vehicle_drive(editor_.script.graph(), vehicle.base)) options.speed = drive->speed, options.escorted = drive->escorted;
}

void VehicleTool::leave() {
    drag_ = -1;
    if (!changing_) return;
    changing_.reset();
    corners_.clear();
    before_.clear();
}

const std::optional<Route>& VehicleTool::route() const {
    if (planned_ == corners_ && planned_for_ == &kind() && planned_map_ == editor_.document_version) return route_;
    planned_ = corners_, planned_for_ = &kind(), planned_map_ = editor_.document_version;
    problem_.clear();
    auto made = plan_route(corners_, kind(), editor_.road_floor());
    if (made) route_ = std::move(*made);
    else route_.reset(), problem_ = made.error().message + (made.error().hint.empty() ? "" : " " + made.error().hint);
    return route_;
}

std::optional<Vec3> VehicleTool::place(const PaneInput& pane) const {
    const Ray ray = pane.view.ray(pane.x, pane.y);
    std::optional<Vec3> at;
    if (pane.flat()) {
        if (std::abs(pane.view.forward.z) < 0.5) return std::nullopt; // from the side nobody can tell where on the ground it is
        const double above = corners_.empty() ? 65536 : corners_.back().z + 256;
        at = Vec3{ray.origin.x, ray.origin.y, level_};
        if (const auto z = editor_.road_floor()(at->x, at->y, above)) at->z = *z;
    } else {
        for (const Hit& hit : editor_.visible_hits(ray)) {
            if (!editor_.can_drive_on(editor_.scene().objects()[hit.object])) continue;
            at = ray.origin + ray.direction * hit.distance;
            break;
        }
        if (!at && std::abs(ray.direction.z) > 1e-3) {
            const double away = (level_ - ray.origin.z) / ray.direction.z;
            if (away > 0 && away < 32768) at = ray.origin + ray.direction * away;
        }
    }
    if (at) at->x = std::round(at->x / 8) * 8, at->y = std::round(at->y / 8) * 8;
    return at;
}

namespace {
double screen_distance(const PaneInput& pane, Vec3 a, Vec3 b) { // from the mouse to this line
    double ax = 0, ay = 0, bx = 0, by = 0;
    if (!pane.view.project(a, ax, ay) || !pane.view.project(b, bx, by)) return 1e9;
    const double dx = bx - ax, dy = by - ay, size = dx * dx + dy * dy;
    const double t = size < 1e-9 ? 0 : std::clamp(((pane.x - ax) * dx + (pane.y - ay) * dy) / size, 0.0, 1.0);
    return std::hypot(pane.x - ax - dx * t, pane.y - ay - dy * t);
}
} // namespace

int VehicleTool::corner_under(const PaneInput& pane) const {
    int best = -1;
    double nearest = ImGui::GetFontSize() * 0.8;
    for (std::size_t i = 0; i < corners_.size(); ++i) {
        const double d = screen_distance(pane, corners_[i], corners_[i]);
        if (d < nearest) nearest = d, best = static_cast<int>(i);
    }
    return best;
}

int VehicleTool::part_under(const PaneInput& pane) const {
    const auto& r = route();
    if (!r) return -1;
    int corner = 0;
    double nearest = ImGui::GetFontSize() * 0.5;
    int best = -1;
    for (std::size_t i = 0; i + 1 < r->points.size(); ++i) {
        if (r->points[i].corner >= 0) corner = r->points[i].corner;
        const double d = screen_distance(pane, r->points[i].at, r->points[i + 1].at);
        if (d < nearest) nearest = d, best = corner;
    }
    return best;
}

void VehicleTool::input(const PaneInput& pane) {
    const ImGuiIO& io = ImGui::GetIO();
    if (pane.hovered && drag_ < 0 && !io.WantTextInput && !corners_.empty() && (ImGui::IsKeyPressed(ImGuiKey_Backspace, false) || ImGui::IsKeyPressed(ImGuiKey_Delete, false))) {
        const int under = corner_under(pane);
        remember();
        corners_.erase(under >= 0 ? corners_.begin() + under : corners_.end() - 1);
    }
    if (pane.hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const int corner = corner_under(pane), part = corner < 0 ? part_under(pane) : -1;
        const auto at = place(pane);
        if (corner < 0 && !at) {
            editor_.report(Severity::info, pane.flat() ? "Click in the 3D view or in the view from above." : "Click on the ground.");
            return;
        }
        remember();
        pane_ = pane.number;
        if (corner >= 0) drag_ = corner;
        else if (corners_.size() >= max_route_corners) editor_.report(Severity::warning, "This way has as many corners as it can have.");
        else if (part >= 0) corners_.insert(corners_.begin() + part + 1, *at), drag_ = part + 1;
        else corners_.push_back(*at), drag_ = static_cast<int>(corners_.size()) - 1;
        if (at) level_ = at->z;
    }
    if (drag_ < 0 || pane.number != pane_) return;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || drag_ >= static_cast<int>(corners_.size())) {
        drag_ = -1;
        if (!before_.empty() && before_.back() == corners_) before_.pop_back(); // only a click on a point
        return;
    }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4)) {
        if (const auto at = place(pane)) corners_[static_cast<std::size_t>(drag_)] = *at;
    }
}

void VehicleTool::stop_drag() {
    if (drag_ < 0) return;
    drag_ = -1;
    step_back();
}

bool VehicleTool::step_back() {
    if (before_.empty()) return false;
    corners_ = std::move(before_.back());
    before_.pop_back();
    return true;
}

bool VehicleTool::finish() {
    if (!route()) {
        editor_.report(Severity::warning, "This does not work yet: " + problem_);
        return false;
    }
    if (!changing_) {
        TemplateOptions o = options;
        o.route = corners_, o.place = corners_[0];
        if (!editor_.add_objective(o)) return false;
        corners_.clear();
        before_.clear();
    } else {
        const Vehicle v = *changing_;
        std::vector<ObjectId> objects;
        bool script = true;
        if (!editor_.edit_both("Change the way of " + v.base, [&](MapEdit& e, Graph& g) -> Status {
                const auto made = change_vehicle_route(v, corners_, editor_.road_floor(), editor_.document(), e, *editor_.catalogue);
                if (!made) return made.error();
                objects = made->objects;
                auto drive = find_vehicle_drive(g, v.base);
                if (!drive) return script = false, Status();
                drive->legs = made->legs, drive->speed = options.speed, drive->escorted = options.escorted;
                return set_vehicle_legs(g, *v.kind, *drive);
            })) return false;
        editor_.select(objects);
        if (script) editor_.report(Severity::info, "The way is changed, and the script goes with it.");
        else editor_.report(Severity::warning, "The way is changed, but " + v.base + " has no event \"drive\" in the script, so nothing drives there.");
        leave();
    }
    if (on_done) on_done();
    return true;
}

void VehicleTool::draw(const PaneInput& pane, ImDrawList* list) {
    const ImU32 orange = ImGui::GetColorU32(colors::selected), blue = ImGui::GetColorU32(colors::accent), white = IM_COL32(255, 255, 255, 255);
    const float unit = ImGui::GetFontSize();
    const auto screen = [&](Vec3 p, ImVec2& out) {
        double x = 0, y = 0;
        if (!pane.view.project(p, x, y)) return false;
        out = {pane.corner.x + static_cast<float>(x), pane.corner.y + static_cast<float>(y)};
        return true;
    };
    const Vec3 lift{0, 0, 6};
    const auto body = [&](Vec3 at, Vec3 angles, ImU32 color) {
        Entity e;
        e.keys.push_back({"angles", std::to_string(angles.x) + " " + std::to_string(angles.y) + " 0"});
        Transform t = entity_transform(e);
        t.origin = at + Vec3{0, 0, kind().height};
        for (const Aabb& b : kind().solid) {
            const auto c = [&](int i) { return t.apply({i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z}); };
            for (int i = 0; i < 8; ++i) for (int bit = 1; bit < 8; bit <<= 1) if (!(i & bit)) draw_map_line(pane, list, c(i), c(i | bit), color, 1.5f);
        }
    };
    const auto area = [&](Vec3 at) { // where somebody counts as near
        const double a = kind().area;
        for (int i = 0; i < 4; ++i) {
            const auto c = [&](int k) { return at + lift + Vec3{(k & 3) == 0 || (k & 3) == 3 ? -a : a, (k & 2) ? a : -a, 0}; };
            draw_map_line(pane, list, c(i), c(i + 1), IM_COL32(120, 220, 130, 200), 1.5f);
        }
    };
    const auto& r = route();
    if (r) {
        const Vec3 facing = start_angles(*r, kind());
        const double yaw = facing.y * std::numbers::pi / 180;
        area(r->points[0].at + Vec3{std::cos(yaw), std::sin(yaw), 0} * kind().area_at.x);
        for (std::size_t i = 0; i + 1 < r->points.size(); ++i) {
            const Vec3 a = r->points[i].at + lift, b = r->points[i + 1].at + lift;
            draw_map_line(pane, list, a, b, IM_COL32(20, 22, 26, 200), 6);
            draw_map_line(pane, list, a, b, orange, 3);
            // Which way it goes.
            const Vec3 d = normalized(b - a), side{-d.y, d.x, 0}, tip = (a + b) * 0.5;
            if (i % 2 == 0) draw_map_line(pane, list, tip, tip - d * 28 + side * 16, orange, 3), draw_map_line(pane, list, tip, tip - d * 28 - side * 16, orange, 3);
        }
        body(r->points[0].at, facing, orange);
        const Vec3 end = r->points.back().at - r->points[r->stop].at;
        body(r->points[r->stop].at, {-std::atan2(end.z, std::hypot(end.x, end.y)) * 180 / std::numbers::pi, std::atan2(end.y, end.x) * 180 / std::numbers::pi, 0}, blue);
    } else {
        for (std::size_t i = 0; i + 1 < corners_.size(); ++i) draw_map_line(pane, list, corners_[i] + lift, corners_[i + 1] + lift, ImGui::GetColorU32(colors::warning), 3);
    }
    const int under = pane.hovered && drag_ < 0 ? corner_under(pane) : pane.number == pane_ ? drag_ : -1;
    if (pane.hovered && drag_ < 0 && under < 0) {
        const bool inside = part_under(pane) >= 0;
        if (const auto at = place(pane)) {
            if (corners_.empty()) {
                body(*at, {}, orange);
            } else if (!inside) {
                draw_map_line(pane, list, corners_.back() + lift, *at + lift, orange, 1.5f);
                if (corners_.size() == 1) {
                    const Vec3 d = *at - corners_[0];
                    if (std::hypot(d.x, d.y) > 16) body(corners_[0], {0, std::atan2(d.y, d.x) * 180 / std::numbers::pi, 0}, orange);
                }
            }
            if (ImVec2 p; screen(*at + lift, p)) list->AddCircle(p, unit * 0.4f, inside ? white : orange, 0, 2);
        }
    }
    for (std::size_t i = 0; i < corners_.size(); ++i) {
        ImVec2 p;
        if (!screen(corners_[i] + lift, p)) continue;
        const float size = unit * (static_cast<int>(i) == under ? 0.75f : 0.62f);
        list->AddCircleFilled(p, size, IM_COL32(20, 22, 26, 255));
        list->AddCircleFilled(p, size - 2, static_cast<int>(i) == under ? white : i == 0 ? orange : blue);
        const std::string text = std::to_string(i + 1);
        const ImVec2 t = ImGui::CalcTextSize(text.c_str());
        list->AddText({p.x - t.x / 2, p.y - t.y / 2}, IM_COL32(20, 22, 26, 255), text.c_str());
    }
}

std::string VehicleTool::hint() const {
    if (drag_ >= 0) return "Let go where the vehicle should drive";
    if (corners_.empty()) return "Click where the vehicle starts";
    if (corners_.size() == 1) return "Now click along the way that it drives";
    if (!route()) return problem_;
    return std::string("Click further along the way, drag a point to move it, click the line for one between. Backspace removes. Enter ") + (changing_ ? "keeps the new way" : "makes the vehicle");
}

void VehicleTool::draw_options() {
    const float unit = ImGui::GetFontSize();
    ImGui::SameLine(0, unit);
    const bool ok = route().has_value();
    ImGui::BeginDisabled(!ok);
    ImGui::PushStyleColor(ImGuiCol_Button, ok ? colors::accent : ImGui::GetStyle().Colors[ImGuiCol_Button]);
    const bool done = ImGui::Button(changing_ ? "Keep the new way" : "Make the vehicle");
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (done) {
        finish();
        return;
    }
    if (!corners_.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Start over")) remember(), corners_.clear();
        tooltip("Removes all points of the way. Ctrl+Z brings them back.");
    }
    if (!changing_) {
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 10);
        if (ImGui::BeginCombo("##vehicle", kind().name)) {
            for (const VehicleKind& k : vehicle_kinds()) {
                if (!ImGui::Selectable(k.name, &k == &kind())) continue;
                options.vehicle = k.id;
                if (options.name == last_name_) options.name = last_name_ = k.name;
            }
            ImGui::EndCombo();
        }
        tooltip("They are models of the game, so every player has them.");
        ImGui::SameLine(0, unit);
        ImGui::TextUnformatted("Escorted by");
        ImGui::SameLine();
        if (ImGui::RadioButton("Allies", options.allies_attack)) options.allies_attack = true;
        ImGui::SameLine();
        if (ImGui::RadioButton("Axis", !options.allies_attack)) options.allies_attack = false;
    }
    ImGui::SameLine(0, unit);
    if (ImGui::Button("Speed and more...")) ImGui::OpenPopup("vehicle settings");
    if (!ImGui::BeginPopup("vehicle settings")) return;
    if (!changing_) {
        ImGui::SetNextItemWidth(unit * 10);
        ImGui::InputTextWithHint("Name for players", "Truck", &options.name);
        tooltip("They read it, such as \"The Truck is on its way!\"");
    }
    auto speed = static_cast<float>(options.speed);
    ImGui::SetNextItemWidth(unit * 10);
    if (ImGui::SliderFloat("Speed", &speed, static_cast<float>(slowest_vehicle), static_cast<float>(fastest_vehicle), "%.0f", ImGuiSliderFlags_AlwaysClamp)) options.speed = speed;
    tooltip("Units per second. A player runs about 220.");
    ImGui::Checkbox("Only while somebody is near", &options.escorted);
    tooltip("It stands still when nobody of its team is beside it. Without this, the first one who comes near starts it, and it drives all the way.");
    if (!changing_) {
        ImGui::Checkbox("Counts for winning", &options.listed);
        tooltip("It is on the list of objectives, and the round ends when all of these are done.");
    }
    ImGui::EndPopup();
}

} // namespace spline
