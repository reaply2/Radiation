#include "core/file_io.h"
#include "map/io.h"
#include "script/lesson.h"
#include "core/file_io.h"
#include "script/assist.h"
#include "script/map_helpers.h"
#include "script/templates.h"
#include "script/node_list.h"

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace spline;

namespace {

const ScriptCatalogue& scripts() {
    static const ScriptCatalogue loaded = *ScriptCatalogue::load(std::filesystem::path(SPLINE_DATA) / "catalogue");
    return loaded;
}
const Lessons& lessons() {
    static const Lessons loaded = [] {
        auto l = Lessons::load(std::filesystem::path(SPLINE_DATA) / "catalogue", scripts());
        if (!l) FAIL(l.error().text());
        return std::move(*l);
    }();
    return loaded;
}
const MapDocument& practice() {
    static MapDocument document;
    static const bool made = [] {
        const auto things = Catalogue::load(std::filesystem::path(SPLINE_DATA) / "catalogue" / "entities.json");
        REQUIRE(things);
        MapEdit edit(document, "Practice");
        const auto s = add_practice_map(document, edit, *things, {"stone/wall", "stone/floor", "stone/ceiling"}, "stone/brick");
        if (!s) FAIL(s.error().text());
        edit.commit();
        return true;
    }();
    static_cast<void>(made);
    return document;
}

SimResult run(const Lesson& lesson, const Graph& graph, const MapNames& names, GameKind game) {
    SimOptions options;
    options.with.catalogue = &scripts(), options.with.map = &names, options.with.game = game;
    options.events = lesson_events(lesson, look_at(lesson, graph, scripts()));
    for (const SimEvent& e : options.events) options.end = std::max(options.end, e.time + 60000);
    options.cvars = {{"g_gametype", 2}};
    return simulate_script(compile_graph(graph, scripts(), game).script, options);
}

} // namespace

TEST_CASE("Every node has a lesson", "[lessons]") {
    for (const NodeOffer& o : node_offers(scripts())) {
        const GraphNode node = o.make();
        INFO(to_string(node.kind) << " " << lesson_key(node, scripts()) << ": " << o.title);
        const Lesson* lesson = lessons().about(node, scripts());
        CHECK(lesson != nullptr);
        if (!lesson) continue;
        // It really contains the node that it is about.
        CHECK(std::any_of(lesson->steps.begin(), lesson->steps.end(), [&](const LessonStep& s) { return s.kind == LessonStep::Kind::node && s.node.kind == node.kind && lesson_key(s.node, scripts()) == lesson->node; }));
    }
}

TEST_CASE("Lessons that are damaged do no harm", "[lessons]") {
    const auto path = std::filesystem::path(SPLINE_DATA) / "catalogue" / "lessons.json";
    const auto text = read_file(path, 1 << 24);
    REQUIRE(text);
    CHECK_FALSE(Lessons::parse("", scripts()));
    CHECK_FALSE(Lessons::parse("[]", scripts()));
    CHECK_FALSE(Lessons::parse(R"({"chapters": 3})", scripts()));
    CHECK_FALSE(Lessons::parse(R"({"chapters": [{"title": "a", "lessons": [{"id": 4}]}]})", scripts()));
    std::uint32_t luck = 7;
    for (int i = 0; i < 120; ++i) {
        std::string broken = text->substr(0, 9000) + "]}]}";
        for (int k = 0; k < 4; ++k) luck = luck * 1664525 + 1013904223, broken[luck % broken.size()] = "\"[]{},:0a\\"[luck >> 24 & 7];
        static_cast<void>(Lessons::parse(broken, scripts()));
    }
}

TEST_CASE("A lesson joins the script of a map", "[lessons]") {
    const Lesson* lesson = lessons().find("count");
    REQUIRE(lesson);
    const auto part = lesson_end(*lesson, scripts());
    REQUIRE(part);
    Graph own = *part;
    const std::size_t nodes = own.nodes.size(), wires = own.wires.size(), numbers = own.variables.size();
    const NodeId first = add_graph(own, *part);
    REQUIRE(own.find(first));
    CHECK(own.find(first)->kind == NodeKind::event);
    CHECK(own.nodes.size() == nodes * 2);
    CHECK(own.wires.size() == wires * 2);
    CHECK(own.variables.size() == numbers); // a number of that name is there already
}

TEST_CASE("Rules of the match that come after a countdown are found and moved", "[lessons][check]") {
    Graph graph;
    add_script_text(graph, "game_manager\n{\n\tspawn\n\t{\n\t\twait 5000\n\t\twm_announce \"five left\"\n\t\twait 5000\n\t\twm_number_of_objectives 2\n\t\twm_objective_status 1 1 0\n\t\twm_announce \"go now\"\n\t}\n}\n");
    ScriptCheck with;
    with.catalogue = &scripts();
    const auto problems = [&] { return check_graph(graph, compile_graph(graph, scripts(), GameKind::etlegacy), with); };
    const auto late = [](const std::vector<GraphProblem>& all) { return std::find_if(all.begin(), all.end(), [](const GraphProblem& p) { return p.message.find("list of objectives comes only 10 seconds") != std::string::npos; }); };
    const auto before = problems();
    const auto found = late(before);
    REQUIRE(found != before.end());
    CHECK(fix_label(*found) == "Move it to the top");
    REQUIRE(apply_fix(graph, *found));
    const auto after = problems();
    CHECK(late(after) == after.end());
    const std::string text = compile_graph(graph, scripts(), GameKind::etlegacy).text;
    const auto at = [&](const char* what) { return text.find(what); };
    CHECK(at("wm_number_of_objectives") < at("wm_objective_status"));
    CHECK(at("wm_objective_status") < at("wait 5000"));
    CHECK(at("wait 5000") < at("five left"));
    CHECK(at("five left") < at("go now"));
    // Ready-made objectives put them there right away.
    Graph own;
    add_script_text(own, "game_manager\n{\n\tspawn\n\t{\n\t\tprint first\n\t\twait 60000\n\t\twm_announce \"late\"\n\t}\n}\n");
    add_script_text(own, "game_manager\n{\n\tspawn\n\t{\n\t\twm_number_of_objectives 3\n\t}\n}\n");
    const std::string joined = compile_graph(own, scripts(), GameKind::etlegacy).text;
    CHECK(joined.find("print") < joined.find("wm_number_of_objectives"));
    CHECK(joined.find("wm_number_of_objectives") < joined.find("wait 60000"));
    CHECK(joined.find("wait 60000") < joined.find("late"));
}

TEST_CASE("Every lesson can be done, has no mistakes and works", "[lessons]") {
    const MapNames names = MapNames::from(practice().content());
    for (const Lesson& lesson : lessons().all()) {
        INFO(lesson.id << ": " << lesson.title);
        CHECK(!lesson.goal.empty());
        CHECK(!lesson.see.empty());
        CHECK(!lesson.tip.empty());
        const auto graph = lesson_end(lesson, scripts());
        if (!graph) FAIL_CHECK(graph.error().text());
        if (!graph) continue;
        // Nodes of old scripts are only in the original game.
        GameKind game = GameKind::etlegacy;
        for (const Graph::NodePtr& n : graph->nodes) {
            if (const ActionInfo* a = n->kind == NodeKind::action ? scripts().action(n->name) : nullptr; a && !a->legacy) game = GameKind::et260b;
        }
        ScriptCheck with;
        with.catalogue = &scripts(), with.map = &names, with.game = game;
        const CompiledGraph compiled = compile_graph(*graph, scripts(), game);
        for (const GraphProblem& p : check_graph(*graph, compiled, with)) {
            INFO(p.message << " " << p.hint);
            const bool about_old = lesson.id.starts_with("o_") || lesson.id.starts_with("oe_") || lesson.id.starts_with("v_") || lesson.id == "d_level";
            CHECK((p.severity == Severity::info || (about_old && p.severity == Severity::warning)));
        }
        MapContent map = practice().content();
        for (const std::string& wrong : add_map_helpers(map, compiled)) FAIL_CHECK(wrong);
        const SimResult result = run(lesson, *graph, names, game);
        std::string log;
        for (const SimStep& s : result.steps) log += std::to_string(s.time) + " " + to_string(s.kind) + " " + s.text + "\n";
        INFO(log << compiled.text);
        CHECK(lesson_worked(lesson, result));
        CHECK_FALSE(result.stopped);
    }
}
