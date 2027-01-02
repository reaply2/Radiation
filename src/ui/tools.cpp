#include "ui/tools.h"

#include "map/group.h"
#include "map/solid.h"

#include "core/platform.h"
#include "ui/theme.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <set>

namespace spline {
namespace {

// Letters are free, because flying needs the right mouse button held down.
constexpr ToolInfo tools[] = {
    {Tool::select, "tool.select", "Select and move", "Click a thing, then drag it, its arrows or its dots.", "2 1 2 8 4 6 6 9 7 8 5 5 8 5 2 1", ImGuiKey_Q},
    {Tool::rotate, "tool.rotate", "Rotate", "Drag a ring to turn the selection.", "8 3 6 1 4 1 2 3 1 5 2 7 4 9 6 9 8 7,8 0 8 3 5 3", ImGuiKey_R},
    {Tool::faces, "tool.faces", "Select faces", "Click single sides of blocks to texture them or to push them.", "1 3 5 1 9 3 5 5 1 3,1 3 1 7 5 9 5 5,5 9 9 7 9 3,2 5 4 6,2 6.5 4 7.5", ImGuiKey_J},
    {Tool::room, "tool.room", "Room", "Drag on the ground. The walls, floor and ceiling come with it.", "1 1 9 1 9 9 1 9 1 1,3 3 7 3 7 7 3 7 3 3,1 1 3 3,9 1 7 3,9 9 7 7,1 9 3 7", ImGuiKey_O},
    {Tool::block, "tool.block", "Block", "Drag on the ground for its base.", "1 3 5 1 9 3 5 5 1 3,1 3 1 7 5 9 5 5,5 9 9 7 9 3", ImGuiKey_B},
    {Tool::ramp, "tool.ramp", "Ramp", "Drag in the direction that goes up.", "1 8 9 8 9 2 1 8", 0},
    {Tool::stairs, "tool.stairs", "Stairs", "Drag in the direction that goes up.", "1 9 1 7 3 7 3 5 5 5 5 3 7 3 7 1 9 1 9 9 1 9", 0},
    {Tool::spiral, "tool.spiral", "Spiral stairs", "Steps around a pole. Drag on the ground for the size of the circle.", "4.5 9 4.5 1 5.5 1 5.5 9 4.5 9,5.5 8 9 7 9 8 5.5 9,4.5 6.5 1 5.5 1 4.5 4.5 5.5,5.5 4 9 3 9 4 5.5 5,4.5 2.5 1 1.5 1 0.5 4.5 1.5", 0},
    {Tool::cylinder, "tool.cylinder", "Cylinder", "Drag on the ground for its base.", "1 2 5 1 9 2 5 3 1 2,1 2 1 8 5 9 9 8 9 2", 0},
    {Tool::cone, "tool.cone", "Cone", "Drag on the ground for its base.", "5 1 1 8 5 9 9 8 5 1", 0},
    {Tool::arch, "tool.arch", "Arch", "Drag along the wall that it stands in.", "1 9 1 4 3 1 7 1 9 4 9 9 7 9 7 5 6 3 4 3 3 5 3 9 1 9", 0},
    {Tool::ball, "tool.ball", "Ball or rock", "Drag on the ground for its place. Each rock is different.", "3 1 7 1 9 3 9 7 7 9 3 9 1 7 1 3 3 1,1 5 5 7 9 5", 0},
    {Tool::curve, "tool.curve", "Curve", "Pipes, rounded corners and smooth sheets.", "1 9 1 6 3 3 6 1 9 1,4 9 4 7 5 5 7 4 9 4,1 9 4 9,9 1 9 4", 0},
    {Tool::opening, "tool.opening", "Door or window", "Click a wall for a door, or drag an opening of any size.", "1 9 1 1 9 1 9 9,3 9 3 3 7 3 7 9,6 6 6 7", ImGuiKey_H},
    {Tool::cut, "tool.cut", "Cut in two", "Draw a line across a brush.", "2 1 8 9,8 1 2 9,1 5 3 5,4 5 6 5,7 5 9 5", ImGuiKey_C},
    {Tool::points, "tool.points", "Corners and edges", "Drag single corners, edges or sides of the selection.", "2 2 8 3 7 8 3 7 2 2,1 1 3 1 3 3 1 3 1 1,7 2 9 2 9 4 7 4 7 2,6 7 8 7 8 9 6 9 6 7", ImGuiKey_P},
    {Tool::paint, "tool.paint", "Paint textures", "Click a side to give it the current texture.", "1 1 7 1 7 4 1 4 1 1,7 2 9 2 9 6 4 6 4 7,3 7 5 7 5 9 3 9 3 7", ImGuiKey_U},
    {Tool::entity, "tool.entity", "Place entity", "Click where it should stand.", "5 1 9 5 5 9 1 5 5 1,5 3 5 7,3 5 7 5", ImGuiKey_E},
    {Tool::path, "tool.path", "Path", "Click point after point for a train or a vehicle to follow.", "1 8 3 4 6 5 9 1,0 7 2 7 2 9 0 9 0 7,8 0 10 0 10 2 8 2 8 0", 0},
    {Tool::vehicle, "tool.vehicle", "Truck or tank", "A truck or a tank that players escort. Click where it starts, then along the way that it drives.", "0 2 6 2 6 7 0 7 0 2,6 4 8 4 10 6 10 7 6 7,1 8 2 7 3 8 2 9 1 8,7 8 8 7 9 8 8 9 7 8", 0},
    {Tool::roadblock, "tool.roadblock", "Roadblock", "The defenders build it on the way of a truck or a tank, and the attackers blow it up. Click on the way.", "0 7 3 1 3 7 0 7,3.5 7 6.5 1 6.5 7 3.5 7,7 7 10 1 10 7 7 7,0 9 10 9", 0},
    {Tool::cargo, "tool.cargo", "Gold to steal", "The attackers steal it and carry it to the truck, which only leaves when all of it is in. Click where it lies.", "1 4 3 2 9 2 9 6 7 8 1 8 1 4,1 4 7 4 9 2,7 4 7 8", 0},
    {Tool::base, "tool.base", "Team base", "Spawn points for a whole team, on free floor and with their area. Click in the middle of the base.", "5 0 9 3 9 9 1 9 1 3 5 0,3.5 9 3.5 6 6.5 6 6.5 9,5 2 5 4,4 3 6 3", 0},
    {Tool::supplies, "tool.supplies", "Health and ammo", "Cabinets that give players health and ammunition. Click a wall, or the floor beside one.", "1 1 9 1 9 9 1 9 1 1,5 1 5 9,3 3 3 7,1.8 5 4.2 5,6.3 7 6.3 4 7 3 7.7 4 7.7 7 6.3 7", 0},
    {Tool::post, "tool.command_post", "Command post", "Engineers build it, and the special weapons of their team load faster. You choose which team. Click a wall, or the floor beside one.", "1 5 9 5 9 9 1 9 1 5,3 5 3 1 6 2.5 3 4,5 7 7 7", 0},
    {Tool::nest, "tool.mg_nest", "MG42 nest", "A machine gun behind sandbags, ready to use or built by engineers first. Click on the floor and drag to where it shoots.", "1 5 9 3,3 5 5 4 4 9,5 4 7 9,0 9 2 7 4 9,6 9 8 7 10 9", 0},
    {Tool::fence, "tool.fence", "Fence", "A fence, a wall or a railing along a line. Click corner after corner. The posts stand on the ground.", "1 2 1 9,5 2 5 9,9 2 9 9,0 4 10 4,0 7 10 7", 0},
    {Tool::terrain, "tool.terrain", "Ground", "Hills and valleys. Lay out the ground, shape it with a brush, and paint a second texture over it.", "0 8 2 5 4 7 6 2 8 5 10 4,0 9 10 9", ImGuiKey_M},
    {Tool::site, "tool.site", "Buildable", "Something that engineers build with their pliers. Click the thing, then click where the crates stand.", "1 9 9 9 9 6 1 6 1 9,3 6 3 3 7 3 7 6,5 3 5 1,3 1 7 1", ImGuiKey_K},
    {Tool::blocker, "tool.blocker", "Invisible block", "Nobody sees it in the game, and it stops players, bullets or grenades. Choose which above the map.", "1 3 1 1 3 1,7 1 9 1 9 3,9 7 9 9 7 9,3 9 1 9 1 7,5 2 5.8 2.8 5 3.6 4.2 2.8 5 2,5 3.6 5 6,3.4 4.4 6.6 4.4,3.8 8 5 6 6.2 8", ImGuiMod_Shift | ImGuiKey_B},
    {Tool::bots, "tool.bots", "Waypoints", "Where bots can walk. Generate them in the Bots window, and change them here.", "1 8 4 5 6 7 9 2,0 7 2 7 2 9 0 9 0 7,3 4 5 4 5 6 3 6 3 4,8 1 10 1 10 3 8 3 8 1", ImGuiKey_N},
};

const ToolInfo& info(Tool tool) {
    return *std::find_if(std::begin(tools), std::end(tools), [&](const ToolInfo& t) { return t.tool == tool; });
}

bool draws_shape(Tool t) { return t == Tool::room || t == Tool::block || t == Tool::ramp || t == Tool::stairs || t == Tool::spiral || t == Tool::cylinder || t == Tool::cone || t == Tool::arch || t == Tool::ball || t == Tool::curve || t == Tool::blocker; }

ShapeKind kind_of(Tool t) {
    switch (t) {
    case Tool::room: return ShapeKind::room;
    case Tool::ramp: return ShapeKind::ramp;
    case Tool::stairs: return ShapeKind::stairs;
    case Tool::cylinder: return ShapeKind::cylinder;
    case Tool::cone: return ShapeKind::cone;
    case Tool::arch: return ShapeKind::arch;
    case Tool::ball: return ShapeKind::ball;
    default: return ShapeKind::block;
    }
}

constexpr ImVec4 axis_colors[] = {{0.93f, 0.35f, 0.33f, 1}, {0.45f, 0.80f, 0.38f, 1}, {0.36f, 0.58f, 0.96f, 1}};
constexpr const char* axis_names[] = {"X", "Y", "Z"};

// Where a ray meets a surface is never exact. Such numbers must not get into a map.
Vec3 tidy(Vec3 v) {
    for (int i = 0; i < 3; ++i) v[i] = std::round(v[i] * 256) / 256 + 0.0;
    return v;
}

Vec3 axis_of(int i) {
    Vec3 v;
    v[i] = 1;
    return v;
}

Vec3 corner_of(const Aabb& box, int i) { return {i & 1 ? box.max.x : box.min.x, i & 2 ? box.max.y : box.min.y, i & 4 ? box.max.z : box.min.z}; }

// How large one pixel is at this place.
double pixel_size(const View& view, Vec3 p) {
    return view.kind == ViewKind::perspective ? std::max(dot(p - view.eye, view.forward), 1.0) * 2 * view.scale / view.height : view.scale;
}

bool to_screen(const View& view, Vec3 p, ImVec2& out) {
    double x = 0, y = 0;
    if (!view.project(p, x, y)) return false;
    out = {static_cast<float>(x), static_cast<float>(y)};
    return true;
}

// A line that may go behind the camera.
void draw_line(const PaneInput& pane, ImDrawList* list, Vec3 a, Vec3 b, ImU32 color, float width) {
    if (!pane.flat()) {
        const double da = dot(a - pane.view.eye, pane.view.forward), db = dot(b - pane.view.eye, pane.view.forward);
        if (da < 1 && db < 1) return;
        if (da < 1) a = a + (b - a) * ((1 - da) / (db - da));
        else if (db < 1) b = b + (a - b) * ((1 - db) / (da - db));
    }
    ImVec2 p, q;
    if (to_screen(pane.view, a, p) && to_screen(pane.view, b, q)) list->AddLine({pane.corner.x + p.x, pane.corner.y + p.y}, {pane.corner.x + q.x, pane.corner.y + q.y}, color, width);
}

void draw_box(const PaneInput& pane, ImDrawList* list, const Aabb& box, ImU32 color, float width) {
    for (int i = 0; i < 8; ++i) {
        for (const int bit : {1, 2, 4}) {
            if (!(i & bit)) draw_line(pane, list, corner_of(box, i), corner_of(box, i | bit), color, width);
        }
    }
}

double distance_to_line(ImVec2 p, ImVec2 a, ImVec2 b) {
    const double x = b.x - a.x, y = b.y - a.y, size = x * x + y * y;
    const double t = size > 0 ? std::clamp(((p.x - a.x) * x + (p.y - a.y) * y) / size, 0.0, 1.0) : 0;
    return std::hypot(p.x - a.x - x * t, p.y - a.y - y * t);
}

// The place on the line that is nearest to the ray.
std::optional<double> along(const Ray& ray, Vec3 point, Vec3 direction) {
    const double b = dot(direction, ray.direction), scale = 1 - b * b;
    if (scale < 1e-4) return std::nullopt;
    const Vec3 between = point - ray.origin;
    return (b * dot(ray.direction, between) - dot(direction, between)) / scale;
}

std::string text_of(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.5g", std::abs(v) < 1e-6 ? 0.0 : v);
    return text;
}

std::string text_of(Vec3 v) { return text_of(v.x) + " x " + text_of(v.y) + " x " + text_of(v.z); }

void label(ImDrawList* list, ImVec2 at, const std::string& text, ImU32 color) {
    const ImVec2 size = ImGui::CalcTextSize(text.c_str());
    const float pad = ImGui::GetFontSize() * 0.3f;
    list->AddRectFilled({at.x - pad, at.y - pad * 0.5f}, {at.x + size.x + pad, at.y + size.y + pad * 0.5f}, IM_COL32(20, 22, 26, 215), pad);
    list->AddText(at, color, text.c_str());
}

} // namespace

std::span<const ToolInfo> all_tools() { return tools; }

void draw_icon(ImDrawList* list, const char* icon, ImVec2 at, float size, ImU32 color) {
    ImVec2 points[32];
    int count = 0;
    const float unit = size / 10;
    const auto end_line = [&] {
        if (count > 1) list->AddPolyline(points, count, color, 0, std::max(1.0f, size * 0.075f));
        count = 0;
    };
    for (const char* p = icon; *p;) {
        char* next = nullptr;
        const float x = std::strtof(p, &next), y = std::strtof(next, &next);
        if (count < 32) points[count++] = {at.x + x * unit, at.y + y * unit};
        p = next;
        if (*p == ',') {
            end_line();
            ++p;
        }
    }
    end_line();
}

bool draw_blocks(Blocks& blocks, GameKind game) {
    const Blocks was = blocks;
    const auto check = [](const char* name, bool& value, bool fixed, const char* help) {
        ImGui::BeginDisabled(fixed);
        ImGui::Checkbox(name, &value);
        ImGui::EndDisabled();
        tooltip(help);
    };
    const bool legacy = game == GameKind::etlegacy;
    check("Players", blocks.players, was.players && (!was.bullets || !legacy),
          !legacy ? "In the original game, whatever stops bullets stops players too. ET: Legacy can do one without the other." : was.players && !was.bullets ? "It has to stop something. Tick Bullets first." : "Nobody can walk or jump through it.");
    ImGui::SameLine();
    check("Bullets", blocks.bullets, !was.players, was.players ? "Shots stop at it, as at glass that does not break." : "It has to stop something. Tick Players first.");
    if (was.bullets != blocks.bullets) blocks.grenades = blocks.bullets;
    ImGui::SameLine();
    check("Grenades", blocks.grenades, blocks.bullets, blocks.bullets ? "Whatever stops bullets stops grenades and rockets too." : "Grenades bounce off, and rockets explode at it.");
    blocks = possible(blocks, game);
    return blocks != was;
}

namespace {
bool is_quick(Tool t) { return t == Tool::base || t == Tool::supplies || t == Tool::post || t == Tool::nest || t == Tool::fence; }
} // namespace

// ---- Choosing

void Tools::choose(Tool tool) {
    if (tool_ == Tool::bots && bots.dragging()) bots.cancel();
    if (tool_ == Tool::terrain && terrain.dragging()) terrain.cancel();
    if (tool_ == Tool::vehicle) vehicle.leave();
    if (is_quick(tool_)) quick.leave();
    if (drag_ != Drag::none) editor_.cancel_live();
    drag_ = Drag::none;
    pressed_ = false;
    line_ready_ = false;
    typed_.clear();
    chosen_grips_.clear();
    grips_version_ = UINT64_MAX;
    last_path_ = 0;
    tool_ = tool;
    if (tool == Tool::vehicle) {
        editor_.select({});
        vehicle.on_done = [this] { choose(Tool::select); };
    }
    if (is_quick(tool)) {
        quick.view_yaw = view_yaw;
        quick.start(tool == Tool::base ? QuickTools::What::base : tool == Tool::supplies ? QuickTools::What::supplies : tool == Tool::post ? QuickTools::What::post : tool == Tool::nest ? QuickTools::What::nest : QuickTools::What::fence);
        // A base is ready a moment after the click, when another tool may be in the hand.
        quick.on_done = [this, tool] { if (tool_ == tool) done_with_tool(); };
    }
    if (tool == Tool::roadblock || tool == Tool::cargo) {
        vehicle_extra.start(tool == Tool::cargo ? VehicleExtra::What::cargo : VehicleExtra::What::roadblock);
        vehicle_extra.on_done = [this] { choose(Tool::select); };
    }
    if (tool == Tool::bots) {
        editor_.select({});
        editor_.bots.wanted = true;
        editor_.bots.check_soon();
    }
    if (tool == Tool::site) {
        // What is selected is meant, unless it is a part of something else.
        site_things_ = editor_.selection();
        std::erase_if(site_things_, [&](ObjectId id) { return !can_be_built(editor_.document(), id); });
        site_step_ = site_things_.empty() ? Site::thing : Site::crates;
        if (site.name.empty()) site.name = "Bridge", site.listed = false;
    }
    if (tool == Tool::blocker && !editor_.settings.tool_surfaces) {
        editor_.settings.tool_surfaces = true;
        editor_.save_settings_soon();
        editor_.report(Severity::info, "Tool surfaces are shown again, so that you see the invisible blocks.");
    }
    if (tool == Tool::faces && !editor_.selection().empty()) editor_.select({}); // a frame around all of it would only be in the way
    if (tool == Tool::points && editor_.selection().empty()) editor_.report(Severity::info, "Click a brush or a curve to see its corners.");
}

Blocks Tools::chosen_blocks() const {
    const Settings& s = editor_.settings;
    return possible({s.block_players, s.block_bullets, s.block_grenades}, editor_.game());
}

void Tools::block_selection() {
    const Aabb box = editor_.selection_bounds();
    if (box.empty()) return editor_.report(Severity::info, "Select what the invisible block should cover.");
    const Blocks blocks = chosen_blocks();
    ObjectId made = 0;
    if (!editor_.edit("Add invisible block", [&](MapEdit& e) -> Status {
            Aabb whole = box; // on whole units, and never flat
            for (int i = 0; i < 3; ++i) {
                whole.min[i] = std::floor(whole.min[i] + 0.01);
                whole.max[i] = std::max(std::ceil(whole.max[i] - 0.01), whole.min[i] + 1);
            }
            const auto id = add_blocker(editor_.document(), e, whole, blocks);
            if (!id) return id.error();
            made = *id;
            return editor_.active_layer > 0 ? e.set_layer(std::vector<ObjectId>{made}, editor_.active_layer) : Status();
        })) return;
    choose(Tool::select);
    editor_.settings.tool_surfaces = true;
    editor_.select({made});
}

void Tools::change_vehicle(const Vehicle& changed) {
    choose(Tool::vehicle);
    vehicle.change(changed);
}

void Tools::place(std::string classname, std::string key, std::string value) {
    choose(Tool::entity);
    entity_ = std::move(classname);
    entity_key_ = std::move(key);
    entity_value_ = std::move(value);
}

void Tools::stop_drag() {
    editor_.cancel_live();
    drag_ = Drag::none;
    pressed_ = false;
    offset_ = {};
    typed_.clear();
}

void Tools::cancel() {
    if (tool_ == Tool::bots && bots.cancel()) return;
    if (tool_ == Tool::terrain && terrain.cancel()) return;
    if (tool_ == Tool::vehicle && vehicle.dragging()) return vehicle.stop_drag();
    if (is_quick(tool_) && quick.cancel()) return;
    if (drag_ != Drag::none) {
        stop_drag();
    } else if (line_ready_) {
        line_ready_ = false;
    } else if (!chosen_grips_.empty()) {
        chosen_grips_.clear();
    } else if (tool_ != Tool::select) {
        choose(Tool::select);
    } else {
        editor_.select({});
    }
}

bool Tools::confirm() {
    if (tool_ == Tool::cut && line_ready_) {
        apply_cut(Keep::both);
        return true;
    }
    if (tool_ == Tool::path) {
        choose(Tool::select);
        return true;
    }
    if (tool_ == Tool::terrain && terrain.waiting()) return terrain.place();
    if (tool_ == Tool::vehicle) return vehicle.finish();
    if (tool_ == Tool::fence) return quick.finish();
    return false;
}

void Tools::done_with_tool() {
    if (!several_ && !ImGui::GetIO().KeyShift) choose(Tool::select);
}

// ---- Numbers

double Tools::snap(double v) const { return ImGui::GetIO().KeyCtrl && drag_ != Drag::none ? v : std::round(v / editor_.settings.grid_size) * editor_.settings.grid_size; }
Vec3 Tools::snap(Vec3 v) const { return {snap(v.x), snap(v.y), snap(v.z)}; }

void Tools::typed_input() {
    if (drag_ == Drag::none || drag_ == Drag::box || drag_ == Drag::sweep || drag_ == Drag::line) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !typed_.empty()) typed_.pop_back();
    // Keys and not characters, because the system sends those only to text fields.
    for (int i = 0; i < 10; ++i) {
        if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_0 + i), false) || ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_Keypad0 + i), false)) typed_ += static_cast<char>('0' + i);
    }
    const auto pressed = [](std::initializer_list<ImGuiKey> keys) { return std::any_of(keys.begin(), keys.end(), [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); }); };
    if (pressed({ImGuiKey_Minus, ImGuiKey_KeypadSubtract})) typed_ += '-';
    if (pressed({ImGuiKey_Period, ImGuiKey_KeypadDecimal})) typed_ += '.';
    if (pressed({ImGuiKey_Space, ImGuiKey_X, ImGuiKey_Comma, ImGuiKey_KeypadMultiply}) && !typed_.empty()) typed_ += ' ';
}

std::vector<double> Tools::typed_numbers() const {
    std::vector<double> out;
    for (const char *p = typed_.data(), *end = p + typed_.size(); p < end;) {
        double value = 0;
        const auto [next, ec] = std::from_chars(p, end, value);
        if (ec == std::errc()) out.push_back(value);
        p = next > p ? next : p + 1;
    }
    return out;
}

std::optional<Vec3> Tools::on_plane(const PaneInput& pane, Vec3 point, Vec3 normal) const {
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const double slope = dot(ray.direction, normal);
    if (std::abs(slope) < 1e-4) return std::nullopt;
    const double distance = dot(point - ray.origin, normal) / slope;
    if (!pane.flat() && (distance < 0 || distance > 32768)) return std::nullopt;
    return tidy(ray.origin + ray.direction * distance);
}

std::optional<Vec3> Tools::ground(const PaneInput& pane) const {
    if (pane.flat()) {
        Vec3 p = pane.view.ray(pane.x, pane.y).origin;
        const Aabb box = editor_.selection_bounds();
        for (int i = 0; i < 3; ++i) {
            if (std::abs(pane.view.forward[i]) > 0.5) p[i] = i == 2 ? level_ : box.empty() ? 0 : box.min[i];
        }
        return p;
    }
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const auto hits = editor_.visible_hits(ray);
    const auto plane = on_plane(pane, {0, 0, level_}, {0, 0, 1});
    if (!hits.empty()) {
        const Vec3 at = tidy(ray.origin + ray.direction * hits.front().distance);
        const SceneObject& object = editor_.scene().objects()[hits.front().object];
        const Brush* brush = object.primitive ? object.primitive->brush() : nullptr;
        if (brush && hits.front().side >= 0 && brush->faces[static_cast<std::size_t>(hits.front().side)].plane().normal.z > 0.7) return at;
        // On a wall: go down along it to the ground, when that is nearer than what lies behind.
        if (!plane || length(*plane - ray.origin) > hits.front().distance) return Vec3{at.x, at.y, level_};
    }
    return plane;
}

// ---- Handles

Vec3 Tools::arrow_place(const PaneInput& pane, const Aabb& box) const {
    const Vec3 middle = box.center();
    ImVec2 p;
    const float edge = ImGui::GetFontSize() * 4;
    const auto seen = [&](Vec3 at) { return to_screen(pane.view, at, p) && p.x > edge && p.y > edge && p.x < static_cast<float>(pane.view.width) - edge && p.y < static_cast<float>(pane.view.height) - edge; };
    if (seen(middle)) return middle;
    // From inside a room its middle may be behind the camera.
    Vec3 best = middle;
    for (const double ahead : {1024.0, 512.0, 256.0, 128.0, 64.0}) {
        Vec3 at = (pane.flat() ? pane.view.center : pane.view.eye) + pane.view.forward * (pane.flat() ? 0 : ahead);
        for (int i = 0; i < 3; ++i) at[i] = std::clamp(at[i], box.min[i], box.max[i]);
        if (seen(at)) return at;
    }
    return best;
}

std::optional<FaceRef> Tools::face_under(const PaneInput& pane) const {
    for (const Hit& hit : editor_.visible_hits(pane.view.ray(pane.x, pane.y))) {
        const SceneObject& object = editor_.scene().objects()[hit.object];
        if (hit.side >= 0 && object.primitive && object.primitive->brush()) return FaceRef{object.id, hit.side};
        if (object.primitive) return std::nullopt; // a curve is in front
    }
    return std::nullopt;
}

std::optional<Tools::FacePlace> Tools::place_of(const FaceRef& f) const {
    const auto slot = editor_.scene().find(f.brush);
    const Brush* brush = slot && editor_.scene().objects()[*slot].primitive ? editor_.scene().objects()[*slot].primitive->brush() : nullptr;
    if (!brush || static_cast<std::size_t>(f.side) >= brush->faces.size()) return std::nullopt;
    const BrushShape shape = build_shape(*brush);
    const auto& side = shape.sides[static_cast<std::size_t>(f.side)];
    if (side.size() < 3) return std::nullopt;
    Aabb box;
    for (const Vec3& p : side) box.add(p);
    return FacePlace{box.center(), brush->faces[static_cast<std::size_t>(f.side)].plane().normal};
}

void Tools::make_handles(const PaneInput& pane) {
    handles_.clear();
    if (drag_ != Drag::none) return;
    const auto add = [&](HandleKind kind, int axis, bool upper, Vec3 from, Vec3 to, std::size_t point = 0) {
        Handle h{kind, axis, upper, {}, {}, point};
        if (to_screen(pane.view, from, h.at) && to_screen(pane.view, to, h.end)) handles_.push_back(h);
    };
    const auto hidden_axis = [&](int i) { return pane.flat() && std::abs(pane.view.forward[i]) > 0.5; };
    const float unit = ImGui::GetFontSize();
    if (tool_ == Tool::points) {
        for (std::size_t i = 0; i < grips_.size(); ++i) add(HandleKind::point, 0, true, grips_[i].at, grips_[i].at, i);
        if (!chosen_grips_.empty()) {
            Vec3 middle;
            for (const std::size_t i : chosen_grips_) middle = middle + grips_[i].at;
            middle = middle * (1.0 / static_cast<double>(chosen_grips_.size()));
            const double size = pixel_size(pane.view, middle) * unit;
            for (int i = 0; i < 3; ++i) {
                if (!hidden_axis(i)) add(HandleKind::arrow, i, true, middle + axis_of(i) * (size * 0.8), middle + axis_of(i) * (size * 4));
            }
        }
        return;
    }
    if (tool_ == Tool::faces && !editor_.faces().empty()) {
        // The arrow stands on the side that was chosen last.
        if (const auto place = place_of(editor_.faces().back())) {
            const double size = pixel_size(pane.view, place->middle) * unit;
            add(HandleKind::push, 0, true, place->middle + place->normal * (size * 0.4), place->middle + place->normal * (size * 4.5));
        }
        return;
    }
    if (editor_.selection().empty() || (tool_ != Tool::select && tool_ != Tool::rotate)) return;
    const Aabb box = editor_.selection_bounds();
    if (box.empty()) return;
    const Vec3 middle = box.center();
    if (tool_ == Tool::rotate) {
        for (int i = 0; i < 3; ++i) {
            if (!pane.flat() || std::abs(pane.view.forward[i]) > 0.5) add(HandleKind::ring, i, true, middle, middle);
        }
        return;
    }
    const bool sized = editor_.has_brushes();
    // All arrows start at one place. Then they never lie on top of each other.
    const Vec3 start = arrow_place(pane, box);
    const double arrow_unit = pixel_size(pane.view, start) * unit;
    for (int i = 0; i < 3; ++i) {
        if (hidden_axis(i)) continue;
        // From further away the dot of this side would lie on the arrow. Then the arrow begins behind the dot.
        const double side = box.max[i] - start[i], from = sized && side < 6.8 * arrow_unit ? std::max(side, 0.0) : 0;
        // Two heads in the same place could not be told apart, so one arrow gets longer.
        double to = from + arrow_unit * 5;
        for (int attempt = 0; attempt < 3; ++attempt) {
            ImVec2 end;
            const bool covered = to_screen(pane.view, start + axis_of(i) * to, end) && std::any_of(handles_.begin(), handles_.end(), [&](const Handle& h) { return h.kind == HandleKind::arrow && std::hypot(h.end.x - end.x, h.end.y - end.y) < unit * 1.8f; });
            if (!covered) break;
            to += arrow_unit * 3;
        }
        add(HandleKind::arrow, i, true, start + axis_of(i) * (from + arrow_unit * 0.9), start + axis_of(i) * to);
        // On something small the dots would leave no place to grab it.
        Vec3 low = middle, high = middle;
        low[i] = box.min[i], high[i] = box.max[i];
        ImVec2 p, q;
        const bool roomy = to_screen(pane.view, low, p) && to_screen(pane.view, high, q) && std::hypot(p.x - q.x, p.y - q.y) > unit * 2;
        for (const bool upper : {true, false}) {
            Vec3 at = middle;
            at[i] = upper ? box.max[i] : box.min[i];
            if (sized && roomy) add(HandleKind::dot, i, upper, at, at);
        }
    }
    // Arrows are drawn over dots, because they also win under the mouse.
    std::stable_partition(handles_.begin(), handles_.end(), [](const Handle& h) { return h.kind == HandleKind::dot; });
}

static float shortest_arrow() { return ImGui::GetFontSize() * 0.9f; }

std::vector<Tools::ShownArrow> Tools::shown_arrows() const {
    std::vector<ShownArrow> out;
    for (const Handle& h : handles_) {
        if (h.kind == HandleKind::arrow && std::hypot(h.end.x - h.at.x, h.end.y - h.at.y) >= shortest_arrow()) out.push_back({h.axis, h.at, h.end});
    }
    return out;
}

static double ring_radius(const View& view, Vec3 middle) { return pixel_size(view, middle) * ImGui::GetFontSize() * 7; }

static std::vector<Vec3> ring_points(Vec3 middle, int axis, double radius) {
    std::vector<Vec3> out;
    const Vec3 u = axis_of((axis + 1) % 3), v = axis_of((axis + 2) % 3);
    for (int i = 0; i <= 64; ++i) {
        const double a = i * std::numbers::pi / 32;
        out.push_back(middle + u * (std::cos(a) * radius) + v * (std::sin(a) * radius));
    }
    return out;
}

const Tools::Handle* Tools::handle_under(const PaneInput& pane) const {
    const ImVec2 mouse{static_cast<float>(pane.x), static_cast<float>(pane.y)};
    const double reach = ImGui::GetFontSize() * 0.55;
    const Handle* best = nullptr;
    double nearest = reach;
    for (const Handle& h : handles_) {
        double d = 1e9;
        if (h.kind == HandleKind::dot || h.kind == HandleKind::point) {
            d = std::hypot(mouse.x - h.at.x, mouse.y - h.at.y) - reach * 0.4;
        } else if (h.kind == HandleKind::arrow || h.kind == HandleKind::push) {
            const float x = h.end.x - h.at.x, y = h.end.y - h.at.y, size = std::hypot(x, y);
            if (size < shortest_arrow()) continue;
            // The head sticks out over the end of the line, and it is wider.
            const float tip = ImGui::GetFontSize() * 0.77f / size;
            const ImVec2 end{h.end.x + x * tip, h.end.y + y * tip};
            const double to_head = distance_to_line(mouse, h.end, end);
            d = distance_to_line(mouse, h.at, end);
            // Seen from in front, one arrow can lie along another. The nearest head wins.
            // The dots of other sides can lie on it too. The arrow wins, unless the mouse is in the middle of a dot. Its head always wins.
            if (d < reach * 1.6) d = std::min(d, reach * 0.8) * 0.3 + std::min(to_head / size, 1.0) * reach * 0.3 - (to_head < reach * 0.7 ? reach * 0.5 : 0);
        } else {
            const Vec3 middle = editor_.selection_bounds().center();
            const auto points = ring_points(middle, h.axis, ring_radius(pane.view, middle));
            for (std::size_t i = 0; i + 1 < points.size(); ++i) {
                ImVec2 a, b;
                if (to_screen(pane.view, points[i], a) && to_screen(pane.view, points[i + 1], b)) d = std::min(d, distance_to_line(mouse, a, b));
            }
        }
        if (d < nearest) nearest = d, best = &h;
    }
    return best;
}

void Tools::find_grips() {
    if (tool_ != Tool::points || (grips_version_ == editor_.selection_version && grips_mode_ == grip_mode_) || drag_ != Drag::none) return;
    std::vector<Vec3> chosen;
    if (grips_mode_ == grip_mode_) {
        for (const std::size_t i : chosen_grips_) chosen.push_back(grips_[i].at + offset_);
    }
    offset_ = {};
    grips_version_ = editor_.selection_version;
    grips_mode_ = grip_mode_;
    grips_.clear();
    chosen_grips_.clear();
    const MapContent& map = editor_.document().content();
    const auto same = [](Vec3 a, Vec3 b) { return length(a - b) < 0.05; };
    const auto add = [&](Vec3 at, std::vector<Vec3> corners) {
        if (grips_.size() < 2000 && std::none_of(grips_.begin(), grips_.end(), [&](const Grip& g) { return same(g.at, at); })) grips_.push_back({at, std::move(corners)});
    };
    for (const ObjectId id : primitives_of(map, editor_.document(), editor_.selection())) {
        const auto place = editor_.document().locate(id);
        const Primitive& p = *map.entities[place.entity].primitives[place.primitive];
        if (const Patch* patch = p.patch()) {
            for (const PatchPoint& point : patch->points) add(point.position, {point.position});
        } else if (const Brush* brush = p.brush()) {
            const BrushShape shape = build_shape(*brush);
            for (const auto& side : shape.sides) {
                if (side.size() < 3) continue;
                Vec3 middle;
                for (std::size_t i = 0; i < side.size(); ++i) {
                    const Vec3 a = side[i], b = side[(i + 1) % side.size()];
                    middle = middle + a * (1.0 / static_cast<double>(side.size()));
                    if (grip_mode_ == 0) add(a, {a});
                    if (grip_mode_ == 1) add((a + b) * 0.5, {a, b});
                }
                if (grip_mode_ == 2) add(middle, side);
            }
        }
    }
    for (std::size_t i = 0; i < grips_.size(); ++i) {
        if (std::any_of(chosen.begin(), chosen.end(), [&](Vec3 c) { return same(c, grips_[i].at); })) chosen_grips_.push_back(i);
    }
}

// ---- The mouse

void Tools::input(const PaneInput& pane) {
    if (tool_ == Tool::bots) {
        bots.input(pane);
        return;
    }
    if (tool_ == Tool::terrain) {
        terrain.input(pane);
        return;
    }
    if (tool_ == Tool::vehicle) return vehicle.input(pane);
    if (is_quick(tool_)) {
        quick.view_yaw = view_yaw;
        return quick.input(pane);
    }
    if (tool_ == Tool::roadblock || tool_ == Tool::cargo) return vehicle_extra.input(pane);
    find_grips();
    const ImGuiIO& io = ImGui::GetIO();
    if (pane.hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        make_handles(pane);
        pressed_ = true;
        pane_ = pane.number;
        press_x_ = pane.x;
        press_y_ = pane.y;
    }
    if (pane.hovered && io.KeyAlt && tool_ == Tool::paint && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && io.MouseDragMaxDistanceSqr[0] < 16) click(pane); // picks a texture
    if (pressed_ && pane.number == pane_) {
        if (drag_ == Drag::none && std::hypot(pane.x - press_x_, pane.y - press_y_) >= 4) {
            PaneInput at_press = pane;
            at_press.x = press_x_;
            at_press.y = press_y_;
            begin(at_press);
        }
        typed_input();
        if (drag_ != Drag::none) update(pane);
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            pressed_ = false;
            if (drag_ != Drag::none) finish(pane);
            else if (pane.hovered) click(pane);
            typed_.clear();
        }
    }
}

void Tools::begin(const PaneInput& pane) {
    error_.clear();
    typed_.clear();
    amount_ = 0;
    offset_ = {};
    made_.clear();
    copy_ = ImGui::GetIO().KeyShift;
    objects_ = editor_.selection();
    box_ = editor_.selection_bounds();
    make_handles(pane); // another view may have made its own since the click
    const Handle* handle = handle_under(pane);
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const auto grab_plane = [&](Vec3 at) {
        start_ = at;
        // From the side, a move along the ground would jump, so go sideways and up instead.
        if (pane.flat()) plane_normal_ = pane.view.forward;
        else if (std::abs(ray.direction.z) > 0.25) plane_normal_ = {0, 0, 1};
        else plane_normal_ = std::abs(pane.view.forward.x) > std::abs(pane.view.forward.y) ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    };
    if (draws_shape(tool_)) {
        const auto at = ground(pane);
        if (!at) return;
        start_ = snap(*at);
        start_.z = at->z;
        if (pane.flat()) start_ = snap(*at);
        drag_ = Drag::shape;
        return;
    }
    if (tool_ == Tool::opening) {
        wall_.reset();
        const auto hits = editor_.visible_hits(ray);
        if (hits.empty() || hits.front().side < 0) return;
        wall_ = hits.front();
        const Brush* brush = editor_.scene().objects()[wall_->object].primitive->brush();
        wall_normal_ = brush->faces[static_cast<std::size_t>(wall_->side)].plane().normal;
        start_ = tidy(ray.origin + ray.direction * wall_->distance);
        drag_ = Drag::opening;
        return;
    }
    if (tool_ == Tool::cut) {
        const auto hits = pane.flat() ? std::vector<Hit>() : editor_.visible_hits(ray);
        plane_normal_ = pane.view.forward;
        start_ = pane.flat() ? ray.origin : Vec3{};
        if (!pane.flat()) {
            if (hits.empty()) return;
            start_ = ray.origin + ray.direction * hits.front().distance;
            const SceneObject& object = editor_.scene().objects()[hits.front().object];
            if (object.primitive && object.primitive->brush() && hits.front().side >= 0) plane_normal_ = object.primitive->brush()->faces[static_cast<std::size_t>(hits.front().side)].plane().normal;
        }
        line_objects_ = editor_.selection();
        if (line_objects_.empty()) {
            if (const auto id = editor_.pick(ray, false, pane.flat())) line_objects_ = {*id};
        }
        line_ready_ = false;
        start_ = snap(start_);
        now_ = start_;
        drag_ = Drag::line;
        return;
    }
    if (tool_ == Tool::points && handle) {
        if (handle->kind == HandleKind::point) {
            if (std::find(chosen_grips_.begin(), chosen_grips_.end(), handle->point) == chosen_grips_.end()) {
                if (!ImGui::GetIO().KeyCtrl) chosen_grips_.clear();
                chosen_grips_.push_back(handle->point);
            }
            axis_ = -1;
            grab_plane(grips_[handle->point].at);
        } else {
            axis_ = handle->axis;
            start_ = {};
            for (const std::size_t i : chosen_grips_) start_ = start_ + grips_[i].at * (1.0 / static_cast<double>(chosen_grips_.size()));
            amount_ = along(ray, start_, axis_of(axis_)).value_or(0);
        }
        now_ = start_;
        drag_ = Drag::points;
        return;
    }
    if (handle && handle->kind == HandleKind::ring) {
        axis_ = handle->axis;
        start_ = on_plane(pane, box_.center(), axis_of(axis_)).value_or(box_.center());
        drag_ = Drag::turn;
        return;
    }
    if (handle && (handle->kind == HandleKind::arrow || handle->kind == HandleKind::dot)) {
        axis_ = handle->axis;
        upper_ = handle->upper;
        start_ = box_.center();
        if (handle->kind == HandleKind::arrow) start_ = arrow_place(pane, box_);
        else start_[axis_] = upper_ ? box_.max[axis_] : box_.min[axis_];
        press_x_ = pane.x;
        amount_ = along(ray, start_, axis_of(axis_)).value_or(0); // where it was grabbed
        now_ = start_ + axis_of(axis_) * amount_;
        drag_ = handle->kind == HandleKind::arrow ? Drag::axis : Drag::resize;
        return;
    }
    if (tool_ == Tool::faces) {
        if (handle && handle->kind == HandleKind::push) {
            const auto place = place_of(editor_.faces().back());
            if (!place) return;
            pushed_ = editor_.faces();
            objects_.clear();
            for (const FaceRef& f : pushed_) {
                if (std::find(objects_.begin(), objects_.end(), f.brush) == objects_.end()) objects_.push_back(f.brush);
            }
            start_ = place->middle;
            push_normal_ = place->normal;
            amount_ = along(ray, start_, push_normal_).value_or(0);
            drag_ = Drag::push;
            return;
        }
        if (!ImGui::GetIO().KeyCtrl) editor_.select_faces({});
        if (const auto face = face_under(pane); face && std::find(editor_.faces().begin(), editor_.faces().end(), *face) == editor_.faces().end()) editor_.select_face(*face, true);
        drag_ = Drag::sweep;
        return;
    }
    // On the selection: move it. Anywhere else: a frame.
    if ((tool_ == Tool::select || tool_ == Tool::rotate) && !objects_.empty()) {
        for (const Hit& hit : editor_.visible_hits(ray)) {
            const ObjectId id = editor_.scene().objects()[hit.object].id;
            const bool mine = editor_.selected(id) || editor_.selected(editor_.whole(id));
            if (mine) {
                grab_plane(pane.flat() ? ray.origin : ray.origin + ray.direction * hit.distance);
                drag_ = Drag::plane;
                return;
            }
            if (!pane.flat()) break;
        }
    }
    if (tool_ == Tool::select || tool_ == Tool::rotate || tool_ == Tool::points) drag_ = Drag::box;
}

Aabb Tools::beside_walls(Aabb inside) const {
    const double wall = editor_.settings.wall;
    Aabb outside = inside;
    for (int i = 0; i < 3; ++i) outside.min[i] -= wall, outside.max[i] += wall;
    Aabb search = outside;
    for (int i = 0; i < 2; ++i) search.min[i] -= wall, search.max[i] += wall;
    std::array<double, 4> best{wall + 0.01, wall + 0.01, wall + 0.01, wall + 0.01}, move{};
    for (const ObjectId id : editor_.touching(search)) {
        const auto slot = editor_.scene().find(id);
        const Aabb& other = editor_.scene().objects()[*slot].bounds;
        if (std::find(made_.begin(), made_.end(), editor_.whole(id)) != made_.end() || other.max.z <= inside.min.z || other.min.z >= inside.max.z) continue;
        for (int i = 0; i < 2; ++i) {
            const double low = other.max[i] - outside.min[i], high = other.min[i] - outside.max[i];
            const auto a = static_cast<std::size_t>(i * 2);
            // Only thin things that stand beside it, not what is inside the new room.
            if (other.max[i] - other.min[i] > wall * 4) continue;
            if (std::abs(low) < best[a] && other.min[i] < inside.min[i]) best[a] = std::abs(low), move[a] = low;
            if (std::abs(high) < best[a + 1] && other.max[i] > inside.max[i]) best[a + 1] = std::abs(high), move[a + 1] = high;
        }
    }
    for (int i = 0; i < 2; ++i) {
        inside.min[i] += move[static_cast<std::size_t>(i * 2)];
        inside.max[i] += move[static_cast<std::size_t>(i * 2 + 1)];
    }
    return inside;
}

Aabb Tools::shape_box(const PaneInput& pane, Vec3 a, Vec3 b) const {
    const Settings& s = editor_.settings;
    const double height = tool_ == Tool::room ? s.room_height : tool_ == Tool::blocker ? s.blocker_height : s.block_height;
    Aabb box;
    box.add(a);
    box.add(b);
    if (!pane.flat()) {
        box.min.z = start_.z;
        box.max.z = start_.z + height;
    } else {
        for (int i = 0; i < 3; ++i) {
            if (std::abs(pane.view.forward[i]) < 0.5) continue;
            const Aabb old = editor_.live_active() ? box_ : editor_.selection_bounds();
            box.min[i] = i == 2 ? level_ : old.empty() ? 0 : old.min[i];
            box.max[i] = box.min[i] + (i == 2 ? height : old.empty() ? 128 : old.max[i] - old.min[i]);
        }
    }
    const std::vector<double> typed = typed_numbers();
    for (int i = 0; i < 3; ++i) {
        const auto n = static_cast<std::size_t>(i);
        if (n < typed.size() && typed[n] > 0) {
            // It grows from where the drag began.
            if (b[i] < a[i] && i < 2) box.min[i] = box.max[i] - typed[n];
            else box.max[i] = box.min[i] + typed[n];
        }
        if (box.max[i] - box.min[i] < 0.125) box.max[i] = box.min[i] + std::max(s.grid_size, 1.0);
    }
    return tool_ == Tool::room && typed.empty() ? beside_walls(box) : box;
}

void Tools::make_shape(const PaneInput& pane, bool one_click) {
    const Settings& s = editor_.settings;
    Vec3 a = start_, b = now_;
    if (one_click) {
        const double side = tool_ == Tool::room ? 384 : tool_ == Tool::spiral ? 192 : 128;
        a = snap(start_ - Vec3{side / 2, side / 2, 0});
        if (!pane.flat()) a.z = start_.z;
        b = a + Vec3{side, side, 0};
        if (pane.flat()) b = b + Vec3{0, 0, tool_ == Tool::blocker ? s.blocker_height : s.block_height};
    }
    const Aabb box = shape_box(pane, a, b);
    const Vec3 way = b - a;
    Heading heading = std::abs(way.x) >= std::abs(way.y) ? (way.x < 0 ? Heading::west : Heading::east) : (way.y < 0 ? Heading::south : Heading::north);
    if (tool_ == Tool::arch) heading = box.size().x >= box.size().y ? Heading::north : Heading::east; // one walks through the long side
    // Outside one can build with sky walls, but a block or stairs of sky cannot be seen in the game.
    const std::string main = tool_ != Tool::room && editor_.is_sky(s.texture) ? editor_.solid_texture() : s.texture;
    const Surfaces surfaces{main, tool_ == Tool::room ? s.floor_texture : "", tool_ == Tool::room ? s.ceiling_texture : ""};
    now_ = b;
    const std::string label_text = std::string("Add ") + ascii_lower(info(tool_).name);
    editor_.live(label_text.c_str(), [&](MapEdit& e) -> Status {
        if (tool_ == Tool::blocker) {
            const auto id = add_blocker(editor_.document(), e, box, chosen_blocks());
            if (!id) return id.error();
            made_ = {*id};
            return editor_.active_layer > 0 ? e.set_layer(made_, editor_.active_layer) : Status();
        }
        if (tool_ == Tool::stairs || tool_ == Tool::spiral) {
            Stairs stairs;
            stairs.spiral = tool_ == Tool::spiral;
            stairs.box = box, stairs.heading = heading, stairs.step = s.step, stairs.fit = s.stairs_fit, stairs.railing = s.stairs_railing;
            stairs.degrees = s.spiral_degrees, stairs.middle = s.spiral_middle, stairs.pole = s.spiral_pole, stairs.right = s.spiral_right;
            const auto id = add_stairs(editor_.document(), e, stairs, main);
            if (!id) return id.error();
            made_ = {*id};
            return editor_.active_layer > 0 ? e.set_layer(made_, editor_.active_layer) : Status();
        }
        ShapeSpec spec;
        spec.kind = tool_ == Tool::ball && rock_ ? ShapeKind::rock : kind_of(tool_);
        spec.seed = static_cast<unsigned>(std::llround(start_.x * 7 + start_.y * 131 + start_.z * 17) & 0xffffff) + 1;
        spec.box = box;
        spec.heading = heading;
        spec.sides = s.sides;
        spec.wall = s.wall;
        spec.step = s.step;
        auto made = tool_ == Tool::curve ? add_curve(editor_.document(), e, curve_, box, heading, main, caps_) : add_shape(editor_.document(), e, spec, surfaces);
        if (!made) return made.error();
        made_ = *made;
        if (editor_.active_layer > 0) return e.set_layer(made_, editor_.active_layer);
        return {};
    });
    box_ = box;
}

const std::vector<FoundStairs>& Tools::stairs() {
    // While something is dragged, the ones from before stay, so that no button jumps.
    const std::array<std::uint64_t, 3> now{editor_.selection_version, editor_.document_version, editor_.live_active() ? stairs_state_[2] : editor_.document().history().state()};
    if (now != stairs_state_) stairs_state_ = now, stairs_ = find_stairs(editor_.document(), editor_.selection());
    return stairs_;
}

void Tools::set_stairs_fit(bool fit) {
    const std::vector<FoundStairs> all = stairs();
    editor_.edit(fit ? "Steps fit the size" : "Steps are stretched", [&](MapEdit& e) -> Status {
        for (FoundStairs f : all) {
            // Steps that were stretched too high become new ones at once.
            const bool make_new = fit && f.as_made && f.count != f.stairs.steps();
            if (fit) f.stairs = fitted(f);
            f.stairs.fit = fit;
            if (auto s = change_stairs(editor_.document(), e, f.entity, f.stairs, make_new); !s) return s;
        }
        return {};
    });
}

void Tools::set_stairs_railing(bool railing) {
    const std::vector<FoundStairs> all = stairs();
    editor_.edit(railing ? "Add a railing" : "Remove the railing", [&](MapEdit& e) -> Status {
        for (FoundStairs f : all) {
            // It is made together with the steps, so stairs that were changed by hand stay as they are.
            if (!f.as_made) return Error{ErrorCode::invalid_argument, "somebody changed these steps by hand.", "", "Press \"Make the steps new\" in the Inspector first."};
            if (f.stairs.railing == railing) continue;
            f.stairs.railing = railing;
            if (auto s = change_stairs(editor_.document(), e, f.entity, f.stairs); !s) return s;
        }
        return {};
    });
}

void Tools::tell_about_sky() {
    const std::string& chosen = editor_.settings.texture;
    if (tool_ == Tool::room || tool_ == Tool::blocker || !editor_.is_sky(chosen)) return;
    editor_.report(Severity::info, "The chosen texture is a sky, and nobody can see a block of sky in the game. So this one got " + editor_.solid_texture() + ". To make a sky on purpose, use Paint.");
}

void Tools::update(const PaneInput& pane) {
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const std::vector<double> typed = typed_numbers();
    const bool lock = editor_.settings.texture_lock;
    // A point entity lands with its origin on the grid, everything else with its lower corner.
    const auto anchor = [&] {
        if (objects_.size() == 1 && !editor_.has_brushes()) {
            const auto at = editor_.document().locate(objects_[0]);
            if (at.found() && !at.is_primitive() && !editor_.live_active()) start_anchor_ = entity_transform(editor_.document().content().entities[at.entity]).origin;
            return start_anchor_;
        }
        return box_.min;
    };
    const auto move = [&](Vec3 offset) {
        offset_ = offset;
        editor_.live(copy_ ? "Duplicate" : "Move", [&](MapEdit& e) -> Status {
            if (!copy_) return offset == Vec3{} ? Status() : e.transform(objects_, Transform::move(offset), lock);
            auto copies = e.insert(copy_objects(editor_.document().content(), objects_), offset);
            if (!copies) return copies.error();
            made_ = *copies;
            return {};
        });
    };
    switch (drag_) {
    case Drag::none: break;
    case Drag::box: break;
    case Drag::sweep:
        if (const auto face = face_under(pane); face && std::find(editor_.faces().begin(), editor_.faces().end(), *face) == editor_.faces().end()) editor_.select_face(*face, true);
        break;
    case Drag::push: {
        const auto at = along(ray, start_, push_normal_);
        if (!at) break;
        // A straight side lands on the grid. A slanted one moves by whole steps.
        const double raw = *at - amount_;
        double by = snap(raw);
        for (int i = 0; i < 3; ++i) {
            if (std::abs(push_normal_[i]) > 0.9999) by = (snap(start_[i] + push_normal_[i] * raw) - start_[i]) * push_normal_[i];
        }
        if (std::abs(raw) < editor_.settings.grid_size / 2 && !ImGui::GetIO().KeyCtrl) by = 0;
        if (!typed.empty()) by = typed[0];
        offset_ = push_normal_ * by;
        editor_.live("Push faces", [&](MapEdit& e) -> Status {
            if (by == 0) return {};
            for (const FaceRef& f : pushed_) {
                if (auto s = e.change(std::span(&f.brush, 1), [&](Primitive& p) -> Status {
                        auto* brush = std::get_if<Brush>(&p.data);
                        if (!brush) return {};
                        const std::size_t sides = brush->faces.size();
                        if (auto moved = move_side(*brush, static_cast<std::size_t>(f.side), by, lock); !moved) return moved;
                        // The numbers of the sides must stay, or others would be selected.
                        if (brush->faces.size() != sides) return Error{ErrorCode::invalid_argument, "another side would disappear.", "", ""};
                        return {};
                    }); !s) return s;
            }
            return {};
        });
        break;
    }
    case Drag::shape: {
        const auto at = pane.flat() ? ground(pane) : on_plane(pane, start_, {0, 0, 1});
        if (!at) break;
        now_ = snap(*at);
        make_shape(pane, false);
        break;
    }
    case Drag::plane: {
        const auto at = on_plane(pane, start_, plane_normal_);
        if (!at) break;
        const Vec3 base = anchor(), raw = *at - start_;
        Vec3 offset;
        for (int i = 0; i < 3; ++i) {
            if (std::abs(plane_normal_[i]) < 0.5) offset[i] = snap(base[i] + raw[i]) - base[i];
        }
        // A tiny move must not push something off its place because it was not on the grid.
        for (int i = 0; i < 3; ++i) {
            if (std::abs(raw[i]) < editor_.settings.grid_size / 2 && !ImGui::GetIO().KeyCtrl) offset[i] = 0;
        }
        move(offset);
        break;
    }
    case Drag::axis: {
        const auto at = along(ray, start_, axis_of(axis_));
        if (!at) break;
        const double base = anchor()[axis_], raw = *at - amount_;
        double by = std::abs(raw) < editor_.settings.grid_size / 2 && !ImGui::GetIO().KeyCtrl ? 0 : snap(base + raw) - base;
        if (!typed.empty()) by = typed[0];
        move(axis_of(axis_) * by);
        break;
    }
    case Drag::resize: {
        const auto at = along(ray, start_, axis_of(axis_));
        if (!at) break;
        double by = snap(start_[axis_] + *at - amount_) - start_[axis_];
        const double size = box_.max[axis_] - box_.min[axis_];
        if (!typed.empty() && typed[0] > 0) by = upper_ ? typed[0] - size : size - typed[0];
        offset_ = axis_of(axis_) * by;
        editor_.live("Resize", [&](MapEdit& e) { return resize(editor_.document(), e, objects_, axis_, upper_, by, lock); });
        break;
    }
    case Drag::turn: {
        const Vec3 middle = box_.center(), axis = axis_of(axis_);
        const auto at = on_plane(pane, middle, axis);
        if (!at) break;
        const Vec3 a = normalized(start_ - middle), b = normalized(*at - middle);
        double angle = std::atan2(dot(cross(a, b), axis), dot(a, b)) * 180 / std::numbers::pi;
        if (!ImGui::GetIO().KeyCtrl) angle = std::round(angle / turn_step_) * turn_step_;
        if (!typed.empty()) angle = typed[0];
        offset_ = axis * angle;
        now_ = *at;
        Vec3 center = middle;
        if (objects_.size() == 1 && !editor_.has_brushes()) center = anchor();
        editor_.live("Turn", [&](MapEdit& e) { return angle == 0 ? Status() : e.transform(objects_, Transform::rotate(axis, angle, center), lock); });
        break;
    }
    case Drag::opening: {
        if (const auto at = on_plane(pane, start_, wall_normal_)) now_ = *at;
        break;
    }
    case Drag::line: {
        if (const auto at = on_plane(pane, start_, plane_normal_)) now_ = snap(*at);
        break;
    }
    case Drag::points: {
        Vec3 offset;
        if (axis_ >= 0) {
            const auto at = along(ray, start_, axis_of(axis_));
            if (!at) break;
            offset[axis_] = typed.empty() ? snap(start_[axis_] + *at - amount_) - start_[axis_] : typed[0];
        } else {
            const auto at = on_plane(pane, start_, plane_normal_);
            if (!at) break;
            for (int i = 0; i < 3; ++i) {
                if (std::abs(plane_normal_[i]) < 0.5) offset[i] = snap(at->operator[](i)) - start_[i];
            }
        }
        offset_ = offset;
        std::vector<Vec3> corners;
        for (const std::size_t i : chosen_grips_) corners.insert(corners.end(), grips_[i].corners.begin(), grips_[i].corners.end());
        editor_.live("Move corners", [&](MapEdit& e) -> Status {
            if (offset == Vec3{}) return {};
            const auto same = [&](Vec3 p) { return std::any_of(corners.begin(), corners.end(), [&](Vec3 c) { return length(c - p) < 0.05; }); };
            return e.change(objects_, [&](Primitive& p) -> Status {
                if (auto* patch = std::get_if<Patch>(&p.data)) {
                    for (PatchPoint& point : patch->points) {
                        if (same(point.position)) point.position = point.position + offset;
                    }
                    return {};
                }
                auto* brush = std::get_if<Brush>(&p.data);
                if (!brush) return {};
                const std::vector<Vec3> mine = corners_of(build_shape(*brush));
                return std::any_of(mine.begin(), mine.end(), same) ? move_corners(*brush, corners, offset, lock) : Status();
            });
        });
        break;
    }
    }
    error_ = editor_.live_error();
}

void Tools::finish(const PaneInput& pane) {
    const Drag was = drag_;
    switch (was) {
    case Drag::none: break;
    case Drag::box: {
        const double x0 = std::min(press_x_, pane.x), x1 = std::max(press_x_, pane.x), y0 = std::min(press_y_, pane.y), y1 = std::max(press_y_, pane.y);
        if (tool_ == Tool::points) {
            if (!ImGui::GetIO().KeyCtrl) chosen_grips_.clear();
            for (std::size_t i = 0; i < grips_.size(); ++i) {
                ImVec2 p;
                if (to_screen(pane.view, grips_[i].at, p) && p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1 && std::find(chosen_grips_.begin(), chosen_grips_.end(), i) == chosen_grips_.end()) chosen_grips_.push_back(i);
            }
            break;
        }
        std::vector<ObjectId> found = editor_.inside([&](const Aabb& box) {
            if (box.empty()) return false;
            for (int i = 0; i < 8; ++i) {
                ImVec2 p;
                if (!to_screen(pane.view, corner_of(box, i), p) || p.x < x0 || p.x > x1 || p.y < y0 || p.y > y1) return false;
            }
            return true;
        });
        if (ImGui::GetIO().KeyCtrl) {
            std::vector<ObjectId> all = editor_.selection();
            for (const ObjectId id : found) {
                if (!editor_.selected(id)) all.push_back(id);
            }
            found = std::move(all);
        }
        editor_.select(std::move(found));
        break;
    }
    case Drag::shape:
        level_ = pane.flat() ? level_ : start_.z;
        if (editor_.finish_live()) {
            editor_.select(made_);
            tell_about_sky();
            drag_ = Drag::none;
            done_with_tool();
        } else if (!error_.empty()) {
            editor_.report(Severity::warning, "Nothing was made: " + error_);
        }
        break;
    case Drag::plane:
    case Drag::axis:
        // A copy on top of the original would only be in the way.
        if (offset_ == Vec3{}) {
            editor_.cancel_live();
            break;
        }
        editor_.finish_live();
        if (copy_) editor_.select(made_);
        break;
    case Drag::sweep: break;
    case Drag::push:
        if (offset_ == Vec3{}) {
            editor_.cancel_live();
            break;
        }
        [[fallthrough]];
    case Drag::resize:
    case Drag::turn:
    case Drag::points:
        if (!editor_.finish_live()) offset_ = {};
        if (!error_.empty()) editor_.report(Severity::warning, "This does not work: " + error_);
        break;
    case Drag::opening:
        if (const auto opening = opening_at(pane, false)) {
            cut_opening(*opening);
            drag_ = Drag::none;
            done_with_tool();
        }
        break;
    case Drag::line:
        line_ready_ = length(now_ - start_) > 0.1 && !line_objects_.empty();
        if (line_ready_ && editor_.selection().empty()) editor_.select(line_objects_);
        break;
    }
    drag_ = Drag::none;
    error_.clear();
}

// ---- Things that engineers build

void Tools::change_site(const BuildingSite& changed, Site step) {
    choose(Tool::site);
    site_changed_ = changed;
    site_step_ = step;
}

std::vector<ObjectId> Tools::buildable_under(const PaneInput& pane) const {
    for (const Hit& hit : editor_.visible_hits(pane.view.ray(pane.x, pane.y))) {
        const ObjectId id = editor_.whole(editor_.scene().objects()[hit.object].id);
        if (can_be_built(editor_.document(), id)) return with_parts(editor_.document().content(), id);
        // The first thing that is seen is meant, but not the areas around it.
        if (const auto at = editor_.document().locate(id); at.found() && !editor_.document().content().entities[at.entity].classname().starts_with("trigger_")) return {};
    }
    return {};
}

void Tools::click_site(const PaneInput& pane) {
    if (site_step_ == Site::thing || site_step_ == Site::other_thing) {
        const auto things = buildable_under(pane);
        if (things.empty()) return editor_.report(Severity::info, "Click a block, a shape or a model that engineers will build. The ground and other entities cannot be used.");
        if (site_step_ == Site::thing) {
            if (ImGui::GetIO().KeyCtrl) site_things_.insert(site_things_.end(), things.begin(), things.end());
            else site_things_ = things;
            editor_.select(site_things_);
            site_step_ = ImGui::GetIO().KeyCtrl ? Site::thing : Site::crates;
            return;
        }
        if (editor_.edit("Build something else", [&](MapEdit& e) { return build_instead(editor_.document(), e, site_changed_, things, editor_.extent()); })) {
            editor_.report(Severity::info, "The crates build this now. What they built before is a part of the map again.");
            choose(Tool::select);
        }
        return;
    }
    auto at = entity_place(pane, "misc_constructiblemarker");
    if (!at) return;
    at->z -= 8; // the middle of a small box on the floor
    if (site_step_ == Site::move_crates) {
        if (editor_.edit("Move the crates", [&](MapEdit& e) { return move_crates(editor_.document(), e, site_changed_, *at, editor_.extent()); })) choose(Tool::select);
        return;
    }
    std::erase_if(site_things_, [&](ObjectId id) { return !editor_.document().locate(id).found(); });
    if (site_things_.empty()) {
        site_step_ = Site::thing;
        return;
    }
    TemplateOptions options = site;
    options.id = "bridge";
    options.brushes = site_things_;
    options.crates = *at;
    options.place = *at;
    options.texture = editor_.solid_texture();
    if (editor_.add_objective(options)) {
        editor_.report(Severity::info, "Engineers can build the " + site.name + " now. In the game only the crates are there at first. Select any part of it to change it in the Inspector.");
        site.name.clear();
        choose(Tool::select);
    }
}

void Tools::draw_site(const PaneInput& pane, ImDrawList* list) const {
    const ImU32 orange = ImGui::GetColorU32(colors::selected);
    const auto box_of = [&](const std::vector<ObjectId>& ids) {
        Aabb box;
        for (const ObjectId id : ids) {
            if (const Aabb b = bounds_of(editor_.document(), std::span(&id, 1)); !b.empty()) box.add(b);
            for (const auto slot : {editor_.scene().find(id)}) if (slot) box.add(editor_.scene().objects()[*slot].bounds);
        }
        return box;
    };
    if (site_step_ == Site::thing || site_step_ == Site::other_thing) {
        if (!pane.hovered) return;
        if (const auto things = buildable_under(pane); !things.empty()) draw_box(pane, list, box_of(things), orange, 2);
        return;
    }
    const Aabb thing = box_of(site_step_ == Site::move_crates ? std::vector{site_changed_.built} : site_things_);
    if (!thing.empty()) draw_box(pane, list, thing, orange, 2);
    if (!pane.hovered) return;
    auto at = entity_place(pane, "misc_constructiblemarker");
    if (!at) return;
    at->z -= 8; // the middle of a small box on the floor
    draw_box(pane, list, {*at - Vec3{32, 32, 0}, *at + Vec3{32, 32, 48}}, orange, 2);
    if (!thing.empty()) draw_line(pane, list, *at + Vec3{0, 0, 24}, thing.center(), orange, 2);
}

void Tools::click(const PaneInput& pane) {
    if (tool_ == Tool::site) return click_site(pane);
    const ImGuiIO& io = ImGui::GetIO();
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const auto surface = [&]() -> std::optional<FaceRef> {
        for (const Hit& hit : editor_.visible_hits(ray)) {
            if (hit.side >= 0) return FaceRef{editor_.scene().objects()[hit.object].id, hit.side};
        }
        return std::nullopt;
    };
    if (tool_ == Tool::faces) {
        make_handles(pane);
        if (handle_under(pane)) return;
        const auto face = face_under(pane);
        if (!face) {
            if (!io.KeyCtrl) editor_.select_faces({});
        } else if (ImGui::GetMouseClickedCount(ImGuiMouseButton_Left) == 0 && io.MouseClickedLastCount[ImGuiMouseButton_Left] == 2) {
            select_whole(*face, io.KeyCtrl);
        } else if (io.KeyCtrl) {
            editor_.select_face(*face, true);
        } else {
            editor_.select_faces({*face});
        }
        return;
    }
    if (tool_ == Tool::paint) {
        const auto hits = editor_.visible_hits(ray);
        const auto hit = std::find_if(hits.begin(), hits.end(), [&](const Hit& h) { return editor_.scene().objects()[h.object].primitive != nullptr; });
        if (hit == hits.end()) return editor_.select({});
        const SceneObject& object = editor_.scene().objects()[hit->object];
        const FaceRef face{object.id, hit->side};
        const Brush* brush = object.primitive->brush();
        const auto& names = editor_.document().content().shaders;
        if (io.KeyAlt) {
            const ShaderId shader = brush ? brush->faces[static_cast<std::size_t>(hit->side)].shader : object.primitive->patch() ? object.primitive->patch()->shader : 0;
            editor_.use_texture(names.name(shader));
            if (brush) editor_.copied_face = brush->faces[static_cast<std::size_t>(hit->side)], editor_.copied_format = brush->format;
            return editor_.report(Severity::info, "Took the texture " + names.name(shader) + ".");
        }
        const std::string texture = editor_.settings.texture;
        // Around a corner: the picture goes on where the last side ended.
        if (io.KeyShift && brush && editor_.copied_face && editor_.copied_format == brush->format) {
            const Face from = *editor_.copied_face;
            const auto side = static_cast<std::size_t>(face.side);
            const BrushShape shape = build_shape(*brush);
            if (side < shape.sides.size() && shape.sides[side].size() >= 3) {
                Face now = brush->faces[side];
                now.shader = from.shader;
                wrap_texture(from, now, brush->format, shape.sides[side]);
                const FaceFormat format = brush->format;
                if (editor_.edit("Paint around the corner", [&](MapEdit& e) { return e.change(std::span(&face.brush, 1), [&](Primitive& p) { std::get<Brush>(p.data).faces[side] = now; return Status{}; }); })) editor_.copied_face = now, editor_.copied_format = format;
            }
            return editor_.select_face(face, io.KeyCtrl);
        }
        editor_.edit("Paint", [&](MapEdit& e) { return brush ? e.set_face_shader(face.brush, static_cast<std::size_t>(face.side), texture) : e.set_shader(std::span(&face.brush, 1), texture); });
        // Shift+click on the next side goes on from here.
        if (const auto at = editor_.document().locate(face.brush); at.found() && at.is_primitive()) {
            if (const Brush* now = editor_.document().content().entities[at.entity].primitives[at.primitive]->brush()) editor_.copied_face = now->faces[static_cast<std::size_t>(face.side)], editor_.copied_format = now->format;
        }
        if (brush) editor_.select_face(face, io.KeyCtrl);
        else editor_.select({face.brush});
        return;
    }
    if (draws_shape(tool_)) {
        const auto at = ground(pane);
        if (!at) return;
        start_ = *at;
        make_shape(pane, true);
        level_ = pane.flat() ? level_ : start_.z;
        if (editor_.finish_live()) {
            editor_.select(made_);
            tell_about_sky();
            done_with_tool();
        }
        return;
    }
    if (tool_ == Tool::opening) {
        const auto opening = opening_at(pane, true);
        if (!opening) return editor_.report(Severity::info, "Click a wall. The opening goes through it.");
        cut_opening(*opening);
        return done_with_tool();
    }
    if (tool_ == Tool::entity) return add_entity(pane);
    if (tool_ == Tool::path) return add_path_point(pane);
    if (tool_ == Tool::points) {
        make_handles(pane);
        if (const Handle* handle = handle_under(pane)) {
            if (handle->kind != HandleKind::point) return;
            const auto it = std::find(chosen_grips_.begin(), chosen_grips_.end(), handle->point);
            const bool had = it != chosen_grips_.end();
            if (!io.KeyCtrl) chosen_grips_ = {handle->point};
            else if (had) chosen_grips_.erase(it);
            else chosen_grips_.push_back(handle->point);
            return;
        }
        chosen_grips_.clear();
    }
    if (tool_ == Tool::cut) line_ready_ = false;
    // A press on an arrow that did not move far enough for a drag must not lose the selection.
    if (tool_ == Tool::select || tool_ == Tool::rotate) {
        make_handles(pane);
        if (const Handle* handle = handle_under(pane); handle && handle->kind != HandleKind::dot) return;
    }
    if (io.KeyShift) {
        if (const auto face = surface()) editor_.select_face(*face, io.KeyCtrl);
        return;
    }
    const auto id = editor_.pick(ray, !io.KeyCtrl, pane.flat());
    if (!id) {
        if (!io.KeyCtrl) editor_.select({});
    } else if (io.KeyCtrl) {
        editor_.toggle(*id);
    } else {
        // A group or a prefab counts as one thing, until a second click on the same place.
        const std::vector<ObjectId> all = with_parts(editor_.document().content(), *id);
        const bool had = all.size() > 1 && editor_.selection().size() == all.size() && editor_.selected(*id);
        editor_.select(had ? std::vector<ObjectId>{*id} : all);
    }
}

// ---- Openings

std::optional<Tools::Opening> Tools::opening_at(const PaneInput& pane, bool one_click) const {
    Vec3 normal = wall_normal_, a = start_, b = now_;
    const Ray ray = pane.view.ray(pane.x, pane.y);
    if (one_click) {
        const auto hits = editor_.visible_hits(ray);
        if (hits.empty() || hits.front().side < 0) return std::nullopt;
        const Brush* brush = editor_.scene().objects()[hits.front().object].primitive->brush();
        normal = brush->faces[static_cast<std::size_t>(hits.front().side)].plane().normal;
        a = b = tidy(ray.origin + ray.direction * hits.front().distance);
    } else if (!wall_) {
        return std::nullopt;
    }
    const bool upright = std::abs(normal.z) < 0.7;
    const Vec3 right = normalized(upright ? cross(Vec3{0, 0, 1}, normal) : cross(Vec3{0, 1, 0}, normal)), up = cross(normal, right);
    const auto grid = [&](double v) { return std::round(v / editor_.settings.grid_size) * editor_.settings.grid_size; };
    double u0 = dot(a, right), u1 = dot(b, right), v0 = dot(a, up), v1 = dot(b, up);
    if (one_click) {
        const double w = window_opening_ ? window_width_ : door_width_, h = window_opening_ || !upright ? window_height_ : door_height_;
        u0 = grid(u0 - w / 2);
        u1 = u0 + w;
        if (window_opening_ || !upright) {
            v0 = grid(v0 - h / 2);
        } else {
            // A door stands on the floor in front of the wall.
            const Vec3 before = a + normal * 1;
            double floor = 1e9;
            for (const Hit& hit : editor_.scene().pick({before, {0, 0, -1}})) floor = std::min(floor, hit.distance);
            v0 = floor < 1024 ? dot(before - Vec3{0, 0, floor}, up) : grid(v0 - h / 2);
        }
        v1 = v0 + h;
    } else {
        u0 = grid(u0), u1 = grid(u1), v0 = grid(v0), v1 = grid(v1);
        const std::vector<double> typed = typed_numbers();
        if (!typed.empty() && typed[0] > 0) u1 = u0 + (u1 < u0 ? -typed[0] : typed[0]);
        if (typed.size() > 1 && typed[1] > 0) v1 = v0 + (v1 < v0 ? -typed[1] : typed[1]);
    }
    if (u0 > u1) std::swap(u0, u1);
    if (v0 > v1) std::swap(v0, v1);
    if (u1 - u0 < 0.5 || v1 - v0 < 0.5) return std::nullopt;
    const double w = dot(a, normal);
    const auto point = [&](double u, double v) { return right * u + up * v + normal * w; };
    Opening out;
    out.corners[0] = point(u0, v0);
    out.corners[1] = point(u1, v0);
    out.corners[2] = point(u1, v1);
    out.corners[3] = point(u0, v1);
    out.inwards = -normal;
    // Every wall behind that touches this one gets the same hole.
    Aabb behind;
    for (const Vec3 c : out.corners) {
        behind.add(c);
        behind.add(c + out.inwards * 512);
    }
    const std::vector<ObjectId> brushes = editor_.touching(behind);
    out.depth = std::max(wall_thickness(editor_.document(), brushes, a, out.inwards), wall_thickness(editor_.document(), brushes, point((u0 + u1) / 2, (v0 + v1) / 2), out.inwards));
    if (out.depth <= 0) return std::nullopt;
    out.depth = std::min(out.depth, 512.0);
    return out;
}

void Tools::cut_opening(const Opening& o) {
    std::vector<Vec3> points;
    for (const Vec3 c : o.corners) {
        points.push_back(c - o.inwards * 0.0);
        points.push_back(c + o.inwards * o.depth);
    }
    const auto hole = make_hull(points, 0, editor_.document().content().brush_format);
    if (!hole) return;
    Aabb box;
    for (const Vec3 p : points) box.add(p);
    const std::vector<ObjectId> brushes = editor_.touching(box);
    if (editor_.edit(window_opening_ ? "Cut window" : "Cut door", [&](MapEdit& e) -> Status {
            const auto count = carve(editor_.document(), e, std::span(&*hole, 1), brushes);
            if (!count) return count.error();
            return *count > 0 ? Status() : Status(Error{ErrorCode::invalid_argument, "there is no wall here.", "", "Click a brush."});
        })) editor_.select({});
}

// ---- Cutting in two

std::optional<Plane> Tools::cut_plane() const {
    const Vec3 normal = normalized(cross(now_ - start_, plane_normal_));
    if (length(normal) < 0.5) return std::nullopt;
    return Plane{normal, dot(normal, start_)};
}

void Tools::apply_cut(Keep keep) {
    const auto plane = cut_plane();
    if (!plane) return;
    std::vector<ObjectId> made;
    const std::vector<ObjectId> ids = editor_.selection().empty() ? line_objects_ : editor_.selection();
    if (editor_.edit("Cut", [&](MapEdit& e) -> Status {
            auto parts = split(editor_.document(), e, ids, *plane, keep);
            if (!parts) return parts.error();
            made = std::move(*parts);
            return {};
        })) {
        editor_.select(std::move(made));
        line_ready_ = false;
        done_with_tool();
    }
}

// ---- Entities

std::optional<Vec3> Tools::entity_place(const PaneInput& pane, std::string_view classname) const {
    const EntityClass* c = editor_.catalogue->find(classname);
    const Aabb box = c && !c->box.empty() ? c->box : Aabb{{-8, -8, -8}, {8, 8, 8}};
    const auto grid = [&](double v) { return std::round(v / editor_.settings.grid_size) * editor_.settings.grid_size; };
    if (pane.flat()) {
        Vec3 p = *ground(pane);
        for (int i = 0; i < 3; ++i) p[i] = std::abs(pane.view.forward[i]) > 0.5 && i != 2 ? p[i] : grid(p[i]);
        if (std::abs(pane.view.forward.z) > 0.5) p.z = level_ - box.min.z;
        return p;
    }
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const auto hits = editor_.visible_hits(ray);
    Vec3 normal{0, 0, 1}, at;
    if (hits.empty()) {
        const auto plane = on_plane(pane, {0, 0, level_}, {0, 0, 1});
        if (!plane) return std::nullopt;
        at = *plane;
    } else {
        at = ray.origin + ray.direction * hits.front().distance;
        const SceneObject& object = editor_.scene().objects()[hits.front().object];
        if (object.primitive && object.primitive->brush() && hits.front().side >= 0) normal = object.primitive->brush()->faces[static_cast<std::size_t>(hits.front().side)].plane().normal;
    }
    // A lamp on the floor lights only the floor.
    if (classname.starts_with("light")) at = at + normal * 64;
    // Far enough from the surface that its box touches it.
    double reach = 0;
    for (int i = 0; i < 8; ++i) reach = std::max(reach, -dot(corner_of(box, i), normal));
    Vec3 p = at;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(normal[i]) < 0.7) p[i] = grid(p[i]);
    }
    return tidy(p + normal * reach);
}

// Players start looking the way the camera looks.
bool turns_with_view(std::string_view name) { return name.starts_with("team_CTF_") || name.starts_with("info_player"); }
double Tools::start_yaw() const { return std::round(view_yaw / 45) * 45; }

void Tools::add_entity(const PaneInput& pane) {
    if (!entity_key_.empty() && entity_value_.empty()) return editor_.report(Severity::warning, entity_key_ == "model" ? "Choose a model in Assets first, then click here again." : "Choose a sound in Assets first, then click here again.");
    const auto at = entity_place(pane, entity_);
    if (!at) return;
    const double angle = turns_with_view(entity_) ? start_yaw() : 0;
    ObjectId made = 0;
    bool extra = false;
    if (editor_.edit(("Place " + entity_).c_str(), [&](MapEdit& e) -> Status {
            const auto entity = add_point_entity(e, *editor_.catalogue, entity_, *at, angle < 0 ? angle + 360 : angle);
            if (!entity) return entity.error();
            made = *entity;
            // The game stops without these two, so the first spawn point brings them along.
            if (entity_.starts_with("team_CTF_")) {
                const auto& all = editor_.document().content().entities;
                if (std::none_of(all.begin(), all.end(), [](const Entity& x) { return iequals(x.classname(), "team_WOLF_objective"); })) {
                    if (auto s = apply_fix(e, made, Fix::add_spawn_area); !s) return s;
                    extra = true;
                }
                if (!has_view(editor_.document().content())) {
                    if (auto s = apply_fix(e, made, Fix::add_view); !s) return s;
                    extra = true;
                }
            }
            if (!entity_key_.empty()) {
                if (auto s = e.set_key(made, entity_key_, entity_value_); !s) return s;
            }
            return editor_.active_layer > 0 ? e.set_layer(std::span(&made, 1), editor_.active_layer) : Status();
        })) {
        editor_.select({made});
        if (extra) editor_.report(Severity::info, "The spawn area and the view for spectators, which the game needs, came with it.");
        done_with_tool();
    }
}

void Tools::add_path_point(const PaneInput& pane) {
    const auto at = entity_place(pane, "info_train_spline_main");
    if (!at) return;
    ObjectId made = 0;
    const MapContent& map = editor_.document().content();
    const auto last = editor_.document().locate(last_path_);
    if (editor_.edit("Add path point", [&](MapEdit& e) -> Status {
            // SP_info_train_spline_main in g_mover.c: a name, the next point as target, and control points.
            const auto point = add_point_entity(e, *editor_.catalogue, "info_train_spline_main", *at);
            if (!point) return point.error();
            made = *point;
            const std::string name = unused_name(map, "path");
            if (auto s = e.set_key(made, "targetname", name); !s) return s;
            if (!last.found()) return {};
            if (auto s = e.set_key(last_path_, "target", name); !s) return s;
            if (!curved_) return {};
            const Vec3 from = place_of(last.entity);
            // Goes on in the direction that the path had, so that the corner is round.
            Vec3 bend = (from + *at) * 0.5;
            for (const EntityLink& link : links_) {
                if (link.kind == EntityLink::Kind::path && link.to == last_path_) {
                    const Vec3 before = link.controls.empty() ? place_of(link.from_entity) : link.controls.back();
                    bend = from + normalized(from - before) * (length(*at - from) / 2);
                }
            }
            for (int i = 0; i < 3; ++i) bend[i] = std::round(bend[i]);
            const auto control = add_point_entity(e, *editor_.catalogue, "info_train_spline_control", bend);
            if (!control) return control.error();
            const std::string control_name = unused_name(map, "path_control");
            if (auto s = e.set_key(*control, "targetname", control_name); !s) return s;
            return e.set_key(last_path_, "control", control_name);
        })) {
        last_path_ = made;
        editor_.select({made});
    }
}

Vec3 Tools::place_of(std::uint32_t index) const {
    const Entity& entity = editor_.document().content().entities[index];
    if (entity.primitives.empty()) return entity_transform(entity).origin;
    Aabb box;
    for (const PrimitivePtr& p : entity.primitives) {
        if (const auto slot = editor_.scene().find(p->id)) box.add(editor_.scene().objects()[*slot].bounds);
    }
    return box.center();
}

// ---- What is drawn over the map

void draw_map_line(const PaneInput& pane, ImDrawList* list, Vec3 a, Vec3 b, ImU32 color, float width) { draw_line(pane, list, a, b, color, width); }

void Tools::draw_links(const PaneInput& pane, ImDrawList* list) {
    const std::uint64_t state = editor_.document().history().state() * 2 + (editor_.live_active() ? 1 : 0);
    // During a drag the ends of the lines follow by themselves. Only bends need a new look.
    if (links_version_ != state || links_document_ != editor_.document_version || (editor_.live_active() && links_.size() + facings_.size() < 1000)) {
        links_version_ = state;
        links_document_ = editor_.document_version;
        links_ = find_links(editor_.document().content());
        facings_ = find_facings(editor_.document().content());
    }
    const bool many = links_.size() > 400;
    const double seconds = ImGui::GetTime();
    for (const EntityLink& link : links_) {
        const bool mine = editor_.selected(link.from) || editor_.selected(link.to);
        if (!mine && (many || !editor_.settings.entities)) continue;
        if (std::max(link.from_entity, link.to_entity) >= editor_.document().content().entities.size()) continue;
        const Vec3 from = place_of(link.from_entity), to = place_of(link.to_entity);
        const ImVec4 base = link.kind == EntityLink::Kind::path ? ImVec4{0.95f, 0.8f, 0.3f, 1} : link.kind == EntityLink::Kind::control ? ImVec4{0.95f, 0.8f, 0.3f, 0.45f} : ImVec4{0.4f, 0.85f, 0.9f, 1};
        const ImU32 color = ImGui::GetColorU32({base.x, base.y, base.z, base.w * (mine ? 1.0f : 0.5f)});
        if (link.kind == EntityLink::Kind::path) {
            Vec3 last = from;
            for (int i = 1; i <= 32; ++i) {
                const Vec3 next = path_point(from, link.controls, to, i / 32.0);
                draw_line(pane, list, last, next, color, mine ? 2.5f : 1.5f);
                last = next;
            }
            if (play_path_) {
                ImVec2 p;
                if (to_screen(pane.view, path_point(from, link.controls, to, std::fmod(seconds / 2, 1.0)), p)) list->AddCircleFilled({pane.corner.x + p.x, pane.corner.y + p.y}, ImGui::GetFontSize() * 0.4f, ImGui::GetColorU32(colors::selected));
            }
        } else {
            draw_line(pane, list, from, to, color, mine ? 2.0f : 1.0f);
        }
        // An arrow in the middle shows the direction.
        ImVec2 a, b;
        const Vec3 half = path_point(from, link.controls, to, 0.5), after = path_point(from, link.controls, to, 0.52);
        if (link.kind != EntityLink::Kind::control && to_screen(pane.view, half, a) && to_screen(pane.view, after, b)) {
            const float x = b.x - a.x, y = b.y - a.y, size = std::hypot(x, y);
            if (size > 0.01f) {
                const float s = ImGui::GetFontSize() * 0.45f, dx = x / size * s, dy = y / size * s;
                const ImVec2 at{pane.corner.x + a.x, pane.corner.y + a.y};
                list->AddTriangleFilled({at.x + dx, at.y + dy}, {at.x - dx - dy, at.y - dy + dx}, {at.x - dx + dy, at.y - dy - dx}, color);
            }
        }
    }
}

// An arrow in the colour of the team, from the marker to where the player will look.
void draw_facing(const PaneInput& pane, ImDrawList* list, Vec3 origin, Vec3 direction, ImU32 color) {
    const Vec3 start = origin + direction * 16, end = origin + direction * 72;
    ImVec2 a, b;
    if (!pane.flat() && dot(start - pane.view.eye, pane.view.forward) < 1) return;
    if (!pane.flat() && dot(end - pane.view.eye, pane.view.forward) < 1) return;
    if (!to_screen(pane.view, start, a) || !to_screen(pane.view, end, b)) return;
    // The head lies flat on the ground, so that the view from above and from the side both show it.
    Vec3 side = cross(direction, {0, 0, 1});
    if (length(side) < 0.01) side = {1, 0, 0};
    side = normalized(side) * 14;
    const Vec3 neck = origin + direction * 46;
    const ImU32 dark = IM_COL32(0, 0, 0, 170);
    draw_line(pane, list, start, neck, dark, 7);
    ImVec2 p, q, r;
    if (to_screen(pane.view, end, p) && to_screen(pane.view, neck + side, q) && to_screen(pane.view, neck - side, r)) {
        for (ImVec2* at : {&p, &q, &r}) at->x += pane.corner.x, at->y += pane.corner.y;
        list->AddTriangle(p, q, r, dark, 5);
        draw_line(pane, list, start, neck, color, 4);
        // Seen from the side it would be nothing but a line.
        list->AddTriangle(p, q, r, color, 2.5f);
        list->AddTriangleFilled(p, q, r, color);
    }
}

ImU32 facing_color(std::string_view kind) {
    if (iequals(kind, "team_CTF_bluespawn")) return IM_COL32(90, 165, 255, 255);
    if (iequals(kind, "team_CTF_redspawn")) return IM_COL32(255, 95, 80, 255);
    return IM_COL32(120, 220, 140, 255);
}

void Tools::draw_facings(const PaneInput& pane, ImDrawList* list) const {
    if (editor_.settings.view_mode == "game") return; // only what a player sees
    const auto& entities = editor_.document().content().entities;
    int checked = 0;
    for (const Facing& f : facings_) {
        if (f.entity >= entities.size()) continue;
        // Neither outside the picture, nor so small that it only hides the marker.
        if (!pane.flat() && dot(f.origin - pane.view.eye, pane.view.forward) < 1) continue;
        ImVec2 a, b;
        if (!to_screen(pane.view, f.origin, a) || !to_screen(pane.view, f.origin + Vec3{0, 0, 1} * 40, b)) continue;
        const float wide = static_cast<float>(pane.view.width), high = static_cast<float>(pane.view.height), room = 200;
        if (a.x < -room || a.y < -room || a.x > wide + room || a.y > high + room) continue;
        ImVec2 c;
        if (!to_screen(pane.view, f.origin + Vec3{1, 1, 0} * 28, c) || std::max(std::hypot(b.x - a.x, b.y - a.y), std::hypot(c.x - a.x, c.y - a.y)) < 8) continue;
        const Entity& entity = entities[f.entity];
        const bool mine = editor_.selected(entity.id);
        if ((!mine && !editor_.settings.entities) || !editor_.scene().find(entity.id)) continue;
        // Not through walls. In a map with hundreds of them the far ones do without.
        if (!pane.flat() && !mine) {
            const Vec3 way = f.origin + f.direction * 40 - pane.view.eye;
            const double away = length(way);
            if (dot(way, pane.view.forward) < 1 || away > 6000 || ++checked > 200) continue;
            const auto hits = editor_.visible_hits({pane.view.eye, way * (1 / away)});
            if (std::any_of(hits.begin(), hits.end(), [&](const Hit& h) { return h.distance < away - 8 && editor_.scene().objects()[h.object].primitive; })) continue;
        }
        draw_facing(pane, list, f.origin, f.direction, mine ? ImGui::GetColorU32(colors::selected) : facing_color(entity.classname()));
    }
}

void Tools::draw_measure(const PaneInput& pane, ImDrawList* list) const {
    const ImVec2 mouse{pane.corner.x + static_cast<float>(pane.x) + ImGui::GetFontSize() * 1.3f, pane.corner.y + static_cast<float>(pane.y) + ImGui::GetFontSize()};
    std::string text;
    switch (drag_) {
    case Drag::shape: text = text_of(box_.size()); break;
    case Drag::plane:
    case Drag::axis:
    case Drag::points:
        for (int i = 0; i < 3; ++i) {
            if (offset_[i] != 0) text += (text.empty() ? "" : "  ") + std::string(axis_names[i]) + " " + (offset_[i] > 0 ? "+" : "") + text_of(offset_[i]);
        }
        if (text.empty()) text = "0";
        break;
    case Drag::resize: text = std::string(axis_names[axis_]) + " " + text_of(box_.max[axis_] - box_.min[axis_] + (upper_ ? 1 : -1) * offset_[axis_]); break;
    case Drag::turn: text = text_of(offset_[axis_]) + " degrees"; break;
    case Drag::opening:
        if (const auto o = opening_at(pane, false)) text = text_of(length(o->corners[1] - o->corners[0])) + " x " + text_of(length(o->corners[3] - o->corners[0]));
        break;
    case Drag::line: text = text_of(length(now_ - start_)); break;
    default: return;
    }
    if (!typed_.empty()) text += "   typed: " + typed_;
    if (!error_.empty()) text += "\n" + error_;
    label(list, mouse, text, ImGui::GetColorU32(error_.empty() ? colors::text : colors::warning));
}

void Tools::select_whole(const FaceRef& face, bool add) {
    std::vector<FaceRef> all = add ? editor_.faces() : std::vector<FaceRef>();
    const auto at = editor_.document().locate(face.brush);
    if (!at.found() || !at.is_primitive()) return;
    const Brush* brush = editor_.document().content().entities[at.entity].primitives[at.primitive]->brush();
    if (!brush) return;
    for (std::size_t i = 0; i < brush->faces.size(); ++i) {
        const FaceRef one{face.brush, static_cast<int>(i)};
        if (one != face && std::find(all.begin(), all.end(), one) == all.end()) all.push_back(one);
    }
    std::erase(all, face);
    all.push_back(face); // the arrow stays on the side that was clicked
    editor_.select_faces(std::move(all));
}

void Tools::draw_face(const PaneInput& pane, ImDrawList* list, const FaceRef& f, ImU32 line, ImU32 fill) const {
    const auto slot = editor_.scene().find(f.brush);
    const Brush* brush = slot && editor_.scene().objects()[*slot].primitive ? editor_.scene().objects()[*slot].primitive->brush() : nullptr;
    if (!brush) return;
    const BrushShape shape = build_shape(*brush);
    if (static_cast<std::size_t>(f.side) >= shape.sides.size()) return;
    const auto& side = shape.sides[static_cast<std::size_t>(f.side)];
    if (fill != 0) {
        // Only when all corners are in front of the camera.
        list->PathClear();
        ImVec2 p;
        for (const Vec3& corner : side) {
            if (to_screen(pane.view, corner, p)) list->PathLineTo({pane.corner.x + p.x, pane.corner.y + p.y});
        }
        if (list->_Path.Size == static_cast<int>(side.size())) list->PathFillConvex(fill);
        else list->PathClear();
    }
    for (std::size_t i = 0; i < side.size(); ++i) draw_line(pane, list, side[i], side[(i + 1) % side.size()], line, 2.5f);
}

void Tools::update_solids() {
    if (solids_job_ || editor_.live_active() || (solids_version_ == editor_.selection_version && solids_assets_ == editor_.assets.get())) return;
    solids_version_ = editor_.selection_version, solids_assets_ = editor_.assets.get();
    solids_.clear();
    const MapContent& map = editor_.document().content();
    if (!editor_.assets || map.entities.empty() || editor_.selection().size() > 50) return;
    MapContent some;
    some.shaders = map.shaders;
    some.entities.emplace_back(); // the world, which gets the shapes
    for (const ObjectId id : editor_.selection()) {
        const auto at = editor_.document().locate(id);
        if (at.found() && !at.is_primitive() && solidity_of(map.entities[at.entity]) != Solidity::none) some.entities.push_back(map.entities[at.entity]);
    }
    if (some.entities.size() < 2) return;
    solids_job_ = editor_.jobs.submit("Shape of models", [this, some = std::move(some), files = editor_.assets, version = solids_version_, &back = editor_.jobs](Job&) mutable {
        add_solids(some, *files->vfs, files->shaders);
        std::vector<std::pair<Vec3, Vec3>> lines;
        for (const PrimitivePtr& p : some.entities[0].primitives) {
            const BrushShape shape = build_shape(*p->brush());
            for (const auto& side : shape.sides) {
                for (std::size_t i = 0; i < side.size(); ++i) {
                    // Each edge belongs to two sides.
                    const Vec3 a = side[i], b = side[(i + 1) % side.size()];
                    if (a.x < b.x || (a.x == b.x && (a.y < b.y || (a.y == b.y && a.z < b.z)))) lines.emplace_back(a, b);
                }
            }
        }
        back.post_to_main([this, lines = std::move(lines), version]() mutable {
            solids_job_.reset();
            if (version == editor_.selection_version) solids_ = std::move(lines);
        });
    });
}

void Tools::draw(const PaneInput& pane, ImDrawList* list) {
    if (draw_more) draw_more(pane, list);
    if (tool_ == Tool::bots || editor_.settings.show_bots) bots.draw(pane, list, tool_ == Tool::bots);
    if (tool_ == Tool::bots) return;
    if (tool_ == Tool::terrain) return terrain.draw(pane, list);
    draw_links(pane, list);
    if (tool_ == Tool::site) return draw_site(pane, list);
    if (tool_ == Tool::vehicle) return vehicle.draw(pane, list);
    if (is_quick(tool_)) {
        quick.view_yaw = view_yaw;
        return quick.draw(pane, list);
    }
    if (tool_ == Tool::roadblock || tool_ == Tool::cargo) return vehicle_extra.draw(pane, list);
    update_solids();
    if (!editor_.live_active() && solids_version_ == editor_.selection_version) {
        for (const auto& [a, b] : solids_) draw_line(pane, list, a, b, IM_COL32(90, 230, 130, 200), 1.5f);
    }
    draw_facings(pane, list);
    const ImVec2 corner = pane.corner;
    const float unit = ImGui::GetFontSize();
    const ImU32 orange = ImGui::GetColorU32(colors::selected);
    // The selected sides.
    if (editor_.faces().size() <= 500) {
        for (const FaceRef& f : editor_.faces()) draw_face(pane, list, f, orange, tool_ == Tool::faces ? IM_COL32(255, 165, 50, 45) : 0);
    }
    if (tool_ == Tool::faces && pane.hovered && !pressed_) {
        if (const auto face = face_under(pane)) draw_face(pane, list, *face, IM_COL32(255, 255, 255, 190), IM_COL32(255, 255, 255, 25));
    }
    if (drag_ == Drag::push && pane.number == pane_) draw_line(pane, list, start_, start_ + offset_, orange, 3);
    if (drag_ != Drag::none && pane.number == pane_) {
        if (drag_ == Drag::box) {
            const ImVec2 a{corner.x + static_cast<float>(press_x_), corner.y + static_cast<float>(press_y_)}, b{corner.x + static_cast<float>(pane.x), corner.y + static_cast<float>(pane.y)};
            const ImVec2 low{std::min(a.x, b.x), std::min(a.y, b.y)}, high{std::max(a.x, b.x), std::max(a.y, b.y)};
            list->AddRectFilled(low, high, IM_COL32(90, 160, 220, 40));
            list->AddRect(low, high, ImGui::GetColorU32(colors::accent));
        }
        if (drag_ == Drag::axis || drag_ == Drag::resize) {
            const ImU32 color = ImGui::GetColorU32(axis_colors[axis_]);
            draw_line(pane, list, start_ - axis_of(axis_) * 4096, start_ + axis_of(axis_) * 4096, color, 1);
        }
        if (drag_ == Drag::turn) {
            const Vec3 middle = box_.center();
            const auto points = ring_points(middle, axis_, ring_radius(pane.view, middle));
            for (std::size_t i = 0; i + 1 < points.size(); ++i) draw_line(pane, list, points[i], points[i + 1], ImGui::GetColorU32(axis_colors[axis_]), 2);
            draw_line(pane, list, middle, start_, ImGui::GetColorU32(ImGuiCol_TextDisabled), 1);
            draw_line(pane, list, middle, now_, orange, 1.5f);
        }
    }
    const bool show_opening = tool_ == Tool::opening && ((drag_ == Drag::opening && pane.number == pane_) || (drag_ == Drag::none && pane.hovered));
    if (show_opening) {
        if (const auto o = opening_at(pane, drag_ == Drag::none)) {
            for (int i = 0; i < 4; ++i) {
                const Vec3 a = o->corners[i], b = o->corners[(i + 1) % 4], in = o->inwards * o->depth;
                draw_line(pane, list, a, b, orange, 2.5f);
                draw_line(pane, list, a + in, b + in, orange, 1);
                draw_line(pane, list, a, a + in, orange, 1);
            }
        }
    }
    if (draws_shape(tool_) && drag_ == Drag::none && pane.hovered) {
        // Where the first corner will be.
        if (const auto at = ground(pane)) {
            Vec3 p = snap(*at);
            if (!pane.flat()) p.z = at->z;
            const double size = editor_.settings.grid_size;
            for (int i = 0; i < 3; ++i) draw_line(pane, list, p - axis_of(i) * (i == 2 ? 0 : size * 2), p + axis_of(i) * size * 2, ImGui::GetColorU32(axis_colors[i]), 2);
        }
    }
    if ((tool_ == Tool::entity || tool_ == Tool::path) && pane.hovered) {
        const std::string name = tool_ == Tool::path ? "info_train_spline_main" : entity_;
        if (const auto at = entity_place(pane, name)) {
            const EntityClass* c = editor_.catalogue->find(name);
            Aabb box = c && !c->box.empty() ? c->box : Aabb{{-8, -8, -8}, {8, 8, 8}};
            box.min = box.min + *at;
            box.max = box.max + *at;
            draw_box(pane, list, box, orange, 2);
            if (const double yaw = start_yaw(); turns_with_view(name)) draw_facing(pane, list, *at, {std::cos(yaw * std::numbers::pi / 180), std::sin(yaw * std::numbers::pi / 180), 0}, orange);
            if (const auto last = editor_.document().locate(last_path_); tool_ == Tool::path && last.found()) draw_line(pane, list, place_of(last.entity), *at, orange, 1);
        }
    }
    if (tool_ == Tool::cut && ((drag_ == Drag::line && pane.number == pane_) || line_ready_)) {
        draw_line(pane, list, start_, now_, orange, 2.5f);
        if (const auto plane = cut_plane()) {
            // A short mark on the side that "in front" means.
            const Vec3 middle = (start_ + now_) * 0.5;
            const double size = pixel_size(pane.view, middle) * unit * 2;
            draw_line(pane, list, middle, middle + plane->normal * size, ImGui::GetColorU32(colors::accent), 3);
            ImVec2 p;
            if (to_screen(pane.view, middle + plane->normal * (size * 1.2), p)) label(list, {corner.x + p.x, corner.y + p.y}, "A", ImGui::GetColorU32(colors::accent));
            const Vec3 in = plane_normal_ * (pane.flat() ? 0 : -1);
            Aabb box = bounds_of(editor_.document(), line_objects_);
            const double depth = box.empty() ? 0 : std::abs(dot(box.size(), Vec3{std::abs(in.x), std::abs(in.y), std::abs(in.z)}));
            draw_line(pane, list, start_, start_ + in * depth, orange, 1);
            draw_line(pane, list, now_, now_ + in * depth, orange, 1);
            draw_line(pane, list, start_ + in * depth, now_ + in * depth, orange, 1);
        }
    }

    find_grips();
    make_handles(pane);
    const Handle* hot = pane.hovered && !pressed_ ? handle_under(pane) : nullptr;
    const auto at_screen = [&](ImVec2 p) { return ImVec2{corner.x + p.x, corner.y + p.y}; };
    for (const Handle& h : handles_) {
        const bool on = &h == hot;
        const ImU32 color = on || h.kind == HandleKind::push ? orange : ImGui::GetColorU32(axis_colors[h.axis]);
        const ImVec2 a = at_screen(h.at), b = at_screen(h.end);
        if (h.kind == HandleKind::dot) {
            const float r = unit * (on ? 0.42f : 0.32f);
            list->AddRectFilled({a.x - r, a.y - r}, {a.x + r, a.y + r}, IM_COL32(20, 22, 26, 255), 2);
            list->AddRectFilled({a.x - r + 1.5f, a.y - r + 1.5f}, {a.x + r - 1.5f, a.y + r - 1.5f}, on ? orange : IM_COL32(240, 240, 240, 255), 2);
        } else if (h.kind == HandleKind::arrow || h.kind == HandleKind::push) {
            const float x = b.x - a.x, y = b.y - a.y, size = std::hypot(x, y);
            if (size < shortest_arrow()) continue; // it points at the viewer
            const float s = unit * 0.55f, dx = x / size * s, dy = y / size * s;
            list->AddLine(a, b, IM_COL32(20, 22, 26, 200), on ? 7.0f : 5.5f);
            list->AddLine(a, b, color, on ? 4.5f : 3.0f);
            list->AddTriangleFilled({b.x + dx * 1.4f, b.y + dy * 1.4f}, {b.x - dx * 0.2f - dy * 0.8f, b.y - dy * 0.2f + dx * 0.8f}, {b.x - dx * 0.2f + dy * 0.8f, b.y - dy * 0.2f - dx * 0.8f}, color);
        } else if (h.kind == HandleKind::ring) {
            const Vec3 middle = editor_.selection_bounds().center();
            const auto points = ring_points(middle, h.axis, ring_radius(pane.view, middle));
            for (std::size_t i = 0; i + 1 < points.size(); ++i) draw_line(pane, list, points[i], points[i + 1], color, on ? 4.5f : 2.5f);
        } else {
            const bool chosen = std::find(chosen_grips_.begin(), chosen_grips_.end(), h.point) != chosen_grips_.end();
            const float r = unit * (on ? 0.38f : 0.27f);
            list->AddRectFilled({a.x - r, a.y - r}, {a.x + r, a.y + r}, IM_COL32(20, 22, 26, 255));
            list->AddRectFilled({a.x - r + 1.5f, a.y - r + 1.5f}, {a.x + r - 1.5f, a.y + r - 1.5f}, on || chosen ? orange : ImGui::GetColorU32(colors::accent));
        }
    }
    if (pane.number == pane_ && drag_ != Drag::none) {
        if (drag_ == Drag::shape) draw_box(pane, list, box_, IM_COL32(255, 255, 255, 110), 1);
        draw_measure(pane, list);
    } else if (hot && hot->kind == HandleKind::push) {
        label(list, {corner.x + static_cast<float>(pane.x) + unit * 1.3f, corner.y + static_cast<float>(pane.y) + unit}, editor_.faces().size() > 1 ? "Drag to push all selected faces" : "Drag to push this face", ImGui::GetColorU32(ImGuiCol_Text));
    } else if (hot && (hot->kind == HandleKind::dot || hot->kind == HandleKind::arrow)) {
        const Aabb box = editor_.selection_bounds();
        const std::string text = hot->kind == HandleKind::dot ? "Drag to resize, " + std::string(axis_names[hot->axis]) + " is " + text_of(box.size()[hot->axis]) : std::string("Drag to move along ") + axis_names[hot->axis];
        label(list, {corner.x + static_cast<float>(pane.x) + unit * 1.3f, corner.y + static_cast<float>(pane.y) + unit}, text, ImGui::GetColorU32(ImGuiCol_Text));
    }
}

std::string Tools::hint(const PaneInput& pane) const {
    const char* camera = pane.flat() ? "" : "   |   Hold the right button and W A S D to fly";
    if (drag_ != Drag::none && drag_ != Drag::box && drag_ != Drag::sweep && drag_ != Drag::line) return "Type a number for an exact value, hold Ctrl to leave the grid, Escape cancels";
    if (tool_ == Tool::bots) return bots.hint() + camera;
    if (tool_ == Tool::terrain) return terrain.hint() + camera;
    if (tool_ == Tool::vehicle) return vehicle.hint() + camera;
    if (is_quick(tool_)) return quick.hint() + camera;
    if (tool_ == Tool::roadblock || tool_ == Tool::cargo) return vehicle_extra.hint() + camera;
    std::string text;
    switch (tool_) {
    case Tool::select:
        text = editor_.selection().empty() ? "Click selects. Choose Room or Block on the left to build. Shift+click selects one side" : editor_.has_brushes() ? "Drag it to move, arrows for one direction, dots to resize. Shift+drag copies, Delete removes, click again goes deeper" : "Drag it to move, arrows for one direction. Shift+drag copies, Delete removes";
        break;
    case Tool::faces: text = editor_.faces().empty() ? "Click a face. Drag across several to take them all" : "Ctrl+click adds one, double click takes the whole block. The arrow pushes. Double-click a texture in Assets to use it"; break;
    case Tool::rotate: text = "Drag a ring to turn. Ctrl turns freely"; break;
    case Tool::points: text = "Click a point, Ctrl+click adds, a frame takes many. Then drag them"; break;
    case Tool::cut: text = line_ready_ ? "Enter keeps both parts. The buttons above keep only one" : "Draw a line across the brush that you want to cut"; break;
    case Tool::paint: text = "Click paints one side. Shift+click goes on around the corner with the picture unbroken. Alt+click takes the texture from a side"; break;
    case Tool::opening: text = "Click a wall for this size, or drag your own"; break;
    case Tool::site:
        text = site_step_ == Site::thing ? "1 of 2: click the thing that engineers will build. Ctrl+click takes several" : site_step_ == Site::crates ? "2 of 2: click where the crates stand. Engineers use their pliers there" : site_step_ == Site::move_crates ? "Click the new place of the crates" : "Click the thing that engineers will build instead";
        break;
    case Tool::entity: text = "Click where it should stand. Shift+click places several"; break;
    case Tool::path: text = "Click the next point. Enter or Escape ends the path"; break;
    case Tool::blocker: text = "Drag on the ground, or click for a standard size. The check marks above say what it stops. Shift keeps the tool"; break;
    case Tool::spiral: text = "Drag on the ground for the circle, or click for a standard size. The first step is where you begin to drag"; break;
    case Tool::stairs:
    case Tool::ramp: text = "Drag on the ground in the direction that goes up, or click for a standard size"; break;
    default: text = "Drag on the ground, or click for a standard size. Shift keeps the tool"; break;
    }
    return text + camera;
}

void Tools::draw_options() {
    Settings& s = editor_.settings;
    const float unit = ImGui::GetFontSize();
    bool save = false;
    const auto number = [&](const char* name, double& value, double low, double high, const char* help) {
        auto v = static_cast<float>(value);
        ImGui::SameLine(0, unit);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(unit * 4.5f);
        if (ImGui::DragFloat((std::string("##") + name).c_str(), &v, 1, static_cast<float>(low), static_cast<float>(high), "%.6g", ImGuiSliderFlags_AlwaysClamp)) value = v;
        save |= ImGui::IsItemDeactivatedAfterEdit();
        tooltip(help);
    };
    const auto texture = [&](const char* name, std::string& value) {
        ImGui::SameLine(0, unit);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::SameLine();
        ImGui::PushID(name);
        if (draw_texture) draw_texture(value, ImGui::GetFrameHeight());
        ImGui::PopID();
        tooltip((value + "\nClick to use the texture that is chosen in Assets. Dragging one here works too.").c_str());
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetDrag::type)) {
                const auto* drag = static_cast<const AssetDrag*>(payload->Data);
                const std::string_view asset = drag->name;
                if (asset.starts_with("textures/")) value = std::string(asset.substr(9)), save = true;
            }
            ImGui::EndDragDropTarget();
        }
        if (&value != &s.texture && ImGui::IsItemClicked()) value = s.texture, save = true;
    };
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + unit * 0.3f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(colors::selected, "%s", info(tool_).name);
    tooltip(info(tool_).help);
    if (tool_ == Tool::bots) {
        bots.draw_options();
        return;
    }
    if (tool_ == Tool::terrain) {
        ImGui::SameLine(0, unit);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Everything for it is in the Ground window.");
        return;
    }
    const auto choice = [&](const char* name, int& value, int mine) {
        ImGui::SameLine();
        ImGui::RadioButton(name, &value, mine);
    };
    switch (tool_) {
    case Tool::bots:
    case Tool::terrain: break; // draw their own
    case Tool::vehicle: vehicle.draw_options(); break;
    case Tool::roadblock:
    case Tool::cargo: vehicle_extra.draw_options(); break;
    case Tool::base:
    case Tool::post:
    case Tool::nest:
    case Tool::supplies: quick.draw_options(); break;
    case Tool::fence:
        quick.draw_options();
        texture("Texture", s.texture);
        break;
    case Tool::select:
    case Tool::rotate: {
        ImGui::SameLine(0, unit);
        if (tool_ == Tool::select && !stairs().empty()) {
            // First in the row, so that it is never cut off.
            const std::vector<FoundStairs> all = stairs();
            bool fit = std::all_of(all.begin(), all.end(), [](const FoundStairs& f) { return f.stairs.fit; });
            if (ImGui::Checkbox("Steps fit the size", &fit)) set_stairs_fit(fit);
            tooltip("When these stairs become higher or lower, new steps are made, as many as they need. Without it the steps are stretched. The height of a step is in the Inspector.");
            ImGui::SameLine();
            bool railing = std::all_of(all.begin(), all.end(), [](const FoundStairs& f) { return f.stairs.railing; });
            if (ImGui::Checkbox("Railing", &railing)) set_stairs_railing(railing);
            tooltip("Posts and a handrail that go along with the steps: on both sides, or on the outside of a spiral.");
            ImGui::SameLine(0, unit);
        }
        ImGui::BeginDisabled(editor_.selection().empty());
        if (ImGui::Button("Turn left")) editor_.turn({0, 0, 1}, 90);
        ImGui::SameLine();
        if (ImGui::Button("Turn right")) editor_.turn({0, 0, 1}, -90);
        ImGui::SameLine();
        if (ImGui::Button("Mirror X")) editor_.flip(0);
        ImGui::SameLine();
        if (ImGui::Button("Mirror Y")) editor_.flip(1);
        ImGui::SameLine();
        if (ImGui::Button("Copy")) editor_.duplicate({s.grid_size, s.grid_size, 0});
        tooltip("Makes a second one beside it. Shift+drag does the same.");
        ImGui::SameLine();
        if (ImGui::Button("Delete")) editor_.delete_selection();
        ImGui::SameLine(0, unit);
        if (ImGui::Button("Group")) editor_.group();
        tooltip("Ties everything that is selected together. One click then selects all of it, and a second click one part. Ctrl+click adds things to the selection.");
        ImGui::SameLine();
        if (ImGui::Button("Ungroup")) editor_.ungroup();
        tooltip("Takes the group apart. Everything in it stays where it is.");
        if (on_make) {
            ImGui::SameLine(0, unit);
            if (ImGui::Button("Break...")) on_make("build.break");
            tooltip("A window, a crate or a wall that explodes, also with a ragged hole while the rest of the wall stays.");
            ImGui::SameLine();
            if (ImGui::Button("Behave...")) on_make("build.behaviour");
            tooltip("Lift, door, fan, flickering light, teleporter, or an area that hurts or heals. Works without a script.");
            ImGui::SameLine();
            if (ImGui::Button("Scale...")) on_make("edit.scale");
            tooltip("Larger or smaller, by a factor or to an exact size.");
        }
        ImGui::EndDisabled();
        if (tool_ == Tool::rotate) number("Steps of", turn_step_, 1, 90, "Degrees. Hold Ctrl to turn freely.");
        ImGui::SameLine(0, unit);
        save |= ImGui::Checkbox("Textures move along", &s.texture_lock);
        break;
    }
    case Tool::faces: {
        const auto& faces = editor_.faces();
        ImGui::SameLine(0, unit);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled(faces.empty() ? "None" : faces.size() == 1 ? "1 face" : "%zu faces", faces.size());
        ImGui::SameLine(0, unit);
        ImGui::BeginDisabled(faces.empty());
        if (ImGui::Button("Whole block")) {
            const std::vector<FaceRef> before = faces;
            for (const FaceRef& f : before) select_whole(f, true);
        }
        tooltip("All faces of the block. A double click does the same.");
        ImGui::SameLine();
        if (ImGui::Button("Same texture")) editor_.select_same_texture();
        tooltip("All faces in the map that have this texture.");
        ImGui::SameLine(0, unit);
        if (ImGui::Button("Give texture")) editor_.apply_texture(s.texture);
        ImGui::EndDisabled();
        texture("Texture", s.texture);
        ImGui::SameLine(0, unit);
        save |= ImGui::Checkbox("Textures move along", &s.texture_lock);
        break;
    }
    case Tool::site: {
        ImGui::SameLine(0, unit);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(colors::selected, "%s", site_step_ == Site::thing ? "1. Click the thing to build" : site_step_ == Site::crates ? "2. Click where the crates stand" : site_step_ == Site::move_crates ? "Click the new place" : "Click the other thing");
        if (site_step_ == Site::move_crates || site_step_ == Site::other_thing) break;
        if (site_step_ == Site::thing && !site_things_.empty()) {
            ImGui::SameLine();
            if (ImGui::Button("That is all of it")) site_step_ = Site::crates;
        }
        ImGui::SameLine(0, unit);
        ImGui::SetNextItemWidth(unit * 9);
        ImGui::InputTextWithHint("##sitename", "Name for players", &site.name);
        tooltip("Players read it when it is built, such as \"Allies built the Bridge!\"");
        ImGui::SameLine(0, unit);
        ImGui::TextUnformatted("Built by");
        int team = site.allies_attack ? 1 : 0;
        choice("Allies", team, 1);
        choice("Axis", team, 0);
        site.allies_attack = team == 1;
        ImGui::SameLine(0, unit);
        ImGui::Checkbox("Can be blown up", &site.can_be_destroyed);
        tooltip("The other team can destroy it with dynamite or a satchel, and then it can be built again.");
        if (site.seconds <= 0) site.seconds = 5;
        number("Seconds", site.seconds, 1, 60, "How long one engineer builds.");
        ImGui::SameLine(0, unit);
        ImGui::Checkbox("On the list of objectives", &site.listed);
        break;
    }
    case Tool::room:
        number("Height", s.room_height, 8, 4096, "From floor to ceiling");
        number("Walls", s.wall, 1, 256, "Thickness of walls, floor and ceiling");
        texture("Wall", s.texture);
        texture("Floor", s.floor_texture);
        texture("Ceiling", s.ceiling_texture);
        ImGui::SameLine();
        if (ImGui::Button("Open sky")) s.ceiling_texture = "skies/sd_siwa", save = true;
        tooltip("Makes the ceiling of new rooms a sky.");
        break;
    case Tool::blocker: {
        number("Height", s.blocker_height, 1, 4096, "How high new ones are. Players jump over what is lower than about 60. Drag the upper dot to change it later.");
        ImGui::SameLine(0, unit);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Stops");
        ImGui::SameLine();
        Blocks blocks = chosen_blocks();
        if (draw_blocks(blocks, editor_.game())) s.block_players = blocks.players, s.block_bullets = blocks.bullets, s.block_grenades = blocks.grenades, save = true;
        ImGui::SameLine(0, unit);
        ImGui::BeginDisabled(editor_.selection().empty());
        const bool around = ImGui::Button("Around the selection");
        tooltip("One block as large as everything that is selected.");
        ImGui::EndDisabled();
        if (around) {
            if (save) editor_.save_settings_soon();
            return block_selection();
        }
        break;
    }
    case Tool::block:
    case Tool::ramp:
    case Tool::cylinder:
    case Tool::cone:
    case Tool::stairs:
    case Tool::spiral:
    case Tool::arch:
    case Tool::ball:
    case Tool::curve:
        number("Height", s.block_height, 1, 4096, "How high new ones are. Drag the upper dot to change it later.");
        if (tool_ == Tool::stairs || tool_ == Tool::spiral) number("Step", s.step, 1, 64, "How high one step is at most. The number of steps follows from it. Players climb at most 18.");
        if (tool_ == Tool::spiral) {
            number("Turn", s.spiral_degrees, 45, 3600, "Degrees from the first step to the last. 360 is once around, 720 is twice. When you make the stairs higher later, they turn on with each new step.");
            number("Middle", s.spiral_middle, 0, 1024, "How wide the pole or the hole in the middle is.");
            ImGui::SameLine();
            save |= ImGui::Checkbox("Pole", &s.spiral_pole);
            tooltip("Without it the middle stays open.");
            int right = s.spiral_right;
            choice("Left", right, 0);
            tooltip("It turns to the left on the way up.");
            choice("Right", right, 1);
            tooltip("It turns to the right on the way up.");
            if (right != static_cast<int>(s.spiral_right)) s.spiral_right = right != 0, save = true;
        }
        if (tool_ == Tool::stairs || tool_ == Tool::spiral) {
            ImGui::SameLine(0, unit);
            save |= ImGui::Checkbox("Steps fit the size", &s.stairs_fit);
            tooltip("When you scale these stairs later, new steps are made, as many as the new height needs. Without it the steps are stretched.");
            ImGui::SameLine();
            save |= ImGui::Checkbox("Railing", &s.stairs_railing);
            tooltip("Posts and a handrail that go along with the steps: on both sides, or on the outside of a spiral.");
        }
        if (tool_ == Tool::arch) number("Thickness", s.wall, 1, 256, "Of the arch");
        if (tool_ == Tool::ball) {
            int rock = rock_;
            ImGui::SameLine(0, unit);
            choice("Ball", rock, 0);
            choice("Rock", rock, 1);
            rock_ = rock != 0;
        }
        if (tool_ == Tool::cylinder || tool_ == Tool::cone || tool_ == Tool::arch || tool_ == Tool::ball) {
            auto sides = static_cast<double>(s.sides);
            number("Sides", sides, 3, 64, "More look rounder and cost more");
            s.sides = static_cast<int>(sides);
        }
        if (tool_ == Tool::curve) {
            int kind = static_cast<int>(curve_);
            const std::pair<const char*, CurveKind> kinds[] = {{"Pipe", CurveKind::pipe}, {"Rounded corner", CurveKind::quarter}, {"Half round", CurveKind::end_cap}, {"Cone", CurveKind::cone}, {"Sheet", CurveKind::sheet}};
            for (const auto& [name, k] : kinds) choice(name, kind, static_cast<int>(k));
            curve_ = static_cast<CurveKind>(kind);
            ImGui::SameLine();
            ImGui::Checkbox("Closed ends", &caps_);
        }
        texture("Texture", s.texture);
        break;
    case Tool::opening: {
        int window = window_opening_;
        ImGui::SameLine(0, unit);
        choice("Door", window, 0);
        choice("Window", window, 1);
        window_opening_ = window != 0;
        number("Width", window_opening_ ? window_width_ : door_width_, 1, 2048, "Of an opening made with one click. A player is 36 wide.");
        number("Height", window_opening_ ? window_height_ : door_height_, 1, 2048, "Of an opening made with one click. A player is 72 high.");
        break;
    }
    case Tool::cut:
        ImGui::SameLine(0, unit);
        ImGui::BeginDisabled(!line_ready_);
        if (ImGui::Button("Keep both parts")) apply_cut(Keep::both);
        ImGui::SameLine();
        if (ImGui::Button("Keep only A")) apply_cut(Keep::front);
        ImGui::SameLine();
        if (ImGui::Button("Remove A")) apply_cut(Keep::back);
        ImGui::EndDisabled();
        break;
    case Tool::points:
        ImGui::SameLine(0, unit);
        choice("Corners", grip_mode_, 0);
        choice("Edges", grip_mode_, 1);
        choice("Sides", grip_mode_, 2);
        ImGui::SameLine(0, unit);
        if (ImGui::Button("Put on grid")) editor_.snap_to_grid();
        break;
    case Tool::paint: texture("Texture", s.texture); break;
    case Tool::entity:
        ImGui::SameLine(0, unit);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(entity_.c_str());
        if (const EntityClass* c = editor_.catalogue->find(entity_)) tooltip(c->text.c_str());
        if (!entity_key_.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", entity_value_.empty() ? "Choose one in Assets below" : entity_value_.c_str());
        }
        break;
    case Tool::path:
        ImGui::SameLine(0, unit);
        ImGui::Checkbox("Curved", &curved_);
        tooltip("Adds a control point between two points. Drag it to bend the path.");
        ImGui::SameLine();
        ImGui::Checkbox("Play", &play_path_);
        tooltip("Moves a dot along every path. Each part takes the same time here. The script sets the real speed.");
        break;
    }
    if (tool_ != Tool::select && tool_ != Tool::rotate && tool_ != Tool::points && tool_ != Tool::faces && tool_ != Tool::paint && tool_ != Tool::path && tool_ != Tool::vehicle && tool_ != Tool::roadblock && tool_ != Tool::cargo) {
        ImGui::SameLine(0, unit);
        ImGui::Checkbox("Make several", &several_);
        tooltip("Keeps this tool after each use. Holding Shift does the same.");
        if (tool_ != Tool::cut) {
            ImGui::SameLine();
            if (ImGui::Button("Done")) choose(Tool::select);
        }
    }
    if (save) editor_.save_settings_soon();
}

} // namespace spline
