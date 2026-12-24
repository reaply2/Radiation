#include "ui/bot_tools.h"

#include "ui/theme.h"
#include "ui/tools.h"

#include <algorithm>
#include <cmath>

namespace spline {
namespace {

constexpr ImU32 white = IM_COL32(235, 238, 242, 255), blue = IM_COL32(90, 170, 235, 255), red = IM_COL32(235, 90, 80, 255), green = IM_COL32(110, 205, 120, 255), yellow = IM_COL32(240, 200, 80, 255),
                orange = IM_COL32(242, 153, 56, 255), violet = IM_COL32(190, 130, 240, 255);

ImU32 color_of(const Waypoint& w) {
    if (w.flags & (nav::block_wall | nav::block_bridge)) return violet;
    if (w.flags & (nav::climb | nav::jump_low | nav::jump_gap | nav::jump)) return yellow;
    if (w.flags & nav::team_only) return w.flags & nav::axis ? red : blue;
    if (w.flags & (nav::door | nav::crouch | nav::prone | nav::in_water | nav::under_water)) return green;
    return w.generated ? IM_COL32(150, 200, 215, 255) : white;
}

ImU32 cost_color(float share) { // green, yellow, red
    const float r = std::min(share * 2, 1.0f), g = std::min(2 - share * 2, 1.0f);
    return IM_COL32(static_cast<int>(70 + 170 * r), static_cast<int>(70 + 140 * g), 80, 255);
}

bool on_screen(const PaneInput& pane, Vec3 p, ImVec2& out) {
    double x = 0, y = 0;
    if (!pane.view.project(p, x, y)) return false;
    out = {pane.corner.x + static_cast<float>(x), pane.corner.y + static_cast<float>(y)};
    return true;
}

double to_line(ImVec2 p, ImVec2 a, ImVec2 b) {
    const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
    const double t = l > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l, 0.0, 1.0) : 0;
    return std::hypot(a.x + dx * t - p.x, a.y + dy * t - p.y);
}

void text_at(ImDrawList* list, ImVec2 at, const std::string& text, ImU32 color) {
    const ImVec2 size = ImGui::CalcTextSize(text.c_str());
    list->AddRectFilled({at.x - 3, at.y - 1}, {at.x + size.x + 3, at.y + size.y + 1}, IM_COL32(15, 17, 20, 190), 3);
    list->AddText(at, color, text.c_str());
}

} // namespace

WayId BotTools::point_at(const PaneInput& pane) const {
    WayId best = 0;
    double near_by = ImGui::GetFontSize() * 0.8, depth = 0;
    for (const WaypointPtr& w : editor_.bots.data().nav.points) {
        double x = 0, y = 0;
        if (!pane.view.project(w->at(), x, y)) continue;
        const double d = std::hypot(x - pane.x, y - pane.y), z = dot(w->at() - pane.view.eye, pane.view.forward);
        // Of two in nearly the same place the front one.
        if (d < near_by - 3 || (d < near_by + 3 && d < ImGui::GetFontSize() * 0.8 && (best == 0 || z < depth))) best = w->id, near_by = std::min(d, near_by), depth = z;
    }
    return best;
}

std::optional<ImVec2> BotTools::place_of(const PaneInput& pane, WayId id) const {
    const Waypoint* w = find_point(editor_.bots.data().nav, id);
    ImVec2 out;
    if (!w || !on_screen(pane, w->at(), out)) return std::nullopt;
    return out;
}

std::optional<std::pair<WayId, WayId>> BotTools::link_at(const PaneInput& pane) const {
    const NavMap& nav = editor_.bots.data().nav;
    const WayIndex index = index_of(nav);
    const ImVec2 mouse{pane.corner.x + static_cast<float>(pane.x), pane.corner.y + static_cast<float>(pane.y)};
    std::optional<std::pair<WayId, WayId>> best;
    double near_by = 7;
    for (const WaypointPtr& w : nav.points) {
        ImVec2 a, b;
        if (w->links.empty() || !on_screen(pane, w->at(), a)) continue;
        for (const WayId to : w->links) {
            const auto it = index.find(to);
            if (it == index.end() || !on_screen(pane, nav.points[it->second]->at(), b)) continue;
            if (const double d = to_line(mouse, a, b); d < near_by) near_by = d, best = {w->id, to};
        }
    }
    return best;
}

std::optional<Vec3> BotTools::ground(const PaneInput& pane) const {
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const auto& world = editor_.bots.checked().world;
    const auto stand = [&](Vec3 p) { return Vec3{std::round(p.x), std::round(p.y), p.z + player::below_origin}; };
    if (!pane.flat()) {
        const auto hits = editor_.visible_hits(ray);
        if (hits.empty()) return std::nullopt;
        // A little back from a wall, so that a click on it still finds the floor in front.
        Vec3 p = ray.origin + ray.direction * (hits.front().distance - 1);
        NavWorld::Floor floor;
        if (world && world->floor_below(p + Vec3{0, 0, 2}, 1024, floor)) p.z = floor.z;
        return stand(p);
    }
    Vec3 p = ray.origin;
    const NavMap& nav = editor_.bots.data().nav;
    const Waypoint* last = editor_.bots.selection.empty() ? nullptr : find_point(nav, editor_.bots.selection.back());
    const Vec3 level = last ? last->at() - Vec3{0, 0, player::below_origin} : editor_.selection_bounds().empty() ? Vec3{} : editor_.selection_bounds().center();
    if (pane.view.kind == ViewKind::front) p.y = level.y;
    if (pane.view.kind == ViewKind::side) p.x = level.x;
    if (pane.view.kind != ViewKind::top) return stand(p);
    p.z = level.z;
    if (world) {
        std::vector<NavWorld::Span> spans;
        std::vector<NavWorld::Floor> floors;
        world->column(p.x, p.y, spans);
        world->floors(spans, floors);
        const auto best = std::min_element(floors.begin(), floors.end(), [&](const auto& a, const auto& b) { return std::abs(a.z - level.z) < std::abs(b.z - level.z); });
        if (best != floors.end()) p.z = best->z;
    }
    return stand(p);
}

void BotTools::press(const PaneInput& pane) {
    pressed_ = true;
    pane_ = pane.number;
    press_x_ = pane.x, press_y_ = pane.y;
    pressed_on_ = point_at(pane);
    painted_.clear();
    erase_ = ImGui::GetIO().KeyShift;
    if (mode == BotMode::paint) drag_ = Drag::paint, paint(pane);
}

void BotTools::paint(const PaneInput& pane) {
    const auto before = painted_.size();
    for (const WaypointPtr& w : editor_.bots.data().nav.points) {
        double x = 0, y = 0;
        if (!pane.view.project(w->at(), x, y) || std::hypot(x - pane.x, y - pane.y) > brush) continue;
        if (std::find(painted_.begin(), painted_.end(), w->id) == painted_.end()) painted_.push_back(w->id);
    }
    if (painted_.size() == before) return;
    static_cast<void>(editor_.bots.document().preview([&](BotData& d) {
        change_points(d.nav, painted_, [&](Waypoint& w) { w.flags = erase_ ? w.flags & ~flag : w.flags | flag; });
        return Status{};
    }));
    editor_.bots.changed();
}

void BotTools::drag(const PaneInput& pane) {
    BotSession& bots = editor_.bots;
    if (drag_ == Drag::none) {
        if (std::hypot(pane.x - press_x_, pane.y - press_y_) < 4) return;
        if (mode == BotMode::link && pressed_on_) {
            drag_ = Drag::link;
        } else if (mode == BotMode::select || mode == BotMode::add) {
            if (pressed_on_ && !bots.selected(pressed_on_)) bots.select({pressed_on_});
            drag_ = pressed_on_ ? Drag::move : Drag::box;
        }
    }
    if (drag_ == Drag::paint) paint(pane);
    if (drag_ != Drag::move) return;
    // Along the floor in the 3D view and from above, and in the plane of the other flat views.
    bots.document().drop_preview();
    const Waypoint* held = find_point(bots.data().nav, pressed_on_);
    if (!held) return;
    const Vec3 from = held->at();
    Vec3 to = from;
    const Ray ray = pane.view.ray(pane.x, pane.y);
    if (pane.view.kind == ViewKind::front || pane.view.kind == ViewKind::side) {
        to = ray.origin;
        if (pane.view.kind == ViewKind::front) to.y = from.y;
        else to.x = from.x;
    } else if (pane.flat()) {
        to = {ray.origin.x, ray.origin.y, from.z};
    } else if (std::abs(ray.direction.z) > 1e-3) {
        const double t = (from.z - ray.origin.z) / ray.direction.z;
        if (t <= 0 || t > 32768) return;
        to = ray.origin + ray.direction * t;
    }
    const Vec3 offset{std::round(to.x - from.x), std::round(to.y - from.y), std::round(to.z - from.z)};
    const auto world = bots.checked().world;
    static_cast<void>(bots.document().preview([&](BotData& d) {
        change_points(d.nav, bots.selection, [&](Waypoint& w) {
            Vec3 p = w.at() + offset;
            // A step or a slope takes the point along.
            NavWorld::Floor floor;
            const Vec3 feet = p - Vec3{0, 0, player::below_origin};
            if (world && offset.z == 0 && !(w.flags & nav::climb) && world->floor_below(feet + Vec3{0, 0, 40}, 104, floor)) p.z = floor.z + player::below_origin;
            w.place(p);
        });
        return Status{};
    }));
    bots.changed();
}

void BotTools::release(const PaneInput& pane) {
    BotSession& bots = editor_.bots;
    const Drag was = std::exchange(drag_, Drag::none);
    pressed_ = false;
    const bool more = ImGui::GetIO().KeyCtrl;
    if (was == Drag::move || was == Drag::paint) {
        bots.document().keep_preview(was == Drag::move ? "Move waypoints" : erase_ ? "Take flag away" : "Paint flag");
        bots.changed();
        return;
    }
    const auto connect = [&](WayId a, WayId b) {
        bots.edit(link == LinkMode::none ? "Remove link" : "Link waypoints", [&](BotData& d) { set_link(d.nav, a, b, link); return Status{}; });
    };
    if (was == Drag::link) {
        if (const WayId to = point_at(pane); to && to != pressed_on_) connect(pressed_on_, to);
        return;
    }
    if (was == Drag::box) {
        const double x0 = std::min(press_x_, pane.x), x1 = std::max(press_x_, pane.x), y0 = std::min(press_y_, pane.y), y1 = std::max(press_y_, pane.y);
        std::vector<WayId> ids = more ? bots.selection : std::vector<WayId>();
        for (const WaypointPtr& w : bots.data().nav.points) {
            double x = 0, y = 0;
            if (pane.view.project(w->at(), x, y) && x >= x0 && x <= x1 && y >= y0 && y <= y1 && std::find(ids.begin(), ids.end(), w->id) == ids.end()) ids.push_back(w->id);
        }
        bots.select(std::move(ids));
        return;
    }
    if (!pane.hovered) return;
    const WayId on = pressed_on_;
    switch (mode) {
    case BotMode::select:
        if (more && on) {
            std::vector<WayId> ids = bots.selection;
            if (bots.selected(on)) std::erase(ids, on);
            else ids.push_back(on);
            bots.select(std::move(ids));
        } else if (on || !more) {
            bots.select(on ? std::vector<WayId>{on} : std::vector<WayId>());
        }
        break;
    case BotMode::add: {
        const WayId last = chain && bots.selection.size() == 1 ? bots.selection[0] : 0;
        if (on) { // go on from here
            if (last && last != on) connect(last, on);
            bots.select({on});
            break;
        }
        const auto at = ground(pane);
        if (!at) {
            editor_.report(Severity::info, "Click on a floor to put a waypoint there.");
            break;
        }
        WayId made = 0;
        bots.edit("Add waypoint", [&](BotData& d) {
            made = add_point(d.nav, *at);
            if (last && link != LinkMode::none) set_link(d.nav, last, made, link);
            return Status{};
        });
        bots.select({made});
        break;
    }
    case BotMode::link:
        if (on) {
            if (bots.selection.size() == 1 && bots.selection[0] != on) connect(bots.selection[0], on), bots.select({});
            else bots.select({on});
        } else if (const auto l = link_at(pane); l && link == LinkMode::none) {
            connect(l->first, l->second);
        }
        break;
    case BotMode::route: {
        std::optional<Vec3> at;
        if (const Waypoint* w = find_point(bots.data().nav, on)) at = w->at();
        else at = ground(pane);
        if (!at) break;
        if (!bots.from || bots.to) bots.from = at, bots.to.reset();
        else bots.to = at;
        bots.find_route();
        break;
    }
    case BotMode::paint: break;
    }
}

void BotTools::input(const PaneInput& pane) {
    if (pane.hovered && !ImGui::GetIO().KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) press(pane);
    if (!pressed_ || pane.number != pane_) return;
    drag(pane);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) release(pane);
}

bool BotTools::cancel() {
    if (pressed_ || drag_ != Drag::none) {
        pressed_ = false;
        drag_ = Drag::none;
        editor_.bots.document().drop_preview();
        editor_.bots.changed();
        return true;
    }
    if (mode == BotMode::route && editor_.bots.from) {
        editor_.bots.from.reset(), editor_.bots.to.reset();
        editor_.bots.find_route();
        return true;
    }
    if (!editor_.bots.selection.empty()) {
        editor_.bots.select({});
        return true;
    }
    if (mode != BotMode::select) {
        mode = BotMode::select;
        return true;
    }
    return false;
}

const std::vector<OverlayLine>& BotTools::lines(bool& changed) {
    BotSession& bots = editor_.bots;
    changed = lines_version_ != bots.version;
    if (!changed) return lines_;
    lines_version_ = bots.version;
    lines_.clear();
    const NavMap& nav = bots.data().nav;
    const WayIndex index = index_of(nav);
    std::vector<float> costs;
    float most = 1;
    if (bots.show_costs) {
        const auto& c = bots.costs();
        for (const float v : c) most = std::isfinite(v) ? std::max(most, v) : most;
        costs.assign(nav.points.size(), INFINITY);
        for (std::size_t i = 0; i < c.size(); ++i) {
            if (const auto it = index.find(bots.checked().graph.point(static_cast<std::uint32_t>(i)).id); it != index.end()) costs[it->second] = c[i];
        }
    }
    const auto put = [&](Vec3 a, Vec3 b, ImU32 ca, ImU32 cb) {
        lines_.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)}, ca, {static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)}, cb});
    };
    const auto color = [&](std::size_t i) { return costs.empty() ? color_of(*nav.points[i]) : std::isfinite(costs[i]) ? cost_color(costs[i] / most) : red; };
    std::vector<WayId> chosen = bots.selection;
    std::sort(chosen.begin(), chosen.end());
    for (std::size_t i = 0; i < nav.points.size(); ++i) {
        const Waypoint& w = *nav.points[i];
        const Vec3 at = w.at();
        const ImU32 c = std::binary_search(chosen.begin(), chosen.end(), w.id) ? orange : color(i);
        put(at - Vec3{0, 0, 24}, at + Vec3{0, 0, 24}, c, c);
        put(at - Vec3{8, 0, 0}, at + Vec3{8, 0, 0}, c, c);
        put(at - Vec3{0, 8, 0}, at + Vec3{0, 8, 0}, c, c);
        for (const WayId l : w.links) {
            const auto it = index.find(l);
            if (it == index.end()) continue;
            const Waypoint& other = *nav.points[it->second];
            const bool both = other.linked(w.id);
            if (both && other.id < w.id) continue;
            const Vec3 to = other.at();
            const ImU32 way = costs.empty() ? both ? IM_COL32(95, 150, 175, 255) : yellow : c, end = costs.empty() ? way : color(it->second);
            put(at, to, way, end);
            if (!both) { // an arrow at two thirds
                const Vec3 d = normalized(to - at), side{-d.y, d.x, 0}, tip = at + (to - at) * 0.66;
                put(tip, tip - d * 14 + side * 7, way, way);
                put(tip, tip - d * 14 - side * 7, way, way);
            }
        }
    }
    return lines_;
}

void BotTools::draw(const PaneInput& pane, ImDrawList* list, bool active) {
    const BotSession& bots = editor_.bots;
    const float unit = ImGui::GetFontSize();
    ImVec2 a, b;
    // The chosen points: how near a bot must come, and where it looks.
    if (bots.selection.size() <= 200) {
        for (const WayId id : bots.selection) {
            const Waypoint* w = find_point(bots.data().nav, id);
            if (!w) continue;
            const Vec3 floor = w->at() - Vec3{0, 0, 23};
            for (int i = 0; i < 24; ++i) {
                const double s = i * 0.2617993877991494, e = (i + 1) * 0.2617993877991494;
                draw_map_line(pane, list, floor + Vec3{std::cos(s), std::sin(s), 0} * w->radius, floor + Vec3{std::cos(e), std::sin(e), 0} * w->radius, orange, 1.5f);
            }
            const Vec3 facing{w->facing[0], w->facing[1], w->facing[2]};
            if (length(facing) > 0.1) draw_map_line(pane, list, w->at(), w->at() + normalized(facing) * 48, orange, 2);
            if (on_screen(pane, w->at(), a)) list->AddCircleFilled(a, unit * 0.25f, orange);
            if (bots.selection.size() == 1 && !w->name.empty() && on_screen(pane, w->at() + Vec3{0, 0, 32}, a)) text_at(list, a, w->name, orange);
        }
    }
    if (bots.route()) {
        const auto& points = bots.route()->points;
        const WayGraph& g = bots.checked().graph;
        for (std::size_t i = 1; i < points.size(); ++i) draw_map_line(pane, list, g.point(points[i - 1]).at(), g.point(points[i]).at(), IM_COL32(120, 235, 130, 255), unit * 0.25f);
    }
    for (const auto& [place, name] : {std::pair(bots.from, "Start"), std::pair(bots.to, "End")}) {
        if (!place || !on_screen(pane, *place, a)) continue;
        list->AddCircleFilled(a, unit * 0.35f, green);
        text_at(list, {a.x + unit * 0.6f, a.y - unit * 0.6f}, name, green);
    }
    // Goals. Those of the game are pale.
    int shown = 0;
    const auto goal = [&](const std::string& name, Vec3 at, bool chosen, bool own) {
        if (shown > 400 || !on_screen(pane, at, a) || a.x < pane.corner.x || a.y < pane.corner.y) return;
        ++shown;
        const ImU32 color = chosen ? orange : own ? violet : IM_COL32(170, 175, 185, 255);
        const float s = unit * 0.35f;
        list->AddQuadFilled({a.x, a.y - s}, {a.x + s, a.y}, {a.x, a.y + s}, {a.x - s, a.y}, color);
        if (chosen || shown <= 60) text_at(list, {a.x + unit * 0.5f, a.y - unit * 0.5f}, name, color);
    };
    for (const BotGoalPtr& g : bots.data().goals.goals) {
        if (!g->goal || g->from_game()) continue;
        const auto at = g->position();
        if (!at) continue;
        goal(g->name, *at, g->name == bots.goal, true);
        if (g->name == bots.goal) {
            for (const Vec3& look : g->aims()) draw_map_line(pane, list, *at + Vec3{0, 0, 16}, *at + Vec3{0, 0, 16} + look * 96, orange, 2);
        }
    }
    for (const GameGoal& g : bots.checked().game) goal(g.name, g.position, g.name == bots.goal, false);
    if (!active) return;
    const ImVec2 mouse{pane.corner.x + static_cast<float>(pane.x), pane.corner.y + static_cast<float>(pane.y)};
    const ImVec2 press{pane.corner.x + static_cast<float>(press_x_), pane.corner.y + static_cast<float>(press_y_)};
    if (drag_ == Drag::box && pane.number == pane_) {
        list->AddRectFilled(press, mouse, IM_COL32(242, 153, 56, 30));
        list->AddRect(press, mouse, orange);
    }
    if (!pane.hovered && pane.number != pane_) return;
    if (drag_ == Drag::link && pane.number == pane_ && place_of(pane, pressed_on_)) list->AddLine(*place_of(pane, pressed_on_), mouse, yellow, 2);
    if (mode == BotMode::paint && pane.hovered) list->AddCircle(mouse, static_cast<float>(brush), ImGui::GetIO().KeyShift ? red : green, 0, 2);
    if (drag_ != Drag::none && drag_ != Drag::link) return;
    if (const WayId id = pane.hovered ? point_at(pane) : 0) {
        const Waypoint& w = *find_point(bots.data().nav, id);
        if (on_screen(pane, w.at(), a)) {
            list->AddCircle(a, unit * 0.5f, white, 0, 2);
            std::string text = w.name.empty() ? "Waypoint " + std::to_string(w.id) : w.name;
            if (w.flags) text += "  " + flags_text(w.flags);
            text_at(list, {a.x + unit * 0.7f, a.y + unit * 0.3f}, text, white);
        }
    } else if (mode == BotMode::link && link == LinkMode::none && pane.hovered) {
        if (const auto l = link_at(pane)) {
            draw_map_line(pane, list, find_point(bots.data().nav, l->first)->at(), find_point(bots.data().nav, l->second)->at(), red, 3);
        }
    }
}

std::string BotTools::hint() const {
    if (drag_ == Drag::move) return "It stays on the floor. The front and side views move it up and down. Escape cancels";
    switch (mode) {
    case BotMode::select: return "Click a waypoint, Ctrl+click adds, a frame takes many. Drag moves them, Delete removes";
    case BotMode::add: return "Click on the floor. Each new waypoint is linked with the last one. Escape begins a new row";
    case BotMode::link: return link == LinkMode::none ? "Click a link to remove it" : "Drag from one waypoint to another";
    case BotMode::paint: return "Drag over waypoints to give them the flag. Shift takes it away";
    case BotMode::route: return bots_text();
    }
    return {};
}

std::string BotTools::bots_text() const {
    const BotSession& b = editor_.bots;
    if (!b.route_text().empty()) return b.route_text() + " Click for a new start";
    return b.from ? "Click where they want to go" : "Click where bots start";
}

void BotTools::draw_options() {
    const float unit = ImGui::GetFontSize();
    const auto button = [&](const char* name, BotMode m, const char* help) {
        ImGui::SameLine();
        if (ImGui::RadioButton(name, mode == m)) {
            static_cast<void>(cancel());
            mode = m;
        }
        tooltip(help);
    };
    ImGui::SameLine(0, unit * 0.5f);
    ImGui::Dummy({0, 0});
    button("Select", BotMode::select, "Choose and move waypoints.");
    button("Add", BotMode::add, "Click on the floor for each new one.");
    button("Link", BotMode::link, "Bots walk along links.");
    button("Paint", BotMode::paint, "Gives a flag to many waypoints.");
    button("Try a route", BotMode::route, "Click a start and an end to see the way that bots take.");
    if (mode == BotMode::add || mode == BotMode::link) {
        ImGui::SameLine(0, unit * 1.5f);
        ImGui::SetNextItemWidth(unit * 7);
        int kind = static_cast<int>(link);
        if (ImGui::Combo("##way", &kind, "Both ways\0One way\0Remove\0")) link = static_cast<LinkMode>(kind);
        tooltip("What a new link does. One way is for drops.");
        if (mode == BotMode::add) {
            ImGui::SameLine();
            ImGui::Checkbox("Link with the last", &chain);
        }
    }
    if (mode == BotMode::paint) {
        ImGui::SameLine(0, unit * 1.5f);
        ImGui::SetNextItemWidth(unit * 10);
        const auto& all = nav_flags();
        const auto now = std::find_if(all.begin(), all.end(), [&](const NavFlagInfo& f) { return f.flag == flag; });
        if (ImGui::BeginCombo("##flag", now == all.end() ? "" : now->title)) {
            for (const NavFlagInfo& f : all) {
                if (f.old) continue;
                if (ImGui::Selectable(f.title, f.flag == flag)) flag = f.flag;
                tooltip(f.text);
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(unit * 6);
        auto size = static_cast<float>(brush);
        if (ImGui::SliderFloat("Brush", &size, 6, 150, "%.0f")) brush = size;
    }
}

} // namespace spline
