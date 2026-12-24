// Turns a graph into script. ET scripts have no if and no loop, only actions
// that end the event. Each construct becomes helper events of the same entity,
// named _sp_<node>, that are run with `trigger self`.
//
// Two rules of the game decide everything here (G_Script_ScriptChange):
// a triggered event that ends at once gives control back to the one before, and
// one that waits throws the rest of the one before away. So what follows a
// construct is never written after it, but handed to it as "what comes then".
#include "script/graph.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>

namespace spline {

namespace {

constexpr int max_depth = 60; // of constructs inside each other

// Some flow nodes stand for several simpler ones, which exist only here. They
// get ids that lead back to the node of the graph. The first one keeps its id.
constexpr NodeId made_bit = 0x80000000;
constexpr NodeId made_id(NodeId id, std::size_t i) { return made_bit | id << 6 | static_cast<NodeId>(i); }
constexpr NodeId real_id(NodeId id) { return id & made_bit ? (id & ~made_bit) >> 6 : id; }

bool parse_int(const std::string& s, int& out) {
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), out);
    return error == std::errc() && end == s.data() + s.size() && !s.empty();
}

// The settings of a call, while its function is written out.
struct Env {
    const GraphNode* call = nullptr;
    const GraphFunction* function = nullptr;
    int parent = 0; // index into envs_, 0 is outside of functions
    std::vector<std::string> values;
};

// What to run when a chain ends.
struct Then {
    enum class Kind { chain, again } kind = Kind::chain;
    NodeId node = 0; // the chain to run, or the loop to go around again
    int pin = 0;
    int env = 0;
    int next = 0;    // index into thens_, 0 for nothing
    int depth = 0;
};

struct Condition { // an accum, globalaccum or cvar and a comparison
    std::string action, number;
    std::string is;
    int value = 0;
};

class Compiler {
public:
    Compiler(const Graph& graph, const ScriptCatalogue& catalogue, GameKind game) : graph_(graph), cat_(catalogue), game_(game) {
        nodes_.reserve(graph.nodes.size());
        for (const Graph::NodePtr& n : graph.nodes) nodes_[n->id] = n.get();
        for (const GraphWire& w : graph.wires) {
            if (!nodes_.contains(w.from) || !nodes_.contains(w.to)) continue;
            out_wires_[key(w.from, w.pin)] = {w.to, w.to_pin};
            ++incoming_[w.to];
        }
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->kind == NodeKind::flow && n->id < 1u << 25) expand(*n);
        }
        envs_.emplace_back();
        thens_.emplace_back();
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->kind == NodeKind::entry) entries_.try_emplace(ascii_lower(n->name), n->id);
        }
    }

    CompiledGraph run() {
        std::vector<GraphBlock> blocks = graph_.blocks;
        std::unordered_map<std::string, std::size_t> by_name;
        std::unordered_map<std::string, int> copies;
        for (std::size_t i = 0; i < blocks.size(); ++i) by_name.try_emplace(block_key(blocks[i].name, copies[ascii_lower(blocks[i].name)]++), i);
        std::vector<std::vector<const GraphNode*>> events(blocks.size());
        const auto take = [&](const GraphNode* n) {
            const std::string name = map_event(n->name) ? holder_name(n->id) : n->block;
            const auto [it, fresh] = by_name.try_emplace(block_key(name, map_event(n->name) ? 0 : n->copy), blocks.size());
            if (fresh) blocks.push_back({name, "", "", "", "}"}), events.emplace_back();
            events[it->second].push_back(n);
        };
        for (const Graph::NodePtr& n : graph_.nodes) {
            if (n->kind == NodeKind::event) take(n.get());
        }
        for (const auto& n : made_) {
            if (n->kind == NodeKind::event) take(n.get());
        }
        for (const GraphVariable& v : graph_.variables) {
            if (v.start == 0) continue;
            const std::string owner = v.owner.empty() ? "game_manager" : ascii_lower(v.owner);
            const auto it = by_name.find(owner);
            const bool ready = it != by_name.end() && std::any_of(events[it->second].begin(), events[it->second].end(), [](const GraphNode* e) { return iequals(e->name, "spawn"); });
            if (!ready) problem(0, Severity::error, "'" + v.name + "' cannot begin with " + std::to_string(v.start) + ", because '" + owner + "' has no event 'When the map starts'.", "Add that event, or let it begin with 0.", {ScriptFix::Kind::add_event, "spawn", owner, {}});
        }

        for (std::size_t b = 0; b < blocks.size(); ++b) {
            ScriptBlock block{blocks[b].name, blocks[b].lead, blocks[b].head, blocks[b].tail, blocks[b].close, {}, 0};
            if (block.name.empty()) problem(events[b].empty() ? 0 : events[b][0]->id, Severity::error, "This event has no script name.", "Choose the entity it belongs to.");
            block_ = &block;
            block_nodes_.clear();
            queue_.clear();
            labels_.clear();
            names_.clear();
            temps_.clear();
            bool started = false;
            for (const GraphNode* event : events[b]) {
                event_ = event;
                ScriptHandler handler;
                handler.event = event->name;
                handler.params = event->args;
                handler.lead = event->lead;
                handler.end_comments = event->end_comments;
                if (map_event(event->name)) {
                    handler.event = "trigger", handler.params = {holder_trigger};
                    set_up(*event);
                }
                Writer w{handler, {real_id(event->id)}};
                if (iequals(event->name, "spawn") && !started) {
                    started = true;
                    for (const GraphVariable& v : graph_.variables) {
                        const bool here = v.owner.empty() ? iequals(block.name, "game_manager") : iequals(v.owner, block.name);
                        if (here && v.start != 0) put(w, event->id, v.owner.empty() ? "globalaccum" : "accum", {"$" + v.name, "set", std::to_string(v.start)});
                    }
                }
                const auto first = follow(event->id, 0);
                chain(w, first.first, first.second, 0, 0, false);
                finish(std::move(w));
            }
            while (!queue_.empty()) {
                const auto work = std::move(queue_.back());
                queue_.pop_back();
                work();
                if (block.handlers.size() > 4 * ScriptLimits::handlers) {
                    problem(event_ ? event_->id : 0, Severity::error, "This needs far more events than the game allows.", "Use fewer nodes inside each other.");
                    break;
                }
            }
            number(block);
            for (std::size_t h = 0; h < block.handlers.size(); ++h) {
                ScriptHandler& handler = block.handlers[h];
                const GraphNode* event = nodes_.at(block_nodes_[h][0]);
                if (event->kind != NodeKind::event || !event->origin || !handler.same_meaning(*event->origin)) continue;
                std::string lead = std::move(handler.lead);
                handler = *event->origin;
                handler.lead = std::move(lead);
            }
            if (block.handlers.empty() && block.head.empty()) continue;
            out_.nodes.push_back(block_nodes_);
            out_.script.blocks.push_back(std::move(block));
        }
        // Scripts that only watch something for an event.
        for (const auto& [name, body] : watchers_) {
            ScriptBlock block{name, "", "", "", "}", {}, 0};
            block_ = &block;
            block_nodes_.clear();
            body();
            number(block);
            out_.nodes.push_back(block_nodes_);
            out_.script.blocks.push_back(std::move(block));
        }
        share();
        out_.script.tail = graph_.tail;
        out_.script.newline = graph_.newline;
        out_.script.broken = graph_.broken;
        out_.text = write_script(out_.script, &out_.lines);
        return std::move(out_);
    }

private:
    struct Writer {
        ScriptHandler& handler;
        std::vector<NodeId> nodes; // 0: the event, then one for each action
    };
    using Target = std::pair<NodeId, int>; // a node and the input to come in at

    static std::uint64_t key(NodeId node, int pin) { return static_cast<std::uint64_t>(node) << 8 | static_cast<std::uint64_t>(pin); }
    Target follow(NodeId node, int pin) const {
        const auto it = out_wires_.find(key(node, pin));
        return it == out_wires_.end() ? Target{0, 0} : it->second;
    }

    void link(NodeId from, int pin, Target to) {
        if (!to.first) return;
        out_wires_[key(from, pin)] = to;
        ++incoming_[to.first];
    }
    Target cut_off(NodeId from, int pin) {
        const Target t = follow(from, pin);
        if (t.first) --incoming_[t.first], out_wires_.erase(key(from, pin));
        return t;
    }
    void stand_in(NodeId id, NodeKind kind, const char* name, std::vector<std::string> args) {
        auto node = std::make_unique<GraphNode>();
        node->id = id, node->kind = kind, node->name = name, node->args = std::move(args);
        nodes_[id] = node.get();
        made_.push_back(std::move(node));
    }

    // ---- What a node needs in the map
    MapHelper& help(NodeId node, std::string classname, std::vector<std::pair<std::string, std::string>> keys) {
        MapHelper h;
        h.classname = std::move(classname), h.keys = std::move(keys), h.node = real_id(node);
        out_.helpers.push_back(std::move(h));
        return out_.helpers.back();
    }
    // An entity that runs a block of its own. target_script_trigger_use in
    // g_target.c sends "trigger" with its target to itself when it is used.
    std::string holder(NodeId node, const std::string& name) {
        help(node, "target_script_trigger", {{"scriptname", name}, {"targetname", name + "_go"}, {"target", holder_trigger}});
        return name;
    }
    static int team_of(const std::string& who) { return iequals(who, "axis") ? 1 : iequals(who, "allies") ? 2 : 3; }
    // The value of a key stands between quotes in the map.
    std::string key_text(NodeId node, std::string text) {
        if (text.find('"') != std::string::npos) problem(node, Severity::warning, "The game cannot show quotes in this text.", "Use ' instead.");
        std::replace(text.begin(), text.end(), '"', '\'');
        return text;
    }
    double seconds_of(NodeId node, const std::string& text, double low, double high) {
        double value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc() || end != text.data() + text.size() || text.empty() || value < low || value > high) {
            problem(node, Severity::error, "'" + text + "' is not a possible number of seconds.", "Use " + std::to_string(static_cast<int>(std::ceil(low))) + " to " + std::to_string(static_cast<int>(high)) + ".");
            return std::max(low, 1.0);
        }
        return value;
    }
    static std::string ms(double seconds) { return std::to_string(std::max(50, static_cast<int>(seconds * 1000 + 0.5))); }
    int whole(NodeId node, const std::string& text, int low, int high, const char* what) {
        int value = 0;
        if (parse_int(text, value) && value >= low && value <= high) return value;
        problem(node, Severity::error, "'" + text + "' is not possible for " + what + ".", "Use " + std::to_string(low) + " to " + std::to_string(high) + ".");
        return low;
    }

    // Everything around an event that the game does not send by itself.
    void set_up(const GraphNode& event) {
        const NodeId id = event.id;
        const auto arg = [&](std::size_t i) { return i < event.args.size() ? event.args[i] : std::string(); };
        const std::string name = holder(id, block_->name), go = name + "_go";
        // Use_Target_Print in g_target.c: 4 shows it to the player who caused it.
        const auto tell = [&](const std::string& text) {
            if (!text.empty()) help(id, "target_print", {{"targetname", go}, {"spawnflags", "4"}, {"message", key_text(id, text)}});
        };
        const auto extra = [this, id](const char* kind, const std::string& param, std::vector<std::pair<std::string, std::vector<std::string>>> actions) {
            ScriptHandler h;
            h.event = kind;
            if (!param.empty()) h.params = {param};
            Writer w{h, {id}};
            for (auto& [action, args] : actions) put(w, id, action, std::move(args));
            finish(std::move(w));
        };
        const std::string kind = ascii_lower(event.name);
        if (kind == "player_spawned") {
            MapHelper h;
            h.kind = MapHelper::Kind::spawn, h.team = team_of(arg(0)), h.target = go, h.node = id;
            out_.helpers.push_back(std::move(h));
            tell(arg(1));
        } else if (kind == "player_near") {
            // Touch_Multi in g_trigger.c
            const std::vector<std::string> classes{"soldier", "fieldops", "medic", "engineer", "covertops"};
            int flags = team_of(arg(2)) % 3;
            for (std::size_t i = 0; i < classes.size(); ++i) {
                if (iequals(arg(3), classes[i])) flags |= 16 << i;
            }
            MapHelper& h = help(id, "trigger_multiple", {{"target", go}, {"spawnflags", std::to_string(flags)}});
            h.at = arg(0), h.size = whole(id, arg(1), 16, 8192, "the distance");
            const std::string pause = arg(4).empty() ? "2" : arg(4);
            h.keys.emplace_back("wait", pause == "-1" ? pause : (seconds_of(id, pause, 0.1, 3600), pause));
            tell(arg(5));
        } else if (kind == "thing_used") {
            MapHelper h;
            h.kind = MapHelper::Kind::fired, h.at = arg(0), h.target = go, h.node = id;
            out_.helpers.push_back(std::move(h));
        } else if (kind == "after") {
            extra("spawn", "", {{"wait", {ms(seconds_of(id, arg(0), 0.05, 36000))}}, {"trigger", {"self", holder_trigger}}});
        } else if (kind == "every") {
            // Another script counts the time, so that this one may wait too.
            const std::string time = ms(seconds_of(id, arg(0), 0.5, 36000)), watcher = holder(id, name + "_time");
            watchers_.emplace_back(watcher, [this, extra, time, name] {
                extra("spawn", "", {{"wait", {time}}, {"trigger", {"self", "_sp_next"}}});
                extra("trigger", "_sp_next", {{"trigger", {name, holder_trigger}}, {"wait", {time}}, {"trigger", {"self", "_sp_next"}}});
            });
        } else if (kind == "number_becomes") {
            Condition c;
            if (!condition(event, 0, c)) return;
            if (c.action == "accum") return problem(id, Severity::error, "This event only sees numbers that all scripts share.", "Choose a shared number.");
            const std::string watcher = holder(id, name + "_look");
            watchers_.emplace_back(watcher, [this, extra, c, id, name] {
                const auto look = [&](const char* again, const char* test, bool fits, std::vector<std::pair<std::string, std::vector<std::string>>> then) {
                    extra("trigger", again, {{"trigger", {"self", test}}, {"wait", {"250"}}, {"trigger", {"self", again}}});
                    ScriptHandler h;
                    h.event = "trigger", h.params = {test};
                    Writer w{h, {id}};
                    put_check(w, id, c, !fits);
                    for (auto& [action, args] : then) put(w, id, action, std::move(args));
                    finish(std::move(w));
                };
                extra("spawn", "", {{"wait", {"250"}}, {"trigger", {"self", "_sp_yes"}}});
                look("_sp_yes", "_sp_is", true, {{"resetscript", {}}, {"trigger", {name, holder_trigger}}, {"trigger", {"self", "_sp_no"}}});
                look("_sp_no", "_sp_not", false, {{"resetscript", {}}, {"trigger", {"self", "_sp_yes"}}});
            });
        }
    }

    // Actions one after the other, from this node on.
    void series(NodeId id, std::vector<std::pair<std::string, std::vector<std::string>>> actions, Target after, std::size_t from = 0) {
        for (std::size_t i = 0; i < actions.size(); ++i) {
            const NodeId now = i == 0 ? (from == 0 ? id : made_id(id, from)) : made_id(id, from + i);
            stand_in(now, NodeKind::action, actions[i].first.c_str(), std::move(actions[i].second));
            link(now, 0, i + 1 < actions.size() ? Target{made_id(id, from + i + 1), 0} : after);
        }
    }
    // This goes on in a script of its own, which nothing else can cut short.
    std::string aside(NodeId id, std::size_t n, std::vector<std::pair<std::string, std::vector<std::string>>> first, Target then) {
        const std::string name = holder(id, holder_name(id) + (n ? "_" + std::to_string(n + 1) : ""));
        const NodeId event = made_id(id, 40 + n);
        stand_in(event, NodeKind::event, "trigger", {holder_trigger});
        made_.back()->block = name;
        if (first.empty()) link(event, 0, then);
        else {
            link(event, 0, {made_id(id, 50), 0});
            series(id, std::move(first), then, 50);
        }
        return name;
    }

    // Where a chain that comes to this node can run: script names, and the outputs that go aside.
    std::set<std::string> origins(NodeId id, bool& aside_too) {
        if (back_.empty()) {
            for (const GraphWire& w : graph_.wires) back_[w.to].push_back(w);
            for (const Graph::NodePtr& n : graph_.nodes) {
                if (n->kind != NodeKind::call) continue;
                for (const Graph::NodePtr& e : graph_.nodes) {
                    if (e->kind == NodeKind::entry && iequals(e->name, n->name)) back_[e->id].push_back({n->id, e->id, 0, 0});
                }
            }
        }
        std::set<std::string> out;
        std::set<NodeId> seen{id};
        std::vector<NodeId> open{id};
        while (!open.empty()) {
            const NodeId now = open.back();
            open.pop_back();
            const GraphNode* n = graph_.find(now);
            if (n && n->kind == NodeKind::event) {
                if (map_event(n->name)) out.insert(holder_name(now)), aside_too = true;
                else out.insert(ascii_lower(n->block));
            }
            const auto it = back_.find(now);
            if (it == back_.end()) continue;
            for (const GraphWire& w : it->second) {
                const GraphNode* from = graph_.find(w.from);
                if (from && from->kind == NodeKind::flow && w.pin > 0 && (from->name == "parallel" || from->name == "later")) out.insert(holder_name(w.from) + "." + std::to_string(w.pin)), aside_too = true;
                else if (seen.insert(w.from).second) open.push_back(w.from);
            }
        }
        return out;
    }
    const char* own_number(NodeId id) const { return wide_.contains(id) ? "globalaccum" : "accum"; }

    bool in_holder() const { return block_->name.starts_with(helper_prefix); }

    // A block of its own belongs to an entity that is nothing in the map.
    bool put_aside(Writer& w, NodeId id, ScriptAction& action) {
        if (!in_holder()) return true;
        const std::string name = ascii_lower(action.name);
        if (name == "playsound" && !action.args.empty()) {
            // Nobody hears the sound of an entity that is not sent to the players.
            if (std::any_of(action.args.begin(), action.args.end(), [](const std::string& a) { return iequals(a, "looping"); })) problem(id, Severity::error, "A sound that goes on needs a thing that makes it, and this event has none.", "Place a target_speaker, and switch it with 'Turn a speaker on'.");
            for (const char* team : {"0", "1"}) put(w, id, "wm_teamvoiceannounce", {team, action.args[0]});
            return false;
        }
        if (name == "trigger" && !action.args.empty() && iequals(action.args[0], "self")) {
            bool any = false;
            std::set<std::string> who = origins(real_id(id), any);
            std::set<std::string> owners;
            for (const std::string& o : who) {
                const std::size_t dot = o.find('.');
                if (dot == std::string::npos) owners.insert(o);
                else {
                    int from = 0;
                    if (parse_int(o.substr(helper_prefix.size(), dot - helper_prefix.size()), from)) owners.merge(origins(static_cast<NodeId>(from), any));
                }
            }
            std::erase_if(owners, [](const std::string& o) { return o.starts_with(helper_prefix); });
            if (owners.size() == 1) action.args[0] = *owners.begin();
            else problem(id, Severity::error, "Nobody knows who \"this one\" is here.", "Choose the script name of the thing instead.");
            return true;
        }
        static const std::set<std::string> own{"gotomarker", "followpath", "followspline", "abortmove", "halt", "faceangles", "setposition", "setrotation", "stoprotation", "setspeed", "attachtotag", "attatchtotrain", "changemodel", "playanim", "startanimation", "freezeanimation",
            "unfreezeanimation", "setmodelfrombrushmodel", "remove", "stopsound", "constructible_class", "constructible_health", "constructible_duration", "constructible_chargebarreq", "constructible_constructxpbonus", "constructible_destructxpbonus", "constructible_weaponclass", "allowtankenter", "allowtankexit"};
        if (own.contains(name)) {
            GraphNode as;
            as.name = action.name, as.args = action.args;
            problem(id, Severity::error, "'" + (cat_.action(name) ? cat_.action(name)->forms[0].title : action.name) + "' works on the thing whose script it is in, and this event belongs to nothing.", "Give the thing an event 'When it is told to' with this in it, and start that with 'Tell something'.");
        }
        return true;
    }

    void expand(const GraphNode& node) {
        static const std::set<std::string> aside_nodes{"parallel", "later", "cooldown", "big_message", "sound_at", "explosion", "smoke", "shake", "hurt"};
        if (!node.function.empty() && aside_nodes.contains(node.name)) {
            problem(node.id, Severity::error, "This node cannot be used inside of a function.", "Put it beside the call of the function.");
            return;
        }
        if (node.name == "counter" || node.name == "once" || node.name == "gate" || node.name == "in_turns" || node.name == "all") {
            bool any = false;
            if (origins(node.id, any).size() > 1 && any) wide_.insert(node.id);
        }
        expand_node(node);
    }

    void expand_node(const GraphNode& node) {
        const NodeId id = node.id;
        const auto arg = [&](std::size_t i) { return i < node.args.size() ? node.args[i] : std::string(); };
        if (node.name == "check") {
            const std::size_t count = node.args.size() < 4 ? 1 : std::min<std::size_t>((node.args.size() - 1) / 3, 8);
            const bool any = iequals(arg(0), "any");
            const Target yes = cut_off(id, 0), no = cut_off(id, 1);
            for (std::size_t i = 0; i < count; ++i) {
                const NodeId now = i == 0 ? id : made_id(id, i);
                stand_in(now, NodeKind::flow, "branch", {arg(1 + i * 3), arg(2 + i * 3), arg(3 + i * 3)});
                const Target next = i + 1 < count ? Target{made_id(id, i + 1), 0} : any ? no : yes;
                link(now, 0, any ? yes : next);
                link(now, 1, any ? next : no);
            }
        } else if (node.name == "switch") {
            const std::vector<std::string> values = switch_values(node);
            std::vector<Target> targets;
            for (std::size_t i = 0; i <= values.size(); ++i) targets.push_back(cut_off(id, static_cast<int>(i)));
            if (values.empty()) problem(id, Severity::error, "This node has no values to choose from.", "Write them with spaces between, such as 1 2 3.");
            for (std::size_t i = 0; i < std::max<std::size_t>(values.size(), 1); ++i) {
                const NodeId now = i == 0 ? id : made_id(id, i);
                stand_in(now, NodeKind::flow, "branch", {arg(0), "==", values.empty() ? "0" : values[i]});
                if (!values.empty()) link(now, 0, targets[i]);
                link(now, 1, i + 1 < values.size() ? Target{made_id(id, i + 1), 0} : targets.back());
            }
        } else if (node.name == "until") {
            int pause = 0;
            if (!parse_int(arg(3), pause) || pause < 50 || pause > 10000000) problem(id, Severity::error, "'" + arg(3) + "' is not possible for the time between two looks.", "Use at least 50 milliseconds.");
            stand_in(id, NodeKind::flow, "branch", {arg(0), arg(1), arg(2)});
            stand_in(made_id(id, 1), NodeKind::action, "wait", {std::to_string(std::max(pause, 50))});
            link(id, 1, {made_id(id, 1), 0});
            link(made_id(id, 1), 0, {id, 0});
        } else if (node.name == "win") {
            const bool axis = iequals(arg(0), "axis");
            const Target after = cut_off(id, 0);
            series(id, {{"wm_setwinner", {axis ? "0" : "1"}}, {"wm_endround", {}}}, after);
        } else if (node.name == "sound_all") {
            const Target after = cut_off(id, 0);
            const int teams = team_of(arg(1));
            if (arg(0).empty()) problem(id, Severity::error, "This node has no sound.", "Choose one.");
            std::vector<std::pair<std::string, std::vector<std::string>>> all;
            for (const int team : {1, 2}) {
                if (teams & team) all.push_back({"wm_teamvoiceannounce", {std::to_string(team - 1), arg(0)}});
            }
            series(id, std::move(all), after);
        } else if (node.name == "countdown") {
            const Target after = cut_off(id, 0);
            const int seconds = whole(id, arg(0), 1, 3600, "the seconds");
            std::string text = arg(1);
            if (text.empty()) text = "#";
            std::vector<std::pair<std::string, std::vector<std::string>>> all;
            int now = seconds;
            const auto say = [&](int left) {
                std::string line = text;
                if (const std::size_t at = line.find('#'); at != std::string::npos) line.replace(at, 1, std::to_string(left));
                all.push_back({"wm_announce", {line}});
            };
            say(now);
            for (const int mark : {60, 30, 20, 10, 5, 4, 3, 2, 1, 0}) {
                if (mark >= seconds) continue;
                all.push_back({"wait", {std::to_string((now - mark) * 1000)}});
                now = mark;
                if (mark > 0) say(mark);
            }
            series(id, std::move(all), after);
        } else if (node.name == "in_turns") {
            const int n = output_count(node);
            std::vector<Target> targets;
            for (int i = 0; i < n; ++i) targets.push_back(cut_off(id, i));
            const std::string action = own_number(id), number = "$~" + std::to_string(id);
            for (int i = 0; i < n; ++i) {
                const NodeId set = made_id(id, 10 + static_cast<std::size_t>(i));
                stand_in(set, NodeKind::action, action.c_str(), {number, "set", std::to_string((i + 1) % n)});
                link(set, 0, targets[static_cast<std::size_t>(i)]);
                if (i + 1 == n) break;
                const NodeId now = i == 0 ? id : made_id(id, static_cast<std::size_t>(i));
                stand_in(now, NodeKind::flow, "branch", {action + " " + number, "==", std::to_string(i)});
                link(now, 0, {set, 0});
                link(now, 1, {made_id(id, static_cast<std::size_t>(i + 2 == n ? 10 + i + 1 : i + 1)), 0});
            }
        } else if (node.name == "parallel") {
            const int n = output_count(node);
            const Target first = cut_off(id, 0);
            std::vector<std::pair<std::string, std::vector<std::string>>> all;
            for (int i = 1; i < n; ++i) {
                if (const Target t = cut_off(id, i); t.first) all.push_back({"trigger", {aside(id, static_cast<std::size_t>(i - 1), {}, t), holder_trigger}});
            }
            if (all.empty()) stand_in(id, NodeKind::reroute, "", {}), link(id, 0, first);
            else series(id, std::move(all), first);
        } else if (node.name == "later") {
            const Target now = cut_off(id, 0), later = cut_off(id, 1);
            const std::string name = aside(id, 0, {{"wait", {ms(seconds_of(id, arg(0), 0.05, 36000))}}}, later);
            series(id, {{"trigger", {name, holder_trigger}}}, now);
        } else if (node.name == "cooldown") {
            const Target on = cut_off(id, 0), soon = cut_off(id, 1);
            const std::string number = "$~" + std::to_string(id);
            const std::string name = aside(id, 0, {{"wait", {ms(seconds_of(id, arg(0), 0.05, 36000))}}, {"globalaccum", {number, "set", "0"}}}, {0, 0});
            stand_in(id, NodeKind::flow, "branch", {"globalaccum " + number, "==", "0"});
            link(id, 0, {made_id(id, 1), 0});
            link(id, 1, soon);
            series(id, {{"globalaccum", {number, "set", "1"}}, {"trigger", {name, holder_trigger}}}, on, 1);
        } else if (node.name == "big_message" || node.name == "sound_at" || node.name == "explosion" || node.name == "smoke" || node.name == "shake" || node.name == "hurt") {
            const Target after = cut_off(id, 0);
            const std::string name = holder_name(id) + "_fx";
            std::vector<std::pair<std::string, std::vector<std::string>>> use{{"alertentity", {name}}};
            if (node.name == "big_message") {
                if (arg(0).empty()) problem(id, Severity::warning, "This message is empty, so nobody sees anything.", "Write the text.");
                help(id, "target_print", {{"targetname", name}, {"spawnflags", std::to_string(team_of(arg(1)) % 3)}, {"message", key_text(id, arg(0))}});
            } else if (node.name == "sound_at") {
                if (arg(0).empty()) problem(id, Severity::error, "This node has no sound.", "Choose one.");
                help(id, "target_speaker", {{"targetname", name}, {"noise", key_text(id, arg(0))}, {"radius", std::to_string(whole(id, arg(2), 64, 16384, "the distance"))}}).at = arg(1);
            } else if (node.name == "explosion") {
                // 2 explode, 4 smoke and 8 rubble (target_effect in g_mover.c)
                help(id, "target_effect", {{"targetname", name}, {"spawnflags", "14"}, {"type", arg(2).empty() ? "rock" : arg(2)}, {"dmg", std::to_string(whole(id, arg(1), 0, 10000, "the damage"))}}).at = arg(0);
            } else if (node.name == "smoke") {
                help(id, "target_smoke", {{"targetname", name}, {"end_size", std::to_string(whole(id, arg(1), 24, 1000, "the size"))}}).at = arg(0);
            } else if (node.name == "shake") {
                const std::string strength = std::to_string(whole(id, arg(1), 1, 10, "the strength"));
                help(id, "target_rumble", {{"targetname", name}, {"duration", std::to_string(whole(id, arg(0), 1, 60, "the seconds"))}, {"rampup", "1"}, {"rampdown", "60"}, {"pitch", strength}, {"yaw", strength}});
                // target_rumble_use in g_target.c switches between off and on. It begins as on without shaking.
                use.push_back(use[0]);
            } else {
                // hurt_use in g_trigger.c switches it. 1 begins switched off, 16 hurts once a second.
                MapHelper& h = help(id, "trigger_hurt", {{"targetname", name}, {"spawnflags", "17"}, {"dmg", std::to_string(whole(id, arg(2), 1, 10000, "the damage"))}});
                h.at = arg(0), h.size = whole(id, arg(1), 16, 8192, "the size");
            }
            series(id, std::move(use), after);
        } else if (node.name == "all") {
            // Events of different things need a number that all of them see.
            std::set<std::string> blocks;
            for (const Graph::NodePtr& n : graph_.nodes) {
                if (n->kind == NodeKind::event && blocks.size() < 2 && leads_to(n->id, id)) blocks.insert(ascii_lower(n->block));
            }
            if (blocks.size() > 1) wide_.insert(id);
        }
    }

    // Also through calls of functions.
    bool leads_to(NodeId from, NodeId to) const {
        std::vector<NodeId> open{from};
        std::set<NodeId> seen{from};
        while (!open.empty()) {
            const NodeId now = open.back();
            open.pop_back();
            if (now == to) return true;
            for (const GraphWire& w : graph_.wires) {
                if (w.from == now && seen.insert(w.to).second) open.push_back(w.to);
            }
            const GraphNode* n = graph_.find(now);
            if (!n || n->kind != NodeKind::call) continue;
            for (const Graph::NodePtr& e : graph_.nodes) {
                if (e->kind == NodeKind::entry && iequals(e->name, n->name) && seen.insert(e->id).second) open.push_back(e->id);
            }
        }
        return false;
    }

    void problem(NodeId node, Severity severity, std::string message, std::string hint = {}, ScriptFix fix = {}) {
        node = real_id(node);
        for (const GraphProblem& p : out_.problems) {
            if (p.node == node && p.message == message) return;
        }
        GraphProblem p;
        p.severity = severity;
        p.message = std::move(message);
        p.hint = std::move(hint);
        p.node = node;
        p.fix = std::move(fix);
        out_.problems.push_back(std::move(p));
    }

    void put(Writer& w, NodeId node, std::string name, std::vector<std::string> args) {
        ScriptAction action;
        action.name = std::move(name);
        action.args = std::move(args);
        w.handler.actions.push_back(std::move(action));
        w.nodes.push_back(real_id(node));
    }

    void finish(Writer w) {
        block_->handlers.push_back(std::move(w.handler));
        block_nodes_.push_back(std::move(w.nodes));
    }

    // ---- Settings
    std::string value_of(const std::string& text, int env) const {
        if (env == 0 || text.find('$') == std::string::npos) return text;
        const Env& e = envs_[static_cast<std::size_t>(env)];
        std::string out = text;
        for (std::size_t i = 0; i < e.function->params.size(); ++i) {
            const std::string& param = e.function->params[i];
            const std::string value = i < e.values.size() ? e.values[i] : "";
            if (iequals(out, "$" + param)) return value;
            for (std::size_t at = 0; (at = out.find("${" + param + "}", at)) != std::string::npos; at += value.size()) out.replace(at, param.size() + 3, value);
        }
        return out;
    }

    // "$name", "accum 3", "globalaccum 0" or "cvar g_gametype"
    bool read_number(NodeId node, const std::string& what, Condition& out) {
        if (what.starts_with("$")) {
            const GraphVariable* v = variable(node, what.substr(1));
            if (!v) return false;
            out.action = v->owner.empty() ? "globalaccum" : "accum";
            out.number = "$" + v->name;
            return true;
        }
        const std::vector<std::string> words = split_script_words(what);
        if (words.size() == 2 && (iequals(words[0], "accum") || iequals(words[0], "globalaccum") || iequals(words[0], "cvar"))) {
            out.action = ascii_lower(words[0]);
            out.number = words[1];
            return true;
        }
        problem(node, Severity::error, what.empty() ? "This node does not say what to compare." : "'" + what + "' is not a number that can be compared.", "Choose a named number, or write for example: cvar g_gametype.");
        return false;
    }

    const GraphVariable* variable(NodeId node, const std::string& name) {
        const GraphVariable* v = graph_.variable(name);
        if (!v) problem(node, Severity::error, "There is no number called '" + name + "'.", "Add it under Numbers, or choose another one.", {ScriptFix::Kind::add_number, {}, name, {}});
        else if (!v->owner.empty() && !iequals(v->owner, block_->name)) problem(node, Severity::error, "'" + v->name + "' belongs to '" + v->owner + "', and '" + block_->name + "' cannot see it.", "Let all scripts share it.", {ScriptFix::Kind::share_number, {}, v->name, {}});
        return v;
    }

    bool condition(const GraphNode& node, int env, Condition& out) {
        const auto arg = [&](std::size_t i) { return i < node.args.size() ? value_of(node.args[i], env) : std::string(); };
        if (!read_number(node.id, arg(0), out)) return false;
        out.is = arg(1);
        if (!parse_int(arg(2), out.value)) {
            problem(node.id, Severity::error, "'" + arg(2) + "' is not a whole number.", "Write the number to compare with.");
            return false;
        }
        return true;
    }

    // An action that ends the event when the comparison is `end_when`.
    void put_check(Writer& w, NodeId node, const Condition& c, bool end_when) {
        const auto add = [&](const char* word, long long value) { put(w, node, c.action, {c.number, word, std::to_string(std::clamp(value, -2147483648LL, 2147483647LL))}); };
        const long long v = c.value;
        if (c.is == "==") add(end_when ? "abort_if_equal" : "abort_if_not_equal", v);
        else if (c.is == "!=") add(end_when ? "abort_if_not_equal" : "abort_if_equal", v);
        else if (c.is == "<") end_when ? add("abort_if_less_than", v) : add("abort_if_greater_than", v - 1);
        else if (c.is == ">") end_when ? add("abort_if_greater_than", v) : add("abort_if_less_than", v + 1);
        else if (c.is == "<=") end_when ? add("abort_if_less_than", v + 1) : add("abort_if_greater_than", v);
        else if (c.is == ">=") end_when ? add("abort_if_greater_than", v - 1) : add("abort_if_less_than", v);
        else if (c.is == "bit on") add(end_when ? "abort_if_bitset" : "abort_if_not_bitset", v);
        else if (c.is == "bit off") add(end_when ? "abort_if_not_bitset" : "abort_if_bitset", v);
        else problem(node, Severity::error, "'" + c.is + "' is not a way to compare.", "It can be ==, !=, <, >, <=, >=, bit on or bit off.");
    }

    // ---- Chains
    int make_then(Then t) {
        t.depth = t.next ? thens_[static_cast<std::size_t>(t.next)].depth + 1 : 1;
        for (std::size_t i = 1; i < thens_.size(); ++i) {
            const Then& o = thens_[i];
            if (o.kind == t.kind && o.node == t.node && o.pin == t.pin && o.env == t.env && o.next == t.next) return static_cast<int>(i);
        }
        thens_.push_back(t);
        return static_cast<int>(thens_.size()) - 1;
    }
    bool too_deep(NodeId node, int then) {
        if (thens_[static_cast<std::size_t>(then)].depth < max_depth) return false;
        problem(node, Severity::error, "This leads back into itself without an end.", "Take away the wire that goes back, or use a Repeat node.");
        return true;
    }

    // Gives the name of a helper event, and writes it later when it is new.
    std::string helper(NodeId node, std::string id, std::function<void(Writer&)> body) {
        const auto [it, fresh] = labels_.try_emplace(std::move(id));
        if (!fresh) return it->second;
        std::string name = std::string(helper_prefix) + std::to_string(real_id(node));
        if (const int n = names_[real_id(node)]++; n > 0) name += "_" + std::to_string(n + 1);
        it->second = name;
        queue_.push_back([this, node, name, event = event_, body = std::move(body)] {
            event_ = event;
            ScriptHandler handler;
            handler.event = "trigger";
            handler.params = {name};
            Writer w{handler, {real_id(node)}};
            body(w);
            finish(std::move(w));
        });
        return name;
    }

    void end(Writer& w, int then) {
        if (then == 0) return;
        const Then t = thens_[static_cast<std::size_t>(then)];
        if (t.kind == Then::Kind::again) put(w, t.node, "trigger", {"self", loop_step(t)});
        else chain(w, t.node, t.pin, t.env, t.next, false);
    }

    std::string at(const char* what, NodeId node, int pin, int env, int then) const {
        return std::string(what) + ' ' + std::to_string(node) + ' ' + std::to_string(pin) + ' ' + std::to_string(env) + ' ' + std::to_string(then);
    }

    // Writes everything from this node on. inside: it is the first node of its own helper.
    void chain(Writer& w, NodeId id, int pin, int env, int then, bool inside) {
        while (id != 0) {
            const GraphNode& node = *nodes_.at(id);
            // Several wires lead here, or one leads back: it gets an event of its own.
            if (!inside && node.kind != NodeKind::reroute && incoming_[id] > 1) {
                put(w, id, "trigger", {"self", helper(id, at("at", id, pin, env, then), [this, id, pin, env, then](Writer& own) { chain(own, id, pin, env, then, true); })});
                return;
            }
            inside = false;
            if (++steps_ > 200000) {
                problem(id, Severity::error, "This script is too large.", "Use fewer calls inside each other.");
                return;
            }
            switch (node.kind) {
            case NodeKind::action: {
                ScriptAction action;
                action.name = node.name;
                action.comments = node.comments;
                action.side_comment = node.side_comment;
                action.args.reserve(node.args.size());
                for (const std::string& a : node.args) action.args.push_back(value_of(a, env));
                fix_variable(id, action);
                if (!put_aside(w, id, action)) break;
                w.handler.actions.push_back(std::move(action));
                w.nodes.push_back(real_id(id));
                break;
            }
            case NodeKind::flow: flow(w, node, pin, env, then); return;
            case NodeKind::call: {
                const GraphFunction* function = graph_.function(node.name);
                const auto entry = entries_.find(ascii_lower(node.name));
                if (!function || entry == entries_.end()) {
                    problem(id, Severity::error, "There is no function called '" + node.name + "'.", "Choose one that exists.");
                    break;
                }
                for (int e = env; e != 0; e = envs_[static_cast<std::size_t>(e)].parent) {
                    if (envs_[static_cast<std::size_t>(e)].function == function) {
                        problem(id, Severity::error, "The function '" + node.name + "' runs itself.", "Take this call out of it.");
                        return;
                    }
                }
                Env inner{&node, function, env, {}};
                for (std::size_t i = 0; i < function->params.size(); ++i) {
                    if (i >= node.args.size() || node.args[i].empty()) problem(id, Severity::error, "The setting '" + function->params[i] + "' of this call is empty.");
                    inner.values.push_back(i < node.args.size() ? value_of(node.args[i], env) : "");
                }
                const auto [it, fresh] = env_ids_.try_emplace({id, env}, static_cast<int>(envs_.size()));
                if (fresh) envs_.push_back(std::move(inner));
                const int inner_env = it->second;
                const auto after = follow(id, 0);
                if (after.first && too_deep(id, then)) return;
                const int next = after.first ? make_then({Then::Kind::chain, after.first, after.second, env, then}) : then;
                const auto first = follow(entry->second, 0);
                if (!first.first) end(w, next);
                else chain(w, first.first, first.second, inner_env, next, false);
                return;
            }
            default: break;
            }
            std::tie(id, pin) = follow(id, 0);
        }
        end(w, then);
    }

    // accum or globalaccum, whichever the number belongs to.
    void fix_variable(NodeId id, ScriptAction& action) {
        const std::size_t place = iequals(action.name, "followspline") ? 1 : 0;
        if (place >= action.args.size() || !action.args[place].starts_with("$") || action.args[place].starts_with("$~")) return;
        const std::string name = ascii_lower(action.name);
        const bool print = name == "printaccum" || name == "printglobalaccum";
        if (name != "accum" && name != "globalaccum" && name != "followspline" && !print) return;
        const GraphVariable* v = variable(id, action.args[place].substr(1));
        if (!v) return;
        const bool shared = v->owner.empty();
        if (print) action.name = shared ? "printglobalaccum" : "printaccum";
        else if (place == 1) action.args[0] = shared ? "globalaccum" : "accum";
        else action.name = shared ? "globalaccum" : "accum";
        action.args[place] = "$" + v->name;
    }

    // Can running this chain change a number, or start an event that does?
    bool may_change(NodeId id, int then) {
        if (then != 0) return true;
        std::set<NodeId> seen;
        while (id != 0 && seen.insert(id).second) {
            const GraphNode& node = *nodes_.at(id);
            if (node.kind == NodeKind::reroute) {
                id = follow(id, 0).first;
                continue;
            }
            if (node.kind != NodeKind::action || incoming_[id] > 1) return true;
            const ActionInfo* info = cat_.action(node.name);
            if (!info || info->group == "Flow" || info->group == "Variables" || info->group == "Entities" || info->group == "Building") {
                // After a wait the event before is gone, so nothing is compared again.
                return !(info && info->name == "wait");
            }
            id = follow(id, 0).first;
        }
        return false;
    }

    // Yes and No. `first` stands before the Yes side.
    void split(Writer& w, NodeId id, const Condition& c, std::vector<std::vector<std::string>> first, Target yes, Target no, int env, int then) {
        const bool yes_empty = !yes.first && first.empty();
        if (yes_empty && !no.first) return end(w, then);
        if (!no.first && then == 0) { // nothing to do for No, so the event may just end
            put_check(w, id, c, false);
            for (const auto& args : first) put(w, id, c.action, args);
            return chain(w, yes.first, yes.second, env, then, false);
        }
        if (yes_empty && then == 0) {
            put_check(w, id, c, true);
            return chain(w, no.first, no.second, env, then, false);
        }
        const bool reset = !first.empty() || may_change(yes.first, then);
        put(w, id, "trigger", {"self", helper(id, at("yes", id, 0, env, then), [this, id, c, first, yes, env, then, reset](Writer& own) {
            put_check(own, id, c, false);
            // Takes the place of the event that asked, so the No side does not run too.
            if (reset) put(own, id, "resetscript", {});
            for (const auto& args : first) put(own, id, c.action, args);
            chain(own, yes.first, yes.second, env, then, false);
        })});
        if (!reset) put_check(w, id, c, true);
        chain(w, no.first, no.second, env, then, false);
    }

    // A number that only this node uses.
    std::string temp(NodeId id) {
        temps_.insert(id);
        return "$~" + std::to_string(id);
    }

    int count_of(const GraphNode& node, std::size_t i, int env, int low, int high, const char* what) {
        int value = 0;
        const std::string text = i < node.args.size() ? value_of(node.args[i], env) : "";
        if (!parse_int(text, value) || value < low || value > high) {
            problem(node.id, Severity::error, "'" + text + "' is not possible for " + what + ".", "Use " + std::to_string(low) + " to " + std::to_string(high) + ".");
            return low;
        }
        return value;
    }

    void flow(Writer& w, const GraphNode& node, int pin, int env, int then) {
        const NodeId id = node.id;
        if (too_deep(id, then)) return;
        if (node.name == "branch") {
            Condition c;
            if (condition(node, env, c)) split(w, id, c, {}, follow(id, 0), follow(id, 1), env, then);
        } else if (node.name == "sequence") {
            int next = then;
            for (int i = output_count(node) - 1; i > 0; --i) {
                if (const Target t = follow(id, i); t.first) next = make_then({Then::Kind::chain, t.first, t.second, env, next});
            }
            const Target first = follow(id, 0);
            if (first.first) chain(w, first.first, first.second, env, next, false);
            else end(w, next);
        } else if (node.name == "random") {
            const int n = output_count(node);
            const std::string number = temp(id);
            put(w, id, "accum", {number, "random", std::to_string(n)});
            Condition c{"accum", number, "==", 0};
            std::vector<int> used;
            for (int i = 0; i < n; ++i) {
                if (follow(id, i).first) used.push_back(i);
            }
            if (used.empty()) {
                problem(id, Severity::warning, "Nothing is connected to this node.");
                return end(w, then);
            }
            for (const int i : used) {
                c.value = i;
                const Target t = follow(id, i);
                if (i == used.back() && then == 0) {
                    put_check(w, id, c, false);
                    return chain(w, t.first, t.second, env, then, false);
                }
                put(w, id, "trigger", {"self", helper(id, at("one", id, i, env, then), [this, id, c, t, env, then](Writer& own) {
                    put_check(own, id, c, false);
                    put(own, id, "resetscript", {});
                    chain(own, t.first, t.second, env, then, false);
                })});
            }
            end(w, then); // an output without a wire
        } else if (node.name == "counter") {
            const std::string number = temp(id);
            Condition c{own_number(id), number, ">=", count_of(node, 0, env, 1, 1000000, "the count")};
            put(w, id, c.action, {number, "inc", "1"});
            std::vector<std::vector<std::string>> first;
            if (node.args.size() < 2 || iequals(node.args[1], "yes")) first.push_back({number, "set", "0"});
            split(w, id, c, first, follow(id, 0), follow(id, 1), env, then);
        } else if (node.name == "once") {
            const std::string number = temp(id);
            split(w, id, {own_number(id), number, "==", 0}, {{number, "set", "1"}}, follow(id, 0), {0, 0}, env, then);
        } else if (node.name == "gate") {
            const std::string number = temp(id);
            const bool open = node.args.empty() || !iequals(node.args[0], "closed");
            if (pin == 0) return split(w, id, {own_number(id), number, "==", open ? 0 : 1}, {}, follow(id, 0), {0, 0}, env, then);
            put(w, id, own_number(id), {number, "set", (pin == 1) == open ? "0" : "1"});
            end(w, then);
        } else if (node.name == "calc") {
            const auto arg = [&](std::size_t i) { return i < node.args.size() ? value_of(node.args[i], env) : std::string(); };
            Condition to, by;
            int value = 0;
            const std::string how = arg(1), other = arg(2);
            const bool plain = parse_int(other, value);
            if (read_number(id, arg(0), to) && (plain || read_number(id, other, by))) {
                if (to.action == "cvar" || by.action == "cvar") problem(id, Severity::error, "The game cannot calculate with a setting of the server.", "Use a number of the script.");
                else if (how != "=" && how != "+" && how != "-") problem(id, Severity::error, "'" + how + "' is not a way to calculate.", "It can be =, + or -.");
                else if (plain) put(w, id, to.action, {to.number, how == "=" ? "set" : "inc", std::to_string(how == "-" ? -static_cast<long long>(value) : value)});
                else if (to.action == by.action && iequals(to.number, by.number)) {
                    if (how != "=") problem(id, Severity::error, "This takes the same number on both sides.", "Use another number.");
                } else {
                    if (how == "=") put(w, id, to.action, {to.number, "set", "0"});
                    add_number(w, id, to, by, how == "-" ? -1 : 1);
                }
            }
            const Target after = follow(id, 0);
            chain(w, after.first, after.second, env, then, false);
        } else if (node.name == "compare") {
            const auto arg = [&](std::size_t i) { return i < node.args.size() ? value_of(node.args[i], env) : std::string(); };
            Condition a, b;
            if (!read_number(id, arg(0), a) || !read_number(id, arg(2), b)) return;
            if (a.action == "cvar" || b.action == "cvar") return problem(id, Severity::error, "The game cannot calculate with a setting of the server.", "Use a number of the script, or the node If.");
            // The difference is above, below or at zero.
            Condition c{"accum", temp(id), arg(1), 0};
            put(w, id, c.action, {c.number, "set", "0"});
            add_number(w, id, c, a, 1);
            add_number(w, id, c, b, -1);
            split(w, id, c, {}, follow(id, 0), follow(id, 1), env, then);
        } else if (node.name == "chance") {
            const std::string number = temp(id);
            const int percent = count_of(node, 0, env, 0, 100, "the chance");
            put(w, id, "accum", {number, "random", "100"});
            split(w, id, {"accum", number, "<", percent}, {}, follow(id, 0), follow(id, 1), env, then);
        } else if (node.name == "all") {
            // A bit for each input. 1 << 30 marks that it is over.
            const std::string number = temp(id), action = wide_.contains(id) ? "globalaccum" : "accum";
            const int inputs = input_count(node);
            const bool again = node.args.size() > 1 && iequals(node.args[1], "yes");
            put(w, id, action, {number, "bitset", std::to_string(std::min(pin, inputs - 1))});
            split(w, id, {action, number, "==", (1 << inputs) - 1}, {{number, "set", again ? "0" : "1073741824"}}, follow(id, 0), {0, 0}, env, then);
        } else if (node.name == "loop") {
            put(w, id, "accum", {temp(id), "set", "0"});
            put(w, id, "trigger", {"self", loop_top(id, env, then)});
        } else {
            problem(id, Severity::error, "This version does not know the node '" + node.name + "'.", "Update SplineEditor, or remove the node.");
            end(w, then);
        }
    }

    // The game can only add what stands in the script, so this goes through the
    // bits of the other number, one small event for each.
    void add_number(Writer& w, NodeId id, const Condition& to, const Condition& by, int sign) {
        for (int bit = 0; bit < 12; ++bit) {
            const std::string label = "bit " + std::to_string(id) + ' ' + std::to_string(bit) + ' ' + std::to_string(sign) + ' ' + to.action + to.number + ' ' + by.action + by.number;
            put(w, id, "trigger", {"self", helper(id, label, [this, id, to, by, sign, bit](Writer& own) {
                Condition c = by;
                c.is = "bit on", c.value = bit;
                put_check(own, id, c, false);
                put(own, id, to.action, {to.number, "inc", std::to_string(sign * (1 << bit))});
            })});
        }
    }

    std::string loop_top(NodeId id, int env, int then) {
        const std::string number = temp(id);
        return helper(id, at("loop", id, 0, env, then), [this, id, env, then, number](Writer& own) {
            const GraphNode& node = *nodes_.at(id);
            const Target body = follow(id, 0);
            const int again = make_then({Then::Kind::again, id, 0, env, then});
            if (!node.args.empty() && iequals(node.args[0], "forever")) {
                if (follow(id, 1).first) problem(id, Severity::warning, "This repeats forever, so nothing runs at Done.");
                if (body.first) chain(own, body.first, body.second, env, again, false);
                else end(own, again);
                return;
            }
            const Condition c{"accum", number, "<", count_of(node, 0, env, 0, 1000000, "the number of times")};
            const Target done = follow(id, 1);
            // Each time and Done, with different things to do then.
            put(own, id, "trigger", {"self", helper(id, at("body", id, 0, env, then), [this, id, c, body, env, again](Writer& inner) {
                put_check(inner, id, c, false);
                put(inner, id, "resetscript", {});
                if (body.first) chain(inner, body.first, body.second, env, again, false);
                else end(inner, again);
            })});
            chain(own, done.first, done.second, env, then, false);
        });
    }

    std::string loop_step(const Then& t) {
        const NodeId id = t.node;
        const int env = t.env, then = t.next;
        const std::string number = temp(id);
        return helper(id, at("again", id, 0, env, then), [this, id, env, then, number](Writer& own) {
            const GraphNode& node = *nodes_.at(id);
            if (node.args.empty() || !iequals(node.args[0], "forever")) put(own, id, "accum", {number, "inc", "1"});
            put(own, id, "wait", {std::to_string(count_of(node, 1, env, 50, 10000000, "the pause"))});
            put(own, id, "trigger", {"self", loop_top(id, env, then)});
        });
    }

    // ---- Numbers get their places last, when all that a script uses is known.
    static bool number_place(const ScriptAction& action, bool& shared, std::size_t& place) {
        place = 0;
        if (iequals(action.name, "accum") || iequals(action.name, "printaccum")) shared = false;
        else if (iequals(action.name, "globalaccum") || iequals(action.name, "printglobalaccum")) shared = true;
        else if (iequals(action.name, "followspline") && !action.args.empty() && (iequals(action.args[0], "accum") || iequals(action.args[0], "globalaccum"))) shared = iequals(action.args[0], "globalaccum"), place = 1;
        else return false;
        return place < action.args.size();
    }

    std::map<std::string, int> give(const std::set<int>& taken, const std::vector<std::string>& wanted, int limit, const std::string& who) {
        std::map<std::string, int> out;
        int next = 0;
        std::size_t missing = 0;
        for (const std::string& name : wanted) {
            while (taken.contains(next)) ++next;
            if (next >= limit) ++missing;
            out[name] = std::min(next, limit - 1);
            ++next;
        }
        if (missing) problem(0, Severity::error, who + " needs " + std::to_string(missing) + " more numbers than the game has (" + std::to_string(limit) + ").", "Use fewer named numbers, or fewer Count, Repeat, Once, Gate, Random, Chance and All nodes.");
        return out;
    }

    void number(ScriptBlock& block) {
        std::set<int> taken;
        const auto each = [&](bool want_shared, const auto& f) {
            for (std::size_t h = 0; h < block.handlers.size(); ++h) {
                for (ScriptAction& action : block.handlers[h].actions) {
                    bool shared = false;
                    std::size_t place = 0;
                    if (number_place(action, shared, place) && shared == want_shared) f(action.args[place]);
                }
            }
        };
        std::set<std::string> used;
        each(false, [&](std::string& arg) {
            if (arg.starts_with("$")) used.insert(ascii_lower(arg));
            else if (int n = 0; parse_int(arg, n)) taken.insert(n);
        });
        std::vector<std::string> wanted;
        for (const GraphVariable& v : graph_.variables) {
            if (!v.owner.empty() && iequals(v.owner, block.name)) wanted.push_back("$" + ascii_lower(v.name));
        }
        for (const std::string& name : used) {
            if (name.starts_with("$~")) wanted.push_back(name);
        }
        const auto places = give(taken, wanted, ScriptLimits::accum, "'" + block.name + "'");
        each(false, [&](std::string& arg) {
            if (const auto it = places.find(ascii_lower(arg)); it != places.end()) arg = std::to_string(it->second);
        });
        for (const GraphVariable& v : graph_.variables) {
            if (const auto it = places.find("$" + ascii_lower(v.name)); it != places.end() && !v.owner.empty() && iequals(v.owner, block.name)) found_[ascii_lower(v.name)] = it->second;
        }
        std::set<int> all = taken;
        for (const auto& [name, n] : places) all.insert(n);
        out_.free_accum.emplace_back(block.name, static_cast<int>(std::count_if(all.begin(), all.end(), [](int n) { return n >= 0 && n < ScriptLimits::accum; })) * -1 + ScriptLimits::accum);
    }

    void share() {
        std::set<int> taken;
        const auto each = [&](const auto& f) {
            for (ScriptBlock& block : out_.script.blocks) {
                for (ScriptHandler& handler : block.handlers) {
                    for (ScriptAction& action : handler.actions) {
                        bool shared = false;
                        std::size_t place = 0;
                        if (number_place(action, shared, place) && shared) f(action.args[place]);
                    }
                }
            }
        };
        each([&](std::string& arg) {
            if (int n = 0; parse_int(arg, n)) taken.insert(n);
        });
        std::set<std::string> own; // of nodes that several things reach
        each([&](std::string& arg) {
            if (arg.starts_with("$~")) own.insert(arg);
        });
        std::vector<std::string> wanted;
        for (const GraphVariable& v : graph_.variables) {
            if (v.owner.empty()) wanted.push_back("$" + ascii_lower(v.name));
        }
        wanted.insert(wanted.end(), own.begin(), own.end());
        const int limit = ScriptLimits::globalaccum(game_);
        const auto places = give(taken, wanted, limit, "The map");
        each([&](std::string& arg) {
            if (const auto it = places.find(ascii_lower(arg)); it != places.end()) arg = std::to_string(it->second);
        });
        for (const auto& [name, n] : places) taken.insert(n), found_[name.substr(1)] = n;
        out_.free_global = limit - static_cast<int>(std::count_if(taken.begin(), taken.end(), [&](int n) { return n >= 0 && n < limit; }));
        for (const GraphVariable& v : graph_.variables) {
            const auto it = found_.find(ascii_lower(v.name));
            out_.numbers.emplace_back(v.name, it == found_.end() ? -1 : it->second);
        }
    }

    const Graph& graph_;
    const ScriptCatalogue& cat_;
    GameKind game_;
    CompiledGraph out_;
    std::unordered_map<NodeId, const GraphNode*> nodes_;
    std::vector<std::unique_ptr<GraphNode>> made_;
    std::set<NodeId> wide_; // count in a shared number
    std::unordered_map<NodeId, std::vector<GraphWire>> back_;
    std::vector<std::pair<std::string, std::function<void()>>> watchers_;
    std::unordered_map<std::uint64_t, Target> out_wires_;
    std::unordered_map<NodeId, int> incoming_;
    std::unordered_map<std::string, NodeId> entries_;
    std::vector<Env> envs_;
    std::map<std::pair<NodeId, int>, int> env_ids_;
    std::vector<Then> thens_;
    std::map<std::string, int> found_;
    std::size_t steps_ = 0;

    // For the block that is being written
    ScriptBlock* block_ = nullptr;
    const GraphNode* event_ = nullptr;
    std::vector<std::vector<NodeId>> block_nodes_;
    std::vector<std::function<void()>> queue_;
    std::map<std::string, std::string> labels_;
    std::map<NodeId, int> names_;
    std::set<NodeId> temps_;
};

} // namespace

CompiledGraph compile_graph(const Graph& graph, const ScriptCatalogue& catalogue, GameKind game) { return Compiler(graph, catalogue, game).run(); }

NodeId CompiledGraph::node_at(ScriptPlace place) const {
    if (place.block >= nodes.size() || place.handler >= nodes[place.block].size()) return 0;
    const auto& list = nodes[place.block][place.handler];
    const std::size_t i = static_cast<std::size_t>(place.action + 1);
    return i < list.size() ? list[i] : 0;
}

std::vector<GraphProblem> check_graph(const Graph& graph, const CompiledGraph& compiled, const ScriptCheck& with) {
    std::vector<GraphProblem> out = compiled.problems;
    // The lines of what was written now, not of the text that was read.
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::int32_t>, std::uint32_t> lines;
    for (std::uint32_t i = static_cast<std::uint32_t>(compiled.lines.size()); i-- > 0;) {
        const ScriptLines& l = compiled.lines[i];
        if (l.block != UINT32_MAX) lines[{l.block, l.handler, l.handler == UINT32_MAX ? -1 : l.action}] = i;
    }
    // What add_map_helpers will put into the map counts as if it were there.
    MapNames names;
    ScriptCheck complete = with;
    if (with.map) {
        names = *with.map;
        const auto by_name = [](const MapNames::Named& a, const MapNames::Named& b) { return a.name < b.name; };
        for (const MapHelper& h : compiled.helpers) {
            for (const auto& [key, value] : h.keys) {
                if (key == "scriptname") names.scriptnames.push_back({ascii_lower(value), h.classname, 0});
                else if (key == "targetname") {
                    MapNames::Named thing{ascii_lower(value), ascii_lower(h.classname), 0};
                    for (const auto& [k, v] : h.keys) {
                        if (k == "target") thing.target = ascii_lower(v);
                        else if (k == "spawnflags") parse_int(v, thing.flags);
                    }
                    names.targetnames.push_back(std::move(thing));
                }
            }
            if (h.kind == MapHelper::Kind::fired && !h.at.empty()) {
                // G_UseTargets is never called for these.
                auto things = MapNames::all(with.map->targetnames, h.at);
                if (things.empty()) things = MapNames::all(with.map->scriptnames, h.at);
                const auto still = [&](const MapNames::Named& t) {
                    const std::string& c = t.classname;
                    return c == "script_mover" || c.starts_with("misc_") || c.starts_with("info_") || c.starts_with("path_corner") || with.catalogue->is(ClassTrait::gone, c);
                };
                if (!things.empty() && std::all_of(things.begin(), things.end(), still)) {
                    GraphProblem g;
                    g.severity = Severity::warning;
                    g.message = "'" + h.at + "' is a " + things[0].classname + ", which does not notice that a player uses it. This never runs.";
                    g.hint = "Put a func_invisible_user or a trigger_multiple around it, and choose that.";
                    g.node = h.node;
                    out.push_back(std::move(g));
                }
            }
            if (h.at.empty() || MapNames::has(with.map->targetnames, h.at) || MapNames::has(with.map->scriptnames, h.at)) continue;
            GraphProblem g;
            g.severity = Severity::error;
            g.message = "Nothing in the map is called '" + h.at + "'.";
            g.hint = "Press Pick, and click the thing in the map.";
            g.node = h.node;
            out.push_back(std::move(g));
        }
        if (compiled.script.find("game_manager")) names.scriptnames.push_back({"game_manager", "script_multiplayer", 0});
        std::stable_sort(names.scriptnames.begin(), names.scriptnames.end(), by_name);
        std::stable_sort(names.targetnames.begin(), names.targetnames.end(), by_name);
        complete.map = &names;
    }
    for (const MapHelper& h : compiled.helpers) {
        if (!h.at.empty() || (h.kind == MapHelper::Kind::entity && h.size == 0 && h.classname != "target_speaker" && h.classname != "target_effect" && h.classname != "target_smoke") || h.kind == MapHelper::Kind::spawn) continue;
        GraphProblem g;
        g.severity = Severity::error;
        g.message = "This node does not say which thing in the map it means.";
        g.hint = "Press Pick, and click the thing in the map.";
        g.node = h.node;
        out.push_back(std::move(g));
    }
    for (ScriptProblem& p : check_script(compiled.script, complete)) {
        GraphProblem g;
        static_cast<ScriptProblem&>(g) = std::move(p);
        g.node = compiled.node_at(g.place);
        if (g.fix.place.block != UINT32_MAX) g.fix_node = compiled.node_at(g.fix.place);
        if (const auto it = lines.find({g.place.block, g.place.handler, g.place.action}); it != lines.end()) g.line = it->second;
        // One node that is written several times has one problem.
        if (g.node && std::any_of(out.begin(), out.end(), [&](const GraphProblem& o) { return o.node == g.node && o.message == g.message; })) continue;
        out.push_back(std::move(g));
    }
    // Nodes that no event leads to are not written.
    std::set<NodeId> reached;
    std::unordered_multimap<NodeId, NodeId> wires;
    for (const GraphWire& w : graph.wires) wires.emplace(w.from, w.to);
    std::vector<NodeId> stack;
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->kind == NodeKind::event || n->kind == NodeKind::entry) stack.push_back(n->id);
    }
    while (!stack.empty()) {
        const NodeId id = stack.back();
        stack.pop_back();
        if (!reached.insert(id).second) continue;
        const auto [begin, end] = wires.equal_range(id);
        for (auto it = begin; it != end; ++it) stack.push_back(it->second);
    }
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->kind == NodeKind::comment || n->kind == NodeKind::frame || n->kind == NodeKind::reroute || reached.contains(n->id)) continue;
        GraphProblem g;
        g.severity = Severity::warning;
        g.message = "No event leads to this node, so it never runs.";
        g.hint = "Connect it, or delete it.";
        g.fix.kind = ScriptFix::Kind::remove_node;
        g.node = n->id;
        out.push_back(std::move(g));
    }
    if (graph.broken) {
        GraphProblem g;
        g.severity = Severity::error;
        g.message = "The end of the script file could not be read, and is kept as it is.";
        g.hint = "Correct the mistake in the script view.";
        out.push_back(std::move(g));
    }
    std::stable_sort(out.begin(), out.end(), [](const GraphProblem& a, const GraphProblem& b) { return a.severity > b.severity; });
    return out;
}

} // namespace spline
