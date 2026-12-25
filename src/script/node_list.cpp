#include "script/node_list.h"

#include "core/platform.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace spline {

namespace {

constexpr std::string_view clipboard_mark = "SplineEditor script nodes\n";

std::vector<std::string> words_of(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : ascii_lower(text)) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || static_cast<signed char>(c) < 0) word += c;
        else if (!word.empty()) out.push_back(std::exchange(word, {}));
    }
    if (!word.empty()) out.push_back(std::move(word));
    return out;
}

// Words that people use and the texts do not.
const std::map<std::string, std::string>& same_words() {
    static const std::map<std::string, std::string> words{
        {"move", "gotomarker followspline faceangles"}, {"rotate", "faceangles turn"}, {"open", "gotomarker"}, {"hide", "invisible setstate"}, {"show", "default setstate"}, {"explode", "dynamited destroyed alertentity kill"},
        {"blow", "dynamited destroyed"}, {"bomb", "dynamite"}, {"delay", "wait"}, {"pause", "wait"}, {"sleep", "wait"}, {"variable", "accum number"}, {"counter", "accum count number"}, {"win", "wm_setwinner"},
        {"winner", "wm_setwinner"}, {"music", "sound"}, {"say", "wm_announce message"}, {"text", "wm_announce message"}, {"message", "wm_announce"}, {"flag", "capture spawn"}, {"respawn", "spawn"}, {"call", "trigger"}, {"run", "trigger"},
        {"repeat", "loop"}, {"while", "loop"}, {"for", "loop"}, {"condition", "branch abort_if"}, {"compare", "branch abort_if"}, {"switch", "branch"}, {"else", "branch"}, {"destroy", "destroyed death remove"}, {"start", "spawn"}, {"begin", "spawn"},
        {"touch", "activate"}, {"press", "activate"}, {"button", "activate"}, {"damage", "pain"}, {"shoot", "pain"}, {"hurt", "pain"}, {"health", "pain sethealth"}, {"time", "wait timelimit"}, {"built", "built construct"}, {"steal", "stolen"}, {"stole", "stolen"}, {"tell", "wm_announce message trigger"}, {"somebody", "player activate"}, {"someone", "player activate"}, {"everybody", "everyone"}, {"all", "everyone"}, {"end", "wm_endround"}, {"finish", "wm_endround"}, {"light", "alertentity setstate"}};
    return words;
}

std::string shorter(const std::string& text, std::size_t length) {
    if (text.size() <= length) return text;
    std::size_t end = length;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    return text.substr(0, end) + "...";
}

std::string with_place(std::string title, const std::string& word) {
    if (const std::size_t at = title.find("{}"); at != std::string::npos) title.replace(at, 2, word);
    return title;
}

} // namespace

GraphNode NodeOffer::make() const {
    GraphNode node;
    node.kind = kind;
    node.name = name;
    node.args = args;
    if (kind == NodeKind::event && map_event(name)) node.block = map_event_block;
    if (kind == NodeKind::comment) node.w = 220, node.h = 90;
    if (kind == NodeKind::frame) node.w = 400, node.h = 300, node.text = "Group";
    return node;
}

std::vector<NodeOffer> node_offers(const ScriptCatalogue& catalogue, const Graph* graph) {
    std::vector<NodeOffer> out;
    const auto preset = [](const std::vector<ScriptArg>& settings) {
        std::vector<std::string> args;
        for (const ScriptArg& a : settings) {
            if (a.optional && a.preset.empty()) break;
            args.push_back(a.preset.empty() && a.type == ArgType::word && !a.words.empty() ? a.words[0] : a.preset);
        }
        return args;
    };
    for (const FlowNode& e : map_events()) {
        NodeOffer o;
        o.kind = NodeKind::event, o.name = e.name, o.title = e.title, o.group = e.group, o.text = e.text, o.example = e.example, o.settings = e.settings, o.args = preset(e.settings);
        out.push_back(std::move(o));
    }
    for (const auto& [name, e] : catalogue.events()) {
        NodeOffer o;
        o.kind = NodeKind::event, o.name = name, o.title = e.title, o.group = "Events", o.text = e.text, o.example = e.example;
        if (e.has_param) o.settings = {e.param}, o.args = preset(o.settings);
        o.original = e.original, o.legacy = e.legacy, o.never = e.never;
        out.push_back(std::move(o));
    }
    for (const GameTrigger& t : catalogue.game_triggers()) {
        NodeOffer o;
        o.kind = NodeKind::event, o.name = "trigger", o.title = "When: " + t.text, o.group = "Events", o.args = {t.name};
        o.text = t.block == "*" ? "The game sends this to the thing itself." : "The game sends this to " + t.block + ".";
        out.push_back(std::move(o));
    }
    for (const FlowNode& f : flow_nodes()) {
        NodeOffer o;
        o.kind = NodeKind::flow, o.name = f.name, o.title = f.title, o.group = f.group, o.text = f.text, o.example = f.example, o.settings = f.settings, o.args = preset(f.settings);
        out.push_back(std::move(o));
    }
    if (graph) {
        for (const GraphFunction& f : graph->functions) {
            NodeOffer o;
            o.kind = NodeKind::call, o.name = f.name, o.title = f.name, o.group = "Functions", o.text = f.note.empty() ? "A function of this script." : f.note;
            for (const std::string& p : f.params) {
                ScriptArg a;
                a.name = p, a.type = ArgType::text;
                o.settings.push_back(std::move(a));
            }
            o.args.resize(f.params.size());
            out.push_back(std::move(o));
        }
    }
    for (const std::string& group : catalogue.groups()) {
        for (const auto& [name, a] : catalogue.actions()) {
            if (a.group != group) continue;
            for (const ScriptForm& form : a.forms) {
                NodeOffer o;
                o.name = name, o.title = with_place(form.title, "a number"), o.group = a.group, o.text = a.text, o.example = a.example, o.settings = form.args, o.args = preset(form.args), o.original = a.original, o.legacy = a.legacy;
                if (o.title.empty()) o.title = name;
                // With the keys it cannot do without.
                if (a.keys) o.args = name == "create" ? std::vector<std::string>{"classname", "", "origin", "0 0 0"} : name == "delete" ? std::vector<std::string>{"targetname", ""} : std::vector<std::string>();
                out.push_back(std::move(o));
            }
        }
    }
    NodeOffer note;
    note.kind = NodeKind::comment, note.name = "comment", note.title = "Note", note.group = "Notes", note.text = "Text on the canvas, for yourself. The game never sees it.";
    out.push_back(note);
    note.kind = NodeKind::frame, note.name = "frame", note.title = "Group", note.text = "A coloured box with a name around nodes. They move along with it, and it can be closed.";
    out.push_back(std::move(note));
    for (NodeOffer& o : out) {
        o.words = ascii_lower(o.title) + "\n" + ascii_lower(o.name);
        for (const std::string& a : o.args) o.words += " " + ascii_lower(a);
        o.words += "\n" + ascii_lower(o.group + " " + o.text);
    }
    return out;
}

std::vector<const NodeOffer*> search_nodes(const std::vector<NodeOffer>& offers, std::string_view query) {
    static const std::set<std::string> small{"a", "an", "the", "is", "are", "it", "to", "of", "if", "when", "i", "my", "in", "on", "and", "be", "do", "does"};
    std::vector<std::string> asked = words_of(query), wanted;
    for (const std::string& w : asked) {
        if (!small.contains(w)) wanted.push_back(w);
    }
    if (wanted.empty()) wanted = asked;
    std::vector<std::pair<int, const NodeOffer*>> found, partly;
    const std::string whole = ascii_lower(query);
    const auto begins = [](const std::vector<std::string>& words, const std::string& w) { return std::any_of(words.begin(), words.end(), [&](const std::string& x) { return x.starts_with(w); }); };
    // "planted" also finds "plant", and "doors" finds "door".
    const auto stem = [](const std::string& w) {
        for (const char* end : {"ing", "ed", "es", "s"}) {
            if (w.size() > 4 && w.ends_with(end)) return w.substr(0, w.size() - std::string_view(end).size());
        }
        return w;
    };
    for (const NodeOffer& o : offers) {
        const std::size_t a = o.words.find('\n'), b = o.words.find('\n', a + 1);
        const std::string title = o.words.substr(0, a), name = o.words.substr(a + 1, b - a - 1);
        const auto in_title = words_of(title), in_name = words_of(name), in_text = words_of(o.words.substr(b + 1));
        int score = 0;
        std::size_t hits = 0;
        for (const std::string& w : wanted) {
            const std::string s = stem(w);
            if (name.starts_with(w)) score += 12;
            else if (begins(in_title, w)) score += 10;
            else if (name.find(w) != std::string::npos) score += 8;
            else if (begins(in_title, s)) score += 7;
            else if (const auto same = same_words().find(w); same != same_words().end() && [&] {
                         const auto list = words_of(same->second);
                         return std::any_of(list.begin(), list.end(), [&](const std::string& x) { return name.starts_with(x) || begins(in_title, x); });
                     }()) score += 5;
            else if (begins(in_text, s)) score += 2;
            else continue;
            ++hits;
        }
        if (hits == 0 && !wanted.empty()) continue;
        if (!whole.empty() && (title == whole || name == whole)) score += 100;
        else if (!whole.empty() && title.starts_with(whole)) score += 20;
        if (o.never) score -= 6;
        if (o.group == "Old and debugging") score -= 4;
        if (hits == wanted.size()) found.emplace_back(score, &o);
        else partly.emplace_back(score + static_cast<int>(hits) * 20, &o);
    }
    // Better something close than nothing.
    if (found.empty()) found = std::move(partly);
    std::stable_sort(found.begin(), found.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    std::vector<const NodeOffer*> out;
    for (const auto& [score, o] : found) out.push_back(o);
    return out;
}

std::string node_title(const GraphNode& node, const ScriptCatalogue& catalogue) {
    switch (node.kind) {
    case NodeKind::event: {
        if (iequals(node.name, "trigger") && !node.args.empty()) {
            for (const GameTrigger& t : catalogue.game_triggers()) {
                if (iequals(t.name, node.args[0]) && (t.block == "*" || iequals(t.block, node.block))) return "When: " + t.text;
            }
        }
        if (const FlowNode* e = map_event(node.name)) return e->title;
        const EventInfo* e = catalogue.event(node.name);
        return e ? e->title : node.name;
    }
    case NodeKind::action: {
        const ActionInfo* a = catalogue.action(node.name);
        if (!a) return node.name;
        const ScriptForm& form = a->forms[a->form_of(node.args)];
        if (form.title.empty()) return a->name;
        const bool named = !node.args.empty() && node.args[0].starts_with("$");
        return with_place(form.title, named ? node.args[0].substr(1) : node.args.empty() ? "a number" : (iequals(node.name, "globalaccum") ? "shared number " : iequals(node.name, "cvar") ? "" : "number ") + node.args[0]);
    }
    case NodeKind::flow: {
        const FlowNode* f = flow_node(node.name);
        return f ? f->title : node.name;
    }
    case NodeKind::entry: return "Start of " + node.name;
    case NodeKind::frame:
    case NodeKind::comment: return node.text;
    default: return node.name;
    }
}

std::string value_words(const ScriptArg* arg, const std::string& value) {
    if (!arg) return value;
    if (arg->type == ArgType::team && (value == "0" || value == "1")) return value == "0" ? "Axis" : "Allies";
    if (arg->type == ArgType::boolean && (value == "0" || value == "1")) return value == "1" ? "yes" : "no";
    if (arg->type == ArgType::milliseconds && !value.empty() && value.size() < 9 && value.find_first_not_of("0123456789") == std::string::npos) {
        std::string text = std::to_string(std::stoi(value) / 1000);
        std::string rest = std::to_string(1000 + std::stoi(value) % 1000).substr(1);
        while (rest.ends_with("0")) rest.pop_back();
        return text + (rest.empty() ? "" : "." + rest) + " s";
    }
    for (std::size_t i = 0; i < std::min(arg->labels.size(), arg->words.size()); ++i) {
        if (iequals(arg->words[i], value)) return arg->labels[i];
    }
    return value;
}

std::string node_summary(const GraphNode& node, const ScriptCatalogue& catalogue) {
    std::string out;
    const auto add = [&](const std::string& word) {
        if (word.empty()) return;
        if (!out.empty()) out += "  ";
        out += word;
    };
    const auto plain = [](const ScriptArg* arg, const std::string& value) -> std::string {
        const std::string words = value_words(arg, value);
        return arg && arg->type == ArgType::boolean && words != value ? arg->name + ": " + words : words;
    };
    if (node.kind == NodeKind::flow && node.name == "branch" && node.args.size() >= 3) {
        const std::string& what = node.args[0];
        return shorter((what.starts_with("$") ? what.substr(1) : what) + "  " + node.args[1] + "  " + node.args[2], 60);
    }
    if (node.kind == NodeKind::flow && node.name == "check") {
        const bool any = !node.args.empty() && node.args[0] == "any";
        for (std::size_t i = 1; i + 2 < node.args.size(); i += 3) {
            const std::string& what = node.args[i];
            out += (i == 1 ? "" : any ? "  or  " : "  and  ") + (what.starts_with("$") ? what.substr(1) : what) + " " + node.args[i + 1] + " " + node.args[i + 2];
        }
        return shorter(out, 60);
    }
    if (node.name == "compare" && node.kind == NodeKind::flow && node.args.size() >= 3) {
        const auto short_name = [](const std::string& s) { return s.starts_with("$") ? s.substr(1) : s; };
        return shorter(short_name(node.args[0]) + "  " + node.args[1] + "  " + short_name(node.args[2]), 60);
    }
    if (const FlowNode* f = node_info(node); f || node.kind == NodeKind::flow) {
        if (node.name == "sequence" || node.name == "random" || node.name == "in_turns" || node.name == "parallel") return {};
        for (std::size_t i = 0; i < node.args.size(); ++i) add(plain(f && i < f->settings.size() ? &f->settings[i] : nullptr, node.args[i]));
        return shorter(out, 60);
    }
    const ActionInfo* a = node.kind == NodeKind::action ? catalogue.action(node.name) : nullptr;
    if (!a) {
        for (const std::string& arg : node.args) add(arg);
        return shorter(out, 60);
    }
    std::vector<bool> told(node.args.size());
    for (const ReadArgs::Part& part : ScriptCatalogue::read_args(*a, node.args).parts) {
        if (part.place >= node.args.size()) continue;
        told[part.place] = true;
        if (part.arg && part.arg->type == ArgType::word) continue;
        if (part.place == 0 && a->forms[0].title.find("{}") != std::string::npos) continue; // stands in the title
        add(plain(part.arg, node.args[part.place]));
    }
    for (std::size_t i = 0; i < told.size(); ++i) {
        if (!told[i]) add(node.args[i]);
    }
    return shorter(out, 60);
}

void remove_and_join(Graph& graph, const std::vector<NodeId>& nodes) {
    std::unordered_set<NodeId> gone{nodes.begin(), nodes.end()};
    std::unordered_map<NodeId, const GraphNode*> known;
    for (const Graph::NodePtr& n : graph.nodes) known[n->id] = n.get();
    std::unordered_map<NodeId, GraphWire> first; // the wire that leaves pin 0
    for (const GraphWire& w : graph.wires) {
        if (w.pin == 0) first[w.from] = w;
    }
    std::vector<GraphWire> joined;
    for (const GraphWire& w : graph.wires) {
        if (gone.contains(w.from) || !gone.contains(w.to)) continue;
        GraphWire on = w;
        std::size_t steps = 0;
        while (gone.contains(on.to) && ++steps <= nodes.size() + 1) {
            const GraphNode* n = known[on.to];
            const auto next = first.find(on.to);
            if (!n || output_count(*n) != 1 || next == first.end()) {
                on.to = 0;
                break;
            }
            on.to = next->second.to, on.to_pin = next->second.to_pin;
        }
        if (on.to && !gone.contains(on.to) && on.to != on.from) joined.push_back(on);
    }
    std::erase_if(graph.nodes, [&](const Graph::NodePtr& n) { return gone.contains(n->id); });
    std::erase_if(graph.wires, [&](const GraphWire& w) { return gone.contains(w.from) || gone.contains(w.to); });
    graph.wires.insert(graph.wires.end(), joined.begin(), joined.end());
    // A function without its start is gone too.
    std::erase_if(graph.functions, [&](const GraphFunction& f) { return std::none_of(graph.nodes.begin(), graph.nodes.end(), [&](const Graph::NodePtr& n) { return n->kind == NodeKind::entry && iequals(n->name, f.name); }); });
}

std::string bad_name(const Graph& graph, std::string_view name) {
    if (name.empty()) return "Give it a name.";
    if (name.size() > 40) return "Use at most 40 letters.";
    for (const char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return "Use only letters, digits and _.";
    }
    if (graph.variable(name) || graph.function(name)) return "This name is taken.";
    return {};
}

Result<NodeId> make_function(Graph& graph, const std::vector<NodeId>& nodes, const std::string& name) {
    const auto refuse = [](std::string why, std::string hint) { return Error{ErrorCode::invalid_argument, std::move(why), {}, std::move(hint)}; };
    if (const std::string bad = bad_name(graph, name); !bad.empty()) return refuse("this is no good name for a function.", bad);
    const std::unordered_set<NodeId> chosen{nodes.begin(), nodes.end()};
    std::string outer;
    const GraphNode* start = nullptr;
    for (const NodeId id : nodes) {
        const GraphNode* n = graph.find(id);
        if (!n) return refuse("one of the nodes does not exist.", "");
        if (n->kind == NodeKind::event || n->kind == NodeKind::entry) return refuse("an event cannot be inside a function.", "Select only the nodes after it.");
        if (n->kind != NodeKind::comment && n->kind != NodeKind::frame) outer = n->function;
    }
    GraphWire in;
    std::vector<GraphWire> ways_in;
    std::set<std::pair<NodeId, int>> ways_out;
    for (const GraphWire& w : graph.wires) {
        if (!chosen.contains(w.from) && chosen.contains(w.to)) {
            if (in.to && (in.to != w.to || in.to_pin != w.to_pin)) return refuse("several of these nodes are reached from outside.", "Select nodes that begin at one place.");
            in = w;
            ways_in.push_back(w);
        }
        if (chosen.contains(w.from) && !chosen.contains(w.to)) ways_out.insert({w.to, w.to_pin});
    }
    if (ways_out.size() > 1) return refuse("these nodes go on in several ways.", "Select nodes that end at one place, or everything after them too.");
    bool open_end = false;
    std::vector<NodeId> first;
    for (const NodeId id : nodes) {
        const GraphNode& n = *graph.find(id);
        for (int pin = 0; pin < output_count(n); ++pin) open_end |= graph.next(id, pin) == 0;
        if (input_count(n) > 0 && std::none_of(graph.wires.begin(), graph.wires.end(), [&](const GraphWire& w) { return w.to == id; })) first.push_back(id);
    }
    if (open_end && !ways_out.empty()) return refuse("one way through these nodes ends here, and another goes on.", "Select everything that comes after them too.");
    if (!in.to && first.size() == 1) in.to = first[0];
    if (!in.to) return refuse("it is not clear where these nodes begin.", "Select nodes that begin at one place.");
    if (in.to_pin != 0) return refuse("a function cannot begin at this input.", "Select the node before it too.");
    start = graph.find(in.to);
    GraphNode call, entry;
    call.kind = NodeKind::call, call.name = name, call.function = outer, call.x = start->x, call.y = start->y, call.group = chosen.contains(start->group) ? 0 : start->group;
    entry.kind = NodeKind::entry, entry.name = name, entry.function = name, entry.x = start->x, entry.y = start->y - 80;
    std::erase_if(graph.wires, [&](const GraphWire& w) { return chosen.contains(w.from) != chosen.contains(w.to); });
    for (const NodeId id : nodes) graph.change(id)->function = name;
    const NodeId call_id = graph.add(std::move(call)), entry_id = graph.add(std::move(entry));
    graph.functions.push_back({name, "", {}});
    for (GraphWire w : ways_in) {
        w.to = call_id, w.to_pin = 0;
        graph.wires.push_back(w);
    }
    if (!ways_out.empty()) graph.wires.push_back({call_id, ways_out.begin()->first, 0, static_cast<std::uint8_t>(ways_out.begin()->second)});
    graph.wires.push_back({entry_id, in.to, 0, 0});
    return call_id;
}

std::string copy_nodes(const Graph& graph, const std::vector<NodeId>& nodes) {
    const std::unordered_set<NodeId> chosen{nodes.begin(), nodes.end()};
    Graph part;
    for (const Graph::NodePtr& n : graph.nodes) {
        if (!chosen.contains(n->id) || n->kind == NodeKind::entry) continue;
        GraphNode copy = *n;
        copy.origin.reset(); // a second one of the same event is better written fresh
        copy.lead.clear();
        copy.function.clear();
        copy.copy = 0;
        part.add(std::move(copy));
    }
    for (const GraphWire& w : graph.wires) {
        if (part.find(w.from) && part.find(w.to)) part.wires.push_back(w);
    }
    return std::string(clipboard_mark) + write_graph_file(part, "");
}

Result<std::vector<NodeId>> paste_nodes(Graph& graph, std::string_view text, float x, float y, const std::string& function) {
    if (!text.starts_with(clipboard_mark)) return Error{ErrorCode::invalid_argument, "the clipboard holds no script nodes.", {}, "Copy some nodes first."};
    const auto part = read_graph_file(text.substr(clipboard_mark.size()));
    if (!part) return part.error();
    std::unordered_map<NodeId, NodeId> fresh;
    float left = 1e9f, top = 1e9f;
    for (const Graph::NodePtr& n : part->graph.nodes) left = std::min(left, n->x), top = std::min(top, n->y);
    std::vector<NodeId> out;
    for (const Graph::NodePtr& n : part->graph.nodes) {
        if (!function.empty() && n->kind == NodeKind::event) continue;
        GraphNode copy = *n;
        copy.id = 0;
        copy.x += x - left, copy.y += y - top;
        copy.function = function;
        fresh[n->id] = graph.add(std::move(copy));
        out.push_back(fresh[n->id]);
    }
    for (const NodeId id : out) if (const NodeId old = graph.find(id)->group) graph.change(id)->group = fresh.contains(old) ? fresh[old] : 0;
    for (GraphWire w : part->graph.wires) {
        if (!fresh.contains(w.from) || !fresh.contains(w.to)) continue;
        w.from = fresh[w.from], w.to = fresh[w.to];
        graph.wires.push_back(w);
    }
    return out;
}

} // namespace spline
