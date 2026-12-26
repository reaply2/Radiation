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

bool draw_builders(Builders& who, bool with_both) {
    const auto one = [&](const char* name, Builders b, ImVec4 color) {
        const bool on = who == b;
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, color), ImGui::PushStyleColor(ImGuiCol_ButtonHovered, color), ImGui::PushStyleColor(ImGuiCol_ButtonActive, color);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        }
        const bool pressed = ImGui::Button(name);
        if (on) ImGui::PopStyleColor(4);
        if (pressed) who = b;
        return pressed && !on;
    };
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2, ImGui::GetStyle().ItemSpacing.y));
    bool changed = one("Axis", Builders::axis, ImVec4(0.72f, 0.22f, 0.19f, 1));
    ImGui::SameLine();
    changed |= one("Allies", Builders::allies, ImVec4(0.20f, 0.42f, 0.78f, 1));
    if (with_both) ImGui::SameLine(), changed |= one("Both teams", Builders::both, ImVec4(0.45f, 0.38f, 0.62f, 1));
    ImGui::PopStyleVar();
    return changed;
}

bool draw_post_settings(PostSpec& spec, bool in_row) {
    const float unit = ImGui::GetFontSize();
    bool changed = false;
    const auto next = [&] { if (in_row) ImGui::SameLine(0, unit); };
    const bool nest = spec.kind == PostKind::nest;
    if (nest) {
        if (ImGui::RadioButton("Ready to use", spec.ready) && !spec.ready) spec.ready = changed = true;
        tooltip("The gun is there from the start. Enough bullets or a grenade break it. Then it smokes, and an engineer of any team repairs it with the pliers.");
        ImGui::SameLine();
        if (ImGui::RadioButton("Engineers build it first", !spec.ready) && spec.ready) spec.ready = false, changed = true;
        tooltip("At the start there are only crates. An engineer builds the gun and its sandbags there.");
        next();
    }
    if (!nest || !spec.ready) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Built by");
        ImGui::SameLine();
        changed |= draw_builders(spec.who, true);
        next();
        changed |= ImGui::Checkbox("Can be blown up", &spec.can_be_destroyed);
        tooltip(nest ? "A satchel or dynamite of the other team takes the whole nest away. Then it can be built again." : "A covert ops of the other team destroys it with a satchel, an engineer with dynamite. Then it can be built again.");
        next();
    }
    if (nest) {
        changed |= ImGui::Checkbox("Sandbags", &spec.sandbags);
        tooltip("Two walls in front of the gun. They stop bullets.");
        next();
        auto arc = static_cast<float>(spec.arc);
        ImGui::SetNextItemWidth(unit * 7);
        // One change when the mouse lets go, and not one for each picture.
        static float held = 0;
        static bool holding = false;
        if (holding) arc = held;
        ImGui::SliderFloat("Turns to each side", &arc, 45, 180, "%.0f degrees", ImGuiSliderFlags_AlwaysClamp);
        holding = ImGui::IsItemActive(), held = arc;
        if (ImGui::IsItemDeactivatedAfterEdit() || (in_row && ImGui::IsItemEdited())) spec.arc = std::round(arc), changed = true;
        tooltip("How far the gun can turn from where it looks. The game allows 45 at least.");
    }
    return changed;
}

void QuickTools::start(What what) {
    what_ = what;
    aim_from_.reset();
    post.kind = PostKind::command_post, nest.kind = PostKind::nest;

    fence.corners.clear();
    line_ready_ = false;
    fence.ground = editor_.settings.fence_ground, fence.fit = editor_.settings.fence_fit;
    fence.random = editor_.settings.fence_random, fence.random_height = editor_.settings.fence_random_height, fence.random_width = editor_.settings.fence_random_width, fence.random_missing = editor_.settings.fence_random_missing;
    if (what != What::base) return;
    // The team that has no spawn points yet comes first.
    bool axis = false, allies = false;
    for (const Entity& e : editor_.document().content().entities) axis |= e.classname() == "team_CTF_redspawn", allies |= e.classname() == "team_CTF_bluespawn";
    if (axis != allies) base.axis = allies;
}

void QuickTools::leave() { fence.corners.clear(), line_ready_ = false; }

bool QuickTools::cancel() {
    if (aim_from_) return aim_from_.reset(), true;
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
    fence.seed = fence.seed % 1000000 + 1; // the next one gets other boards
    leave();
    editor_.select({made});
    if (on_done) on_done();
    return true;
}

std::optional<QuickTools::Spot> QuickTools::spot(const PaneInput& pane, double away) const {
    Spot out;
    const auto floor = editor_.road_floor();
    const auto at_wall = [&](Vec3 p, Vec3 normal) {
        normal = normalized(Vec3{normal.x, normal.y, 0});
        const Vec3 q = p + normal * away;
        const auto z = floor(q.x + normal.x * away, q.y + normal.y * away, p.z + 8);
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

// Where the button went down, and it shoots to where the mouse is now.
std::optional<QuickTools::Spot> QuickTools::gun_spot(const PaneInput& pane) const {
    const auto mouse = ground_under(editor_, pane, aim_from_ ? aim_from_->z : 0, 65536);
    if (!aim_from_) return mouse ? std::optional(Spot{*mouse, std::round(view_yaw / 15) * 15}) : std::nullopt;
    Spot out{*aim_from_, std::round(view_yaw / 15) * 15};
    if (!mouse) return out;
    const Vec3 d = *mouse - *aim_from_;
    if (std::hypot(d.x, d.y) >= 32) out.yaw = std::round(std::atan2(d.y, d.x) * 180 / std::numbers::pi / 5) * 5;
    return out;
}

void QuickTools::make_post(PostSpec spec, const Spot& at) {
    spec.place = at.floor, spec.yaw = at.yaw;
    std::vector<ObjectId> made;
    if (!editor_.edit_both(usual_name(spec.kind), [&](MapEdit& e, Graph& g) -> Status {
            auto result = add_post(spec, editor_.document(), e, *editor_.catalogue, g);
            if (!result) return result.error();
            made = std::move(result->objects);
            return editor_.active_layer > 0 ? e.set_layer(made, editor_.active_layer) : Status();
        })) return;
    editor_.select(made);
    const std::string who = spec.who == Builders::both ? "both teams" : std::string("the ") + to_string(spec.who);
    if (spec.kind == PostKind::command_post) editor_.report(Severity::info, "Engineers of " + who + " can open it now. While it stands, special weapons of its team load faster. The Inspector on the right changes who can build it.");
    else if (spec.ready) editor_.report(Severity::info, "The gun is ready from the start. When it is shot to pieces, engineers repair it. The Inspector on the right changes that.");
    else editor_.report(Severity::info, "At the start there are only the crates. Engineers of " + who + " build the gun there. The Inspector on the right changes who.");
    post.name.clear(), nest.name.clear();
    if (on_done) on_done();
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
    if (aim_from_) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
        const auto at = gun_spot(pane);
        aim_from_.reset();
        if (at) make_post(nest, *at);
        return;
    }
    if (!pane.hovered || io.KeyAlt || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;

    const auto no_place = [&] { editor_.report(Severity::info, pane.flat() ? "Click in the 3D view or in the view from above." : "Click on the ground."); };
    if (what_ == What::supplies) {
        // The cabinets are 13 deep, and their middle is their origin.
        const auto s = spot(pane, 8);
        if (!s) return no_place();
        CabinetSpec spec = supplies;
        spec.floor = s->floor, spec.yaw = s->yaw;
        std::vector<ObjectId> made;
        if (!editor_.edit("Health and ammo", [&](MapEdit& e) -> Status {
                auto ids = add_cabinets(editor_.document(), e, *editor_.catalogue, spec);
                if (!ids) return ids.error();
                made = std::move(*ids);
                return editor_.active_layer > 0 ? e.set_layer(made, editor_.active_layer) : Status();
            })) return;
        editor_.select(made);
        editor_.report(Severity::info, "Players who stand in front of it get health and ammunition now. The lights of the cabinet show how much is left.");
        if (on_done) on_done();
        return;
    }
    if (what_ == What::post) {
        const auto s = spot(pane, 20);
        return s ? make_post(post, *s) : no_place();
    }
    const auto at = ground_under(editor_, pane, fence.corners.empty() || what_ != What::fence ? 0 : fence.corners.back().z, 65536);
    if (!at) return no_place();
    if (what_ == What::nest) return void(aim_from_ = *at);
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
            if (!editor_.edit_both("Team base", [&](MapEdit& e, Graph& g) -> Status {
                    auto ids = add_whole_base(editor_.document(), e, *editor_.catalogue, g, spec, **plan);
                    if (!ids) return ids.error();
                    made = std::move(*ids);
                    return editor_.active_layer > 0 ? e.set_layer(made, editor_.active_layer) : Status();
                })) return;
            editor_.select(made);
            const int count = static_cast<int>((*plan)->feet.size()) / (spec.capture ? 2 : 1);
            const std::string text = std::to_string(count) + (count == 1 ? " spawn point" : " spawn points") + (spec.capture ? " for each team. Whoever touches the flag starts here, first the " : " for the ") + (spec.axis ? "Axis" : "Allies") + (spec.capture ? "." : ", with their area. The Inspector on the right changes the team.");
            const int wanted = spec.capture ? std::min(spec.count, most_in_base / 2) : spec.count;
            std::string lacks;
            if (count < wanted) lacks = " There was no room for the other " + std::to_string(wanted - count) + ".";
            if (!(*plan)->missing.empty()) lacks += " There was no good place for " + (*plan)->missing + ". Place it by hand.";
            editor_.report(lacks.empty() ? Severity::info : Severity::warning, text + lacks);
            base.name.clear();
            if (!spec.capture) base.axis = !spec.axis; // the other team is next
            if (what_ == What::base && on_done) on_done();
        });
    });
}

void QuickTools::draw(const PaneInput& pane, ImDrawList* list) {
    const ImU32 orange = ImGui::GetColorU32(colors::selected);
    const Vec3 lift{0, 0, 4};
    if (what_ == What::supplies) {
        if (!pane.hovered) return;
        const auto s = spot(pane, 8);
        if (!s) return;
        const bool both = supplies.health && supplies.ammo;
        const double half = both ? 43 : 19;
        turned_box(pane, list, s->floor, s->yaw, {{-6.6, -half, 0}, {6.6, half, 58}}, orange);
        turned_box(pane, list, s->floor + lift, s->yaw, {{8, -half, 0}, {42, half, 1}}, IM_COL32(120, 220, 120, 255));
        return;
    }
    const auto color_of = [](Builders who) { return who == Builders::axis ? IM_COL32(235, 90, 80, 255) : who == Builders::allies ? IM_COL32(90, 150, 245, 255) : IM_COL32(190, 160, 250, 255); };
    if (what_ == What::post) {
        if (!pane.hovered) return;
        const auto s = spot(pane, 20);
        if (!s) return;
        turned_box(pane, list, s->floor, s->yaw, {{-18, -66, 0}, {18, 66, 104}}, color_of(post.who));
        turned_box(pane, list, s->floor + lift, s->yaw, {{20, -66, 0}, {96, 66, 1}}, IM_COL32(120, 220, 120, 255)); // where engineers stand
        return;
    }
    if (what_ == What::nest) {
        if (!pane.hovered && !aim_from_) return;
        const auto s = gun_spot(pane);
        if (!s) return;
        const ImU32 color = nest.ready ? orange : color_of(nest.who);
        const auto to = [&](double turn, double away) { const double a = (s->yaw + turn) * std::numbers::pi / 180; return s->floor + lift + Vec3{std::cos(a), std::sin(a), 0} * away; };
        if (nest.sandbags) bold_line(pane, list, to(0, 76), to(94, 79), color, 3), bold_line(pane, list, to(0, 76), to(-94, 79), color, 3);
        turned_box(pane, list, s->floor, s->yaw, {{-8, -8, 0}, {32, 8, 52}}, color);
        // What it can reach
        Vec3 last = to(-nest.arc, 200);
        draw_map_line(pane, list, s->floor + lift, last, color, 1.5f);
        for (int i = 1; i <= 16; ++i) {
            const Vec3 p = to(-nest.arc + nest.arc * i / 8, 200);
            draw_map_line(pane, list, last, p, color, 1.5f), last = p;
        }
        draw_map_line(pane, list, last, s->floor + lift, color, 1.5f);
        if (!nest.ready) turned_box(pane, list, s->floor, s->yaw, {{-116, -32, 0}, {-52, 32, 40}}, IM_COL32(120, 220, 120, 255)); // the crates
        return;
    }
    std::optional<Vec3> mouse;
    if (pane.hovered)
 mouse = ground_under(editor_, pane, fence.corners.empty() ? 0 : fence.corners.back().z, 65536);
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
    if (what_ == What::post) return "Click a wall, or the floor beside one. Engineers build the command post there";
    if (what_ == What::nest) return aim_from_ ? "Let go when it points to where it shoots. Escape drops it" : "Click on the floor. Hold the button and drag to where the gun shoots";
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
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("For the");
        ImGui::SameLine();
        Builders team = base.axis ? Builders::axis : Builders::allies;
        draw_builders(team, false);
        base.axis = team == Builders::axis;
        ImGui::SameLine(0, unit);
        if (ImGui::Button("With...")) ImGui::OpenPopup("With##base");
        tooltip("What else comes with the base: cabinets, a command post, MG42 nests or a flag.");
        if (ImGui::BeginPopup("With##base")) {
            ImGui::Checkbox("Health and ammo", &base.cabinets);
            tooltip("Two cabinets at the closest wall.");
            ImGui::Checkbox("Command post", &base.post);
            tooltip("At a wall. Only engineers of this team can build it.");
            ImGui::SetNextItemWidth(unit * 6);
            ImGui::SliderInt("MG42 nests at the way out", &base.nests, 0, 2, "%d", ImGuiSliderFlags_AlwaysClamp);
            tooltip("They are ready to use and look away from the base.");
            ImGui::Separator();
            ImGui::Checkbox("The other team can capture it", &base.capture);
            tooltip("A flag stands in the middle. Who touches it gets the base, so there are spawn points for both teams. The team that you chose has it at first.");
            ImGui::EndPopup();
        }
        const int with = base.cabinets + base.post + (base.nests > 0) + base.capture;
        ImGui::SameLine();
        if (with) ImGui::Text("%d more", with);
        else ImGui::TextDisabled("nothing else");
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 8);
        ImGui::SliderInt("Players", &base.count, 1, most_in_base, "%d", ImGuiSliderFlags_AlwaysClamp);
        tooltip("How many spawn points. As many as fit are made.");
        ImGui::SameLine(0, unit);
        ImGui::Checkbox("Look to the way out", &look_out);
        tooltip("Each player looks where one leaves the base. Without it, all look the same way as the camera does now.");
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 9);
        ImGui::InputTextWithHint("Name for players", base.capture ? "Forward Base" : base.axis ? "Axis Base" : "Allied Base", &base.name);
        return;
    }
    if (what_ == What::post || what_ == What::nest) {
        PostSpec& spec = what_ == What::nest ? nest : post;
        draw_post_settings(spec, true);
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 9);
        ImGui::InputTextWithHint("Name for players", usual_name(spec.kind), &spec.name);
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
    for (const FenceKind k : fence_kinds) {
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
    Settings& s = editor_.settings;
    if (fence.has_boards()) {
        ImGui::SameLine(0, unit);
        if (ImGui::Checkbox("Randomize", &fence.random)) s.fence_random = fence.random, editor_.save_settings_soon();
        tooltip("Boards of different height and width, and some are missing, so that it looks old and made by hand.");
        if (fence.random) {
            ImGui::SameLine();
            if (ImGui::Button("How much...")) ImGui::OpenPopup("how much");
            if (ImGui::BeginPopup("how much")) {
                bool changed = false;
                const auto slider = [&](const char* name, double& value, double most, const char* format, const char* help) {
                    auto v = static_cast<float>(value);
                    ImGui::SetNextItemWidth(unit * 12);
                    if (ImGui::SliderFloat(name, &v, 0, static_cast<float>(most), format, ImGuiSliderFlags_AlwaysClamp)) value = std::round(v), changed = true;
                    tooltip(help);
                };
                slider("Heights", fence.random_height, most_random_height, "%.0f units", "How far a board can be higher or lower.");
                slider("Widths", fence.random_width, most_random_width, "%.0f %%", "How much wider or narrower a board can be.");
                slider("Missing planks", fence.random_missing, most_random_missing, "%.0f %%", "How many boards are gone.");
                if (changed) s.fence_random_height = fence.random_height, s.fence_random_width = fence.random_width, s.fence_random_missing = fence.random_missing, editor_.save_settings_soon();
                ImGui::EndPopup();
            }
        }
    }
    number("Height", fence.height, 8, 1024, "Players jump over what is up to about 48 high.");
    number("Posts every", fence.spacing, 8, 1024, "How far two posts are apart at most.");
    ImGui::SameLine(0, unit);
    if (ImGui::Checkbox("Follow the ground", &fence.ground)) s.fence_ground = fence.ground, editor_.save_settings_soon();
    tooltip("Each post stands on what is below it, also on hills and steps. Without it, the line goes straight from one corner to the next.");
    ImGui::SameLine();
    if (ImGui::Checkbox("Posts fit the size", &fence.fit)) s.fence_fit = fence.fit, editor_.save_settings_soon();
    tooltip("When you scale it later, it gets more posts. Without it, the boards are stretched.");
}

} // namespace spline
