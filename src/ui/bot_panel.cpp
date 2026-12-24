#include "ui/bot_panel.h"

#include "core/platform.h"
#include "ui/theme.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace spline {
namespace {

// The next item goes beside the last one, or below it when the window is too narrow.
void next_to(float width) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) ImGui::NewLine();
}

const char* team_name(int teams) { return teams == 2 ? "Axis" : teams == 4 ? "Allies" : teams == 6 ? "Both" : "Nobody"; }
ImVec4 color_of(Severity s) { return s == Severity::error ? colors::bad : s == Severity::warning ? colors::warning : colors::quiet; }

bool contains(std::string_view text, std::string_view part) {
    return std::search(text.begin(), text.end(), part.begin(), part.end(), [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }) != text.end();
}

} // namespace

bool BotPanel::command(std::string_view id, bool only_ask) {
    BotSession& bots = editor_.bots;
    const UndoStack& h = bots.document().history();
    const auto all = [&] {
        std::vector<WayId> ids;
        for (const WaypointPtr& w : bots.data().nav.points) ids.push_back(w->id);
        return ids;
    };
    if (id == "edit.undo") {
        if (!only_ask) bots.undo();
        return h.can_undo();
    }
    if (id == "edit.redo") {
        if (!only_ask) bots.redo();
        return h.can_redo();
    }
    if (id == "edit.delete") {
        const bool points = !bots.selection.empty();
        if (!only_ask && points) bots.edit("Delete waypoints", [ids = bots.selection](BotData& d) { remove_points(d.nav, ids); return Status{}; });
        return points;
    }
    if (id == "edit.select_all") {
        if (!only_ask) bots.select(all());
        return !bots.data().nav.empty();
    }
    if (id == "edit.deselect") {
        if (!only_ask) bots.select({});
        return !bots.selection.empty();
    }
    if (id == "view.frame") {
        const Waypoint* w = bots.selection.empty() ? nullptr : find_point(bots.data().nav, bots.selection.back());
        if (!only_ask && w && on_look) on_look(w->at());
        return w != nullptr;
    }
    return false;
}

bool BotPanel::teams(const char* id, int& value) {
    bool changed = false;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.5f);
    if (ImGui::BeginCombo(id, team_name(value))) {
        for (const int t : {6, 2, 4}) {
            if (ImGui::Selectable(team_name(t), t == value) && t != value) value = t, changed = true;
        }
        ImGui::EndCombo();
    }
    return changed;
}

bool BotPanel::goal_name(const char* id, std::string& name, std::string_view type) {
    bool changed = false;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    if (ImGui::BeginCombo(id, name.empty() ? "Choose..." : name.c_str(), ImGuiComboFlags_HeightLarge)) {
        const auto offer = [&](const std::string& n) {
            if (!type.empty() && !n.starts_with(type)) return;
            if (ImGui::Selectable(n.c_str(), n == name)) name = n, changed = true;
        };
        std::string group;
        for (const std::string& n : editor_.bots.checked().names) {
            // DEFEND_Wall_1 and _2 are meant together most of the time.
            const std::size_t cut = n.find_last_not_of("0123456789");
            const std::string stem = cut != std::string::npos && cut + 1 < n.size() && n[cut] == '_' ? n.substr(0, cut) : std::string();
            if (type.empty() && !stem.empty() && stem != group) offer(stem + ".*"), group = stem;
            offer(n);
        }
        if (editor_.bots.checked().names.empty()) ImGui::TextDisabled("There are no goals yet.");
        ImGui::EndCombo();
    }
    return changed;
}

void BotPanel::edit_plan(const char* label, const std::function<void(BotPlan&)>& change) {
    editor_.bots.edit(label, [&](BotData& d) { change(d.plan); return Status{}; });
}

void BotPanel::draw() {
    BotSession& bots = editor_.bots;
    focused_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    if (!bots.wanted) bots.wanted = true, bots.check_soon();
    if (bots.conflict) {
        ImGui::TextColored(colors::warning, "Another program changed the bot files of this map.");
        if (ImGui::Button("Use the files")) bots.reload();
        tooltip("Takes over what is in them. Undo brings yours back.");
        ImGui::SameLine();
        if (ImGui::Button("Keep mine")) bots.overwrite = true, bots.conflict = false, editor_.report(Severity::info, "The next save replaces the bot files. A backup stays.");
        ImGui::Separator();
    }
    if (!ImGui::BeginTabBar("bots")) return;
    const auto wrong = std::count_if(bots.checked().problems.begin(), bots.checked().problems.end(), [](const WayProblem& p) { return p.severity != Severity::info; }) + static_cast<std::ptrdiff_t>(bots.checked().plan.size());
    const auto tab = [&](int number, const std::string& name, void (BotPanel::*content)()) {
        const bool now = want_tab_ == number;
        if (ImGui::BeginTabItem(name.c_str(), nullptr, now ? ImGuiTabItemFlags_SetSelected : 0)) {
            if (ImGui::BeginChild("content")) (this->*content)();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
    };
    tab(0, "Waypoints", &BotPanel::draw_waypoints);
    tab(1, "Goals", &BotPanel::draw_goals);
    tab(2, "Reactions", &BotPanel::draw_reactions);
    tab(3, "Routes", &BotPanel::draw_routes);
    tab(4, "Checks" + (wrong ? " (" + std::to_string(wrong) + ")" : std::string()) + "###checks", &BotPanel::draw_problems);
    want_tab_ = -1;
    ImGui::EndTabBar();
}

void BotPanel::draw_waypoints() {
    BotSession& bots = editor_.bots;
    const NavMap& nav = bots.data().nav;
    const float unit = ImGui::GetFontSize();
    if (bots.generating()) {
        ImGui::ProgressBar(bots.progress(), {unit * 12, 0});
        ImGui::SameLine();
        if (ImGui::Button("Stop")) bots.cancel_generate();
    } else {
        if (ImGui::Button("Generate waypoints")) {
            GenerateOptions options;
            options.spacing = spacing_;
            if (only_selection_ && !editor_.selection().empty()) options.area = editor_.selection_bounds();
            bots.generate(options);
        }
        tooltip("Looks where players can walk, crouch, jump, climb and swim from the spawn points on. Waypoints that you made or changed stay.");
        ImGui::SameLine();
        auto spacing = static_cast<float>(spacing_);
        ImGui::SetNextItemWidth(unit * 5);
        if (ImGui::DragFloat("apart", &spacing, 4, 96, 512, "%.0f", ImGuiSliderFlags_AlwaysClamp)) spacing_ = spacing;
        tooltip("How far waypoints are from each other in the open.");
        ImGui::BeginDisabled(editor_.selection().empty());
        ImGui::Checkbox("Only around the selected brushes", &only_selection_);
        ImGui::EndDisabled();
    }
    if (nav.empty()) {
        ImGui::TextWrapped("Bots walk from waypoint to waypoint. This map has none yet. Generate them, or choose the Waypoints tool and click on the floor.");
    } else {
        const auto made = std::count_if(nav.points.begin(), nav.points.end(), [](const WaypointPtr& w) { return w->generated; });
        ImGui::TextDisabled("%zu waypoints, %zu of them generated.", nav.points.size(), static_cast<std::size_t>(made));
        int kind = nav.version == 9 ? 1 : 0;
        ImGui::SetNextItemWidth(unit * 5);
        if (ImGui::Combo("file version", &kind, "8\0" "9\0")) bots.edit("Set file version", [&](BotData& d) { use_version(d.nav, kind == 1 ? 9 : 8); return Status{}; });
        tooltip("Every Omni-bot for ET reads version 8. Version 9 is for 0.9 and newer.");
        next_to(unit * 7);
        if (ImGui::Button("Write table")) bots.write_table();
        tooltip("Writes <map>.way.csv beside the map, for a spreadsheet or a text editor.");
    }
    if (!editor_.path().empty()) {
        if (!nav.empty()) next_to(unit * 6);
        if (ImGui::Button("Read table")) bots.read_table();
        tooltip("Replaces all waypoints with those of <map>.way.csv beside the map. It can be undone.");
    }
    if (ImGui::Button("Edit in the map") && on_open_tool) on_open_tool();
    tooltip("The Waypoints tool: add, move, link and paint.");
    ImGui::SameLine();
    if (ImGui::Checkbox("Always show them", &editor_.settings.show_bots)) editor_.save_settings_soon();
    ImGui::SeparatorText(bots.selection.empty() ? "Nothing selected" : bots.selection.size() == 1 ? "Selected waypoint" : (std::to_string(bots.selection.size()) + " selected waypoints").c_str());
    if (bots.selection.empty()) return;
    const std::vector<WayId> ids = bots.selection;
    std::vector<const Waypoint*> points;
    for (const WayId id : ids) {
        if (const Waypoint* w = find_point(nav, id)) points.push_back(w);
    }
    if (points.empty()) return;
    const Waypoint first = *points.front();
    const auto change = [&](const char* label, const std::function<void(Waypoint&)>& f) { bots.edit(label, [&](BotData& d) { change_points(d.nav, ids, f); return Status{}; }); };
    // Numbers follow the mouse and become one undo step.
    const auto live = [&](const char* label, const std::function<void(Waypoint&)>& f, bool moved) {
        if (moved) {
            static_cast<void>(bots.document().preview([&](BotData& d) { change_points(d.nav, ids, f); return Status{}; }));
            bots.changed();
        }
        if (ImGui::IsItemDeactivated() && bots.document().previewing()) bots.document().keep_preview(label), bots.changed();
    };
    if (ids.size() == 1) {
        std::string name = first.name;
        ImGui::SetNextItemWidth(unit * 12);
        ImGui::InputText("Name", &name);
        if (ImGui::IsItemDeactivatedAfterEdit() && name != first.name) change("Name waypoint", [&](Waypoint& w) { w.name = name; });
        float at[3] = {first.position[0], first.position[1], first.position[2]};
        ImGui::SetNextItemWidth(unit * 14);
        const bool moved = ImGui::DragFloat3("Position", at, 1, -65536, 65536, "%.0f", ImGuiSliderFlags_AlwaysClamp);
        live("Move waypoint", [&](Waypoint& w) { w.position = {at[0], at[1], at[2]}; }, moved);
    }
    float radius = first.radius;
    ImGui::SetNextItemWidth(unit * 6);
    const bool resized = ImGui::DragFloat("Radius", &radius, 1, 1, 1000, "%.0f", ImGuiSliderFlags_AlwaysClamp);
    live("Change radius", [&](Waypoint& w) { w.radius = radius; }, resized);
    tooltip("A bot that comes this near goes on to the next one. Small ones for doors and edges.");
    if (camera && ImGui::Button("Look as the camera")) change("Set direction", [d = camera().second](Waypoint& w) { w.facing = {static_cast<float>(d.x), static_cast<float>(d.y), static_cast<float>(d.z)}; });
    tooltip("Bots look this way at the waypoint, for climbing and jumping.");
    ImGui::SameLine();
    if (ImGui::Button("Look anywhere")) change("Clear direction", [](Waypoint& w) { w.facing = {}; });
    if (ImGui::TreeNodeEx("Flags", ImGuiTreeNodeFlags_DefaultOpen)) {
        const int columns = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / (unit * 11)));
        if (ImGui::BeginTable("flags", columns)) {
            for (const NavFlagInfo& f : nav_flags()) {
                const auto with = std::count_if(points.begin(), points.end(), [&](const Waypoint* w) { return w->has(f.flag); });
                if (f.old && with == 0) continue;
                ImGui::TableNextColumn();
                bool on = with > 0;
                ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, with > 0 && with < static_cast<std::ptrdiff_t>(points.size()));
                if (ImGui::Checkbox(f.title, &on)) change(on ? "Set flag" : "Clear flag", [&](Waypoint& w) { w.flags = on ? w.flags | f.flag : w.flags & ~f.flag; });
                ImGui::PopItemFlag();
                tooltip((std::string(f.text) + (f.old ? "\nOmni-bot ignores this one now. Checks can turn it into a goal." : "")).c_str());
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }
    const auto edit = [&](const char* label, const std::function<void(NavMap&)>& f) { bots.edit(label, [&](BotData& d) { f(d.nav); return Status{}; }); };
    ImGui::BeginDisabled(ids.size() < 2);
    if (ImGui::Button("Link in a row")) edit("Link waypoints", [&](NavMap& n) { for (std::size_t i = 1; i < ids.size(); ++i) set_link(n, ids[i - 1], ids[i], LinkMode::both); });
    tooltip("Each with the next one, in the order of your clicks.");
    ImGui::SameLine();
    if (ImGui::Button("Unlink")) edit("Remove links", [&](NavMap& n) { for (const WayId a : ids) for (const WayId b : ids) if (a < b) set_link(n, a, b, LinkMode::none); });
    tooltip("Removes all links between them.");
    ImGui::SameLine();
    if (ImGui::Button("Merge")) {
        edit("Merge waypoints", [&](NavMap& n) { merge_points(n, ids); });
        bots.select({ids[0]});
    }
    tooltip("One waypoint in the middle takes over all links.");
    ImGui::EndDisabled();
    const bool pair = points.size() == 2 && (points[0]->linked(points[1]->id) || points[1]->linked(points[0]->id));
    ImGui::BeginDisabled(!pair);
    if (ImGui::Button("Split link")) edit("Split link", [&](NavMap& n) { split_link(n, ids[0], ids[1]); });
    tooltip("Puts a new waypoint in the middle of the link between two.");
    ImGui::EndDisabled();
    for (const int axis : {0, 1}) {
        ImGui::SameLine();
        if (ImGui::Button(axis == 0 ? "Mirror X" : "Mirror Y")) {
            std::vector<WayId> made;
            const Aabb box = editor_.scene().bounds();
            edit("Mirror waypoints", [&](NavMap& n) { made = mirror_points(n, ids, axis, box.center()[axis]); });
            bots.select(made);
        }
        tooltip("A copy on the other side of the middle of the map, for maps that are alike on both sides. Axis and Allies change places.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) static_cast<void>(command("edit.delete", false));
}

void BotPanel::draw_goals() {
    BotSession& bots = editor_.bots;
    const BotSession::Checked& c = bots.checked();
    const float unit = ImGui::GetFontSize();
    if (bots.opened().goals_error) ImGui::TextColored(colors::warning, "The goal file of this map could not be read. It stays as it is.");
    const std::vector<Suggestion> offers = c.suggestions;
    if (!offers.empty()) {
        if (ImGui::Button(("Add all " + std::to_string(offers.size()) + " suggestions").c_str())) {
            bots.edit("Add suggested goals", [&](BotData& d) {
                for (const Suggestion& s : offers) {
                    if (!d.goals.find(s.goal.name)) d.goals.goals.push_back(std::make_shared<const BotGoal>(s.goal));
                }
                return Status{};
            });
        }
        ImGui::SameLine();
        if (ImGui::TreeNode("Look at them")) {
            for (std::size_t i = 0; i < offers.size(); ++i) {
                const Suggestion& s = offers[i];
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::SmallButton("Add")) {
                    bots.edit("Add suggested goal", [&](BotData& d) {
                        if (!d.goals.find(s.goal.name)) d.goals.goals.push_back(std::make_shared<const BotGoal>(s.goal));
                        return Status{};
                    });
                }
                ImGui::SameLine();
                if (ImGui::Selectable((s.goal.name + "  (" + team_name(s.goal.teams()) + ")").c_str()) && on_look && s.goal.position()) on_look(*s.goal.position());
                tooltip(s.why.c_str());
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
    } else if (bots.data().nav.empty()) {
        ImGui::TextDisabled("Suggestions appear once the map has waypoints.");
    }
    // A new one
    const auto& types = goal_types();
    std::vector<const GoalType*> own;
    for (const GoalType& t : types) {
        if (!t.by_game) own.push_back(&t);
    }
    new_type_ = std::clamp(new_type_, 0, static_cast<int>(own.size()) - 1);
    ImGui::SetNextItemWidth(unit * 8);
    if (ImGui::BeginCombo("##type", own[static_cast<std::size_t>(new_type_)]->title)) {
        for (std::size_t i = 0; i < own.size(); ++i) {
            if (ImGui::Selectable(own[i]->title, static_cast<int>(i) == new_type_)) new_type_ = static_cast<int>(i);
            tooltip(own[i]->text);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(unit * 8);
    ImGui::InputText("##name", &new_name_);
    tooltip("Its name, such as the objective that it belongs to.");
    next_to(unit * 9.5f);
    const Waypoint* chosen = bots.selection.size() == 1 ? find_point(bots.data().nav, bots.selection[0]) : nullptr;
    if (ImGui::Button(chosen ? "Add at the waypoint" : "Add at the camera") && camera) {
        const auto [eye, ahead] = camera();
        BotGoal g = make_goal(own[static_cast<std::size_t>(new_type_)]->type, new_name_, chosen ? chosen->at() : eye - Vec3{0, 0, 40}, own[static_cast<std::size_t>(new_type_)]->aims ? std::optional<Vec3>(ahead) : std::nullopt, 6);
        const std::string stem = g.name;
        for (int i = 1; bots.data().goals.find(g.name); ++i) g.name = stem + "_" + std::to_string(i);
        if (bots.edit("Add goal", [&](BotData& d) { d.goals.goals.push_back(std::make_shared<const BotGoal>(g)); return Status{}; })) bots.goal = g.name, ++bots.version;
    }
    tooltip("It looks where the camera looks. Go to a good place in the 3D view first.");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "Search goals", &filter_);
    if (ImGui::BeginChild("list", {0, ImGui::GetContentRegionAvail().y * (bots.goal.empty() ? 1.0f : 0.5f)}, ImGuiChildFlags_Borders)) {
        const auto row = [&](const std::string& name, int who, std::optional<Vec3> at, bool game) {
            if (!filter_.empty() && !contains(name, filter_)) return;
            if (game) ImGui::PushStyleColor(ImGuiCol_Text, colors::quiet);
            if (ImGui::Selectable((name + "  (" + team_name(who) + ")").c_str(), name == bots.goal)) {
                bots.goal = name, ++bots.version;
                if (at && on_look && ImGui::IsMouseDoubleClicked(0)) on_look(*at);
            }
            if (game) ImGui::PopStyleColor();
            tooltip(game ? "The game makes this one from the map. The Reactions tab can switch it." : "Double click to go there.");
        };
        for (const BotGoalPtr& g : bots.data().goals.goals) {
            if (g->goal && !g->from_game()) row(g->name, g->teams(), g->position(), false);
        }
        for (const GameGoal& g : c.game) row(g.name, g.teams, g.position, true);
    }
    ImGui::EndChild();
    const BotGoal* g = bots.data().goals.find(bots.goal);
    if (!g || g->from_game()) return;
    const BotGoal now = *g;
    const auto change = [&](const char* label, const std::function<void(BotGoal&)>& f) {
        bots.edit(label, [&](BotData& d) {
            for (BotGoalPtr& p : d.goals.goals) {
                if (p->name != now.name) continue;
                BotGoal copy = *p;
                f(copy);
                p = std::make_shared<const BotGoal>(std::move(copy));
                break;
            }
            return Status{};
        });
    };
    std::string name = now.name;
    ImGui::SetNextItemWidth(unit * 14);
    ImGui::InputText("Name", &name);
    if (ImGui::IsItemDeactivatedAfterEdit() && name != now.name) {
        name = goal_word(name);
        if (name.empty() || bots.data().goals.find(name)) editor_.report(Severity::warning, "Another goal has this name.");
        else change("Name goal", [&](BotGoal& x) { x.name = name, x.raw.clear(); }), bots.goal = name;
        return;
    }
    int who = now.teams();
    if (teams("Team", who)) change("Change team of goal", [&](BotGoal& x) { x.set("TeamAvailability", GmValue::number(who)); });
    if (camera) {
        if (ImGui::Button("Move to the camera")) change("Move goal", [&](BotGoal& x) { x.set("Position", GmValue::vec(camera().first - Vec3{0, 0, 40})); });
        next_to(unit * 9);
        if (ImGui::Button("Look as the camera")) change("Set view of goal", [&](BotGoal& x) { x.set("AimVectors", GmValue::list({camera().second})); });
        next_to(unit * 7.5f);
        if (ImGui::Button("Also look there")) change("Add view to goal", [&](BotGoal& x) { auto all = x.aims(); all.push_back(camera().second); x.set("AimVectors", GmValue::list(all)); });
        tooltip("Bots change between all of these.");
        ImGui::SameLine();
    }
    if (ImGui::Button("Delete goal")) {
        bots.edit("Delete goal", [&](BotData& d) { std::erase_if(d.goals.goals, [&](const BotGoalPtr& p) { return p->name == now.name; }); return Status{}; });
        return;
    }
    // The other numbers, as Omni-bot calls them.
    for (const GmField& f : now.fields) {
        if (f.value.kind != GmValue::Kind::number || f.key == "TeamAvailability" || f.key == "CreateOnLoad") continue;
        auto v = std::strtod(f.value.text.c_str(), nullptr);
        ImGui::SetNextItemWidth(unit * 6);
        ImGui::InputDouble(f.key.c_str(), &v, 0, 0, "%.6g");
        if (ImGui::IsItemDeactivatedAfterEdit()) change("Change goal", [&](BotGoal& x) { x.set(f.key, GmValue::number(v)); });
    }
}

bool BotPanel::switches(std::vector<GoalSwitch>& list, const char* id) {
    bool changed = false;
    ImGui::PushID(id);
    for (std::size_t i = 0; i < list.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        int on = list[i].on ? 0 : 1;
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
        if (ImGui::Combo("##on", &on, "Start\0Stop\0")) list[i].on = on == 0, changed = true;
        ImGui::SameLine();
        changed |= goal_name("##goals", list[i].goals);
        next_to(ImGui::GetFontSize() * 9.5f);
        ImGui::TextUnformatted("for");
        ImGui::SameLine();
        changed |= teams("##teams", list[i].teams);
        ImGui::SameLine();
        const bool remove = ImGui::SmallButton("X");
        ImGui::PopID();
        if (remove) {
            list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            break;
        }
    }
    if (ImGui::SmallButton("Add goals to switch")) {
        const auto& names = editor_.bots.checked().names;
        list.push_back({names.empty() ? "DEFEND_.*" : names.front(), 6, true});
        changed = true;
    }
    ImGui::PopID();
    return changed;
}

void BotPanel::draw_reactions() {
    BotSession& bots = editor_.bots;
    const BotSession::Checked& c = bots.checked();
    const float unit = ImGui::GetFontSize();
    ImGui::TextWrapped("Bots listen to the announcements of the game. Choose what they should do after each one.");
    for (const PlanProblem& p : std::vector(c.plan)) {
        ImGui::PushID(&p);
        if (p.fix != PlanFix::none && ImGui::SmallButton("Fix")) bots.fix(p);
        if (p.fix != PlanFix::none) ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, color_of(p.severity));
        ImGui::TextWrapped("%s", (p.message + " " + p.hint).c_str());
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
    if (const auto offers = c.reactions; !offers.empty()) {
        if (ImGui::Button(("Add " + std::to_string(offers.size()) + (offers.size() == 1 ? " suggestion" : " suggestions")).c_str())) edit_plan("Add suggested reactions", [&](BotPlan& p) { p.reactions.insert(p.reactions.end(), offers.begin(), offers.end()); });
        std::string text;
        for (const BotReaction& r : offers) {
            text += r.text + "\n";
            for (const GoalSwitch& s : r.switches) text += std::string("   ") + (s.on ? "start " : "stop ") + s.goals + "\n";
        }
        tooltip(text.c_str());
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(unit * 14);
    if (ImGui::BeginCombo("##new", "Add an announcement...", ImGuiComboFlags_HeightLarge)) {
        for (const Announcement& a : c.said) {
            if (std::any_of(bots.data().plan.reactions.begin(), bots.data().plan.reactions.end(), [&](const BotReaction& r) { return r.text == a.text; })) continue;
            ImGui::PushID(&a);
            if (ImGui::Selectable(a.text.c_str())) edit_plan("Add reaction", [&](BotPlan& p) { p.reactions.push_back({a.text, a.node, {}}); });
            ImGui::PopID();
        }
        if (c.said.empty()) ImGui::TextDisabled("The script of the map announces nothing yet.");
        ImGui::EndCombo();
    }
    BotPlan plan = bots.data().plan;
    bool changed = false;
    if (ImGui::CollapsingHeader("When the map starts", ImGuiTreeNodeFlags_DefaultOpen)) changed |= switches(plan.start, "start");
    for (std::size_t i = 0; i < plan.reactions.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        bool keep = true;
        if (ImGui::CollapsingHeader(("\"" + plan.reactions[i].text + "\"###r").c_str(), &keep, ImGuiTreeNodeFlags_DefaultOpen)) changed |= switches(plan.reactions[i].switches, "r");
        ImGui::PopID();
        if (!keep) {
            plan.reactions.erase(plan.reactions.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            break;
        }
    }
    if (changed) edit_plan("Change reactions", [&](BotPlan& p) { p = plan; });
}

void BotPanel::draw_routes() {
    BotSession& bots = editor_.bots;
    const BotSession::Checked& c = bots.checked();
    const float unit = ImGui::GetFontSize();
    ImGui::SeparatorText("Try a route");
    if (ImGui::Button("Click start and end in the map")) {
        if (on_open_tool) on_open_tool();
        tools_.mode = BotMode::route;
    }
    bool again = false;
    int team = bots.who.team == 0 ? 6 : bots.who.team;
    if (teams("Team", team)) bots.who.team = team == 6 ? 0 : team, again = true;
    ImGui::SameLine();
    again |= ImGui::Checkbox("In disguise", &bots.who.disguised);
    tooltip("A covert ops in the uniform of the enemy.");
    ImGui::SetNextItemWidth(unit * 14);
    if (ImGui::BeginCombo("##from", "From a spawn point...")) {
        for (std::size_t i = 0; i < c.spawns.size(); ++i) {
            const SpawnPlace& s = c.spawns[i];
            char text[96];
            std::snprintf(text, sizeof text, "%s at %.0f %.0f %.0f", team_name(s.teams), s.feet.x, s.feet.y, s.feet.z);
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(text)) bots.from = s.feet + Vec3{0, 0, 24}, again = true;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    std::string to;
    if (goal_name("To##to", to)) {
        for (const BotGoalPtr& g : bots.data().goals.goals) {
            if (g->goal && g->name == to && g->position()) bots.to = g->position(), again = true;
        }
        for (const GameGoal& g : c.game) {
            if (g.name == to) bots.to = g.position, again = true;
        }
    }
    if (!c.changes.empty() && ImGui::TreeNodeEx("When", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& [id, name] : c.changes) {
            bool on = bots.who.state.contains(id);
            ImGui::PushID(static_cast<int>(id));
            if (ImGui::Checkbox(name.c_str(), &on)) {
                if (on) bots.who.state.insert(id);
                else bots.who.state.erase(id);
                again = true;
            }
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
    if (ImGui::Checkbox("Colour waypoints by the way from the spawn points", &bots.show_costs)) ++bots.version;
    tooltip("Green is near, red is far away or out of reach.");
    if (again) bots.find_route();
    if (!bots.route_text().empty()) ImGui::TextWrapped("%s", bots.route_text().c_str());
    ImGui::SeparatorText("Ways that bots choose from");
    ImGui::TextWrapped("Bots take the shortest way by themselves. With route points from the Goals tab they also use others.");
    BotPlan plan = bots.data().plan;
    bool changed = false;
    for (std::size_t i = 0; i < plan.routes.size(); ++i) {
        BotRoute& r = plan.routes[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Separator();
        changed |= goal_name("Goal", r.goal);
        for (std::size_t k = 0; k < r.points.size(); ++k) {
            ImGui::PushID(static_cast<int>(k));
            changed |= goal_name("through", r.points[k], "ROUTE");
            ImGui::SameLine();
            const bool gone = ImGui::SmallButton("X");
            ImGui::PopID();
            if (gone) {
                r.points.erase(r.points.begin() + static_cast<std::ptrdiff_t>(k));
                changed = true;
                break;
            }
        }
        if (ImGui::SmallButton("Add route point")) {
            const auto it = std::find_if(c.names.begin(), c.names.end(), [](const std::string& n) { return n.starts_with("ROUTE"); });
            if (it == c.names.end()) editor_.report(Severity::info, "Add a goal of the type Route point first, in the Goals tab.");
            else r.points.push_back(*it), changed = true;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(unit * 4);
        double weight = r.weight;
        ImGui::InputDouble("Weight", &weight, 0, 0, "%.3g");
        if (ImGui::IsItemDeactivatedAfterEdit()) r.weight = std::clamp(weight, 0.0, 1000.0), changed = true;
        tooltip("Twice as much is taken twice as often.");
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("Delete route");
        ImGui::PopID();
        if (gone) {
            plan.routes.erase(plan.routes.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            break;
        }
    }
    if (ImGui::Button("Add route") && !c.names.empty()) plan.routes.push_back({c.names.front(), {}, 1}), changed = true;
    if (changed) edit_plan("Change routes", [&](BotPlan& p) { p = plan; });
}

void BotPanel::draw_problems() {
    BotSession& bots = editor_.bots;
    const std::vector<WayProblem> problems = bots.checked().problems; // a fix changes the list
    if (problems.empty() && bots.checked().plan.empty()) {
        ImGui::TextDisabled(bots.data().empty() ? "There is nothing to check yet." : "No problems found.");
        return;
    }
    const auto old = std::count_if(problems.begin(), problems.end(), [](const WayProblem& p) { return p.fix == WayFix::clear_old_flags; });
    if (old > 0 && ImGui::Button("Turn all old flags into goals")) bots.edit("Convert old flags", [](BotData& d) { convert_old_flags(d); return Status{}; });
    for (const PlanProblem& p : bots.checked().plan) ImGui::TextColored(color_of(p.severity), "Reactions: %s", p.message.c_str());
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(problems.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const WayProblem& p = problems[static_cast<std::size_t>(i)];
            ImGui::PushID(i);
            if (p.fix != WayFix::none) {
                if (ImGui::SmallButton("Fix")) bots.fix(p);
                ImGui::SameLine();
            }
            ImGui::PushStyleColor(ImGuiCol_Text, color_of(p.severity));
            if (ImGui::Selectable(p.message.c_str())) {
                if (const Waypoint* w = find_point(bots.data().nav, p.point)) {
                    bots.select(p.other ? std::vector<WayId>{p.point, p.other} : std::vector<WayId>{p.point});
                    if (on_look) on_look(w->at());
                } else if (const BotGoal* g = bots.data().goals.find(p.goal)) {
                    bots.goal = p.goal, ++bots.version;
                    if (on_look && g->position()) on_look(*g->position());
                }
            }
            ImGui::PopStyleColor();
            tooltip(p.hint.c_str());
            ImGui::PopID();
        }
    }
}

} // namespace spline
