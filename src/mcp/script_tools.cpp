// Tools for map scripts: the list of nodes, scripts as graphs and back, checks
// and the simulator. They use the same code as the Script window.
#include "core/platform.h"
#include "mcp/server.h"
#include "script/node_list.h"
#include "script/script_file.h"
#include "script/simulate.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace spline::mcp {
namespace {

using namespace schema;

constexpr std::size_t max_problems = 100;

// What a call is about. Without text, path or graph it is the script that
// belongs to the document.
struct Source {
    std::shared_ptr<const ScriptCatalogue> catalogue;
    ScriptCheck with;
    MapNames names;
    Graph graph;
    std::string text; // of the file or the call. Empty for a graph
    std::vector<Diagnostic> problems; // from reading the text
    std::filesystem::path path;
    bool from_graph = false;
};

json graph_json(const Graph& graph) {
    json file = json::parse(write_graph_file(graph, {}));
    for (const char* key : {"about", "version", "script"}) file.erase(key);
    return file;
}

Result<Graph> graph_from(json in) {
    const auto wrong = [](std::string what, std::string where) { return Error{ErrorCode::invalid_argument, std::move(what), std::move(where), "import_script shows how a graph looks."}; };
    in["version"] = 1;
    in["script"] = "";
    for (const char* key : {"wires", "variables", "functions", "blocks"}) {
        if (!in.contains(key)) in[key] = json::array();
    }
    bool placed = false;
    std::map<NodeId, std::size_t> ids;
    for (std::size_t i = 0; i < in["nodes"].size(); ++i) {
        const json& node = in["nodes"][i];
        placed = placed || node.contains("x");
        if (!ids.emplace(node["id"].get<NodeId>(), i).second) return wrong("two nodes have the id " + node["id"].dump() + ".", "nodes[" + std::to_string(i) + "]");
        const std::string kind = node["kind"], name = node.value("name", "");
        if (kind == "flow" && !flow_node(name)) return wrong("there is no flow node \"" + name + "\". list_script_nodes has them.", "nodes[" + std::to_string(i) + "]");
        if (kind == "event" && node.value("block", "").empty() && node.value("function", "").empty()) return wrong("an event needs \"block\", the script name it belongs to.", "nodes[" + std::to_string(i) + "]");
        if (name.empty() && (kind == "event" || kind == "action" || kind == "call" || kind == "entry")) return wrong("this node needs a name.", "nodes[" + std::to_string(i) + "]");
    }
    auto read = read_graph_file(in.dump());
    if (!read) return wrong(read.error().message, "graph");
    Graph& graph = read->graph;
    // The reader leaves out wires that fit nowhere. Here that is a mistake to tell about.
    if (graph.wires.size() != in["wires"].size()) {
        for (std::size_t i = 0; i < in["wires"].size(); ++i) {
            const json& w = in["wires"][i];
            const GraphWire wire{w[0].get<NodeId>(), w[2].get<NodeId>(), w[1].get<std::uint8_t>(), w[3].get<std::uint8_t>()};
            if (std::find(graph.wires.begin(), graph.wires.end(), wire) == graph.wires.end()) {
                return wrong("this wire does not fit. It is [from, out pin, to, in pin], and both nodes must have these pins and be in the same function.", "wires[" + std::to_string(i) + "]");
            }
        }
    }
    // One wire leaves each pin, as on the canvas.
    std::vector<GraphWire> wires = std::move(graph.wires);
    graph.wires.clear();
    for (std::size_t i = 0; i < wires.size(); ++i) {
        if (graph.next(wires[i].from, wires[i].pin)) return wrong("two wires leave the same pin. Use a flow node \"sequence\" to go on in two ways.", "wires[" + std::to_string(i) + "]");
        if (auto s = graph.connect(wires[i]); !s) return wrong(s.error().message, "wires[" + std::to_string(i) + "]");
    }
    if (!placed) arrange(graph);
    return std::move(graph);
}

Result<Source> find_source(Workspace& ws, const json& args) {
    Source out;
    const int given = static_cast<int>(args.contains("text")) + static_cast<int>(args.contains("path")) + static_cast<int>(args.contains("graph"));
    if (given > 1) return Error{ErrorCode::invalid_argument, "give only one of \"text\", \"path\" and \"graph\".", "", ""};
    const Document* doc = nullptr;
    if (args.contains("document_id")) {
        const auto found = ws.document(args["document_id"]);
        if (!found) return found.error();
        doc = *found;
        out.names = MapNames::from(doc->map.content());
    }
    std::optional<ScriptState> editor;
    if (doc && doc->id == editor_document) {
        if (auto s = ws.editor()->on_main([&] { editor = ws.editor()->script(); }); !s) return s.error();
        out.catalogue = editor->catalogue;
        out.with = editor->with;
    } else {
        const auto catalogue = ws.script_catalogue();
        if (!catalogue) return catalogue.error();
        out.catalogue = *catalogue;
    }
    if (args.contains("game")) out.with.game = args["game"] == "et260b" ? GameKind::et260b : GameKind::etlegacy;
    out.with.catalogue = out.catalogue.get();

    const auto from_text = [&](std::string text) {
        ParsedScript parsed = parse_script(text);
        out.graph = import_script(parsed.script);
        out.problems = std::move(parsed.problems);
        out.text = std::move(text);
    };
    if (args.contains("text")) {
        from_text(args["text"].get<std::string>());
    } else if (args.contains("graph")) {
        auto graph = graph_from(args["graph"]);
        if (!graph) return graph.error();
        out.graph = std::move(*graph);
        out.from_graph = true;
    } else if (!args.contains("path") && editor) {
        out.graph = std::move(editor->graph);
        out.from_graph = true;
    } else {
        Result<std::filesystem::path> path = std::filesystem::path();
        if (args.contains("path")) path = ws.readable(args["path"].get<std::string>());
        else if (!doc) return Error{ErrorCode::invalid_argument, "there is no script to work on.", "", "Give one of \"text\", \"path\", \"graph\" or \"document_id\"."};
        else if (doc->path.empty()) return Error{ErrorCode::invalid_argument, "this map has no file yet, so it has no script.", doc->id, "Give \"text\", \"path\" or \"graph\"."};
        else path = script_file_of(doc->path);
        if (!path) return path.error();
        if (!iequals(path_to_utf8(path->extension()), ".script")) return Error{ErrorCode::invalid_argument, "a map script ends in \".script\".", path_to_utf8(*path), ""};
        std::error_code ec;
        if (!std::filesystem::is_regular_file(*path, ec)) return Error{ErrorCode::not_found, "there is no such script.", ws.display(*path), "compile_graph with \"save_as\" makes one."};
        // Together with the graph file beside it, which has the flow nodes.
        auto opened = open_script(*path, *out.catalogue, out.with.game);
        if (!opened) return opened.error();
        out.graph = std::move(opened->graph);
        out.text = std::move(opened->text);
        out.problems = std::move(opened->problems);
        out.path = *path;
    }
    return out;
}

json problem_json(const ScriptProblem& p) {
    json item{{"severity", to_string(p.severity)}, {"message", p.message}};
    if (!p.hint.empty()) item["hint"] = p.hint;
    if (p.line) item["line"] = p.line;
    return item;
}

struct Problems {
    json list = json::array();
    std::size_t errors = 0, warnings = 0;
    void add(Severity severity, json item) {
        errors += severity == Severity::error;
        warnings += severity == Severity::warning;
        if (list.size() < max_problems) list.push_back(std::move(item));
    }
    void write(json& out) {
        out["problems"] = std::move(list);
        out["errors"] = errors;
        out["warnings"] = warnings;
    }
};

Problems problems_of(const Source& source, const CompiledGraph& compiled) {
    Problems out;
    ScriptCheck with = source.with;
    with.map = &source.names;
    if (source.names.targetnames.empty() && source.names.scriptnames.empty()) with.map = nullptr;
    for (const Diagnostic& p : source.problems) out.add(p.severity, {{"severity", to_string(p.severity)}, {"message", p.message}, {"line", std::max(p.line, 1u)}});
    for (const GraphProblem& p : check_graph(source.graph, compiled, with)) {
        json item = problem_json(p);
        if (p.node) item["node"] = p.node;
        out.add(p.severity, std::move(item));
    }
    return out;
}

// ---- list_script_nodes

Result<json> list_nodes(Workspace& ws, const json& args) {
    const auto source = ws.script_catalogue();
    if (!source) return source.error();
    const GameKind game = args.value("game", "etlegacy") == "et260b" ? GameKind::et260b : GameKind::etlegacy;
    const std::vector<NodeOffer> offers = node_offers(**source);
    const std::string kind = args.value("kind", ""), group = args.value("group", "");
    const std::size_t offset = args.value("offset", std::size_t{0}), limit = args.value("limit", std::size_t{20});
    std::size_t total = 0;
    json items = json::array(), groups = json::array();
    for (const NodeOffer& offer : offers) {
        if (std::find(groups.begin(), groups.end(), offer.group) == groups.end()) groups.push_back(offer.group);
    }
    for (const NodeOffer* offer : search_nodes(offers, args.value("query", ""))) {
        if (!offer->in(game) || (!kind.empty() && kind != to_string(offer->kind)) || (!group.empty() && !iequals(group, offer->group))) continue;
        if (total++ < offset || items.size() >= limit) continue;
        json settings = json::array();
        for (const ScriptArg& a : offer->settings) {
            json setting{{"name", a.name}, {"type", to_string(a.type)}, {"help", a.text}, {"optional", a.optional}};
            if (!a.words.empty()) setting["words"] = a.words;
            settings.push_back(std::move(setting));
        }
        json item{{"kind", to_string(offer->kind)}, {"name", offer->name}, {"title", offer->title}, {"group", offer->group}, {"help", offer->text}, {"example", offer->example},
                  {"args", offer->args}, {"settings", settings}, {"et260b", offer->original}, {"etlegacy", offer->legacy}};
        if (offer->never) item["never_sent"] = true;
        if (offer->kind == NodeKind::flow) {
            if (const FlowNode* flow = flow_node(offer->name)) item["in_pins"] = flow->inputs, item["out_pins"] = flow->outputs;
        }
        items.push_back(std::move(item));
    }
    return json{{"total", total}, {"offset", offset}, {"nodes", items}, {"groups", groups}};
}

// ---- import_script and compile_graph

Result<json> import_tool(Workspace& ws, const json& args) {
    const auto source = find_source(ws, args);
    if (!source) return source.error();
    const CompiledGraph compiled = compile_graph(source->graph, *source->catalogue, source->with.game);
    json out{{"graph", graph_json(source->graph)}, {"node_count", source->graph.nodes.size()}, {"script_names", json::array()}};
    for (const GraphBlock& b : source->graph.blocks) out["script_names"].push_back(b.name);
    if (!source->from_graph) out["unchanged_when_saved"] = compiled.text == source->text;
    problems_of(*source, compiled).write(out);
    return out;
}

Result<json> compile_tool(Workspace& ws, const json& args) {
    const auto source = find_source(ws, args);
    if (!source) return source.error();
    const bool to_editor = args.value("in_editor", false);
    if (to_editor && !(args.contains("document_id") && args["document_id"] == editor_document)) {
        return Error{ErrorCode::invalid_argument, "\"in_editor\" needs document_id \"editor\".", "", "Start spline-mcp with --attach, while the editor is open."};
    }
    const CompiledGraph compiled = compile_graph(source->graph, *source->catalogue, source->with.game);
    json numbers = json::array();
    for (std::size_t i = 0; i < compiled.numbers.size() && i < source->graph.variables.size(); ++i) {
        numbers.push_back({{"name", source->graph.variables[i].name}, {"owner", source->graph.variables[i].owner}, {"buffer", compiled.numbers[i].second}});
    }
    json out{{"script", compiled.text}, {"numbers", numbers}, {"free_shared_numbers", compiled.free_global}, {"changed_editor", false}};
    Problems problems = problems_of(*source, compiled);
    const std::size_t errors = problems.errors;
    problems.write(out);
    if (!to_editor && !args.contains("save_as")) return out;
    if (errors > 0 && !args.value("even_with_errors", false)) {
        const auto first = std::find_if(out["problems"].begin(), out["problems"].end(), [](const json& p) { return p["severity"] == "error"; });
        return Error{ErrorCode::invalid_argument, "the script has mistakes that stop the map from loading, so nothing was changed. The first: " + (first == out["problems"].end() ? std::string("see validate_script.") : (*first)["message"].get<std::string>()), "",
                     "Correct them, or set \"even_with_errors\"."};
    }
    if (args.contains("save_as")) {
        const auto path = ws.writable(args["save_as"].get<std::string>(), ".script");
        if (!path) return path.error();
        const FileStamp none;
        SaveScriptOptions how;
        if (!args.value("overwrite", false)) how.expected = &none;
        std::error_code ec;
        const bool existed = std::filesystem::exists(*path, ec);
        const auto saved = save_script(*path, source->graph, compiled, how);
        if (!saved) {
            Error error = saved.error();
            if (error.code == ErrorCode::conflict) error.hint = "Save to another path, or set \"overwrite\" to replace that file. A backup is kept.";
            return error;
        }
        out["path"] = ws.display(*path);
        if (existed) out["backup"] = path_to_utf8(backup_path(*path, 1));
    }
    if (to_editor) {
        Status done;
        if (auto s = ws.editor()->on_main([&] { done = ws.editor()->edit_script(args.value("label", "Script from MCP"), source->graph); }); !s) return s.error();
        if (!done) return done.error();
        out["changed_editor"] = true;
    }
    return out;
}

// ---- validate_script

Result<json> validate_tool(Workspace& ws, const json& args) {
    const auto source = find_source(ws, args);
    if (!source) return source.error();
    const CompiledGraph compiled = compile_graph(source->graph, *source->catalogue, source->with.game);
    json out;
    problems_of(*source, compiled).write(out);
    out["loads"] = out["errors"] == 0;
    out["compared_with_map"] = args.contains("document_id");
    return out;
}

// ---- simulate_event

Result<json> simulate_tool(Workspace& ws, const json& args) {
    const auto source = find_source(ws, args);
    if (!source) return source.error();
    const CompiledGraph compiled = compile_graph(source->graph, *source->catalogue, source->with.game);
    // Read again, as the game would, which also gives the lines.
    const Script script = parse_script(compiled.text).script;
    SimOptions options;
    options.with = source->with;
    options.with.map = args.contains("document_id") ? &source->names : nullptr;
    options.end = static_cast<int>(args.value("seconds", 60.0) * 1000);
    options.seed = args.value("seed", 1u);
    options.fire_spawn = args.value("start_map", true);
    options.warmup = args.value("warmup", false);
    options.max_steps = 20000;
    json unknown = json::array();
    for (const json& e : args.value("events", json::array())) {
        const std::string block = e["script_name"];
        if (!script.find(block) && std::find(unknown.begin(), unknown.end(), block) == unknown.end()) unknown.push_back(block);
        options.events.push_back({static_cast<int>(e.value("time", 0.0) * 1000), block, e["event"], e.value("param", "")});
    }
    if (!unknown.empty()) return Error{ErrorCode::not_found, "the script has no part with this name.", unknown[0], "import_script lists the script names."};
    const json cvars = args.value("cvars", json::object());
    for (const auto& [name, value] : cvars.items()) options.cvars[name] = value.get<int>();
    const SimResult result = simulate_script(script, options);

    const std::size_t offset = args.value("offset", std::size_t{0}), limit = args.value("limit", std::size_t{200});
    const auto name_of = [&](std::uint32_t block) { return block < script.blocks.size() ? script.blocks[block].name : std::string(); };
    const auto place = [&](json& item, ScriptPlace at) {
        if (at.block >= script.blocks.size() || at.handler >= script.blocks[at.block].handlers.size()) return;
        const ScriptHandler& handler = script.blocks[at.block].handlers[at.handler];
        item["line"] = at.action >= 0 && static_cast<std::size_t>(at.action) < handler.actions.size() ? handler.actions[static_cast<std::size_t>(at.action)].line : handler.line;
        if (const NodeId node = compiled.node_at(at)) item["node"] = node;
    };
    json steps = json::array(), waiting = json::array(), numbers = json::object();
    for (std::size_t i = offset; i < result.steps.size() && steps.size() < limit; ++i) {
        const SimStep& step = result.steps[i];
        json item{{"time", step.time / 1000.0}, {"script_name", name_of(step.entity)}, {"kind", to_string(step.kind)}, {"text", step.text}};
        place(item, step.place);
        steps.push_back(std::move(item));
    }
    for (const auto& [block, at] : result.waiting) {
        json item{{"script_name", name_of(block)}};
        place(item, at);
        waiting.push_back(std::move(item));
    }
    for (std::size_t b = 0; b < result.numbers.accum.size(); ++b) {
        const auto& a = result.numbers.accum[b];
        if (std::any_of(a.begin(), a.end(), [](int v) { return v != 0; })) numbers[name_of(static_cast<std::uint32_t>(b))] = a;
    }
    return json{{"about", "A simulation of the script only. Players, physics and the map are left out."}, {"total", result.steps.size()}, {"offset", offset}, {"steps", steps}, {"waiting", waiting},
                {"numbers", numbers}, {"shared_numbers", result.numbers.global}, {"stopped_by_error", result.stopped}, {"cut", result.cut}, {"seconds", result.time / 1000.0}};
}

json with_source(json fields) {
    fields["document_id"] = text("A map from open_map or create_map, or \"editor\". Names are compared with it, and without text, path or graph its own script is used");
    fields["text"] = text("A script");
    fields["path"] = text("A .script file. The graph file beside it is used too");
    json node = object({{"id", integer("Your choice, but only once", 1, 0x7fffffff)}, {"kind", choice("entry begins a function, and call uses it", {"event", "action", "flow", "call", "entry", "reroute", "comment", "frame"})},
                        {"name", text("As in the script, from list_script_nodes")}, {"block", text("For events: the script name of the entity, or game_manager")},
                        {"args", list("The settings, one word or sentence each. $name uses a number of the graph", text(""))}, {"text", text("Of comments and frames")}, {"function", text("The function the node is in")},
                        {"x", number("")}, {"y", number("")}},
                       {"id", "kind"});
    node["additionalProperties"] = true; // what import_script gives may be handed back
    json wire = list("[from id, out pin, to id, in pin], pins count from 0", integer("", 0, 0x7fffffff), 4);
    wire["minItems"] = 4;
    json graph = object({{"nodes", list("", node)}, {"wires", list("", wire)},
                         {"variables", list("Named numbers", object({{"name", text("")}, {"owner", text("The script name, or empty when all share it")}, {"start", integer("", INT32_MIN, INT32_MAX)}, {"note", text("")}}, {"name"}), 1000)},
                         {"functions", list("", object({{"name", text("")}, {"params", list("", text(""), 100)}, {"note", text("")}}, {"name"}), 1000)}},
                        {"nodes"}, "Nodes and wires. Places are chosen when no node has x");
    graph["additionalProperties"] = true;
    fields["graph"] = graph;
    fields["game"] = choice("etlegacy when left out, or the game of the editor", {"et260b", "etlegacy"});
    return fields;
}

json with_problems(json fields) {
    fields["problems"] = list("At most 100", object({{"severity", choice("", {"info", "warning", "error"})}, {"message", text("")}, {"hint", text("")}, {"line", integer("", 1, UINT32_MAX)}, {"node", integer("Id in the graph", 1, UINT32_MAX)}}, {"severity", "message"}));
    fields["errors"] = integer("Mistakes that stop the map from loading, or an event from working", 0, INT64_MAX);
    fields["warnings"] = integer("", 0, INT64_MAX);
    return fields;
}

} // namespace

std::vector<Tool> script_tools() {
    const json count = integer("", 0, INT64_MAX);
    const json texts = list("", text(""));
    const json game = choice("etlegacy when left out", {"et260b", "etlegacy"});
    json seconds = number("How long to run, 60 when left out");
    seconds["minimum"] = 0, seconds["maximum"] = 7200;
    json time = number("Seconds after the start of the map");
    time["minimum"] = 0, time["maximum"] = 7200;
    json event = object({{"script_name", text("Whose script")}, {"event", text("Such as trigger or death")}, {"param", text("Such as the name of the trigger")}, {"time", time}}, {"script_name", "event"});
    json cvars = any_object("Settings of the server that the script asks for");
    cvars["additionalProperties"] = integer("", INT32_MIN, INT32_MAX);

    std::vector<Tool> tools;
    tools.push_back({"list_script_nodes", "Find script events and actions", "Everything a map script can use, with help, settings and an example. Search in plain words, such as \"open a door\".",
                     object({{"query", text("Plain words, or a script name")}, {"kind", choice("", {"event", "action", "flow"})}, {"group", text("One of \"groups\" in the answer")}, {"game", game},
                             {"offset", integer("", 0, 100000)}, {"limit", integer("20 when left out", 1, 500)}}),
                     object({{"total", count}, {"offset", count}, {"groups", texts}, {"nodes", list("", object({{"kind", text("")}, {"name", text("")}, {"title", text("")}, {"group", text("")}, {"help", text("")}, {"example", text("")},
                             {"args", texts}, {"settings", list("", any_object(""))}, {"et260b", flag("")}, {"etlegacy", flag("")}, {"never_sent", flag("The game never sends this event")}, {"in_pins", texts}, {"out_pins", texts}}, {"kind", "name"}))}},
                            {"total", "nodes"}),
                     true, false, list_nodes});
    tools.push_back({"import_script", "Turn a script into a graph", "Reads a map script and gives its nodes and wires. Change them, and hand the graph to compile_graph.",
                     object(with_source({})),
                     object(with_problems({{"graph", any_object("")}, {"node_count", count}, {"script_names", texts}, {"unchanged_when_saved", flag("Writing the graph gives the same file, byte for byte")}}), {"graph", "node_count", "problems"}),
                     true, false, import_tool});
    tools.push_back({"compile_graph", "Turn a graph into a script", "Makes the script text from a graph, or from a text or file. Can save it, or put it into the editor as one undo step. Neither happens when the script has errors, unless told to.",
                     object(with_source({{"save_as", text("A .script file in the project folder. Its graph is saved beside it")}, {"overwrite", flag("Replace an existing file. A backup is kept")},
                                         {"in_editor", flag("Replace the script in the editor's window. Needs document_id \"editor\"")}, {"label", text("Name of the undo step")}, {"even_with_errors", flag("")}})),
                     object(with_problems({{"script", text("")}, {"path", text("")}, {"backup", text("")}, {"changed_editor", flag("")}, {"numbers", list("The buffer of each named number", any_object(""))}, {"free_shared_numbers", integer("", -1000000, 1000)}}), {"script", "problems", "changed_editor"}),
                     false, true, compile_tool});
    tools.push_back({"validate_script", "Check a script", "Finds what stops the map from loading, handlers that never run, events that get lost while another waits, and names that are not in the map.",
                     object(with_source({})), object(with_problems({{"loads", flag("No errors")}, {"compared_with_map", flag("")}}), {"loads", "problems", "errors", "warnings"}), true, false, validate_tool});
    tools.push_back({"simulate_event", "Test run a script", "Starts the map's script and sends events to it, without the game. Tells step by step what runs, waits and is lost.",
                     object(with_source({{"events", list("What happens from outside, such as a trigger or the death of an object", event, 1000)}, {"seconds", seconds}, {"seed", integer("For random choices", 0, UINT32_MAX)},
                                         {"start_map", flag("Begin with the spawn events. True when left out")}, {"warmup", flag("")}, {"cvars", cvars}, {"offset", integer("Skip steps", 0, 100000)}, {"limit", integer("Steps, 200 when left out", 1, 5000)}})),
                     object({{"about", text("")}, {"total", count}, {"offset", count}, {"steps", list("", object({{"time", number("")}, {"script_name", text("")}, {"kind", text("")}, {"text", text("")}, {"line", count}, {"node", count}}, {"time", "kind", "text"}))},
                             {"waiting", list("What still waits at the end", any_object(""))}, {"numbers", any_object("accum buffers that are not 0, by script name")}, {"shared_numbers", list("globalaccum", integer("", INT32_MIN, INT32_MAX))},
                             {"stopped_by_error", flag("The game would stop here")}, {"cut", flag("There were more steps than the simulator allows")}, {"seconds", number("")}},
                            {"total", "steps", "stopped_by_error"}),
                     true, false, simulate_tool});
    return tools;
}

} // namespace spline::mcp
