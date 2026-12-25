#include "script/mission.h"

#include "core/platform.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {

bool stage_can_end(std::string_view id) { return id == "dynamite" || id == "documents" || id == "vehicle"; }

std::string mission_problem(const MissionSpec& s) {
    if (s.stages.empty()) return "Add a stage first.";
    if (s.stages.size() > 8) return "The game shows at most 8 objectives."; // MAX_OBJECTIVES in bg_public.h
    for (std::size_t i = 0; i < s.stages.size(); ++i) {
        const MissionStage& stage = s.stages[i];
        if (stage.id != "bridge" && stage.id != "flag" && !stage_can_end(stage.id)) return "Stage " + std::to_string(i + 1) + " cannot be a part of a plan.";
        if (stage.name.empty()) return "Give stage " + std::to_string(i + 1) + " a name.";
        for (std::size_t k = 0; k < i; ++k) if (iequals(s.stages[k].name, stage.name)) return "Two stages have the name \"" + stage.name + "\".";
    }
    if (!stage_can_end(s.stages.back().id)) return "The last stage must end the match: a wall to blow up, documents or a vehicle.";
    return {};
}

Result<MissionResult> add_mission(const MissionSpec& s, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph) {
    if (const std::string bad = mission_problem(s); !bad.empty()) return Error{ErrorCode::invalid_argument, bad, "", ""};
    MissionResult out;
    const Vec3 line = s.to - s.from;
    const double far = std::hypot(line.x, line.y);
    if (far < 256) return Error{ErrorCode::invalid_argument, "the start and the end are too close together.", "", "Put them at least 256 units apart."};
    const Heading heading = std::abs(line.x) >= std::abs(line.y) ? (line.x >= 0 ? Heading::east : Heading::west) : line.y >= 0 ? Heading::north : Heading::south;
    const double yaw = heading == Heading::east ? 0 : heading == Heading::north ? 90 : heading == Heading::west ? 180 : 270;
    const auto on_floor = [&](Vec3 p) {
        p.x = std::round(p.x / 8) * 8, p.y = std::round(p.y / 8) * 8;
        if (s.floor) p.z = std::ceil(s.floor(p.x, p.y, p.z));
        return p;
    };
    const char* teams[] = {"Axis", "Allies"};
    const int attackers = s.allies_attack ? 1 : 0;
    const auto spawns = [&](Vec3 place, int team, const std::string& name, bool active, double angle, std::vector<ObjectId>& into) -> Status {
        const double turn = angle * std::numbers::pi / 180;
        const Vec3 ahead{std::cos(turn), std::sin(turn), 0}, side{-ahead.y, ahead.x, 0};
        for (int i = 0; i < 8; ++i) {
            const Vec3 p = on_floor(place - ahead * (72.0 * (i / 4)) + side * (72.0 * (i % 4) - 108));
            const auto id = add_point_entity(edit, catalogue, team ? "team_CTF_bluespawn" : "team_CTF_redspawn", p + Vec3{0, 0, 32}, angle);
            if (!id) return id.error();
            // 2 is STARTACTIVE. Others wait for alertentity, see Use_Team_Spawnpoint in g_team.c.
            if (auto st = edit.set_key(*id, "spawnflags", active ? "2" : "0"); !st) return st;
            if (!name.empty()) if (auto st = edit.set_key(*id, "targetname", name); !st) return st;
            into.push_back(*id);
        }
        // The name of this place in the limbo menu. Its flag says whose it is: 1 Axis, 2 Allies.
        const auto area = add_point_entity(edit, catalogue, "team_WOLF_objective", on_floor(place) + Vec3{0, 0, 64}, 0);
        if (!area) return area.error();
        into.push_back(*area);
        return {};
    };
    const auto describe = [&](ObjectId area, const std::string& text, int team) -> Status {
        if (auto st = edit.set_key(area, "description", text); !st) return st;
        return edit.set_key(area, "spawnflags", team ? "2" : "1");
    };

    if (s.first_spawns) {
        for (const int team : {attackers, 1 - attackers}) {
            const bool attack = team == attackers;
            std::vector<ObjectId> made;
            // The defenders stand behind the last stage and look at it.
            const Vec3 place = attack ? s.from : s.to + line * (std::min(448.0, far * 0.25) / far);
            if (auto st = spawns(place, team, "", true, attack ? yaw : std::fmod(yaw + 180, 360), made); !st) return st.error();
            if (auto st = describe(made.back(), std::string(teams[team]) + " Base", team); !st) return st.error();
            out.objects.insert(out.objects.end(), made.begin(), made.end());
        }
    }

    struct Done { std::string block, event; };
    std::vector<Done> done;
    for (std::size_t i = 0; i < s.stages.size(); ++i) {
        const MissionStage& stage = s.stages[i];
        TemplateOptions o;
        o.id = stage.id, o.name = stage.name, o.allies_attack = s.allies_attack, o.heading = heading, o.brushes = stage.brushes, o.texture = s.texture, o.extent = s.extent, o.floor = s.floor ? Floor([&s](double x, double y, double z) { return std::optional(s.floor(x, y, z)); }) : Floor();
        o.place = on_floor(stage.place ? *stage.place : s.from + line * ((i + 1.0) / static_cast<double>(s.stages.size())));
        if (stage.id == "vehicle") {
            // It arrives where the stage is, and comes from the direction of the one before.
            const double part = far / static_cast<double>(s.stages.size());
            o.route = {on_floor(o.place - normalized(Vec3{line.x, line.y, 0}) * std::clamp(part * 0.6, 640.0, 3072.0)), o.place};
        }
        auto made = add_template(o, document, edit, catalogue, graph);
        if (!made) return made.error();
        std::vector<ObjectId> mine = made->objects;
        const std::string& base = made->base;
        out.bases.push_back(base);
        done.push_back(stage.id == "documents" ? Done{base + "_goal", "death"} : stage.id == "bridge" ? Done{base, "built final"} : stage.id == "vehicle" ? Done{base, made->done} :
                       stage.id == "flag" ? Done{base, s.allies_attack ? "trigger allied_capture" : "trigger axis_capture"} : Done{base, "death"});
        if (stage.spawns_move && stage.id != "flag") {
            std::vector<ObjectId> places;
            if (auto st = spawns(o.place - normalized(Vec3{line.x, line.y, 0}) * 256, attackers, base + "_forward", false, yaw, places); !st) return st.error();
            const std::string area = base + "_forward_area";
            if (auto st = edit.set_key(places.back(), "targetname", area); !st) return st.error();
            if (auto st = edit.set_key(places.back(), "scriptname", area); !st) return st.error();
            if (auto st = describe(places.back(), "Forward Base " + std::to_string(i + 1), attackers); !st) return st.error();
            mine.insert(mine.end(), places.begin(), places.end());
        }
        out.stages.push_back(mine);
        out.objects.insert(out.objects.end(), mine.begin(), mine.end());
    }

    // ---- What makes it a chain. One number says how far the attackers are, so
    // that building a bridge a second time does not open the next stage again.
    const std::string counter = [&] {
        std::string name = "mission_stage";
        for (int i = 2; graph.variable(name); ++i) name = "mission_stage" + std::to_string(i);
        return name;
    }();
    graph.variables.push_back({counter, "game_manager", 0, "How many stages of the plan are done"});
    const auto wait_for = [&](std::size_t i, bool open) { // what a locked stage is made of
        const std::string& base = out.bases[i];
        const std::string& id = s.stages[i].id;
        const char* state = open ? " default\n" : " invisible\n";
        std::string t;
        // Without its area the game lets nobody plant or build there, see G_SetEntState in g_utils.c.
        if (id == "dynamite" || id == "bridge") t += "\t\tsetstate " + base + "_area" + state;
        if (id == "bridge") t += "\t\tsetstate " + base + "_materials" + state;
        if (id == "documents") t += "\t\tsetstate " + base + "_goal" + state;
        if (id == "vehicle" && s.stages[i].brushes.empty()) t += open ? "\t\ttrigger " + base + " unlock\n" : "\t\taccum $" + base + "_locked bitset 0\n";
        else if (id == "vehicle") t += "\t\tsetstate " + base + "_stop1" + state + "\t\tsetstate " + base + "_stop2" + state;
        if (id == "flag") t += "\t\tsetstate " + base + state;
        return t;
    };
    const std::string prefix = counter == "mission_stage" ? "stage" : counter.substr(8);
    for (std::size_t i = 0; i < s.stages.size(); ++i) {
        const bool moves = s.stages[i].spawns_move && s.stages[i].id != "flag", last = i + 1 == s.stages.size();
        if ((last || !s.in_order) && !moves) continue;
        const std::string event = prefix + std::to_string(i + 1) + "_done", number = std::to_string(i);
        add_script_text(graph, done[i].block + "\n{\n\t" + done[i].event + "\n\t{\n\t\ttrigger game_manager " + event + "\n\t}\n}\n"); // one at a time, because it joins them to events that are there
        std::string text = "game_manager\n{\n\ttrigger " + event + "\n\t{\n";
        if (s.in_order) text += "\t\taccum $" + counter + " abort_if_not_equal " + number + "\n\t\taccum $" + counter + " set " + std::to_string(i + 1) + "\n";
        else text += "\t\taccum $" + counter + " abort_if_bitset " + number + "\n\t\taccum $" + counter + " bitset " + number + "\n";
        if (moves) {
            text += "\t\talertentity " + out.bases[i] + "_forward\n";
            text += "\t\tsetstate " + out.bases[i] + "_forward_area default\n";
            text += "\t\tsetautospawn \"Forward Base " + std::to_string(i + 1) + "\" " + std::to_string(attackers) + "\n";
        }
        if (!last && s.in_order) text += wait_for(i + 1, true) + "\t\twm_announce \"Next: " + s.stages[i + 1].name + "\"\n";
        text += "\t}\n}\n";
        add_script_text(graph, text);
    }
    // The areas look for what they belong to in their first moments, see
    // Think_SetupObjectiveInfo in g_trigger.c, so they are locked a little later.
    // Each does it in a script of its own, where no other event can cut the wait short.
    const auto lock = [&](const std::string& block, const std::string& what, bool later = true) { add_script_text(graph, block + "\n{\n\tspawn\n\t{\n" + (later ? "\t\twait 500\n" : "") + what + "\t}\n}\n"); };
    for (std::size_t i = 0; i < s.stages.size(); ++i) {
        const bool model = s.stages[i].id == "vehicle" && s.stages[i].brushes.empty();
        if (s.in_order && i) lock(out.bases[i] + (model ? "" : s.stages[i].id == "vehicle" ? "_stop2" : "_area"), wait_for(i, false), !model);
        const std::string forward = out.bases[i] + "_forward_area";
        if (s.stages[i].spawns_move && s.stages[i].id != "flag") lock(forward, "\t\tsetstate " + forward + " invisible\n"); // nobody can choose it yet
    }
    return out;
}

} // namespace spline
