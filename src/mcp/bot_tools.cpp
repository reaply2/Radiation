// Tools for waypoints and goals. They use the same code as the Bots window.
#include "bots/bot_script.h"
#include "core/platform.h"
#include "map/io.h"
#include "mcp/server.h"

#include <algorithm>
#include <cmath>

namespace spline::mcp {
namespace {

using namespace schema;

json place(Vec3 p) { return {std::round(p.x * 100) / 100, std::round(p.y * 100) / 100, std::round(p.z * 100) / 100}; }
Vec3 vec(const json& v) { return {v[0].get<double>(), v[1].get<double>(), v[2].get<double>()}; }

// What a call is about: the files beside a map, a single .way, or what the editor has open.
struct Source {
    BotData data;
    OpenedBots opened;
    MapContent map;
    bool has_map = false, in_editor = false;
    SurfaceLookup surfaces = surface_by_name;
    std::filesystem::path file; // the map
    std::uint64_t version = 0, state = 0; // of the editor
    std::vector<std::string> notes;
};

Result<Source> find_source(Workspace& ws, const json& args) {
    Source out;
    if (args.contains("path") == args.contains("document_id")) return Error{ErrorCode::invalid_argument, "give either \"document_id\" or \"path\".", "", ""};
    if (args.contains("path")) {
        const auto path = ws.readable(args["path"].get<std::string>());
        if (!path) return path.error();
        const std::string name = path_to_utf8(path->filename());
        if (iequals(path_to_utf8(path->extension()), ".way") || name.ends_with(".way.csv")) {
            const auto text = read_file(*path, max_way_size);
            if (!text) return text.error();
            auto way = name.ends_with(".csv") ? read_way_csv(*text) : read_way(*text);
            if (!way) return way.error();
            out.data.nav = std::move(way->nav);
            out.notes = std::move(way->notes);
            return out;
        }
        if (!iequals(path_to_utf8(path->extension()), ".map")) return Error{ErrorCode::unsupported, "waypoints are in .way and .way.csv files, or beside a .map.", args["path"], ""};
        auto map = load_map_file(*path);
        if (!map) return map.error();
        out.map = std::move(map->parsed.map);
        out.file = *path;
    } else {
        const auto doc = ws.document(args["document_id"]);
        if (!doc) return doc.error();
        out.map = (*doc)->map.content();
        out.file = (*doc)->path;
        out.in_editor = (*doc)->id == editor_document;
    }
    out.has_map = true;
    if (out.in_editor) {
        EditorLink& editor = *ws.editor();
        BotState bots;
        if (auto s = editor.on_main([&] { bots = editor.bots(), out.version = editor.version(); }); !s) return s.error();
        out.data = std::move(bots.data);
        out.opened = std::move(bots.opened);
        out.state = bots.state;
        if (bots.surfaces) out.surfaces = bots.surfaces;
        if (bots.solids) bots.solids(out.map);
    } else if (!out.file.empty()) {
        out.opened = open_bots(out.file);
        out.data = out.opened.data;
        out.notes = out.opened.notes;
        for (const auto& e : {out.opened.way_error, out.opened.goals_error}) {
            if (e) out.notes.push_back(e->text());
        }
    }
    return out;
}

const char* team_text(int teams) { return teams == 2 ? "axis" : teams == 4 ? "allies" : "both"; }

json goal_json(const BotGoal& g) {
    json out{{"name", g.name}, {"type", g.type()}, {"teams", team_text(g.teams())}};
    if (g.position()) out["place"] = place(*g.position());
    return out;
}

Result<json> load_waypoints(Workspace& ws, const json& args) {
    const auto source = find_source(ws, args);
    if (!source) return source.error();
    const NavMap& nav = source->data.nav;
    const std::size_t from = args.value("offset", std::size_t{0}), count = args.value("limit", std::size_t{200});
    json points = json::array(), goals = json::array(), game = json::array(), reactions = json::array();
    std::size_t links = 0;
    for (const WaypointPtr& w : nav.points) links += w->links.size();
    for (std::size_t i = from; i < nav.points.size() && i - from < count; ++i) {
        const Waypoint& w = *nav.points[i];
        json p{{"id", w.id}, {"place", place(w.at())}, {"radius", w.radius}, {"links", w.links}};
        if (w.flags) p["flags"] = flags_text(w.flags);
        if (!w.name.empty()) p["name"] = w.name;
        if (w.generated) p["generated"] = true;
        points.push_back(std::move(p));
    }
    for (const BotGoalPtr& g : source->data.goals.goals) {
        if (g->goal && !g->from_game()) goals.push_back(goal_json(*g));
    }
    if (source->has_map) {
        for (const GameGoal& g : game_goals(source->map)) game.push_back({{"name", g.name}, {"type", g.type}, {"teams", team_text(g.teams)}, {"place", place(g.position)}, {"object_id", g.entity}});
    }
    for (const BotReaction& r : source->data.plan.reactions) {
        json switches = json::array();
        for (const GoalSwitch& s : r.switches) switches.push_back({{"goals", s.goals}, {"teams", team_text(s.teams)}, {"on", s.on}});
        reactions.push_back({{"announcement", r.text}, {"switches", switches}});
    }
    return json{{"version", nav.version}, {"waypoints", nav.points.size()}, {"links", links}, {"points", points}, {"goals", goals}, {"game_goals", game}, {"reactions", reactions}, {"notes", source->notes}};
}

Result<json> generate_ways(Workspace& ws, const json& args) {
    auto found = find_source(ws, args);
    if (!found) return found.error();
    if (!found->has_map) return Error{ErrorCode::invalid_argument, "waypoints can only be made for a map.", "", "Give a document_id, or the path of a .map."};
    GenerateOptions options;
    options.spacing = std::clamp(args.value("spacing", options.spacing), 96.0, 512.0);
    if (args.contains("area")) {
        options.area.emplace();
        options.area->add(vec(args["area"]["from"]));
        options.area->add(vec(args["area"]["to"]));
    }
    std::filesystem::path target;
    if (!found->in_editor) {
        if (found->file.empty()) return Error{ErrorCode::invalid_argument, "this map has no file yet, so its waypoints have no place.", "", "Save it with save_map first."};
        const auto may = ws.writable(path_to_utf8(found->file), ".map");
        if (!may) return may.error();
        if (found->opened.way_error) return *found->opened.way_error;
        target = *may;
    }
    const bool suggest = args.value("suggest_goals", false);
    const auto source = std::make_shared<Source>(std::move(*found));
    const auto& record = ws.start_job("Generate waypoints", [source, options, target, suggest, editor = ws.editor(), &jobs = ws.job_system()](Job& job) -> Result<json> {
        const NavWorld world = NavWorld::build(source->map, source->surfaces);
        auto made = generate_waypoints(world, source->map, source->data.nav, options, jobs, &job);
        if (!made) return made.error();
        BotData data = source->data;
        data.nav = std::move(made->nav);
        json goals = json::array();
        if (suggest) {
            for (const Suggestion& s : suggest_goals(source->map, game_goals(source->map), data.goals, WayGraph(data.nav, &world), world, &job)) {
                data.goals.goals.push_back(std::make_shared<const BotGoal>(s.goal));
                json g = goal_json(s.goal);
                g["why"] = s.why;
                goals.push_back(std::move(g));
            }
        }
        json out{{"added", made->added}, {"kept", made->kept}, {"removed", made->removed}, {"waypoints", data.nav.points.size()}, {"goals", goals}, {"notes", made->notes}};
        if (job.cancel_requested()) return Error{ErrorCode::cancelled, "cancelled. Nothing was changed.", "", ""};
        if (!source->in_editor) {
            const auto saved = save_bots(target, data, source->opened);
            if (!saved) return saved.error();
            out["files"] = {path_to_utf8(bot_files_of(target).way.filename()), path_to_utf8(bot_files_of(target).goals.filename())};
            return out;
        }
        Status done;
        const Status reached = editor->on_main([&] {
            if (editor->version() != source->version || editor->bots().state != source->state) done = Error{ErrorCode::conflict, "the waypoints in the editor changed meanwhile.", "", "Start again."};
            else done = editor->edit_bots("Generate waypoints", std::move(data));
        });
        if (!reached) return reached.error();
        if (!done) return done.error();
        return out;
    });
    return json{{"job_id", record.id}};
}

Result<json> validate_ways(Workspace& ws, const json& args) {
    const auto source = find_source(ws, args);
    if (!source) return source.error();
    const NavWorld world = NavWorld::build(source->map, source->surfaces);
    const WayGraph graph(source->data.nav, source->has_map ? &world : nullptr);
    const auto problems = check_ways(source->data.nav, graph, {source->has_map ? &world : nullptr, &source->data.goals, spawn_places(source->map)});
    json list = json::array();
    std::size_t errors = 0;
    for (const WayProblem& p : problems) {
        errors += p.severity == Severity::error;
        if (list.size() >= args.value("limit", std::size_t{100})) continue;
        json item{{"severity", p.severity == Severity::error ? "error" : p.severity == Severity::warning ? "warning" : "info"}, {"message", p.message}};
        if (!p.hint.empty()) item["hint"] = p.hint;
        if (p.point) item["waypoint"] = p.point;
        if (p.other) item["link_to"] = p.other;
        if (!p.goal.empty()) item["goal"] = p.goal;
        list.push_back(std::move(item));
    }
    return json{{"waypoints", source->data.nav.points.size()}, {"problems", list}, {"errors", errors}, {"total", problems.size()}};
}

Result<json> find_route(Workspace& ws, const json& args) {
    const auto source = find_source(ws, args);
    if (!source) return source.error();
    const NavWorld world = NavWorld::build(source->map, source->surfaces);
    const WayGraph graph(source->data.nav, source->has_map ? &world : nullptr);
    Traveller who;
    const std::string team = args.value("team", "any");
    who.team = team == "axis" ? 2 : team == "allies" ? 4 : 0;
    who.disguised = args.value("disguised", false);
    for (const json& id : args.value("changed", json::array())) who.state.insert(id.get<ObjectId>());
    std::uint32_t ends[2] = {};
    for (const int i : {0, 1}) {
        const char* key = i == 0 ? "from" : "to";
        const json& given = args[key];
        std::optional<Vec3> at;
        if (given.is_array()) {
            at = vec(given);
        } else {
            const std::string name = given.get<std::string>();
            if (const BotGoal* g = source->data.goals.find(name)) at = g->position();
            for (const GameGoal& g : game_goals(source->map)) {
                if (g.name == name) at = g.position;
            }
            if (!at) return Error{ErrorCode::not_found, "there is no goal with this name.", name, "load_waypoints lists them."};
        }
        const auto point = graph.nearest(*at, who);
        if (!point) return Error{ErrorCode::not_found, "no waypoint is near.", key, "generate_waypoints makes some."};
        ends[i] = *point;
    }
    const auto route = graph.route(ends[0], ends[1], who);
    if (!route) return json{{"found", false}, {"waypoints", json::array()}};
    json points = json::array();
    for (const std::uint32_t p : route->points) points.push_back({{"id", graph.point(p).id}, {"place", place(graph.point(p).at())}});
    return json{{"found", true}, {"length", std::round(route->length)}, {"cost", std::round(route->cost)}, {"waypoints", points}};
}

} // namespace

std::vector<Tool> bot_tools() {
    const json count = integer("", 0, INT64_MAX);
    const json id = text("An open map, or \"editor\"."), path = text("A .map, whose bot files lie beside it. Some tools also take a .way or .way.csv.");
    const json where{{"type", {"array", "string"}}, {"description", "[x, y, z], or the name of a goal"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
    const json objects = list("", any_object(""));
    std::vector<Tool> tools;
    tools.push_back({"load_waypoints", "Read waypoints and goals", "What Omni-bot knows about a map: waypoints with their links (one way each), goals, the goals that the game makes itself, and what bots do on announcements.",
                     object({{"document_id", id}, {"path", path}, {"offset", integer("First waypoint", 0, 1000000)}, {"limit", integer("At most this many waypoints, 200 when left out", 0, 2000)}}),
                     object({{"version", count}, {"waypoints", count}, {"links", count}, {"points", objects}, {"goals", objects}, {"game_goals", objects}, {"reactions", objects}, {"notes", list("", text(""))}}, {"waypoints", "points", "goals"}), true, false, load_waypoints});
    tools.push_back({"generate_waypoints", "Make waypoints from the map", "Starts a job that looks where players can go from the spawn points on. Waypoints made by hand stay. In the editor it is one undo step. For other maps it writes the files beside the map, and old ones are kept as backups.",
                     object({{"document_id", id}, {"path", path}, {"spacing", number("How far they are apart in the open, from 96 to 512, 224 when left out")}, {"area", object({{"from", vector("")}, {"to", vector("")}}, {"from", "to"}, "Only in this box")}, {"suggest_goals", flag("Also adds places to defend, attack and snipe")}}),
                     object({{"job_id", text("For get_job. Its result has the numbers")}}, {"job_id"}), false, false, generate_ways});
    tools.push_back({"validate_waypoints", "Check waypoints", "Finds waypoints in walls, links through walls, places that bots cannot reach or leave, goals out of reach and old flags.",
                     object({{"document_id", id}, {"path", path}, {"limit", integer("At most this many problems, 100 when left out", 0, 2000)}}), object({{"waypoints", count}, {"problems", objects}, {"errors", count}, {"total", count}}, {"problems", "errors", "total"}), true, false, validate_ways});
    tools.push_back({"find_route", "The way that bots take", "From one place to another, for a team and a state of the map.",
                     object({{"document_id", id}, {"path", path}, {"from", where}, {"to", where}, {"team", choice("", {"any", "axis", "allies"})}, {"disguised", flag("A covert ops in the uniform of the enemy")}, {"changed", list("object_ids of walls that are gone and things that are built", integer("", 0, INT64_MAX))}}, {"from", "to"}),
                     object({{"found", flag("")}, {"length", number("")}, {"cost", number("")}, {"waypoints", objects}}, {"found", "waypoints"}), true, false, find_route});
    return tools;
}

} // namespace spline::mcp
