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
constexpr NodeId made_id(NodeId id, std::size_t i) { return made_bit | id << 4 | static_cast<NodeId>(i); }
constexpr NodeId real_id(NodeId id) { return id & made_bit ? (id & ~made_bit) >> 4 : id; }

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
            if (n->kind == NodeKind::flow && n->id < 1u << 27) expand(*n);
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
        for (const Graph::NodePtr& n : graph_.nodes) {
            if (n->kind != NodeKind::event) continue;
            const auto [it, fresh] = by_name.try_emplace(block_key(n->block, n->copy), blocks.size());
            if (fresh) blocks.push_back({n->block, "", "", "", "}"}), events.emplace_back();
            events[it->second].push_back(n.get());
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
                Writer w{handler, {event->id}};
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

    void expand(const GraphNode& node) {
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
        if (place >= action.args.size() || !action.args[place].starts_with("$")) return;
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
            Condition c{"accum", number, ">=", count_of(node, 0, env, 1, 1000000, "the count")};
            put(w, id, "accum", {number, "inc", "1"});
            std::vector<std::vector<std::string>> first;
            if (node.args.size() < 2 || iequals(node.args[1], "yes")) first.push_back({number, "set", "0"});
            split(w, id, c, first, follow(id, 0), follow(id, 1), env, then);
        } else if (node.name == "once") {
            const std::string number = temp(id);
            split(w, id, {"accum", number, "==", 0}, {{number, "set", "1"}}, follow(id, 0), {0, 0}, env, then);
        } else if (node.name == "gate") {
            const std::string number = temp(id);
            const bool open = node.args.empty() || !iequals(node.args[0], "closed");
            if (pin == 0) return split(w, id, {"accum", number, "==", open ? 0 : 1}, {}, follow(id, 0), {0, 0}, env, then);
            put(w, id, "accum", {number, "set", (pin == 1) == open ? "0" : "1"});
            end(w, then);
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
    for (ScriptProblem& p : check_script(compiled.script, with)) {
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
