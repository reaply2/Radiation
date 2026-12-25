#include "script/templates.h"

#include "script/vehicle.h"
#include "map/site.h"
#include "core/platform.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

namespace spline {
namespace {

constexpr const char* manager = "game_manager"; // as in all stock maps
constexpr const char* counter = "objectives_done";

std::string fill(std::string text, const std::map<std::string, std::string>& words) {
    for (const auto& [word, value] : words) {
        const std::string mark = "@" + word + "@";
        for (std::size_t at = 0; (at = text.find(mark, at)) != std::string::npos; at += value.size()) text.replace(at, mark.size(), value);
    }
    return text;
}

std::string number(double v) {
    std::string s = std::to_string(static_cast<long long>(std::llround(v)));
    return s;
}

// The event of a block, 0 for none.
NodeId find_event(const Graph& graph, std::string_view block, std::string_view event, std::string_view param = {}) {
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->kind != NodeKind::event || n->copy != 0 || !iequals(n->block, block) || !iequals(n->name, event)) continue;
        std::string have;
        for (const std::string& a : n->args) have += (have.empty() ? "" : " ") + a;
        if (iequals(have, param)) return n->id;
    }
    return 0;
}

NodeId find_action(const Graph& graph, NodeId event, const std::function<bool(const GraphNode&)>& fits) {
    NodeId at = event;
    for (std::size_t steps = 0; at && steps <= graph.nodes.size(); ++steps, at = graph.next(at)) {
        if (const GraphNode* n = graph.find(at); n->kind == NodeKind::action && fits(*n)) return at;
    }
    return 0;
}

NodeId last_of(const Graph& graph, NodeId event) {
    NodeId at = event;
    for (std::size_t steps = 0; steps <= graph.nodes.size(); ++steps) {
        const NodeId next = graph.next(at);
        if (!next) break;
        at = next;
    }
    return at;
}

// The last node of an event that runs before anything there can wait.
NodeId before_wait(const Graph& graph, NodeId event) {
    NodeId at = event;
    for (std::size_t steps = 0; steps <= graph.nodes.size(); ++steps) {
        const NodeId next = graph.next(at);
        const GraphNode* n = graph.find(next);
        if (!n || n->kind != NodeKind::action || iequals(n->name, "wait") || (iequals(n->name, "trigger") && !n->args.empty() && iequals(n->args[0], "self")) || std::any_of(n->args.begin(), n->args.end(), [](const std::string& a) { return iequals(a, "wait") || iequals(a, "wait_while_equal"); }) || iequals(n->name, "faceangles") || iequals(n->name, "playanim") || iequals(n->name, "halt") || iequals(n->name, "resetscript")) break;
        at = next;
    }
    return at;
}

} // namespace

const std::vector<TemplateInfo>& script_templates() {
    static const std::vector<TemplateInfo> list{
        {"match", "Rules of the match", "The time limit, how often the teams come back, and who wins when the time is over. Every map needs this once. The other ones add it when it is missing.", "", false, true},
        {"dynamite", "Blow up a wall", "The attackers plant dynamite to destroy it. It counts for winning.", "Old Wall", true, true},
        {"documents", "Steal documents", "The attackers carry something from one place to another. It counts for winning.", "Secret Documents", false, true},
        {"bridge", "Build a bridge", "Engineers of the attackers build it, and the others can blow it up again.", "Bridge", true, true},
        {"command_post", "Command post", "Engineers of either team build it. Their team then loads its special weapons faster.", "Command Post", false, false},
        {"flag", "Capture a flag", "Who touches the flag gets the spawn points around it.", "Forward Flag", false, true},
        {"vehicle", "Escort a vehicle", "It drives on while an attacker is beside it. It counts for winning.", "Truck", true, true},
    };
    return list;
}

std::vector<NodeId> add_script_text(Graph& graph, std::string_view text) {
    Graph extra = import_script(parse_script(text).script);
    arrange(extra);
    float bottom = 0, left = 0;
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->function.empty()) bottom = std::max(bottom, n->y + node_size(*n).h);
    }
    if (!graph.nodes.empty()) bottom += 90;
    std::vector<NodeId> fresh;
    std::map<NodeId, NodeId> made; // old to new
    for (const Graph::NodePtr& n : extra.nodes) {
        if (n->kind == NodeKind::event) {
            std::string param;
            for (const std::string& a : n->args) param += (param.empty() ? "" : " ") + a;
            if (const NodeId old = find_event(graph, n->block, n->name, param)) {
                // Everything of this chain hangs on the end of the old one.
                // The rules of the match must not stand behind a countdown that somebody made there.
                NodeId after = iequals(n->name, "spawn") ? before_wait(graph, old) : last_of(graph, old);
                const NodeId rest = graph.next(after);
                graph.disconnect(after, 0);
                const std::vector<NodeId> below = rest ? graph.chain(rest) : std::vector<NodeId>();
                const float top = rest ? graph.find(rest)->y : 0;
                float x = graph.find(after)->x, y = graph.find(after)->y + node_size(*graph.find(after)).h + 22;
                for (NodeId at = extra.next(n->id); at; at = extra.next(at)) {
                    GraphNode node = *extra.find(at);
                    node.id = 0, node.x = x, node.y = y;
                    y += node_size(node).h + 22;
                    const NodeId id = graph.add(std::move(node));
                    made[at] = id;
                    static_cast<void>(graph.connect({after, id, 0, 0}));
                    after = id;
                }
                if (rest) {
                    static_cast<void>(graph.connect({after, rest, 0, 0}));
                    for (const NodeId id : below) graph.change(id)->y += y - top;
                }
                made[n->id] = 0;
                continue;
            }
        }
        if (made.contains(n->id)) continue;
        GraphNode node = *n;
        node.id = 0;
        node.origin.reset();
        node.x += left, node.y += bottom;
        const bool event = node.kind == NodeKind::event;
        made[n->id] = graph.add(std::move(node));
        if (event) fresh.push_back(made[n->id]);
    }
    for (const GraphWire& w : extra.wires) {
        const NodeId from = made[w.from], to = made[w.to];
        if (from && to && !graph.next(from, w.pin)) static_cast<void>(graph.connect({from, to, w.pin, w.to_pin}));
    }
    return fresh;
}

Result<TemplateResult> add_template(const TemplateOptions& options, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph) {
    const auto info = std::find_if(script_templates().begin(), script_templates().end(), [&](const TemplateInfo& t) { return t.id == options.id; });
    if (info == script_templates().end()) return Error{ErrorCode::invalid_argument, "There is no ready-made objective called \"" + options.id + "\".", "", "Use one of: match, dynamite, documents, bridge, command_post, flag, vehicle."};
    TemplateResult out;
    std::string name = options.name.empty() ? info->subject : options.name;
    // Quotes would end the text for the game.
    std::erase_if(name, [](char c) { return c == '"' || c == '\\' || static_cast<unsigned char>(c) < 32; });
    if (name.size() > 40) name.resize(40);
    std::string base = ascii_lower(name);
    for (char& c : base) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) c = '_';
    }
    if (base.empty()) base = "objective";
    base = unused_name(document.content(), base);
    while (std::any_of(graph.nodes.begin(), graph.nodes.end(), [&](const auto& n) { return n->kind == NodeKind::event && iequals(n->block, base); })) base += "b";
    out.base = base;
    const int attackers = options.allies_attack ? 1 : 0, defenders = 1 - attackers; // 0 is Axis, 1 is Allies
    const char* teams[] = {"Axis", "Allies"};
    std::map<std::string, std::string> words{{"x", base}, {"name", name}, {"attack", std::to_string(attackers)}, {"defend", std::to_string(defenders)}, {"Attackers", teams[attackers]}, {"Defenders", teams[defenders]},
                                             {"done", options.allies_attack ? "allies_objective_done" : "axis_objective_done"}};
    const Vec3 forward = options.heading == Heading::east ? Vec3{1, 0, 0} : options.heading == Heading::west ? Vec3{-1, 0, 0} : options.heading == Heading::north ? Vec3{0, 1, 0} : Vec3{0, -1, 0};
    const Vec3 side{-forward.y, forward.x, 0};
    const auto at = [&](double ahead, double left, double up) { return options.place + forward * ahead + side * left + Vec3{0, 0, up}; };
    const auto box_of = [&](Vec3 a, Vec3 b) { return Aabb{{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}, {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}}; };

    using Keys = std::vector<std::pair<const char*, std::string>>;
    const auto set = [&](ObjectId id, const Keys& keys) -> Status {
        for (const auto& [key, value] : keys) {
            if (auto s = edit.set_key(id, key, value); !s) return s;
        }
        out.objects.push_back(id);
        return {};
    };
    const auto point = [&](const char* classname, Vec3 place, const Keys& keys, double angle = 0) -> Status {
        const auto id = add_point_entity(edit, catalogue, classname, place, angle);
        return id ? set(*id, keys) : Status(id.error());
    };
    const auto solid = [&](const char* classname, const Aabb& box, const std::string& texture, const Keys& keys) -> Status {
        ShapeSpec spec;
        spec.box = box;
        const auto shape = add_shape(document, edit, spec, {texture, texture, texture});
        if (!shape) return shape.error();
        const auto id = make_entity(document, edit, *shape, classname);
        return id ? set(*id, keys) : Status(id.error());
    };
    // The selected brushes, or a new shape. Tells where they are.
    Aabb body;
    const auto main_part = [&](const char* classname, const Aabb& box, const Keys& keys) -> Status {
        if (!options.brushes.empty()) {
            const auto id = one_entity(document, edit, options.brushes, classname, base, body, options.extent);
            if (!id) return id.error();
            if (*id != 0) return set(*id, keys);
        }
        body = box;
        return solid(classname, box, options.texture, keys);
    };
    // Without it nobody sees that there is something to build. As in the maps of
    // the game: crates to see, and a marker around them that stops players and
    // that bots look for (SP_misc_constructiblemarker in g_misc.c). The model of
    // the marker itself would be drawn without its skin, see CG_Mover in cg_ents.c.
    // Both have one name, and setstate changes everything with that name.
    const auto materials = [&](Vec3 place, const char* whose) -> Status {
        const std::string id = base + "_materials";
        if (!catalogue.find("misc_constructiblemarker") || !catalogue.find("misc_gamemodel")) return {};
        if (auto s = point("misc_gamemodel", place + Vec3{0, 0, 4}, {{"_group", id}, {"targetname", id}, {"model", "models/mapobjects/cmarker/cmarker_crates.md3"}, {"skin", std::string("models/mapobjects/cmarker/") + whose + "_crates.skin"}}); !s) return s;
        if (auto s = solid("misc_constructiblemarker", {{place.x - 32, place.y - 32, place.z}, {place.x + 32, place.y + 32, place.z + 48}}, "common/clip", {{"_group", id}, {"targetname", id}, {"scriptname", id}, {"target", base + "_area"}, {"description", name}}); !s) return s;
        const ObjectId marker = out.objects.back();
        ShapeSpec spec;
        spec.box = {{place.x - 4, place.y - 4, place.z}, {place.x + 4, place.y + 4, place.z + 8}};
        const auto origin = add_shape(document, edit, spec, {"common/origin", "common/origin", "common/origin"});
        return origin ? edit.move_to_entity(*origin, marker) : Status(origin.error());
    };
    const auto around = [&](const Aabb& b, double margin) { return Aabb{{b.min.x - margin, b.min.y - margin, b.min.z}, {b.max.x + margin, b.max.y + margin, b.max.z + 32}}; };

    // ---- The match itself
    const std::vector<Entity>& entities = document.content().entities;
    if (std::none_of(entities.begin(), entities.end(), [](const Entity& e) { return iequals(e.classname(), "script_multiplayer"); })) {
        if (auto s = point("script_multiplayer", at(0, 96, 96), {{"scriptname", manager}}); !s) return s.error();
    }
    const auto script = [&](std::string_view text) {
        const auto fresh = add_script_text(graph, fill(std::string(text), words));
        out.events.insert(out.events.end(), fresh.begin(), fresh.end());
    };
    if (!find_event(graph, manager, "spawn")) {
        script(R"(game_manager
{
	spawn
	{
		wm_axis_respawntime 30
		wm_allied_respawntime 20
		wm_set_round_timelimit 20
		// Who wins when the time is over: 0 Axis, 1 Allies
		wm_set_defending_team @defend@
		wm_setwinner @defend@
	}
}
)");
    }
    if (options.id == "match") {
        out.next = "Change the times in the Script window, below game_manager. Then add objectives.";
        return out;
    }

    // ---- Its number on the list of objectives
    const auto numbered = [&](bool wins) -> Status {
        const NodeId start = find_event(graph, manager, "spawn");
        int count = 1;
        if (NodeId node = find_action(graph, start, [](const GraphNode& n) { return iequals(n.name, "wm_number_of_objectives"); })) {
            const GraphNode* old = graph.find(node);
            count = (old->args.empty() ? 0 : std::atoi(old->args[0].c_str())) + 1;
            // MAX_OBJECTIVES in bg_public.h, checked in G_ScriptAction_NumberofObjectives.
            if (count > 8) return Error{ErrorCode::too_large, "The game shows at most 8 objectives, and this map has them.", "", "Remove one in the Script window first, below game_manager."};
            graph.change(node)->args = {std::to_string(count)};
        } else {
            script("game_manager\n{\n\tspawn\n\t{\n\t\twm_number_of_objectives 1\n\t}\n}\n");
        }
        words["n"] = std::to_string(count);
        script("game_manager\n{\n\tspawn\n\t{\n\t\t// @n@: @name@\n\t\twm_objective_status @n@ 0 0\n\t\twm_objective_status @n@ 1 0\n\t}\n}\n");
        if (!wins) return {};
        // The round ends when all objectives that count are done.
        const NodeId done = find_event(graph, manager, "trigger", words["done"]);
        if (!done) {
            if (!graph.variable(counter)) graph.variables.push_back({counter, manager, 0, "How many of the objectives that count are done"});
            script(R"(game_manager
{
	trigger @done@
	{
		accum $objectives_done inc 1
		// How many objectives it takes to win
		accum $objectives_done abort_if_not_equal 1
		wm_setwinner @attack@
		wait 1500
		wm_endround
	}
}
)");
        } else if (const NodeId limit = find_action(graph, done, [](const GraphNode& n) { return iequals(n.name, "accum") && n.args.size() >= 3 && n.args[0] == std::string("$") + counter && iequals(n.args[1], "abort_if_not_equal"); })) {
            GraphNode* node = graph.change(limit);
            node->args[2] = std::to_string(std::atoi(node->args[2].c_str()) + 1);
        } else out.next = "The event \"" + words["done"] + "\" of game_manager was changed by hand, so set there how many objectives it takes to win. ";
        return {};
    };

    const std::string attack_flag = attackers ? "2" : "1", defend_flag = attackers ? "1" : "2"; // of trigger_objective_info: AXIS_OBJECTIVE 1, ALLIED_OBJECTIVE 2
    if (options.id == "dynamite") {
        // Dynamite needs a trigger_objective_info of the other team around it, and
        // class 3 for the damage, see G_ExplodeMissile in g_missile.c and
        // SP_func_explosive in g_mover.c. With health 0 bots would leave it alone, and
        // with more the class still keeps weaker weapons from breaking it (G_Damage).
        if (auto s = main_part("func_explosive", box_of(at(-8, -64, 0), at(8, 64, 128)), {{"targetname", base}, {"scriptname", base}, {"health", "100"}, {"constructible_class", "3"}, {"type", "brick"}, {"mass", "200"}}); !s) return s.error();
        if (auto s = solid("trigger_objective_info", around(body, 64), "common/trigger", {{"target", base}, {"targetname", base + "_area"}, {"scriptname", base + "_area"}, {"track", "the " + name}, {"shortname", name}, {"spawnflags", std::to_string(std::atoi(defend_flag.c_str()) + 16)}, {"score", "10"}}); !s) return s.error();
        if (auto s = numbered(true); !s) return s.error();
        script(R"(@x@
{
	death
	{
		wm_announce "@Attackers@ destroyed the @name@!"
		wm_objective_status @n@ @attack@ 1
		wm_objective_status @n@ @defend@ 2
		trigger game_manager @done@
	}
}
)");
        out.next += "Dynamite works anywhere in the area around it. Make that area larger or smaller as you like.";
    } else if (options.id == "documents") {
        // An item with a targetname is not there at first, see FinishSpawningItem in g_items.c.
        // Allies carry what Axis own, the red flag, see Team_TouchEnemyFlag in g_team.c.
        if (auto s = point(attackers ? "team_CTF_redflag" : "team_CTF_blueflag", at(0, 0, 32), {{"scriptname", base}, {"message", "the " + name}, {"model", "models/multiplayer/secretdocs/secretdocs.md3"}}); !s) return s.error();
        const Vec3 p = at(0, 0, 0), q = at(256, 0, 0);
        if (auto s = solid("trigger_objective_info", {{p.x - 64, p.y - 64, p.z}, {p.x + 64, p.y + 64, p.z + 96}}, "common/trigger", {{"targetname", base + "_area"}, {"scriptname", base + "_area"}, {"track", "the " + name}, {"shortname", name}, {"spawnflags", std::to_string(std::atoi(defend_flag.c_str()) + 16)}}); !s) return s.error();
        if (auto s = solid("trigger_flagonly_multiple", {{q.x - 64, q.y - 64, q.z}, {q.x + 64, q.y + 64, q.z + 96}}, "common/trigger", {{"targetname", base + "_goal"}, {"scriptname", base + "_goal"}, {"spawnflags", attackers ? "1" : "2"}}); !s) return s.error();
        if (auto s = numbered(true); !s) return s.error();
        script(R"(@x@
{
	trigger stolen
	{
		wm_announce "@Attackers@ have the @name@!"
	}

	trigger returned
	{
		wm_announce "@Defenders@ brought back the @name@!"
	}
}

@x@_goal
{
	death
	{
		wm_announce "@Attackers@ escaped with the @name@!"
		wm_objective_status @n@ @attack@ 1
		wm_objective_status @n@ @defend@ 2
		trigger game_manager @done@
	}
}
)");
        out.next += "Move the second area, " + base + "_goal, to where they must be taken.";
    } else if (options.id == "bridge") {
        // AXIS_CONSTRUCTIBLE 4, ALLIED_CONSTRUCTIBLE 8, see SP_func_constructible in g_mover.c.
        // INVULNERABLE is 2.
        Keys keys{{"targetname", base}, {"scriptname", base}, {"spawnflags", std::to_string((attackers ? 8 : 4) + (options.can_be_destroyed ? 0 : 2))}, {"constructible_class", "2"}, {"track", base}};
        if (options.seconds > 0) keys.push_back({"constructible_duration", std::to_string(static_cast<int>(std::clamp(options.seconds, 0.5, 60.0) * 1000))});
        if (auto s = main_part("func_constructible", box_of(at(-128, -48, 0), at(128, 48, 8)), keys); !s) return s.error();
        const ObjectId built = out.objects.back();
        if (auto s = solid("trigger_objective_info", around(body, 64), "common/trigger", {{"target", base}, {"targetname", base + "_area"}, {"scriptname", base + "_area"}, {"track", "the " + name}, {"shortname", name}, {"spawnflags", attack_flag}, {"score", "10"}}); !s) return s.error();
        // Beside the end where one arrives.
        const Vec3 middle = body.center(), size = body.size();
        Vec3 spot = middle - forward * (std::abs(dot(size, forward)) / 2 + 24) + side * (std::abs(dot(size, side)) / 2 + 24);
        spot.z = body.min.z;
        if (options.crates) spot = *options.crates;
        if (auto s = materials(spot, attackers ? "allied" : "axis"); !s) return s.error();
        if (options.crates) {
            if (const auto site = building_site(document, built)) {
                if (auto s = fit_area(edit, *site, options.extent); !s) return s.error();
            }
        }
        if (options.listed) {
            if (auto s = numbered(false); !s) return s.error();
        }
        const auto status = [&](const char* attack, const char* defend) { return options.listed ? std::string("\t\twm_objective_status @n@ @attack@ ") + attack + "\n\t\twm_objective_status @n@ @defend@ " + defend + "\n" : std::string(); };
        std::string text = "@x@\n{\n\tbuilt final\n\t{\n\t\tsetstate @x@_materials invisible\n\t\twm_announce \"@Attackers@ built the @name@!\"\n" + status("1", "2") + "\t}\n";
        if (options.can_be_destroyed) text += "\n\tdestroyed final\n\t{\n\t\tsetstate @x@_materials default\n\t\twm_announce \"@Defenders@ destroyed the @name@!\"\n" + status("0", "0") + "\t}\n";
        script(text + "}\n");
        out.next += "In the game only the crates are there at first, until somebody builds it. The area around it is where engineers can work.";
    } else if (options.id == "command_post") {
        // Two constructions with one name, one for each team, see
        // Think_SetupObjectiveInfo in g_trigger.c.
        const Aabb box = box_of(at(-16, -32, 0), at(16, 32, 48));
        for (const int team : {0, 1}) {
            if (auto s = solid("func_constructible", box, options.texture, {{"targetname", base}, {"scriptname", base + (team ? "_allies" : "_axis")}, {"spawnflags", team ? "8" : "4"}, {"constructible_class", "2"}}); !s) return s.error();
        }
        if (auto s = solid("trigger_objective_info", around(box, 64), "common/trigger", {{"target", base}, {"targetname", base + "_area"}, {"scriptname", base + "_area"}, {"track", "the " + name}, {"shortname", name}, {"spawnflags", "67"}, {"score", "5"}}); !s) return s.error();
        if (auto s = materials(at(0, 0, 0), "neutral"); !s) return s.error();
        for (const int team : {0, 1}) {
            words["own"] = std::to_string(team), words["Own"] = teams[team], words["part"] = team ? "allies" : "axis";
            script(R"(@x@_@part@
{
	built final
	{
		setstate @x@_materials invisible
		sethqstatus @own@ 1
		wm_announce "@Own@ @name@ is ready. Charge speed is up!"
	}

	destroyed final
	{
		setstate @x@_materials default
		sethqstatus @own@ 0
		wm_announce "@Own@ @name@ is destroyed!"
	}
}
)");
        }
        out.next += "In the game only the crates are there until an engineer builds it. Both teams have a brush of their own in the same place.";
    } else if (options.id == "flag") {
        // SPAWNPOINT 1 switches the spawn points that it targets, see checkpoint_spawntouch in g_team.c.
        if (auto s = point("team_WOLF_checkpoint", at(0, 0, 0), {{"targetname", base}, {"scriptname", base}, {"spawnflags", "1"}, {"target", base + "_spawns"}}); !s) return s.error();
        if (auto s = point("team_WOLF_objective", at(0, 0, 64), {{"targetname", base + "_area"}, {"scriptname", base + "_area"}, {"description", name}, {"spawnflags", defenders ? "2" : "1"}}); !s) return s.error();
        const double yaw = options.heading == Heading::east ? 0 : options.heading == Heading::north ? 90 : options.heading == Heading::west ? 180 : 270;
        for (int i = 0; i < 4; ++i) {
            for (const int team : {0, 1}) {
                // The defenders own it at first.
                if (auto s = point(team ? "team_CTF_bluespawn" : "team_CTF_redspawn", at(-96 - 64 * (i / 2), (team ? 48 : -48) + (team ? 64 : -64) * (i % 2), 32), {{"targetname", base + "_spawns"}, {"spawnflags", team == defenders ? "2" : "0"}}, yaw); !s) return s.error();
            }
        }
        if (auto s = numbered(false); !s) return s.error();
        const std::string owner = base + "_owner"; // 0 Axis, 1 Allies
        graph.variables.push_back({owner, base, 0, "0 Axis, 1 Allies"});
        words["owner"] = "$" + owner;
        script("@x@\n{\n\tspawn\n\t{\n\t\t// Who has it at first: 0 Axis, 1 Allies\n\t\taccum @owner@ set @defend@\n\t}\n}\n");
        for (const int team : {defenders, attackers}) {
            words["own"] = std::to_string(team), words["other"] = std::to_string(1 - team), words["Own"] = teams[team], words["event"] = team ? "allied_capture" : "axis_capture";
            script(R"(@x@
{
	trigger @event@
	{
		accum @owner@ abort_if_equal @own@
		accum @owner@ set @own@
		wm_announce "@Own@ captured the @name@!"
		wm_objective_status @n@ @own@ 1
		wm_objective_status @n@ @other@ 2
		alertentity @x@_area
		setautospawn "@name@" @own@
	}
}
)");
        }
        out.next += "Move the spawn points around it to where there is room for players.";
    } else if (options.brushes.empty() && !options.simple) {
        VehicleSpec spec;
        spec.kind = options.vehicle, spec.base = base, spec.allies = options.allies_attack, spec.corners = options.route, spec.floor = options.floor;
        if (spec.corners.empty()) spec.corners = {at(0, 0, 0), at(768, 0, 0)};
        const auto made = add_vehicle(spec, document, edit, catalogue);
        if (!made) return made.error();
        out.objects.insert(out.objects.end(), made->objects.begin(), made->objects.end());
        if (options.listed) {
            if (auto s = numbered(true); !s) return s.error();
        }
        const auto fresh = add_vehicle_script(graph, *find_vehicle_kind(options.vehicle), {base, name, made->legs, options.speed, options.escorted});
        out.events.insert(out.events.end(), fresh.begin(), fresh.end());
        script(std::string("@x@\n{\n\ttrigger arrived\n\t{\n\t\twm_announce \"@Attackers@ brought the @name@ through!\"\n") +
               (options.listed ? "\t\twm_objective_status @n@ @attack@ 1\n\t\twm_objective_status @n@ @defend@ 2\n\t\ttrigger game_manager @done@\n" : "") + "\t}\n}\n");
        out.done = "trigger arrived";
        out.next += options.escorted ? "It drives while one of the " + words["Attackers"] + " is near, and stands still when nobody is. Select it and choose \"Change the way\" to lead it somewhere else." : "It starts when one of the " + words["Attackers"] + " comes near. Select it and choose \"Change the way\" to lead it somewhere else.";
    } else {
        out.done = "trigger go2";
        // A script_mover goes where its origin brush is, see followspline in g_script_actions.c.
        const Aabb box = box_of(at(-64, -32, 8), at(64, 32, 72));
        if (auto s = main_part("script_mover", box, {{"targetname", base}, {"scriptname", base}, {"spawnflags", "2"}}); !s) return s.error();
        const ObjectId mover = out.objects.back();
        const Vec3 center{(body.min.x + body.max.x) / 2, (body.min.y + body.max.y) / 2, body.min.z + 16};
        ShapeSpec origin;
        origin.box = {{center.x - 8, center.y - 8, center.z - 8}, {center.x + 8, center.y + 8, center.z + 8}};
        const auto middle = add_shape(document, edit, origin, {"common/origin", "common/origin", "common/origin"});
        if (!middle) return middle.error();
        if (auto s = edit.move_to_entity(*middle, mover); !s) return s.error();
        for (int i = 1; i <= 3; ++i) {
            Keys keys{{"targetname", base + "_path" + std::to_string(i)}};
            if (i < 3) keys.emplace_back("target", base + "_path" + std::to_string(i + 1));
            if (auto s = point("info_train_spline_main", center + forward * (384.0 * (i - 1)), keys); !s) return s.error();
        }
        // AXIS_ONLY 1, ALLIED_ONLY 2
        for (int i = 0; i < 2; ++i) {
            const Vec3 shift = forward * (384.0 * i);
            Aabb area = around(body, 96);
            area.min = area.min + shift, area.max = area.max + shift;
            if (auto s = solid("trigger_multiple", area, "common/trigger", {{"targetname", base + "_stop" + std::to_string(i + 1)}, {"scriptname", base + "_stop" + std::to_string(i + 1)}, {"spawnflags", attackers ? "2" : "1"}}); !s) return s.error();
        }
        if (auto s = numbered(true); !s) return s.error();
        const std::string stage = base + "_stage";
        graph.variables.push_back({stage, base, 0, "0 at the first stop, 1 driving, 2 at the second stop, 3 driving, 4 arrived"});
        words["stage"] = "$" + stage;
        script(R"(@x@
{
	trigger go1
	{
		accum @stage@ abort_if_not_equal 0
		accum @stage@ set 1
		wm_announce "The @name@ is on its way!"
		followspline 0 @x@_path1 80 wait
		accum @stage@ set 2
	}

	trigger go2
	{
		accum @stage@ abort_if_not_equal 2
		accum @stage@ set 3
		followspline 0 @x@_path2 80 wait
		accum @stage@ set 4
		wm_announce "@Attackers@ brought the @name@ through!"
		wm_objective_status @n@ @attack@ 1
		wm_objective_status @n@ @defend@ 2
		trigger game_manager @done@
	}
}

@x@_stop1
{
	activate
	{
		trigger @x@ go1
	}
}

@x@_stop2
{
	activate
	{
		trigger @x@ go2
	}
}
)");
        out.next += "Move the points of its path. At each of the two areas it waits for an attacker.";
    }
    return out;
}

} // namespace spline
