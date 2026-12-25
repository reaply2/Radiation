#include "script/names.h"

#include "core/platform.h"
#include "script/node_list.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace spline {
namespace {

Error wrong(std::string message, std::string hint) { return Error{ErrorCode::invalid_argument, std::move(message), "", std::move(hint)}; }

bool names_a_thing(ArgType type) {
    return type == ArgType::entity || type == ArgType::marker || type == ArgType::scriptname || type == ArgType::spline || type == ArgType::goal || type == ArgType::spawnarea;
}

// Whether the value of this key is the name of a thing, or leads to one.
bool holds_name(const Entity& e, std::string_view key) {
    if (iequals(key, "targetname") || iequals(key, "scriptname")) return true;
    // Use_Target_Scripttrigger in g_target.c: target is the name of a trigger there, and ainame the script.
    if (iequals(e.classname(), "target_script_trigger")) return iequals(key, "ainame");
    if (iequals(e.classname(), "team_WOLF_objective") && iequals(key, "description")) return true;
    return is_link_key(key);
}

// Calls it with every place in a node that holds the name of a thing.
template <class Call> void each_name(GraphNode& n, const ScriptCatalogue& catalogue, const Call& call) {
    if (n.kind == NodeKind::event && !map_event(n.name)) call(n.block);
    const std::vector<ScriptArg>* settings = nullptr;
    if (n.kind == NodeKind::flow) {
        if (const FlowNode* f = flow_node(n.name)) settings = &f->settings;
    } else if (n.kind == NodeKind::event) {
        if (const FlowNode* f = map_event(n.name)) settings = &f->settings;
    } else if (n.kind == NodeKind::action) {
        const ActionInfo* info = catalogue.action(n.name);
        if (!info) return;
        if (info->keys) {
            for (std::size_t i = 0; i + 1 < n.args.size(); i += 2) {
                if (iequals(n.args[i], "targetname") || iequals(n.args[i], "scriptname") || is_link_key(n.args[i])) call(n.args[i + 1]);
            }
            return;
        }
        for (const ReadArgs::Part& p : ScriptCatalogue::read_args(*info, n.args).parts) {
            if (p.arg && names_a_thing(p.arg->type) && p.place < n.args.size()) call(n.args[p.place]);
        }
        return;
    }
    if (!settings) return;
    for (std::size_t i = 0; i < settings->size() && i < n.args.size(); ++i) if (names_a_thing((*settings)[i].type)) call(n.args[i]);
}

} // namespace

std::vector<FoundNode> find_nodes(const Graph& graph, const ScriptCatalogue& catalogue, std::string_view text, std::size_t most) {
    std::vector<std::string> words;
    std::string word;
    for (const char c : ascii_lower(text) + " ") {
        if (c != ' ') word += c;
        else if (!word.empty()) words.push_back(std::exchange(word, {}));
    }
    std::vector<FoundNode> out;
    if (words.empty()) return out;
    for (const Graph::NodePtr& n : graph.nodes) {
        FoundNode found{n->id, n->kind == NodeKind::frame ? "Group" : n->kind == NodeKind::comment ? "Note" : node_title(*n, catalogue), n->kind == NodeKind::comment || n->kind == NodeKind::frame ? n->text : node_summary(*n, catalogue)};
        std::string all = found.title + " " + found.detail + " " + n->name + " " + n->block + " " + n->text + " " + n->side_comment + " " + n->function;
        for (const std::string& a : n->args) all += " " + a;
        for (const std::string& c : n->comments) all += " " + c;
        all = ascii_lower(all);
        if (!std::all_of(words.begin(), words.end(), [&](const std::string& w) { return all.find(w) != std::string::npos; })) continue;
        if (n->kind == NodeKind::event && !n->block.empty()) found.detail = n->block + (found.detail.empty() ? "" : "  " + found.detail);
        std::replace(found.detail.begin(), found.detail.end(), '\n', ' ');
        out.push_back(std::move(found));
        if (out.size() >= most) break;
    }
    return out;
}

NameUses count_name(const MapContent& map, const Graph& graph, const ScriptCatalogue& catalogue, std::string_view name) {
    NameUses out;
    if (name.empty()) return out;
    for (const Entity& e : map.entities) {
        for (const auto& kv : e.keys) {
            if (!iequals(kv.value, name) || !holds_name(e, kv.key)) continue;
            ++out.map;
            out.named |= iequals(kv.key, "targetname") || iequals(kv.key, "scriptname") || iequals(kv.key, "description");
        }
    }
    for (const Graph::NodePtr& n : graph.nodes) {
        GraphNode copy = *n;
        each_name(copy, catalogue, [&](const std::string& v) { out.script += iequals(v, name); });
    }
    for (const GraphVariable& v : graph.variables) out.script += iequals(v.owner, name);
    return out;
}

std::string bad_new_name(const MapContent& map, const Graph& graph, const ScriptCatalogue& catalogue, std::string_view from, std::string_view to) {
    if (from.empty()) return "Say which name should change.";
    // The game itself looks for these: G_Script_ScriptEvent with level.gameManager, and `self` in g_script_actions.c.
    for (const char* fixed : {"game_manager", "self", "player", "global", "activator"}) {
        if (iequals(from, fixed)) return "The game itself looks for the name " + std::string(from) + ", so it has to stay.";
        if (iequals(to, fixed)) return "The game uses the name " + std::string(to) + " for something else.";
    }
    if (!count_name(map, graph, catalogue, from).any()) return "Nothing has the name " + std::string(from) + ".";
    if (to.empty()) return "Write the new name.";
    if (to == from) return "This is the old name.";
    if (to.size() > 63) return "The name is too long. The game takes up to 63 letters.";
    bool shown = false, inner = false; // to players, or only in the map
    for (const Entity& e : map.entities) {
        for (const auto& kv : e.keys) if (iequals(kv.value, from) && holds_name(e, kv.key)) (iequals(kv.key, "description") ? shown : inner) = true;
    }
    for (const char c : to) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\' || c == '{' || c == '}' || u < 32) return "The name cannot hold quotes, brackets or a backslash.";
        if ((inner || !shown) && (u <= 32 || u > 126)) return "Use only letters, digits and _ in the name, without spaces.";
    }
    if (to.find("//") != std::string_view::npos || to.find("/*") != std::string_view::npos || to.front() == '$') return "Use only letters, digits and _ in the name.";
    if (!iequals(from, to) && count_name(map, graph, catalogue, to).any()) return "The name " + std::string(to) + " is used already. Two things would become one for the script.";
    return {};
}

Result<NameUses> rename_everywhere(const MapDocument& document, MapEdit& edit, Graph& graph, const ScriptCatalogue& catalogue, const std::string& from, const std::string& to) {
    if (const std::string bad = bad_new_name(document.content(), graph, catalogue, from, to); !bad.empty()) return wrong(bad, "Choose another name.");
    NameUses out;
    // First what to change, because each change moves things in memory.
    std::vector<std::pair<ObjectId, std::string>> places;
    for (const Entity& e : document.content().entities) {
        for (const auto& kv : e.keys) if (iequals(kv.value, from) && holds_name(e, kv.key)) places.emplace_back(e.id, kv.key);
    }
    for (const auto& [id, key] : places) if (auto s = edit.set_key(id, key, to); !s) return s.error();
    out.map = places.size();
    std::vector<NodeId> nodes;
    for (const Graph::NodePtr& n : graph.nodes) {
        GraphNode copy = *n;
        bool here = false;
        each_name(copy, catalogue, [&](const std::string& v) { here |= iequals(v, from); });
        if (here) nodes.push_back(n->id);
    }
    for (const NodeId id : nodes) each_name(*graph.change(id), catalogue, [&](std::string& v) { if (iequals(v, from)) v = to, ++out.script; });
    for (GraphVariable& v : graph.variables) if (iequals(v.owner, from)) v.owner = to, ++out.script;
    return out;
}

// ---- Ready-made scripts

const std::vector<ScriptRecipe>& script_recipes() {
    static const std::vector<ScriptRecipe> recipes = [] {
        const auto ask = [](const char* name, ArgType type, const char* text, const char* preset = "", std::vector<std::string> words = {}) {
            ScriptArg a;
            a.name = name, a.type = type, a.text = text, a.preset = preset, a.words = std::move(words);
            return a;
        };
        const auto who = [&](const char* name, const char* preset) { return ask(name, ArgType::choice, "Whose players", preset, {"everybody", "axis", "allies"}); };
        return std::vector<ScriptRecipe>{
            {"alarm", "Alarm when somebody comes near", "A siren that everybody hears and a message, at most once in half a minute.",
             {ask("Place", ArgType::entity, "The thing that is guarded"), ask("Distance", ArgType::integer, "From its middle to each side", "256"), who("Who sets it off", "allies"), ask("Sound", ArgType::sound, "The siren", "sound/world/alarm_01.wav"), ask("Message", ArgType::message, "What everybody reads", "Intruders in the base!")}},
            {"lift", "Lift with two buttons", "One button sends it up, the other one brings it down. It goes on correctly when both are pressed at once.",
             {ask("Lift", ArgType::scriptname, "The thing that moves, a script_mover"), ask("Stop below", ArgType::marker, "A path_corner at the lower stop"), ask("Stop above", ArgType::marker, "A path_corner at the upper stop"), ask("Button for up", ArgType::entity, "A button or an area"), ask("Button for down", ArgType::entity, "A button or an area"), ask("Speed", ArgType::number, "Units per second", "100")}},
            {"countdown", "Open after a countdown", "Somebody uses a button, everybody reads how many seconds are left, and then it opens. Works once in a round.",
             {ask("Button", ArgType::entity, "A button or an area"), ask("What opens", ArgType::entity, "A door, a light or anything else that can be used"), ask("Seconds", ArgType::integer, "How long it takes", "10"), ask("Message", ArgType::message, "# becomes the seconds that are left", "The gate opens in # seconds")}},
            {"both", "Two switches for one thing", "It opens once both switches were used, in any order.",
             {ask("First switch", ArgType::entity, "A button or an area"), ask("Second switch", ArgType::entity, "A button or an area"), ask("What opens", ArgType::entity, "A door, a light or anything else that can be used"), ask("Message", ArgType::message, "What everybody reads then", "The gate is open!")}},
            {"ambush", "Ambush after something breaks", "A moment after a wall is gone or an item is taken, there is an explosion somewhere else and a message.",
             {ask("What begins it", ArgType::entity, "A wall that breaks, an item or a button"), ask("Seconds", ArgType::integer, "How long until it happens", "3"), ask("Explosion at", ArgType::entity, "Any thing with a name"), ask("Message", ArgType::message, "What everybody reads", "It is an ambush!")}},
            {"shells", "Shells that hit by chance", "Again and again an explosion at one of three places. It hurts players who stand there.",
             {ask("First place", ArgType::entity, "Any thing with a name"), ask("Second place", ArgType::entity, "Any thing with a name"), ask("Third place", ArgType::entity, "Any thing with a name"), ask("Seconds", ArgType::integer, "Between two shells", "20"), ask("Damage", ArgType::integer, "In the middle, and also how far it reaches", "100")}},
            {"gas", "Gas for some seconds", "A button fills a room with gas. It hurts everybody inside, and then it goes away.",
             {ask("Button", ArgType::entity, "A button or an area"), ask("Middle of the gas", ArgType::entity, "Any thing with a name"), ask("Size", ArgType::integer, "From the middle to each side", "192"), ask("Seconds", ArgType::integer, "How long it stays", "10")}},
            {"later", "Something opens later in the round", "After some minutes a door or a light is used, and everybody reads about it.",
             {ask("Seconds", ArgType::integer, "After the start of the round", "300"), ask("What opens", ArgType::entity, "A door, a light or anything else that can be used"), ask("Message", ArgType::message, "What everybody reads", "The back gate is open now!")}},
            {"win_both", "Win when two things are gone", "The team wins once both are destroyed or taken, in any order.",
             {ask("First thing", ArgType::entity, "A wall that breaks, or an item"), ask("Second thing", ArgType::entity, "A wall that breaks, or an item"), ask("Winner", ArgType::choice, "The team that wins", "allies", {"allies", "axis"}), ask("Message after the first", ArgType::message, "What everybody reads", "One is gone, one is left!")}},
        };
    }();
    return recipes;
}

std::string recipe_problem(const ScriptRecipe& recipe, const std::vector<std::string>& answers) {
    for (std::size_t i = 0; i < recipe.asks.size(); ++i) {
        const ScriptArg& ask = recipe.asks[i];
        const std::string value = i < answers.size() ? answers[i] : "";
        if (value.empty()) return "Say what goes into " + ask.name + ".";
        int number = 0;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
        if ((ask.type == ArgType::integer || ask.type == ArgType::number) && (error != std::errc() || end != value.data() + value.size() || number < 1 || number > 3600)) return ask.name + " needs a number from 1 to 3600.";
        if (ask.type == ArgType::choice && std::find(ask.words.begin(), ask.words.end(), value) == ask.words.end()) return "Choose one for " + ask.name + ".";
        if (value.find('"') != std::string::npos) return ask.name + " cannot hold quotes.";
    }
    for (std::size_t i = 0; i < recipe.asks.size(); ++i) {
        for (std::size_t j = i + 1; j < recipe.asks.size(); ++j) {
            const bool same_kind = recipe.asks[i].type == recipe.asks[j].type && (recipe.asks[i].type == ArgType::entity || recipe.asks[i].type == ArgType::marker);
            if (same_kind && recipe.id != "ambush" && iequals(answers[i], answers[j])) return recipe.asks[i].name + " and " + recipe.asks[j].name + " must be different things.";
        }
    }
    return {};
}

Result<std::vector<NodeId>> add_recipe(Graph& graph, const ScriptRecipe& recipe, const std::vector<std::string>& answers) {
    if (const std::string bad = recipe_problem(recipe, answers); !bad.empty()) return wrong(bad, "Fill in all fields.");
    float x = 0;
    for (const Graph::NodePtr& n : graph.nodes) if (n->function.empty()) x = std::max(x, n->x + node_size(*n).w + 60);
    float y = 0, wide = 0;
    std::vector<NodeId> events;
    Status status;
    // Adds a node below the last one, and joins it to a pin of another one.
    const auto add = [&](NodeKind kind, std::string name, std::vector<std::string> args, NodeId from = 0, int pin = 0, int into = 0) {
        GraphNode n;
        n.kind = kind, n.name = std::move(name), n.args = std::move(args);
        if (kind == NodeKind::event) {
            if (wide > 0) x += wide + 60;
            y = 0, wide = 0;
            n.block = map_event_block;
        }
        n.x = x, n.y = y;
        const NodeSize size = node_size(n);
        y += size.h + 22, wide = std::max(wide, size.w);
        const NodeId id = graph.add(std::move(n));
        if (kind == NodeKind::event) events.push_back(id);
        else if (from && status) if (auto s = graph.connect({from, id, static_cast<std::uint8_t>(pin), static_cast<std::uint8_t>(into)}); !s) status = s;
        return id;
    };
    const auto join = [&](NodeId from, NodeId to, int into) { if (status) if (auto s = graph.connect({from, to, 0, static_cast<std::uint8_t>(into)}); !s) status = s; };
    const auto event = [&](const char* name, std::vector<std::string> args) { return add(NodeKind::event, name, std::move(args)); };
    const auto flow = [&](NodeId from, const char* name, std::vector<std::string> args, int pin = 0) { return add(NodeKind::flow, name, std::move(args), from, pin); };
    const auto act = [&](NodeId from, const char* name, std::vector<std::string> args) { return add(NodeKind::action, name, std::move(args), from); };
    const auto& a = answers;
    const auto seconds = [](const std::string& s) { return s + "000"; };
    if (recipe.id == "alarm") {
        NodeId n = event("player_near", {a[0], a[1], a[2], "any", "30", ""});
        n = flow(n, "sound_all", {a[3], "everybody"});
        flow(n, "big_message", {a[4], "everybody"});
    } else if (recipe.id == "lift") {
        // A script name can stand in one block only, so what is there already goes on being used.
        act(event("thing_used", {a[3]}), "trigger", {a[0], "lift_up"});
        act(event("thing_used", {a[4]}), "trigger", {a[0], "lift_down"});
        for (const bool up : {true, false}) {
            const NodeId n = event("trigger", {up ? "lift_up" : "lift_down"});
            graph.change(n)->block = a[0];
            act(n, "gotomarker", {up ? a[2] : a[1], a[5], "wait"});
        }
    } else if (recipe.id == "countdown") {
        NodeId n = flow(event("thing_used", {a[0]}), "once", {});
        n = flow(n, "countdown", {a[2], a[3]});
        act(n, "alertentity", {a[1]});
    } else if (recipe.id == "both" || recipe.id == "win_both") {
        const bool win = recipe.id == "win_both";
        const NodeId first = event("thing_used", {a[0]});
        NodeId n = flow(first, "all", {"2", "no"});
        if (win) {
            flow(n, "win", {a[2]});
        } else {
            n = act(n, "alertentity", {a[2]});
            flow(n, "big_message", {a[3], "everybody"});
        }
        const NodeId all = graph.next(first), second = event("thing_used", {a[1]});
        join(second, all, 1);
        if (win) {
            const NodeId only = flow(event("thing_used", {a[0]}), "once", {});
            flow(only, "big_message", {a[3], "everybody"});
            join(event("thing_used", {a[1]}), only, 0);
        }
    } else if (recipe.id == "ambush") {
        NodeId n = act(event("thing_used", {a[0]}), "wait", {seconds(a[1])});
        n = flow(n, "explosion", {a[2], "100", "rock"});
        n = flow(n, "shake", {"2", "5"});
        flow(n, "big_message", {a[3], "everybody"});
    } else if (recipe.id == "shells") {
        const NodeId n = flow(event("every", {a[3]}), "random", {"3"});
        const float top = y, left = x;
        for (int i = 0; i < 3; ++i) {
            y = top, x = left + static_cast<float>(i) * 260;
            NodeId last = flow(n, "explosion", {a[static_cast<std::size_t>(i)], a[4], "rock"}, i);
            flow(last, "shake", {"1", "3"});
        }
    } else if (recipe.id == "gas") {
        NodeId n = flow(event("thing_used", {a[0]}), "cooldown", {std::to_string(std::stoi(a[3]) + 2)});
        // The second time around the same two nodes end what they began.
        n = flow(n, "loop", {"2", seconds(a[3])});
        n = flow(n, "smoke", {a[1], a[2]});
        flow(n, "hurt", {a[1], a[2], "10"});
    } else if (recipe.id == "later") {
        const NodeId n = act(event("after", {a[0]}), "alertentity", {a[1]});
        flow(n, "big_message", {a[2], "everybody"});
    } else return wrong("there is no ready-made script with this name.", "Choose one from the list.");
    if (!status) return status.error();
    return events;
}

} // namespace spline
