#include "ui/bot_session.h"

#include "map/solid.h"
#include "core/platform.h"
#include "ui/editor.h"

#include <algorithm>
#include <cmath>

namespace spline {

bool BotSession::edit(const char* label, const std::function<Status(BotData&)>& change) {
    document_.drop_preview();
    const Status status = document_.edit(label, change);
    if (!status) editor_.report(status.error());
    changed();
    return static_cast<bool>(status);
}

void BotSession::undo() {
    document_.drop_preview();
    document_.undo();
    changed();
}

void BotSession::redo() {
    document_.drop_preview();
    document_.redo();
    changed();
}

void BotSession::changed() {
    ++version;
    const WayIndex index = index_of(data().nav);
    std::erase_if(selection, [&](WayId id) { return !index.contains(id); });
    if (!goal.empty() && !data().goals.find(goal)) goal.clear();
    editor_.script_changed();
    check_soon();
}

bool BotSession::selected(WayId id) const { return std::find(selection.begin(), selection.end(), id) != selection.end(); }

void BotSession::select(std::vector<WayId> ids) {
    selection = std::move(ids);
    ++version;
}

void BotSession::check_soon() {
    if (due_ || (!wanted && data().empty())) return;
    due_ = true;
    at_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(120);
}

void BotSession::map_changed() {
    map_old_ = true;
    check_soon();
}

double BotSession::seconds_to_update() const {
    if (!due_ || job_ || document_.previewing()) return -1;
    return std::max(std::chrono::duration<double>(at_ - std::chrono::steady_clock::now()).count(), 0.0);
}

void BotSession::update() {
    if (!due_ || job_ || document_.previewing() || std::chrono::steady_clock::now() < at_) return;
    due_ = false;
    struct Work {
        MapContent map;
        Graph graph;
        std::shared_ptr<Checked> out = std::make_shared<Checked>();
    };
    const auto work = std::make_shared<Work>();
    work->map = editor_.document().content();
    work->graph = editor_.script.graph();
    work->out->data = data();
    work->out->version = document_.version();
    work->out->world = map_old_ ? nullptr : world_;
    map_old_ = false;
    job_ = editor_.jobs.submit("Check waypoints", [this, work, files = editor_.assets, scripts = editor_.script.catalogue, kind = editor_.game(), hand = opened_.script, count = opened_count_, &back = editor_.jobs](Job& job) {
        Checked& c = *work->out;
        const BotData& d = c.data;
        if (!c.world && files) add_solids(work->map, *files->vfs, files->shaders);
        if (!c.world) c.world = std::make_shared<const NavWorld>(NavWorld::build(work->map, files ? surfaces_of({files, &files->shaders}) : SurfaceLookup(surface_by_name)));
        c.graph = WayGraph(d.nav, c.world.get());
        c.spawns = spawn_places(work->map);
        c.problems = check_ways(d.nav, c.graph, {c.world.get(), &d.goals, c.spawns}, &job);
        c.game = game_goals(work->map);
        for (const GameGoal& g : c.game) c.names.push_back(g.name);
        for (const BotGoalPtr& g : d.goals.goals) {
            if (g->goal) c.names.push_back(g->name);
        }
        std::sort(c.names.begin(), c.names.end());
        c.names.erase(std::unique(c.names.begin(), c.names.end()), c.names.end());
        if (!d.nav.empty()) c.suggestions = suggest_goals(work->map, c.game, d.goals, c.graph, *c.world, &job);
        if (!scripts->empty()) {
            const CompiledGraph compiled = compile_graph(work->graph, *scripts, kind);
            c.said = announcements_of(compiled.script);
            for (Announcement& a : c.said) a.node = compiled.node_at({a.block, a.handler, static_cast<std::int32_t>(a.action)});
            c.reactions = suggest_reactions(c.game, d.goals, compiled.script, c.said, d.plan);
            c.plan = check_plan(d.plan, hand, c.said, c.names);
        }
        for (const Entity& e : work->map.entities) {
            const bool wall = e.classname() == "func_explosive";
            if ((!wall && e.classname() != "func_constructible") || e.primitives.empty()) continue;
            const std::string* name = nullptr;
            for (const char* key : {"track", "scriptname", "targetname"}) name = name ? name : e.find(key);
            c.changes.emplace_back(e.id, (name ? *name : std::string(e.classname())) + (wall ? " is gone" : " is built"));
        }
        back.post_to_main([this, work, count] {
            job_.reset();
            if (count != opened_count_) return;
            world_ = work->out->world;
            checked_ = work->out;
            ++version;
            find_route();
        });
    });
}

void BotSession::generate(const GenerateOptions& options) {
    if (generate_job_) return;
    generate_job_ = editor_.jobs.submit("Generate waypoints", [this, options, map = editor_.document().content(), nav = data().nav, state = document_.version(), files = editor_.assets, count = opened_count_, &back = editor_.jobs](Job& job) mutable {
        if (files) add_solids(map, *files->vfs, files->shaders);
        const NavWorld world = NavWorld::build(map, files ? surfaces_of({files, &files->shaders}) : SurfaceLookup(surface_by_name));
        auto made = std::make_shared<Result<Generated>>(generate_waypoints(world, map, nav, options, back, &job));
        back.post_to_main([this, made, state, count] {
            generate_job_.reset();
            ++version;
            if (count != opened_count_) return;
            if (!*made) {
                if (made->error().code != ErrorCode::cancelled) editor_.report(made->error());
                return;
            }
            if (state != document_.version()) {
                editor_.report(Severity::warning, "You changed waypoints meanwhile, so the new ones were dropped. Generate again.");
                return;
            }
            const Generated& g = **made;
            edit("Generate waypoints", [&](BotData& d) { d.nav = g.nav; return Status{}; });
            for (const std::string& note : g.notes) editor_.report(Severity::warning, note);
            editor_.report(Severity::info, "Made " + std::to_string(g.added) + " waypoints" + (g.kept ? " and kept " + std::to_string(g.kept) + " of yours." : "."));
        });
    });
}

void BotSession::cancel_generate() {
    if (generate_job_) generate_job_->cancel();
}

namespace {
std::filesystem::path table_of(const std::filesystem::path& map) {
    std::filesystem::path out = bot_files_of(map).way;
    out += ".csv";
    return out;
}
} // namespace

void BotSession::write_table() const {
    if (editor_.path().empty()) return editor_.report(Severity::warning, "Save the map first. The table goes beside it.");
    editor_.jobs.submit("Write table", [file = table_of(editor_.path()), nav = data().nav, &editor = editor_](Job&) {
        const auto text = write_way_csv(nav);
        const Status done = text ? save_file(file, *text) : Status(text.error());
        editor.jobs.post_to_main([&editor, done, file] {
            if (!done) editor.report(done.error());
            else editor.report(Severity::info, "Wrote " + path_to_utf8(file) + ".");
        });
    });
}

void BotSession::read_table() {
    if (editor_.path().empty()) return editor_.report(Severity::warning, "Save the map first. The table is looked for beside it.");
    editor_.jobs.submit("Read table", [this, file = table_of(editor_.path()), count = opened_count_](Job&) {
        const auto text = read_file(file, max_way_size);
        auto way = std::make_shared<Result<ReadWay>>(text ? read_way_csv(*text) : Result<ReadWay>(text.error()));
        editor_.jobs.post_to_main([this, way, count] {
            if (count != opened_count_) return;
            if (!*way) return editor_.report(way->error());
            edit("Read table", [&](BotData& d) {
                NavMap nav = (*way)->nav;
                nav.time = d.nav.time, nav.comment = d.nav.comment, nav.bounds = d.nav.bounds;
                use_version(nav, d.nav.version == 9 ? 9 : 8);
                d.nav = std::move(nav);
                return Status{};
            });
            editor_.report(Severity::info, "Read " + std::to_string(data().nav.points.size()) + " waypoints.");
        });
    });
}

void BotSession::find_route() {
    route_.reset();
    route_text_.clear();
    ++version;
    costs_version_ = UINT64_MAX;
    if (!from || !to) return;
    const WayGraph& g = checked_->graph;
    const auto a = g.nearest(*from, who), b = g.nearest(*to, who);
    if (!a || !b) {
        route_text_ = a ? "No waypoint is near the end." : "No waypoint is near the start.";
        return;
    }
    route_ = g.route(*a, *b, who);
    if (!route_) {
        route_text_ = "There is no way for them.";
        return;
    }
    char text[96];
    // Players run 220 units in a second with a weapon in the hand (g_speed 320 times 0.7 or so).
    std::snprintf(text, sizeof text, "%.0f units over %zu points, about %.0f seconds.", route_->length, route_->points.size(), route_->length / 220);
    route_text_ = text;
}

const std::vector<float>& BotSession::costs() {
    if (costs_version_ != version) {
        costs_version_ = version;
        std::vector<std::uint32_t> starts;
        for (const SpawnPlace& s : checked_->spawns) {
            if (who.team != 0 && !(s.teams & who.team)) continue;
            if (const auto p = checked_->graph.nearest(s.feet + Vec3{0, 0, 24}, who)) starts.push_back(*p);
        }
        costs_ = checked_->graph.costs(starts, who);
    }
    return costs_;
}

void BotSession::fix(const WayProblem& p) {
    edit("Fix waypoints", [&](BotData& d) -> Status {
        switch (p.fix) {
        case WayFix::remove_point: remove_points(d.nav, {p.point}); break;
        case WayFix::remove_link: set_link(d.nav, p.point, p.other, LinkMode::none); break;
        case WayFix::link_back: set_link(d.nav, p.point, p.other, LinkMode::both); break;
        case WayFix::smaller_radius: change_points(d.nav, {p.point}, [](Waypoint& w) { w.radius = std::max(w.radius / 2, 8.0f); }); break;
        case WayFix::clear_old_flags: convert_old_flags(d); break;
        case WayFix::none: break;
        }
        return {};
    });
}

void BotSession::fix(const PlanProblem& p) {
    edit("Fix reaction", [&](BotData& d) -> Status {
        if (p.reaction >= d.plan.reactions.size()) return {};
        const auto at = d.plan.reactions.begin() + static_cast<std::ptrdiff_t>(p.reaction);
        if (p.fix == PlanFix::new_text) at->text = p.text;
        if (p.fix == PlanFix::remove) d.plan.reactions.erase(at);
        return {};
    });
}

void BotSession::use(OpenedBots opened) {
    ++opened_count_;
    cancel_generate();
    document_.replace(opened.data);
    opened_ = std::move(opened);
    checked_ = std::make_shared<Checked>();
    world_.reset();
    map_old_ = true;
    conflict = overwrite = false;
    selection.clear();
    goal.clear();
    from.reset(), to.reset(), route_.reset(), route_text_.clear();
    who = {};
    for (const std::string& note : opened_.notes) editor_.report(Severity::warning, note);
    for (const auto& error : {opened_.way_error, opened_.goals_error}) {
        if (error) editor_.report(*error);
    }
    ++version;
    due_ = false;
    check_soon();
}

void BotSession::saved(OpenedBots now, std::uint64_t state) {
    opened_ = std::move(now);
    conflict = overwrite = false;
    document_.history().mark_saved(state);
    ++version;
}

void BotSession::reload() {
    if (editor_.path().empty()) return;
    editor_.jobs.submit("Open bot files", [this, map = editor_.path(), count = opened_count_, &back = editor_.jobs](Job&) {
        const auto now = std::make_shared<OpenedBots>(open_bots(map));
        back.post_to_main([this, now, count] {
            if (count != opened_count_) return;
            opened_ = *now;
            conflict = false;
            edit("Use the bot files", [&](BotData& d) { d = now->data; return Status{}; });
        });
    });
}

} // namespace spline
