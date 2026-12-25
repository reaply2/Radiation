#include "script/ideas.h"

#include "core/platform.h"
#include "script/map_helpers.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace spline {
namespace {

GraphNode node(NodeKind kind, std::string name, std::vector<std::string> args = {}) {
    GraphNode n;
    n.kind = kind, n.name = std::move(name), n.args = std::move(args);
    return n;
}
GraphNode act(std::string name, std::vector<std::string> args) { return node(NodeKind::action, std::move(name), std::move(args)); }
GraphNode event(std::string block, std::string name, std::vector<std::string> args = {}) {
    GraphNode n = node(NodeKind::event, std::move(name), std::move(args));
    n.block = std::move(block);
    return n;
}

class Finder {
public:
    Finder(const MapContent& map, const Graph& graph) : map_(map), graph_(graph) {
        for (const Entity& e : map.entities) {
            for (const char* key : {"targetname", "scriptname"}) if (const std::string* v = e.find(key)) taken_.insert(key + (":" + ascii_lower(*v)));
            if (const std::string* v = e.find("target")) targets_.insert(ascii_lower(*v));
        }
        for (const Graph::NodePtr& n : graph.nodes) {
            for (const std::string& a : n->args) used_.insert(ascii_lower(a));
        }
    }

    std::vector<ScriptIdea> find() {
        match();
        doors();
        movers();
        targets();
        flags();
        greet();
        return std::move(out_);
    }

private:
    static bool is(const Entity& e, std::string_view name) { return iequals(e.classname(), name); }
    static std::string value(const Entity& e, std::string_view key) {
        const std::string* v = e.find(key);
        return v ? *v : std::string();
    }
    bool has_event(std::string_view block, std::string_view name) const {
        return std::any_of(graph_.nodes.begin(), graph_.nodes.end(), [&](const Graph::NodePtr& n) { return n->kind == NodeKind::event && iequals(n->name, name) && (block.empty() || iequals(n->block, block)); });
    }
    bool has_block(std::string_view block) const {
        return std::any_of(graph_.nodes.begin(), graph_.nodes.end(), [&](const Graph::NodePtr& n) { return n->kind == NodeKind::event && iequals(n->block, block); });
    }
    // The name of a thing, or a new one that the idea will give it.
    std::string name_of(const Entity& e, const char* key, ScriptIdea& idea) {
        if (const std::string has = value(e, key); !has.empty()) return has;
        const char* other = std::string_view(key) == "scriptname" ? "targetname" : "scriptname";
        std::string base = value(e, other), name = base;
        if (base.empty()) {
            base = ascii_lower(e.classname());
            for (const std::string_view start : {"func_", "script_", "misc_", "trigger_", "team_wolf_", "team_"}) {
                if (base.starts_with(start) && base.size() > start.size()) base.erase(0, start.size());
            }
            name = base + "_1";
        }
        for (int i = 2; taken_.contains(key + (":" + ascii_lower(name))); ++i) name = base + "_" + std::to_string(i);
        taken_.insert(key + (":" + ascii_lower(name)));
        idea.names.push_back({e.id, key, name});
        return name;
    }
    static std::string plain(std::string name) {
        std::replace(name.begin(), name.end(), '_', ' ');
        std::erase(name, '"');
        return name;
    }

    void match() {
        if (has_event("game_manager", "spawn")) return;
        ScriptIdea idea;
        idea.title = "Set up the match";
        idea.why = "Sets how long a round lasts, how fast players come back, and who wins when the time is over. Every map with objectives needs it.";
        idea.chains = {{event("game_manager", "spawn"), act("wm_axis_respawntime", {"30"}), act("wm_allied_respawntime", {"20"}), act("wm_set_round_timelimit", {"20"}), act("wm_set_defending_team", {"0"}), act("wm_setwinner", {"0"})}};
        out_.push_back(std::move(idea));
    }

    void doors() {
        int count = 0;
        for (const Entity& e : map_.entities) {
            // A door with a name waits until something uses it (SP_func_door in g_mover.c).
            if (!is(e, "func_door") && !is(e, "func_door_rotating")) continue;
            const std::string name = value(e, "targetname");
            if (name.empty() || targets_.contains(ascii_lower(name)) || used_.contains(ascii_lower(name)) || ++count > 4) continue;
            const auto at = entity_middle(e);
            if (!at) continue;
            const Entity* opener = nullptr;
            double nearest = 1024;
            for (const Entity& o : map_.entities) {
                if (!is(o, "func_button") && !is(o, "func_invisible_user") && !is(o, "trigger_multiple")) continue;
                if (!value(o, "target").empty() || has_block(value(o, "scriptname")) || (o.find("targetname") && used_.contains(ascii_lower(value(o, "targetname"))))) continue;
                const auto there = entity_middle(o);
                if (const double d = there ? length(*there - *at) : 1e30; d < nearest) nearest = d, opener = &o;
            }
            ScriptIdea idea;
            idea.thing = e.id;
            if (opener) {
                const std::string by = name_of(*opener, "targetname", idea);
                idea.title = "Open " + name + " with " + by;
                idea.why = "Nothing opens this door yet, and " + by + " is close to it and does nothing.";
                idea.chains = {{event(map_event_block, "thing_used", {by}), act("alertentity", {name})}};
            } else {
                idea.title = "Open " + name + " when a player comes near";
                idea.why = "This door has a name, so it waits for something that opens it. Nothing does yet.";
                idea.chains = {{event(map_event_block, "player_near", {name, "128", "everybody", "any", "5", ""}), act("alertentity", {name})}};
            }
            out_.push_back(std::move(idea));
        }
    }

    void movers() {
        int count = 0;
        for (const Entity& e : map_.entities) {
            if (!is(e, "script_mover") || (e.find("scriptname") && has_block(value(e, "scriptname")))) continue;
            const auto at = entity_middle(e);
            if (!at || ++count > 4) continue;
            std::vector<std::pair<double, std::string>> marks;
            for (const Entity& p : map_.entities) {
                const std::string name = value(p, "targetname");
                if (!is(p, "path_corner") || name.empty() || used_.contains(ascii_lower(name))) continue;
                if (const auto there = entity_middle(p); there && length(*there - *at) < 4096) marks.emplace_back(length(*there - *at), name);
            }
            std::sort(marks.begin(), marks.end());
            if (marks.size() < 2 || iequals(marks[0].second, marks[1].second)) continue;
            ScriptIdea idea;
            idea.thing = e.id;
            const std::string name = name_of(e, "scriptname", idea);
            idea.title = "Move " + name + " to and fro";
            idea.why = "It goes to " + marks[0].second + ", waits, goes to " + marks[1].second + ", and begins again. For a lift, a cart or a gate.";
            idea.chains = {{event(name, "spawn"), act("wait", {"1000"}), act("trigger", {"self", "move_on"})},
                           {event(name, "trigger", {"move_on"}), act("gotomarker", {marks[0].second, "100", "wait"}), act("wait", {"2000"}), act("gotomarker", {marks[1].second, "100", "wait"}), act("wait", {"2000"}), act("trigger", {"self", "move_on"})}};
            out_.push_back(std::move(idea));
        }
    }

    // Things to blow up or to build, which belong to an area with an objective.
    void targets() {
        int count = 0;
        for (const Entity& e : map_.entities) {
            const bool wall = is(e, "func_explosive"), build = is(e, "func_constructible");
            if ((!wall && !build) || value(e, "targetname").empty()) continue;
            const auto area = std::find_if(map_.entities.begin(), map_.entities.end(), [&](const Entity& o) { return is(o, "trigger_objective_info") && iequals(value(o, "target"), value(e, "targetname")); });
            if (area == map_.entities.end() || (e.find("scriptname") && has_event(value(e, "scriptname"), wall ? "death" : "built")) || ++count > 4) continue;
            ScriptIdea idea;
            idea.thing = e.id;
            const std::string name = name_of(e, "scriptname", idea);
            std::string called = value(*area, "shortname");
            called = plain(called.empty() ? value(e, "targetname") : called);
            idea.title = "Tell everybody when " + called + (wall ? " is destroyed" : " is built");
            idea.why = "Players get no message about it yet.";
            idea.chains = {{wall ? event(name, "death") : event(name, "built", {"final"}), act("wm_announce", {called + (wall ? " was destroyed!" : " was built!")})}};
            out_.push_back(std::move(idea));
        }
    }

    void flags() {
        int count = 0;
        for (const Entity& e : map_.entities) {
            const std::string script = value(e, "scriptname");
            if (is(e, "team_WOLF_checkpoint")) {
                // checkpoint_touch in g_team.c sends both.
                if ((!script.empty() && has_block(script)) || ++count > 4) continue;
                ScriptIdea idea;
                idea.thing = e.id;
                const std::string name = name_of(e, "scriptname", idea);
                idea.title = "Tell everybody who takes " + name;
                idea.why = "This flag can be captured, but nobody hears about it yet.";
                idea.chains = {{event(name, "trigger", {"axis_capture"}), act("wm_announce", {"The Axis captured the flag!"})}, {event(name, "trigger", {"allied_capture"}), act("wm_announce", {"The Allies captured the flag!"})}};
                out_.push_back(std::move(idea));
            }
            if (is(e, "trigger_flagonly") || is(e, "trigger_flagonly_multiple")) {
                // The red flag is what the Allies carry (RED_FLAG of trigger_flagonly in g_trigger.c).
                const int which = std::atoi(value(e, "spawnflags").c_str()) & 3;
                if ((which != 1 && which != 2) || (!script.empty() && has_event(script, "death")) || ++count > 4) continue;
                ScriptIdea idea;
                idea.thing = e.id;
                const std::string name = name_of(e, "scriptname", idea), team = which == 1 ? "Allies" : "Axis";
                idea.title = "Win when the " + team + " bring it to " + name;
                idea.why = "Somebody can carry the objective here, but nothing happens then.";
                idea.chains = {{event(name, "death"), act("wm_announce", {"The " + team + " got away with it!"}), node(NodeKind::flow, "win", {which == 1 ? "allies" : "axis"})}};
                out_.push_back(std::move(idea));
            }
        }
    }

    void greet() {
        if (has_event("", "player_spawned")) return;
        ScriptIdea idea;
        idea.title = "Tell players what to do when they spawn";
        idea.why = "A text in the middle of the screen, a different one for each team.";
        idea.chains = {{event(map_event_block, "player_spawned", {"axis", "Defend the base!"})}, {event(map_event_block, "player_spawned", {"allies", "Attack the base!"})}};
        out_.push_back(std::move(idea));
    }

    const MapContent& map_;
    const Graph& graph_;
    std::set<std::string> taken_, targets_, used_;
    std::vector<ScriptIdea> out_;
};

} // namespace

std::vector<ScriptIdea> script_ideas(const MapContent& map, const Graph& graph) {
    if (map.entities.empty()) return {};
    return Finder(map, graph).find();
}

Result<std::vector<NodeId>> add_idea(Graph& graph, const ScriptIdea& idea) {
    float x = 0;
    for (const Graph::NodePtr& n : graph.nodes) if (n->function.empty()) x = std::max(x, n->x + node_size(*n).w + 60);
    std::vector<NodeId> events;
    for (const std::vector<GraphNode>& chain : idea.chains) {
        float y = 0, wide = 0;
        NodeId last = 0;
        for (const GraphNode& given : chain) {
            GraphNode n = given;
            n.x = x, n.y = y;
            const NodeSize size = node_size(n);
            y += size.h + 22, wide = std::max(wide, size.w);
            const NodeId id = graph.add(std::move(n));
            if (last) {
                if (auto s = graph.connect({last, id, 0, 0}); !s) return s.error();
            } else events.push_back(id);
            last = id;
        }
        x += wide + 60;
    }
    return events;
}

} // namespace spline
