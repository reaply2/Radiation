#pragma once
// What must hold for every script text, however damaged. Shared by the fuzzer
// and the short run in the tests.
#include "script/node_list.h"
#include "script/simulate.h"
#include "script/templates.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace spline::fuzz {

inline const ScriptCatalogue& script_catalogue() {
    static const ScriptCatalogue loaded = [] {
        auto result = ScriptCatalogue::load(SPLINE_DATA "/catalogue");
        if (!result) std::fprintf(stderr, "%s\n", result.error().text().c_str()), std::abort();
        return std::move(*result);
    }();
    return loaded;
}

inline void must(bool ok, const char* what, const std::string& detail = {}) {
    if (ok) return;
    std::fprintf(stderr, "%s %s\n", what, detail.c_str());
    std::abort();
}

inline void check_script_text(std::string_view text) {
    ParsedScript parsed = parse_script(text);
    if (const std::string now = write_script(parsed.script); now != text) must(false, "an unedited script changed:", std::string(text) + "\n--- now ---\n" + now);
    const ScriptCatalogue& catalogue = script_catalogue();
    const Graph graph = import_script(parsed.script);
    const CompiledGraph same = compile_graph(graph, catalogue, GameKind::etlegacy);
    must(same.text == text, "import and export changed the text:", std::string(text) + "\n--- now ---\n" + same.text);
    static_cast<void>(check_graph(graph, same, {&catalogue, GameKind::et260b, nullptr, {}, {}, {}}));
    // The list of speakers is a text file of the map too.
    MapNames names;
    names.read_speakers(text);
    static_cast<void>(check_script(parsed.script, {&catalogue, GameKind::etlegacy, &names, {}, {}, {}}));
    const auto file = read_graph_file(write_graph_file(graph, text));
    must(static_cast<bool>(file), "the graph file was not read back");
    must(file->script == text && compile_graph(file->graph, catalogue, GameKind::etlegacy).text == text, "the graph file changed the script");
    // Copying everything into the same graph, and adding the text to it once more.
    Graph twice = graph;
    std::vector<NodeId> all;
    for (const Graph::NodePtr& n : graph.nodes) all.push_back(n->id);
    must(all.empty() || static_cast<bool>(paste_nodes(twice, copy_nodes(graph, all), 0, 0, "")), "copied nodes could not be pasted");
    add_script_text(twice, text);
    static_cast<void>(compile_graph(twice, catalogue, GameKind::etlegacy));
    static const std::vector<NodeOffer> offers = node_offers(catalogue);
    static_cast<void>(search_nodes(offers, text.substr(0, 60)));
    SimOptions options;
    options.with.catalogue = &catalogue;
    options.end = 1000;
    options.max_steps = 300;
    options.events = {{100, "*", "activate", "axis"}, {200, "*", "trigger", "a"}, {300, "*", "pain", "10 200"}};
    static_cast<void>(simulate_script(parsed.script, options));
    if (parsed.script.broken) return;
    for (ScriptBlock& block : parsed.script.blocks) {
        block.head.clear();
        for (ScriptHandler& handler : block.handlers) handler.raw.clear();
    }
    std::string reason;
    const std::string written = write_script(parsed.script);
    must(same_meaning(parsed.script, parse_script(written).script, &reason), "the meaning changed:", reason + "\n" + written);
}

} // namespace spline::fuzz
