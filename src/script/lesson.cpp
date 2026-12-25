#include "script/lesson.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "script/node_list.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <map>
#include <set>

using json = nlohmann::json;

namespace spline {

namespace {

using Words = std::vector<std::string>;
using Do = LessonState::Do;

std::optional<double> as_number(std::string_view text) {
    double value = 0;
    const auto end = std::from_chars(text.data(), text.data() + text.size(), value);
    return end.ec == std::errc() && end.ptr == text.data() + text.size() && !text.empty() ? std::optional(value) : std::nullopt;
}

bool same(std::string_view a, std::string_view b) {
    const auto x = as_number(a), y = as_number(b);
    return iequals(a, b) || (x && y && *x == *y);
}

// The words "wait 1000" as a node. The first one says what kind it is, unless it is an action.
GraphNode read_node(const std::string& line, const ScriptCatalogue& catalogue) {
    Words words = split_script_words(line);
    GraphNode node;
    const auto take = [&] {
        if (words.empty()) throw Error{ErrorCode::corrupt, "A step of a lesson is not complete.", line, ""};
        std::string first = words[0];
        words.erase(words.begin());
        return first;
    };
    const std::string first = take();
    if (first == "comment" || first == "frame") {
        node.kind = first == "frame" ? NodeKind::frame : NodeKind::comment;
        node.name = first, node.text = words.empty() ? "" : words[0];
        node.w = 280, node.h = first == "frame" ? 200.0f : 80.0f;
        return node;
    }
    node.kind = first == "when" || first == "map" ? NodeKind::event : first == "flow" ? NodeKind::flow : first == "call" ? NodeKind::call : NodeKind::action;
    if (first == "when") node.block = take();
    if (first == "map") node.block = map_event_block;
    node.name = node.kind == NodeKind::action ? first : take();
    node.args = words;
    const bool known = first == "map" ? map_event(node.name) != nullptr : first == "when" ? catalogue.event(node.name) != nullptr : first == "flow" ? flow_node(node.name) != nullptr : first == "call" || catalogue.action(node.name) != nullptr;
    if (!known) throw Error{ErrorCode::corrupt, "A lesson uses a node that does not exist.", line, ""};
    return node;
}

NodeId after_bends(const Graph& graph, NodeId from, int pin) {
    NodeId at = graph.next(from, pin);
    for (int i = 0; i < 64; ++i) {
        const GraphNode* node = graph.find(at);
        if (!node || node->kind != NodeKind::reroute) break;
        at = graph.next(at);
    }
    return at;
}

// Where a wire ends, with the pin.
std::pair<NodeId, int> end_of(const Graph& graph, NodeId from, int pin) {
    for (int i = 0; i < 64; ++i) {
        const auto w = std::find_if(graph.wires.begin(), graph.wires.end(), [&](const GraphWire& x) { return x.from == from && x.pin == pin; });
        if (w == graph.wires.end()) return {0, 0};
        const GraphNode* node = graph.find(w->to);
        if (!node || node->kind != NodeKind::reroute) return {w->to, w->to_pin};
        from = w->to, pin = 0;
    }
    return {0, 0};
}

bool is_note(const GraphNode& node) { return node.kind == NodeKind::comment || node.kind == NodeKind::frame; }
bool stands_alone(const GraphNode& node) { return node.kind == NodeKind::event || is_note(node); }
bool same_node(const GraphNode& a, const GraphNode& b) { return a.kind == b.kind && (is_note(a) || iequals(a.name, b.name)); }

struct Difference {
    int arg = -1;
    std::string name, value, now;
    bool option = false, key = false, form = false;
    const ScriptArg* what = nullptr;
};

// The first setting that is not as the lesson wants it.
std::optional<Difference> difference(const GraphNode& want, const GraphNode& has, const Graph& graph, const ScriptCatalogue& catalogue) {
    const auto now = [&](std::size_t i) { return i < has.args.size() ? has.args[i] : std::string(); };
    // Any text is good where the player only reads it.
    const auto fits = [&](const ScriptArg* arg, std::size_t i) { return arg && (arg->type == ArgType::message || arg->type == ArgType::rest) ? !now(i).empty() : same(now(i), want.args[i]); };
    const ActionInfo* action = want.kind == NodeKind::action ? catalogue.action(want.name) : nullptr;
    if (action && action->keys) {
        for (std::size_t i = 0; i + 1 < want.args.size(); i += 2) {
            std::size_t at = 0;
            while (at < has.args.size() && !iequals(has.args[at], want.args[i])) at += 2;
            if (at >= has.args.size() || !same(now(at + 1), want.args[i + 1])) return Difference{static_cast<int>(std::min(at, has.args.size()) + 1), want.args[i], want.args[i + 1], now(at + 1), false, at >= has.args.size(), false};
        }
        return std::nullopt;
    }
    if (action) {
        const std::size_t form = action->form_of(want.args);
        if (form != action->form_of(has.args)) return Difference{0, "What", node_title(want, catalogue), {}, false, false, true};
        const ReadArgs read = ScriptCatalogue::read_args(*action, want.args);
        for (const ReadArgs::Part& p : read.parts) {
            if (p.place >= want.args.size() || (p.arg && p.arg->type == ArgType::word)) continue;
            if (!fits(p.arg, p.place)) return Difference{static_cast<int>(p.place), p.option && !p.arg ? p.option->text : p.arg ? p.arg->name : want.args[p.place], want.args[p.place], now(p.place), p.option && !p.arg, false, false, p.arg};
        }
        return std::nullopt;
    }
    const EventInfo* event = want.kind == NodeKind::event ? catalogue.event(want.name) : nullptr;
    const FlowNode* flow = node_info(want);
    const GraphFunction* function = want.kind == NodeKind::call ? graph.function(want.name) : nullptr;
    for (std::size_t i = 0; i < want.args.size(); ++i) {
        const ScriptArg* arg = event && event->has_param ? &event->param : nullptr;
        if (flow && !flow->settings.empty()) arg = &flow->settings[want.name == "check" && i > 0 ? 1 + (i - 1) % 3 : std::min(i, flow->settings.size() - 1)];
        const std::string name = arg ? arg->name : function && i < function->params.size() ? function->params[i] : "setting";
        if (want.kind == NodeKind::call ? now(i).empty() : !fits(arg, i)) return Difference{static_cast<int>(i), name, want.args[i], now(i), false, false, false, arg};
    }
    return std::nullopt;
}

} // namespace

std::string lesson_key(const GraphNode& node, const ScriptCatalogue& catalogue) {
    std::string key = ascii_lower(node.name);
    if (node.kind == NodeKind::event) {
        // Names that the game itself sends have a title of their own.
        for (const GameTrigger& t : catalogue.game_triggers()) {
            if (key == "trigger" && !node.args.empty() && iequals(t.name, node.args[0])) return "trigger " + ascii_lower(t.name);
        }
        const EventInfo* event = catalogue.event(node.name);
        return event && event->never ? "event " + key : key;
    }
    const ActionInfo* action = node.kind == NodeKind::action ? catalogue.action(node.name) : nullptr;
    if (!action || action->keys || action->forms.size() < 2) return key;
    for (const ScriptArg& a : action->forms[action->form_of(node.args)].args) {
        if (a.type == ArgType::word) return key + " " + ascii_lower(a.words.at(0));
    }
    return key;
}

Result<Lessons> Lessons::load(const std::filesystem::path& folder, const ScriptCatalogue& catalogue) {
    const auto text = read_file(folder / "lessons.json", 4 << 20);
    if (!text) return text.error();
    return parse(*text, catalogue);
}

Result<Lessons> Lessons::parse(std::string_view text, const ScriptCatalogue& catalogue) {
    Lessons out;
    std::string at = "lessons.json";
    try {
        const json in = json::parse(text);
        const auto number = [](const std::string& word) {
            const auto value = as_number(word);
            if (!value || *value < 0 || *value > 64) throw Error{ErrorCode::corrupt, "A lesson has a bad number.", word, ""};
            return static_cast<int>(*value);
        };
        for (const json& chapter : in.at("chapters")) {
            out.chapters_.push_back(chapter.at("title").get<std::string>());
            for (const json& l : chapter.at("lessons")) {
                Lesson lesson;
                lesson.id = l.at("id").get<std::string>();
                at = "lesson " + lesson.id;
                lesson.chapter = out.chapters_.back();
                lesson.title = l.at("title").get<std::string>();
                lesson.goal = l.at("goal").get<std::string>();
                lesson.see = l.at("see").get<std::string>();
                lesson.tip = l.value("tip", "");
                lesson.node = l.value("node", "");
                lesson.function = l.value("function", "");
                lesson.expect = l.at("expect").get<Words>();
                for (const json& s : l.at("steps")) {
                    LessonStep step;
                    std::string line = s.at(0).get<std::string>();
                    step.why = s.at(1).get<std::string>();
                    const int index = static_cast<int>(lesson.steps.size());
                    step.after = index - 1;
                    // "2:1 wait 1000" hangs on the second output of the second step.
                    if (const std::size_t colon = line.find(':'), space = line.find(' '); colon < space && line[0] >= '0' && line[0] <= '9') {
                        step.after = number(line.substr(0, colon)) - 1;
                        step.pin = number(line.substr(colon + 1, space - colon - 1));
                        line.erase(0, space + 1);
                    }
                    const Words words = split_script_words(line);
                    if (!words.empty() && words[0] == "number") {
                        step.kind = LessonStep::Kind::number;
                        step.after = -1;
                        step.number = {words.at(1), words.size() > 2 ? words[2] : "", words.size() > 3 ? std::atoi(words[3].c_str()) : 0, ""};
                    } else if (!words.empty() && words[0] == "wire") {
                        step.kind = LessonStep::Kind::wire;
                        const std::size_t colon = words.at(1).find(':');
                        if (colon == std::string::npos) throw Error{ErrorCode::corrupt, "A wire needs the step and its input.", line, ""};
                        step.to = number(words[1].substr(0, colon)) - 1, step.to_pin = number(words[1].substr(colon + 1));
                    } else {
                        step.node = read_node(line, catalogue);
                        if (stands_alone(step.node)) step.after = -1;
                    }
                    if (step.after >= index || step.to >= index || (step.kind == LessonStep::Kind::node && !stands_alone(step.node) && (step.after < 0 || lesson.steps[static_cast<std::size_t>(step.after)].kind != LessonStep::Kind::node)))
                        throw Error{ErrorCode::corrupt, "A step hangs on nothing.", line, ""};
                    lesson.steps.push_back(std::move(step));
                }
                for (const json& t : l.at("try")) {
                    SimEvent e;
                    e.time = static_cast<int>(t.at(0).get<double>() * 1000);
                    e.block = t.at(1).get<std::string>();
                    e.event = t.at(2).is_number() ? std::to_string(t[2].get<int>()) : t[2].get<std::string>();
                    if (t.size() > 3) e.param = t[3].get<std::string>();
                    lesson.tries.push_back(std::move(e));
                }
                if (out.find(lesson.id)) throw Error{ErrorCode::corrupt, "Two lessons have the same id.", lesson.id, ""};
                out.all_.push_back(std::move(lesson));
            }
        }
    } catch (const Error& e) {
        return Error{e.code, "The lessons are damaged at " + at + ": " + e.message, e.where, "Install the editor again."};
    } catch (const std::exception& e) {
        return Error{ErrorCode::corrupt, "The lessons are damaged at " + at + ".", e.what(), "Install the editor again."};
    }
    return out;
}

const Lesson* Lessons::find(std::string_view id) const {
    const auto it = std::find_if(all_.begin(), all_.end(), [&](const Lesson& l) { return l.id == id; });
    return it == all_.end() ? nullptr : &*it;
}

const Lesson* Lessons::about(const GraphNode& node, const ScriptCatalogue& catalogue) const {
    std::string key = lesson_key(node, catalogue);
    if (node.kind == NodeKind::call) key = "call";
    auto it = std::find_if(all_.begin(), all_.end(), [&](const Lesson& l) { return !l.node.empty() && l.node == key; });
    return it == all_.end() ? nullptr : &*it;
}

LessonState look_at(const Lesson& lesson, const Graph& graph, const ScriptCatalogue& catalogue) {
    LessonState out;
    const std::size_t count = lesson.steps.size();
    out.made.assign(count, 0);
    std::set<NodeId> used;
    // Which events belong to which step. The ones that fit best go first.
    for (int pass = 0; pass < 3; ++pass) {
        for (std::size_t i = 0; i < count; ++i) {
            const LessonStep& s = lesson.steps[i];
            if (out.made[i] || s.kind != LessonStep::Kind::node || s.node.kind != NodeKind::event) continue;
            for (const Graph::NodePtr& n : graph.nodes) {
                if (!same_node(*n, s.node) || !n->function.empty() || used.contains(n->id)) continue;
                const bool whose = map_event(s.node.name) || iequals(n->block, s.node.block), settings = !difference(s.node, *n, graph, catalogue);
                if ((pass < 2 && !whose) || (pass < 1 && !settings)) continue;
                out.made[i] = n->id;
                used.insert(n->id);
                break;
            }
        }
    }
    const auto quoted = [](const std::string& text) { return "\"" + text + "\""; };
    const auto stop = [&](Do what, std::size_t step, std::string text) {
        out.what = what, out.step = step, out.text = std::move(text);
        return out;
    };
    for (std::size_t i = 0; i < count; ++i) {
        const LessonStep& s = lesson.steps[i];
        if (s.kind == LessonStep::Kind::number) {
            const GraphVariable* v = graph.variable(s.number.name);
            out.value = s.number.name;
            const std::string owner = s.number.owner.empty() ? "shared by all scripts" : "only " + s.number.owner;
            if (!v) return stop(Do::number, i, "Press New number on the left. Write " + s.number.name + ", choose " + quoted(owner) + ", and press OK.");
            if (!iequals(v->owner, s.number.owner)) return stop(Do::number, i, "Open the number " + s.number.name + " on the left, and choose " + quoted(owner) + ".");
            continue;
        }
        const NodeId before = s.after >= 0 ? out.made[static_cast<std::size_t>(s.after)] : 0;
        const GraphNode* from = graph.find(before);
        const std::string from_title = from ? node_title(*from, catalogue) : "";
        const std::string pin_name = from ? output_name(*from, s.pin) : "";
        const std::string dot = from && output_count(*from) > 1 ? "the round dot " + quoted(pin_name) + " below " : "the round dot below ";
        if (s.kind == LessonStep::Kind::wire) {
            const NodeId to = out.made[static_cast<std::size_t>(s.to)];
            const GraphNode* target = graph.find(to);
            if (end_of(graph, before, s.pin) != std::pair(to, s.to_pin) && target) {
                out.node = before, out.pin = s.pin, out.target = to, out.arg = s.to_pin;
                return stop(Do::connect, i, "Drag from " + dot + quoted(from_title) + " to the dot " + quoted(input_name(*target, s.to_pin)) + " on top of " + quoted(node_title(*target, catalogue)) + ".");
            }
            continue;
        }
        const std::string title = node_title(s.node, catalogue);
        const bool event = s.node.kind == NodeKind::event;
        if (is_note(s.node)) {
            for (const Graph::NodePtr& n : graph.nodes) {
                if (same_node(*n, s.node)) out.made[i] = n->id;
            }
            const char* name = s.node.kind == NodeKind::frame ? "Frame" : "Note";
            out.value = name;
            if (!out.made[i]) return stop(Do::event, i, "Press Add above the canvas, and choose " + quoted(name) + ". Then write its text on the right.");
            continue;
        }
        out.value = title;
        if (!event) {
            NodeId at = after_bends(graph, before, s.pin);
            out.node = before, out.pin = s.pin;
            const GraphNode* has = graph.find(at);
            if (!has) {
                // It may stand somewhere else already.
                for (const Graph::NodePtr& n : graph.nodes) {
                    if (!same_node(*n, s.node) || !n->function.empty() || std::any_of(graph.wires.begin(), graph.wires.end(), [&](const GraphWire& w) { return w.to == n->id; })) continue;
                    out.target = n->id, out.arg = 0;
                    return stop(Do::connect, i, quoted(title) + " is there, but nothing leads to it. Drag from " + dot + quoted(from_title) + " to the dot on top of it.");
                }
                return stop(Do::node, i, "Click " + dot + quoted(from_title) + ". Then choose " + quoted(title) + ".");
            }
            if (!same_node(*has, s.node)) {
                out.node = at;
                return stop(Do::other, i, quoted(node_title(*has, catalogue)) + " stands where " + quoted(title) + " belongs. Click it, and press Delete on the keyboard.");
            }
            out.made[i] = at;
        } else if (!out.made[i]) {
            return stop(Do::event, i, "Press Add event on the left, below Scripts. Then choose " + quoted(title) + ".");
        }
        const NodeId id = out.made[i];
        const GraphNode& node = *graph.find(id);
        out.node = id;
        if (event && !map_event(s.node.name) && !iequals(node.block, s.node.block)) {
            out.value = s.node.block, out.setting = "Whose";
            return stop(Do::whose, i, "Click " + quoted(title) + ". On the right, set Whose to " + s.node.block + ".");
        }
        if (const auto d = difference(s.node, node, graph, catalogue)) {
            out.arg = d->arg, out.setting = d->name, out.value = d->value, out.option = d->option;
            const std::string name = quoted(node_title(node, catalogue));
            std::string value = value_words(d->what, d->value);
            if (value.starts_with("$")) value.erase(0, 1);
            if (d->key) return stop(Do::setting, i, "Click " + name + ". On the right, press Add key. Write " + d->name + " on the left side and " + d->value + " on the right side.");
            if (d->option) return stop(Do::setting, i, "Click " + name + ". On the right, tick " + quoted(d->name) + ".");
            return stop(Do::setting, i, "Click " + name + ". On the right, set " + quoted(d->name) + " to " + value + ".");
        }
    }
    out.node = 0;
    for (const NodeId id : out.made) {
        if (!out.node) out.node = id;
    }
    out.value.clear();
    return stop(Do::tryout, count, "Everything is in place. Press Try it, and see what your script does.");
}

Result<NodeId> do_step(const Lesson& lesson, const LessonState& state, Graph& graph) {
    if (state.step >= lesson.steps.size()) return state.node;
    const LessonStep& s = lesson.steps[state.step];
    const auto add = [&](float x, float y) {
        GraphNode node = s.node;
        node.x = x, node.y = y;
        return graph.add(std::move(node));
    };
    switch (state.what) {
    case Do::number:
        for (GraphVariable& v : graph.variables) {
            if (iequals(v.name, s.number.name)) {
                v.owner = s.number.owner;
                return NodeId{0};
            }
        }
        graph.variables.push_back(s.number);
        return NodeId{0};
    case Do::event: {
        float right = 0;
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->function.empty()) right = std::max(right, n->x + node_size(*n).w + 60);
        }
        return add(right, 0);
    }
    case Do::whose: graph.change(state.node)->block = s.node.block, graph.change(state.node)->copy = 0; return state.node;
    case Do::other: graph.remove(state.node); return NodeId{0};
    case Do::node: {
        const GraphNode* before = graph.find(state.node);
        if (!before) break;
        const NodeId id = add(before->x + static_cast<float>(state.pin) * 300, before->y + node_size(*before).h + 34);
        if (auto c = graph.connect({state.node, id, static_cast<std::uint8_t>(state.pin), 0}); !c) return c.error();
        return id;
    }
    case Do::setting: graph.change(state.node)->args = s.node.args; return state.node;
    case Do::connect:
        if (auto c = graph.connect({state.node, state.target, static_cast<std::uint8_t>(state.pin), static_cast<std::uint8_t>(state.arg)}); !c) return c.error();
        return state.target;
    case Do::tryout: return state.node;
    }
    return Error{ErrorCode::invalid_argument, "This step cannot be done now.", lesson.title, "Start the lesson again."};
}

Graph lesson_start(const Lesson& lesson) {
    Graph graph;
    if (lesson.function.empty()) return graph;
    graph.functions.push_back({lesson.function, "Shows a message and plays a sound", {"text"}});
    GraphNode entry, say;
    entry.kind = NodeKind::entry, entry.name = lesson.function, entry.function = lesson.function;
    say.name = "wm_announce", say.args = {"$text"}, say.function = lesson.function, say.y = 80;
    const NodeId a = graph.add(std::move(entry)), b = graph.add(std::move(say));
    static_cast<void>(graph.connect({a, b, 0, 0}));
    return graph;
}

Result<Graph> lesson_end(const Lesson& lesson, const ScriptCatalogue& catalogue) {
    Graph graph = lesson_start(lesson);
    for (std::size_t i = 0; i <= lesson.steps.size() * 3; ++i) {
        const LessonState state = look_at(lesson, graph, catalogue);
        if (state.what == Do::tryout) {
            arrange(graph);
            return graph;
        }
        if (auto done = do_step(lesson, state, graph); !done) return done.error();
    }
    return Error{ErrorCode::internal, "The lesson \"" + lesson.title + "\" never ends.", look_at(lesson, graph, catalogue).text, ""};
}

std::vector<SimEvent> lesson_events(const Lesson& lesson, const LessonState& state) {
    std::vector<SimEvent> out = lesson.tries;
    for (SimEvent& e : out) {
        const auto step = as_number(e.event);
        if (e.block != "map" || !step || *step < 1 || *step > static_cast<double>(state.made.size())) continue;
        e.block = holder_name(state.made[static_cast<std::size_t>(*step) - 1]), e.event = "trigger", e.param = holder_trigger;
    }
    return out;
}

NodeId add_graph(Graph& to, const Graph& part) {
    for (const GraphVariable& v : part.variables) {
        if (!to.variable(v.name)) to.variables.push_back(v);
    }
    std::set<std::string> known; // functions that are there already stay as they are
    for (const GraphFunction& f : part.functions) {
        if (to.function(f.name)) known.insert(ascii_lower(f.name));
        else to.functions.push_back(f);
    }
    float bottom = 0;
    for (const Graph::NodePtr& n : to.nodes) {
        if (n->function.empty()) bottom = std::max(bottom, n->y + node_size(*n).h + 90);
    }
    std::map<NodeId, NodeId> made;
    NodeId first = 0;
    for (const Graph::NodePtr& n : part.nodes) {
        if (known.contains(ascii_lower(n->function))) continue;
        GraphNode copy = *n;
        copy.id = 0, copy.copy = 0;
        copy.origin.reset();
        if (copy.function.empty()) copy.y += bottom;
        const bool event = copy.kind == NodeKind::event;
        const NodeId id = to.add(std::move(copy));
        made[n->id] = id;
        if (event && !first) first = id;
    }
    for (const GraphWire& w : part.wires) {
        if (made.contains(w.from) && made.contains(w.to)) static_cast<void>(to.connect({made[w.from], made[w.to], w.pin, w.to_pin}));
    }
    return first;
}

std::string step_words(const SimStep& s, const Graph& graph, const CompiledGraph& compiled, const ScriptCatalogue& catalogue) {
    const NodeId id = compiled.node_at(s.place);
    const GraphNode* node = id ? graph.find(id) : nullptr;
    switch (s.kind) {
    case SimStep::Kind::event: return node && node->kind == NodeKind::event ? node_title(*node, catalogue) + (map_event(node->name) ? "" : ": " + node->block) + (node->args.empty() || map_event(node->name) ? "" : " (" + node->args[0] + ")") : "";
    case SimStep::Kind::action: {
        if (!node || node->kind == NodeKind::event) return {};
        const std::string detail = node_summary(*node, catalogue);
        return "    " + node_title(*node, catalogue) + (detail.empty() ? "" : ":  " + detail);
    }
    case SimStep::Kind::note:
    case SimStep::Kind::error: return "    " + s.text;
    case SimStep::Kind::discarded: return node && node->kind == NodeKind::action && graph.next(id) ? "    The rest of what ran before is skipped." : "";
    default: return {};
    }
}

bool lesson_worked(const Lesson& lesson, const SimResult& result) {
    std::size_t next = 0;
    for (const SimStep& s : result.steps) {
        if (s.kind == SimStep::Kind::error) return false;
        while (next < lesson.expect.size() && s.text.find(lesson.expect[next]) != std::string::npos) {
            ++next;
            break;
        }
    }
    return next == lesson.expect.size();
}

} // namespace spline
