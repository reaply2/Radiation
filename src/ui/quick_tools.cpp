#include "ui/quick_tools.h"

#include "map/solid.h"
#include "ui/theme.h"
#include "ui/tools.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {
namespace {

constexpr ImU32 dark = IM_COL32(20, 22, 26, 200);

void bold_line(const PaneInput& pane, ImDrawList* list, Vec3 a, Vec3 b, ImU32 color, float width) {
    draw_map_line(pane, list, a, b, dark, width + 2.5f);
    draw_map_line(pane, list, a, b, color, width);
}

void turned_box(const PaneInput& pane, ImDrawList* list, Vec3 at, double yaw, const Aabb& b, ImU32 color) {
    const double c = std::cos(yaw * std::numbers::pi / 180), s = std::sin(yaw * std::numbers::pi / 180);
    const auto corner = [&](int i) {
        const Vec3 p{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
        return at + Vec3{p.x * c - p.y * s, p.x * s + p.y * c, p.z};
    };
    for (int i = 0; i < 8; ++i) for (int bit = 1; bit < 8; bit <<= 1) if (!(i & bit)) draw_map_line(pane, list, corner(i), corner(i | bit), color, 2);
}

} // namespace

void QuickTools::start(What what) {
    what_ = what;
    fence.corners.clear();
    line_ready_ = false;
    fence.ground = editor_.settings.fence_ground, fence.fit = editor_.settings.fence_fit;
    if (what != What::base) return;
    // The team that has no spawn points yet comes first.
    bool axis = false, allies = false;
    for (const Entity& e : editor_.document().content().entities) axis |= e.classname() == "team_CTF_redspawn", allies |= e.classname() == "team_CTF_bluespawn";
    if (axis != allies) base.axis = allies;
}

void QuickTools::leave() { fence.corners.clear(), line_ready_ = false; }

bool QuickTools::cancel() {
    if (what_ != What::fence || fence.corners.empty()) return false;
    leave();
    return true;
}

bool QuickTools::step_back() {
    if (what_ != What::fence || fence.corners.empty()) return false;
    fence.corners.pop_back(), line_ready_ = false;
    return true;
}

bool QuickTools::finish() {
    if (what_ != What::fence || fence.corners.empty()) return false;
    if (fence.corners.size() < 2) {
        editor_.report(Severity::info, "Click at least one more place. The fence goes from one to the next.");
        return true;
    }
    ObjectId made = 0;
    if (!editor_.edit(to_string(fence.kind), [&](MapEdit& e) -> Status {
            const auto id = add_fence(editor_.document(), e, fence, editor_.solid_texture());
            if (!id) return id.error();
            made = *id;
            return editor_.active_layer > 0 ? e.set_layer(std::vector<ObjectId>{made}, editor_.active_layer) : Status();
        })) return true;
    leave();
    editor_.select({made});
    if (on_done) on_done();
    return true;
}

std::optional<CabinetSpec> QuickTools::spot(const PaneInput& pane) const {
    CabinetSpec out = supplies;
    const auto floor = editor_.road_floor();
    const auto at_wall = [&](Vec3 p, Vec3 normal) {
        normal = normalized(Vec3{normal.x, normal.y, 0});
        // The cabinets are 13 deep, and their middle is their origin.
        const Vec3 q = p + normal * 8;
        const auto z = floor(q.x + normal.x * 8, q.y + normal.y * 8, p.z + 8);
        if (!z) return false;
        out.floor = {q.x, q.y, *z}, out.yaw = std::atan2(normal.y, normal.x) * 180 / std::numbers::pi;
        return true;
    };
    const auto side_of = [&](const Hit& hit) -> std::optional<Vec3> {
        const SceneObject& o = editor_.scene().objects()[hit.object];
        const Brush* b = o.primitive ? o.primitive->brush() : nullptr;
        if (!b || hit.side < 0 || !editor_.can_drive_on(o)) return std::nullopt;
        const Vec3 n = b->faces[static_cast<std::size_t>(hit.side)].plane().normal;
        return std::abs(n.z) < 0.3 ? std::optional(n) : std::nullopt;
    };
    if (!pane.flat()) {
        const Ray ray = pane.view.ray(pane.x, pane.y);
        for (const Hit& hit : editor_.visible_hits(ray)) {
            if (!editor_.can_drive_on(editor_.scene().objects()[hit.object])) continue;
            if (const auto n = side_of(hit); n && at_wall(ray.origin + ray.direction * hit.distance, *n)) return out;
            break;
        }
    }
    const auto at = ground_under(editor_, pane, 0, 65536);
    if (!at) return std::nullopt;
    // The closest wall, but not one that is far away.
    double best = 72;
    std::optional<std::pair<Vec3, Vec3>> wall;
    const Vec3 middle = *at + Vec3{0, 0, 32};
    for (int i = 0; i < 16; ++i) {
        const double a = i * std::numbers::pi / 8;
        const Ray ray{middle, {std::cos(a), std::sin(a), 0}};
        for (const Hit& hit : editor_.scene().pick(ray)) {
            if (hit.distance >= best) break;
            const auto n = side_of(hit);
            if (!n) continue;
            const double straight = hit.distance * -dot(*n, ray.direction);
            if (straight > 0 && straight < best) best = straight, wall = {middle - *n * straight, *n};
            break;
        }
    }
    if (wall && at_wall(wall->first, wall->second)) return out;
    out.floor = *at;
    out.yaw = std::round((view_yaw + 180) / 45) * 45; // to the camera
    return out;
}

const FenceLine& QuickTools::line(std::optional<Vec3> mouse) const {
    const std::pair now{editor_.document_version, editor_.document().history().state()};
    if (now != ground_state_) ground_state_ = now, ground_ = ground_of(editor_.document().content()), line_ready_ = false;
    Fence f = fence;
    if (mouse && !f.corners.empty()) f.corners.push_back(*mouse);
    const auto same = [](Vec3 a, Vec3 b) { return length(a - b) < 0.01; };
    if (line_ready_ && f.kind == line_of_.kind && f.spacing == line_of_.spacing && f.ground == line_of_.ground && std::equal(f.corners.begin(), f.corners.end(), line_of_.corners.begin(), line_of_.corners.end(), same)) return line_;
    line_ = posts_of(f, ground_), line_of_ = std::move(f), line_ready_ = true;
    return line_;
}

void QuickTools::input(const PaneInput& pane) {
    const ImGuiIO& io = ImGui::GetIO();
    if (what_ == What::fence && !fence.corners.empty() && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Backspace) && pane.hovered) step_back();
    if (!pane.hovered || io.KeyAlt || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
    const auto no_place = [&] { editor_.report(Severity::info, pane.flat() ? "Click in the 3D view or in the view from above." : "Click on the ground."); };
    if (what_ == What::supplies) {
        const auto s = spot(pane);
        if (!s) return no_place();
        std::vector<ObjectId> made;
        if (!editor_.edit("Health and ammo", [&](MapEdit& e) -> Status {
                auto ids = add_cabinets(editor_.document(), e, *editor_.catalogue, *s);
                if (!ids) return ids.error();
                made = std::move(*ids);
                return editor_.active_layer > 0 ? e.set_layer(made, editor_.active_layer) : Status();
            })) return;
        editor_.select(made);
        editor_.report(Severity::info, "Players who stand in front of it get health and ammunition now. The lights of the cabinet show how much is left.");
        if (on_done) on_done();
        return;
    }
    const auto at = ground_under(editor_, pane, fence.corners.empty() || what_ != What::fence ? 0 : fence.corners.back().z, 65536);
    if (!at) return no_place();
    if (what_ == What::fence) {
        if (!fence.corners.empty() && length(*at - fence.corners.back()) < 12) {
            finish(); // a double click ends it
            return;
        }
        fence.corners.push_back(*at), line_ready_ = false;
        return;
    }
    if (job_) return;
    BaseSpec spec = base;
    spec.place = *at;
    if (!look_out) spec.yaw = view_yaw;
    const std::pair state{editor_.document_version, editor_.document().history().state()};
    job_ = editor_.jobs.submit("Team base", [this, spec, state, map = editor_.document().content(), files = editor_.assets, &back = editor_.jobs](Job&) mutable {
        if (files) add_solids(map, *files->vfs, files->shaders);
        const NavWorld world = NavWorld::build(map, files ? surfaces_of({files, &files->shaders}) : SurfaceLookup(surface_by_name));
        auto plan = std::make_shared<Result<BasePlan>>(plan_base(world, map, spec));
        back.post_to_main([this, spec, state, plan] {
            job_.reset();
            if (!*plan) return editor_.report(plan->error());
            if (state != std::pair{editor_.document_version, editor_.document().history().state()}) return editor_.report(Severity::warning, "The map changed meanwhile, so no base was made. Click again.");
            std::vector<ObjectId> made;
            if (!editor_.edit("Team base", [&](MapEdit& e) -> Status {
                    auto ids = add_base(editor_.document(), e, *editor_.catalogue, spec, **plan);
                    if (!ids) return ids.error();
                    made = std::move(*ids);
                    return editor_.active_layer > 0 ? e.set_layer(made, editor_.active_layer) : Status();
                })) return;
            editor_.select(made);
            const auto count = (*plan)->feet.size();
            const std::string text = std::to_string(count) + (count == 1 ? " spawn point" : " spawn points") + " for the " + (spec.axis ? "Axis" : "Allies") + ", with their area.";
            if (static_cast<int>(count) < spec.count) editor_.report(Severity::warning, text + " There was no room for the other " + std::to_string(spec.count - static_cast<int>(count)) + ".");
            else editor_.report(Severity::info, text);
            base.name.clear();
            base.axis = !spec.axis; // the other team is next
            if (what_ == What::base && on_done) on_done();
        });
    });
}

void QuickTools::draw(const PaneInput& pane, ImDrawList* list) {
    const ImU32 orange = ImGui::GetColorU32(colors::selected);
    const Vec3 lift{0, 0, 4};
    if (what_ == What::supplies) {
        if (!pane.hovered) return;
        const auto s = spot(pane);
        if (!s) return;
        const bool both = s->health && s->ammo;
        const double half = both ? 43 : 19;
        turned_box(pane, list, s->floor, s->yaw, {{-6.6, -half, 0}, {6.6, half, 58}}, orange);
        turned_box(pane, list, s->floor + lift, s->yaw, {{8, -half, 0}, {42, half, 1}}, IM_COL32(120, 220, 120, 255));
        return;
    }
    std::optional<Vec3> mouse;
    if (pane.hovered) mouse = ground_under(editor_, pane, fence.corners.empty() ? 0 : fence.corners.back().z, 65536);
    if (what_ == What::base) {
        if (!mouse) return;
        const double side = std::ceil(std::sqrt(std::clamp(base.count, 1, most_in_base))) * 28;
        const ImU32 color = base.axis ? IM_COL32(235, 90, 80, 255) : IM_COL32(90, 150, 245, 255);
        const Vec3 a = *mouse + lift + Vec3{-side, -side, 0}, b = *mouse + lift + Vec3{side, side, 0};
        bold_line(pane, list, a, {b.x, a.y, a.z}, color, 2.5f), bold_line(pane, list, {b.x, a.y, a.z}, b, color, 2.5f), bold_line(pane, list, b, {a.x, b.y, a.z}, color, 2.5f), bold_line(pane, list, {a.x, b.y, a.z}, a, color, 2.5f);
        if (!look_out) {
            const double turn = view_yaw * std::numbers::pi / 180;
            bold_line(pane, list, *mouse + lift, *mouse + lift + Vec3{std::cos(turn), std::sin(turn), 0} * (side + 48), color, 3);
        }
        return;
    }
    if (fence.corners.empty()) {
        if (mouse) draw_map_line(pane, list, *mouse, *mouse + Vec3{0, 0, fence.height}, orange, 3);
        return;
    }
    const FenceLine& l = line(mouse);
    const Vec3 up{0, 0, fence.height};
    if (l.posts.size() < 2) draw_map_line(pane, list, fence.corners[0], fence.corners[0] + up, orange, 3);
    for (std::size_t i = 0; i < l.posts.size(); ++i) {
        const bool corner = std::find(l.corners.begin(), l.corners.end(), static_cast<int>(i)) != l.corners.end();
        draw_map_line(pane, list, l.posts[i], l.posts[i] + up, orange, corner ? 3.5f : 1.5f);
        if (i + 1 < l.posts.size()) bold_line(pane, list, l.posts[i] + up, l.posts[i + 1] + up, orange, 2), draw_map_line(pane, list, l.posts[i] + lift, l.posts[i + 1] + lift, orange, 1.5f);
    }
}

std::string QuickTools::hint() const {
    if (what_ == What::supplies) return "Click a wall, or the floor beside one. Players get health and ammunition in front of it";
    if (what_ == What::base) return job_ ? "Looking for free floor and the way out..." : "Click on the floor, in the middle of the base";
    if (fence.corners.empty()) return "Click where it begins";
    return "Click the next corner. Enter makes it, Backspace takes the last point back, Escape drops the line";
}

void QuickTools::draw_options() {
    const float unit = ImGui::GetFontSize();
    ImGui::SameLine(0, unit);
    const auto total = [&](const char* name, int& value, const char* help) {
        ImGui::SameLine();
        ImGui::BeginDisabled(value == 0);
        ImGui::SetNextItemWidth(unit * 5);
        ImGui::DragInt(name, &value, 1, 1, 9998, value == 0 ? "no end" : "%d", ImGuiSliderFlags_AlwaysClamp);
        tooltip(help);
        ImGui::EndDisabled();
    };
    if (what_ == What::base) {
        int team = base.axis ? 0 : 1;
        ImGui::RadioButton("Axis", &team, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Allies", &team, 1);
        base.axis = team == 0;
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 8);
        ImGui::SliderInt("Players", &base.count, 1, most_in_base, "%d", ImGuiSliderFlags_AlwaysClamp);
        tooltip("How many spawn points. As many as fit are made.");
        ImGui::SameLine(0, unit);
        ImGui::Checkbox("Look to the way out", &look_out);
        tooltip("Each player looks where one leaves the base. Without it, all look the same way as the camera does now.");
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 9);
        ImGui::InputTextWithHint("Name for players", base.axis ? "Axis Base" : "Allied Base", &base.name);
        return;
    }
    if (what_ == What::supplies) {
        // One of them always stays.
        if (ImGui::Checkbox("Health", &supplies.health) && !supplies.health) supplies.ammo = true;
        if (supplies.health) total("##health", supplies.health_total, "How many health points it gives before it is empty. It fills up again by itself.");
        ImGui::SameLine(0, unit);
        if (ImGui::Checkbox("Ammo", &supplies.ammo) && !supplies.ammo) supplies.health = true;
        if (supplies.ammo) total("##ammo", supplies.ammo_total, "How many clips it gives before it is empty. It fills up again by itself.");
        ImGui::SameLine(0, unit);
        bool endless = supplies.health_total == 0;
        if (ImGui::Checkbox("Never empty", &endless)) supplies.health_total = endless ? 0 : 400, supplies.ammo_total = endless ? 0 : 20;
        ImGui::SameLine(0, unit);
        ImGui::Checkbox("On the map of the players", &supplies.on_map);
        tooltip("Shows a sign on the command map. The game takes 18 such signs and objectives together.");
        return;
    }
    // First in the row, so that they are never cut off.
    ImGui::BeginDisabled(fence.corners.size() < 2);
    if (ImGui::Button("Make it")) finish();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(fence.corners.empty());
    if (ImGui::Button("Take back")) step_back();
    tooltip("The last point. Backspace does the same.");
    ImGui::EndDisabled();
    ImGui::SameLine(0, unit);
    for (const FenceKind k : {FenceKind::fence, FenceKind::wall, FenceKind::railing}) {
        if (ImGui::RadioButton(to_string(k), fence.kind == k)) {
            const Fence usual = usual_fence(k);
            fence.kind = k, fence.height = usual.height, fence.spacing = usual.spacing, line_ready_ = false;
        }
        ImGui::SameLine();
    }
    const auto number = [&](const char* name, double& value, double low, double high, const char* help) {
        ImGui::SameLine(0, unit);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::SameLine();
        auto v = static_cast<float>(value);
        ImGui::SetNextItemWidth(unit * 4);
        if (ImGui::DragFloat((std::string("##") + name).c_str(), &v, 1, static_cast<float>(low), static_cast<float>(high), "%.0f", ImGuiSliderFlags_AlwaysClamp)) value = std::round(v);
        tooltip(help);
    };
    number("Height", fence.height, 8, 1024, "Players jump over what is up to about 48 high.");
    number("Posts every", fence.spacing, 8, 1024, "How far two posts are apart at most.");
    ImGui::SameLine(0, unit);
    Settings& s = editor_.settings;
    if (ImGui::Checkbox("Follow the ground", &fence.ground)) s.fence_ground = fence.ground, editor_.save_settings_soon();
    tooltip("Each post stands on what is below it, also on hills and steps. Without it, the line goes straight from one corner to the next.");
    ImGui::SameLine();
    if (ImGui::Checkbox("Posts fit the size", &fence.fit)) s.fence_fit = fence.fit, editor_.save_settings_soon();
    tooltip("When you scale it later, it gets more posts. Without it, the boards are stretched.");
}

} // namespace spline
