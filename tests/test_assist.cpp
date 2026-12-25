#include "script/assist.h"
#include "script/ideas.h"
#include "script/names.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <set>

using namespace spline;

namespace {

const ScriptCatalogue& catalogue() {
    static const ScriptCatalogue c = [] {
        auto loaded = ScriptCatalogue::load(std::filesystem::path(SPLINE_DATA) / "catalogue");
        REQUIRE(loaded);
        return std::move(*loaded);
    }();
    return c;
}

struct World {
    Graph graph;
    MapNames names;
    std::vector<NodeOffer> offers;
    NodeId event = 0, last = 0;

    World() {
        graph = import_script(parse_script("gate\n{\n\ttrigger open_up\n\t{\n\t\tgotomarker gate_top 100 wait\n\t}\n}\nswitch\n{\n\tactivate\n\t{\n\t\ttrigger gate open_up\n\t}\n}\n").script);
        graph.variables = {{"hits", "", 0, ""}, {"stage", "gate", 0, ""}};
        names.targetnames = {{"gate_top", "path_corner", 1}, {"main_door", "func_door", 2}, {"siren", "target_speaker", 3}};
        names.scriptnames = {{"gate", "script_mover", 4}, {"switch", "func_button", 5}};
        for (const auto& n : graph.nodes) {
            if (n->name == "gotomarker") last = n->id;
            if (n->name == "trigger" && n->kind == NodeKind::event) event = n->id;
        }
        offers = node_offers(catalogue(), &graph);
    }
    AssistPlace place(NodeId from = 0, const std::string& block = "") { return {&graph, &catalogue(), &names, from, block}; }
    std::string read(const char* text, NodeId from = 0) {
        std::string out;
        for (const NodeOffer& o : understand(offers, text, place(from))) {
            out += (out.empty() ? "" : " | ") + o.name;
            for (const std::string& a : o.args) out += " " + (a.find(' ') == std::string::npos ? a : "'" + a + "'");
        }
        return out;
    }
    std::vector<GraphProblem> problems() { return check_graph(graph, compile_graph(graph, catalogue(), GameKind::etlegacy), {&catalogue(), GameKind::etlegacy, &names, {}, {}, {}}); }
    // Presses the button of the first problem with these words.
    std::string fix(const char* words) {
        for (const GraphProblem& p : problems()) {
            if (p.message.find(words) == std::string::npos) continue;
            const std::string label = fix_label(p);
            if (label.empty()) return "no button";
            const auto done = apply_fix(graph, p);
            return done ? label : done.error().text();
        }
        return "no such problem";
    }
};

} // namespace

TEST_CASE("A sentence becomes nodes with their settings", "[script][assist]") {
    World w;
    CHECK(w.read("wait 2.5 s") == "wait 2500");
    CHECK(w.read("wait 2 seconds") == "wait 2000");
    CHECK(w.read("wait 3") == "wait 3000");
    CHECK(w.read("wait 750") == "wait 750");
    CHECK(w.read("play sound/world/alarm.wav") == "playsound sound/world/alarm.wav");
    CHECK(w.read("announce The gate is open!") == "wm_announce 'The gate is open!'");
    CHECK(w.read("say \"Hello, then go\"") == "wm_announce 'Hello, then go'");
    CHECK(w.read("trigger gate open_up") == "trigger gate open_up");
    CHECK(w.read("tell the gate to close") == "trigger gate close");
    CHECK(w.read("move to gate top 200 and wait") == "gotomarker gate_top 200 wait");
    CHECK(w.read("use main door") == "alertentity main_door");
    CHECK(w.read("if hits is 3") == "branch $hits == 3");
    CHECK(w.read("if hits>=3 and stage is not 1") == "check all $hits >= 3 $stage != 1");
    CHECK(w.read("if hits = 3 or stage < 2") == "check any $hits == 3 $stage < 2");
    CHECK(w.read("wait until hits is at least 2") == "until $hits >= 2 500");
    CHECK(w.read("add 2 to hits") == "globalaccum $hits inc 2");
    CHECK(w.read("stage = 4") == "accum $stage set 4");
    CHECK(w.read("set stage to 4") == "accum $stage set 4");
    CHECK(w.read("hits + 1") == "globalaccum $hits inc 1");
    CHECK(w.read("repeat 5 times every 2 s") == "loop 5 2000");
    CHECK(w.read("25% chance") == "chance 25");
    CHECK(w.read("set winner allies") == "wm_setwinner 1");
    CHECK(w.read("when a player spawns, wait 1 second, show a message Hello there") == "player_spawned everybody  | wait 1000 | big_message 'Hello there' everybody");
    CHECK(w.read("when a player spawns, wait 1 second, show a message") == "player_spawned everybody  | wait 1000 | big_message 'Your message' everybody");
    CHECK(w.read("wait 2 s, then announce \"Go, go\" and then trigger gate open_up") == "wait 2000 | wm_announce 'Go, go' | trigger gate open_up");
    // Only words to search for.
    CHECK(w.read("wait").empty());
    CHECK(w.read("play sound").empty());
    CHECK(w.read("xyzzy 5").empty());
    CHECK(w.read("").empty());
    CHECK(w.read("if unknown is 3").empty());
    // An event does not go inside a chain.
    CHECK(w.read("when it is damaged below 50", w.last).empty());
    // Nothing that is typed does harm.
    for (const char* text : {"\"", "'", "= = =", "if", "if hits", "if hits is", "wait until hits", "repeat", "add 2 to", "%", "1e300 s", "-5 s", "$", ", , then , .", "hits +", "set", "if hits is 3 and"}) static_cast<void>(w.read(text));
    static_cast<void>(w.read(std::string(500, '9').c_str()));
}

TEST_CASE("What usually comes next is there, and names are filled in", "[script][assist]") {
    World w;
    // Each word of the list exists, for every node that can be a start.
    for (const NodeOffer& o : w.offers) {
        if (o.kind != NodeKind::action && o.kind != NodeKind::flow && o.kind != NodeKind::event) continue;
        Graph g;
        const NodeId from = g.add(o.make());
        INFO(o.name);
        CHECK(usually_next(w.offers, {&g, &catalogue(), nullptr, from, ""}, false).size() >= 2);
    }
    const auto next = usually_next(w.offers, w.place(w.last), false);
    REQUIRE_FALSE(next.empty());
    CHECK(next[0]->name == "wait");
    const auto events = usually_next(w.offers, w.place(0, "switch"), true);
    REQUIRE_FALSE(events.empty());
    CHECK(std::none_of(events.begin(), events.end(), [](const NodeOffer* o) { return o->name == "activate"; })); // it has that one
    // The same marker again, as before in this event.
    const auto move = std::find_if(w.offers.begin(), w.offers.end(), [](const NodeOffer& o) { return o.name == "setposition"; });
    NodeOffer offer = *move;
    fill_in(offer, w.place(w.last));
    CHECK(offer.args.at(0) == "gate_top");
}

TEST_CASE("Only what this map can do is suggested", "[script][assist]") {
    World w;
    const auto has = [&](std::string_view name) {
        const auto next = usually_next(w.offers, w.place(w.last), false);
        return std::any_of(next.begin(), next.end(), [&](const NodeOffer* o) { return o->name == name; });
    };
    CHECK(has("gotomarker"));
    w.names.targetnames.erase(w.names.targetnames.begin()); // the marker
    CHECK_FALSE(has("gotomarker"));
    CHECK(has("playsound"));
}

TEST_CASE("All mistakes are repaired in one go", "[script][assist]") {
    World w;
    w.graph.change(w.last)->name = "gotomaker";
    w.graph.change(w.last)->args[0] = "gate_tpo";
    const auto check = [&](const Graph& g) { return check_graph(g, compile_graph(g, catalogue(), GameKind::etlegacy), {&catalogue(), GameKind::etlegacy, &w.names, {}, {}, {}}); };
    // The wrong marker is seen only after the action has its right name.
    CHECK(repair_all(w.graph, check) == 2);
    CHECK(w.graph.find(w.last)->name == "gotomarker");
    CHECK(w.graph.find(w.last)->args[0] == "gate_top");
    CHECK(repair_all(w.graph, check) == 0);
}

TEST_CASE("Ideas for a map work without a mistake, and go away once they are used", "[script][assist][ideas]") {
    MapContent map;
    const auto thing = [&](std::initializer_list<std::pair<const char*, const char*>> keys) {
        Entity e;
        e.id = map.next_id++;
        for (const auto& [key, value] : keys) e.keys.push_back({key, value});
        map.entities.push_back(e);
    };
    thing({{"classname", "worldspawn"}});
    thing({{"classname", "func_door"}, {"targetname", "gate"}, {"origin", "0 0 0"}});
    thing({{"classname", "func_door"}, {"targetname", "far_gate"}, {"origin", "9000 0 0"}});
    thing({{"classname", "func_door"}, {"origin", "0 0 0"}}); // opens by itself
    thing({{"classname", "func_button"}, {"origin", "100 0 0"}});
    thing({{"classname", "script_mover"}, {"targetname", "lift"}, {"origin", "0 500 0"}});
    thing({{"classname", "path_corner"}, {"targetname", "low"}, {"origin", "0 500 0"}});
    thing({{"classname", "path_corner"}, {"targetname", "high"}, {"origin", "0 500 300"}});
    thing({{"classname", "func_explosive"}, {"targetname", "wall"}, {"origin", "0 900 0"}});
    thing({{"classname", "trigger_objective_info"}, {"target", "wall"}, {"shortname", "Old Wall"}, {"origin", "0 900 0"}});
    thing({{"classname", "team_WOLF_checkpoint"}, {"origin", "0 1200 0"}});
    thing({{"classname", "trigger_flagonly_multiple"}, {"spawnflags", "1"}, {"origin", "0 1500 0"}});
    Graph graph;
    std::set<std::string> titles;
    for (int turn = 0; turn < 20; ++turn) {
        const auto ideas = script_ideas(map, graph);
        if (ideas.empty()) break;
        INFO(ideas[0].title);
        CHECK(titles.insert(ideas[0].title).second);
        CHECK_FALSE(ideas[0].why.empty());
        for (const ScriptIdea::Name& n : ideas[0].names) {
            for (Entity& e : map.entities) if (e.id == n.id) e.keys.push_back({n.key, n.value});
        }
        const auto made = add_idea(graph, ideas[0]);
        REQUIRE(made);
        CHECK(made->size() == ideas[0].chains.size());
        const MapNames names = MapNames::from(map);
        for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
            for (const GraphProblem& p : check_graph(graph, compile_graph(graph, catalogue(), game), {&catalogue(), game, &names, {}, {}, {}})) {
                INFO(p.message);
                CHECK(p.severity < Severity::warning);
            }
        }
    }
    CHECK(script_ideas(map, graph).empty());
    CHECK(titles == std::set<std::string>{"Set up the match", "Open gate with button_1", "Open far_gate when a player comes near", "Move lift to and fro", "Tell everybody when Old Wall is destroyed", "Tell everybody who takes checkpoint_1",
                                          "Win when the Allies bring it to flagonly_multiple_1", "Tell players what to do when they spawn"});
}

TEST_CASE("Mistakes in a script can be repaired with one click", "[script][assist]") {
    World w;
    GraphNode* move = w.graph.change(w.last);
    move->args[0] = "gate_tpo";
    CHECK(w.fix("gate_tpo") == "Change to \"gate_top\"");
    CHECK(w.graph.find(w.last)->args[0] == "gate_top");
    w.graph.change(w.last)->name = "gotomaker";
    CHECK(w.fix("no action 'gotomaker'") == "Change to \"gotomarker\"");
    CHECK(w.graph.find(w.last)->name == "gotomarker");

    // The same value twice: only the wrong one changes.
    w.graph.change(w.last)->name = "startanimation";
    w.graph.change(w.last)->args = {"0", "0", "15"};
    CHECK(w.fix("does not work for count") == "Change to \"20\"");
    CHECK(w.graph.find(w.last)->args == std::vector<std::string>{"0", "20", "15"});
    // Fog as older versions wrote it.
    w.graph.change(w.last)->name = "setglobalfog";
    w.graph.change(w.last)->args = {"0", "1000", "0.5", "0.4", "0.3", "4096"};
    CHECK(w.fix("in brackets") == "Add the brackets");
    CHECK(w.graph.find(w.last)->args == std::vector<std::string>{"0", "1000", "(", "0.5", "0.4", "0.3", ")", "4096"});
    // A thing that this action does not switch.
    w.graph.change(w.last)->name = "enablespeaker";
    w.graph.change(w.last)->args = {"siren"};
    CHECK(w.fix("is a target_speaker") == "Change to \"alertentity\"");
    CHECK(w.graph.find(w.last)->name == "alertentity");
    w.graph.change(w.last)->name = "gotomarker";
    w.graph.change(w.last)->args = {"gate_top", "100", "wait"};

    // An event that nobody has.
    for (const auto& n : w.graph.nodes) {
        if (n->name == "trigger" && n->kind == NodeKind::action) {
            w.graph.change(n->id)->args[1] = "self_destruct";
            break;
        }
    }
    CHECK(w.fix("has no event 'trigger self_destruct'") == "Add that event");
    CHECK(w.fix("has no event 'trigger self_destruct'") == "no such problem");
    CHECK(std::any_of(w.graph.nodes.begin(), w.graph.nodes.end(), [](const auto& n) { return n->kind == NodeKind::event && n->block == "gate" && n->args == std::vector<std::string>{"self_destruct"}; }));

    // A number that does not exist.
    GraphNode set;
    set.name = "accum", set.args = {"$shots", "inc", "1"};
    const NodeId id = w.graph.add(set);
    REQUIRE(w.graph.connect({w.last, id, 0, 0}));
    CHECK(w.fix("no number called 'shots'") == "Make the number \"shots\"");
    CHECK(w.graph.variable("shots"));
    // A move that would be skipped.
    w.graph.change(w.last)->args = {"gate_top", "100"};
    GraphNode again;
    again.name = "gotomarker", again.args = {"gate_top", "50"};
    const NodeId second = w.graph.add(again);
    REQUIRE(w.graph.connect({id, second, 0, 0}));
    CHECK(w.fix("skips this move") == "Let the move before wait");
    CHECK(w.graph.find(w.last)->args.back() == "wait");
    // Alone on the canvas.
    GraphNode lost;
    lost.name = "wait", lost.args = {"50"};
    w.graph.add(lost);
    CHECK(w.fix("No event leads to this node") == "Delete it");
    for (const GraphProblem& p : w.problems()) CHECK((p.severity != Severity::error || (UNSCOPED_INFO(p.message), false)));
}

TEST_CASE("A graph tells what starts what, and says it in words", "[script][assist]") {
    World w;
    const auto told = told_events(w.graph);
    REQUIRE(told.size() == 1);
    CHECK(told[0].second == w.event);
    CHECK(w.graph.find(told[0].first)->name == "trigger");
    CHECK(in_words(w.graph, w.event, catalogue()) == "When it is told to (open_up):\n   Move to: gate_top  100  wait");
    CHECK(in_words(w.graph, w.last, catalogue()).empty());
    // A ring comes to an end.
    REQUIRE_FALSE(w.graph.connect({w.last, w.last, 0, 0}));
    GraphNode wait;
    wait.name = "wait", wait.args = {"50"};
    const NodeId id = w.graph.add(wait);
    REQUIRE(w.graph.connect({w.last, id, 0, 0}));
    REQUIRE(w.graph.connect({id, w.last, 0, 0}));
    CHECK(in_words(w.graph, w.event, catalogue()).find("above") != std::string::npos);
    // self is whoever the event belongs to.
    Graph g = import_script(parse_script("a\n{\n\tspawn\n\t{\n\t\ttrigger self go\n\t}\n\ttrigger go\n\t{\n\t}\n}\nb\n{\n\ttrigger go\n\t{\n\t}\n}\n").script);
    const auto self = told_events(g);
    REQUIRE(self.size() == 1);
    CHECK(g.find(self[0].second)->block == "a");
}

TEST_CASE("A name changes in the map and in the script at once", "[script][names]") {
    MapDocument document;
    MapEdit edit(document, "things");
    const auto thing = [&](std::initializer_list<std::pair<const char*, const char*>> keys) {
        const auto id = edit.add_entity("info_null");
        REQUIRE(id);
        for (const auto& [key, value] : keys) REQUIRE(edit.set_key(*id, key, value));
        return *id;
    };
    const ObjectId gate = thing({{"classname", "script_mover"}, {"targetname", "gate"}, {"scriptname", "gate"}});
    const ObjectId button = thing({{"classname", "func_button"}, {"target", "Gate"}, {"message", "gate"}});
    const ObjectId sender = thing({{"classname", "target_script_trigger"}, {"target", "gate"}, {"ainame", "gate"}});
    const ObjectId spawn = thing({{"classname", "team_WOLF_objective"}, {"description", "Old City"}});
    Graph graph = import_script(parse_script("gate\n{\n\ttrigger gate\n\t{\n\t\tsetstate gate default\n\t\tplaysound gate\n\t}\n}\nother\n{\n\tspawn\n\t{\n\t\ttrigger gate gate\n\t\tsetautospawn \"Old City\" 0\n\t\tset\n\t\t{\n\t\t\ttarget gate\n\t\t\tmessage gate\n\t\t}\n\t}\n}\n").script);
    graph.variables = {{"hits", "gate", 0, ""}};

    CHECK_FALSE(bad_new_name(document.content(), graph, catalogue(), "gate", "").empty());
    CHECK_FALSE(bad_new_name(document.content(), graph, catalogue(), "gate", "big gate").empty());
    CHECK_FALSE(bad_new_name(document.content(), graph, catalogue(), "gate", "other").empty()); // a script has it
    CHECK_FALSE(bad_new_name(document.content(), graph, catalogue(), "nothing", "x").empty());
    CHECK_FALSE(bad_new_name(document.content(), graph, catalogue(), "game_manager", "x").empty());
    CHECK(bad_new_name(document.content(), graph, catalogue(), "Old City", "New City").empty());

    const auto done = rename_everywhere(document, edit, graph, catalogue(), "gate", "main_gate");
    REQUIRE(done);
    CHECK(done->map == 4);
    CHECK(done->script == 5);
    REQUIRE(rename_everywhere(document, edit, graph, catalogue(), "Old City", "New City"));
    const auto value = [&](ObjectId id, const char* key) { return *document.content().entities[document.locate(id).entity].find(key); };
    CHECK(value(gate, "targetname") == "main_gate");
    CHECK(value(gate, "scriptname") == "main_gate");
    CHECK(value(button, "target") == "main_gate");
    CHECK(value(button, "message") == "gate"); // only text
    CHECK(value(sender, "target") == "gate");  // the name of a trigger
    CHECK(value(sender, "ainame") == "main_gate");
    CHECK(value(spawn, "description") == "New City");
    CHECK(graph.variables[0].owner == "main_gate");
    const std::string text = write_script(compile_graph(graph, catalogue(), GameKind::etlegacy).script);
    INFO(text);
    for (const char* s : {"trigger gate\n", "setstate main_gate default", "playsound gate", "trigger main_gate gate", "setautospawn \"New City\" 0", "message gate"}) CHECK(text.find(s) != std::string::npos);
}

TEST_CASE("Nodes are found by any of their words", "[script][names]") {
    World w;
    CHECK(find_nodes(w.graph, catalogue(), "").empty());
    REQUIRE(find_nodes(w.graph, catalogue(), "gate_top 100").size() == 1);
    CHECK(find_nodes(w.graph, catalogue(), "GATE_TOP")[0].node == w.last);
    CHECK(find_nodes(w.graph, catalogue(), "move to").size() == 1); // its plain title
    CHECK(find_nodes(w.graph, catalogue(), "gate_top nothing").empty());
    CHECK(find_nodes(w.graph, catalogue(), "g", 2).size() == 2);
}

TEST_CASE("Every ready-made script works without a mistake", "[script][names][recipes]") {
    MapContent map;
    const auto thing = [&](std::initializer_list<std::pair<const char*, const char*>> keys) {
        Entity e;
        e.id = map.next_id++;
        for (const auto& [key, value] : keys) e.keys.push_back({key, value});
        map.entities.push_back(e);
    };
    thing({{"classname", "worldspawn"}});
    thing({{"classname", "script_multiplayer"}, {"scriptname", "game_manager"}});
    thing({{"classname", "script_mover"}, {"targetname", "lift"}, {"scriptname", "lift"}, {"origin", "0 500 0"}});
    for (const char* name : {"thing_1", "thing_2", "thing_3", "thing_4"}) thing({{"classname", "func_button"}, {"targetname", name}, {"origin", "0 0 0"}});
    for (const char* name : {"mark_1", "mark_2"}) thing({{"classname", "path_corner"}, {"targetname", name}, {"origin", "0 0 100"}});
    const MapNames names = MapNames::from(map);
    Graph all;
    std::set<std::string> ids;
    for (const ScriptRecipe& recipe : script_recipes()) {
        INFO(recipe.id);
        CHECK(ids.insert(recipe.id).second);
        std::vector<std::string> answers;
        int things = 0, marks = 0;
        for (const ScriptArg& ask : recipe.asks) {
            answers.push_back(ask.type == ArgType::entity ? "thing_" + std::to_string(++things) : ask.type == ArgType::marker ? "mark_" + std::to_string(++marks) : ask.type == ArgType::scriptname ? "lift" : ask.preset);
        }
        CHECK(recipe_problem(recipe, answers).empty());
        CHECK_FALSE(recipe_problem(recipe, {}).empty());
        for (const bool together : {false, true}) {
            Graph fresh;
            Graph& g = together ? all : fresh;
            const auto made = add_recipe(g, recipe, answers);
            REQUIRE(made);
            CHECK_FALSE(made->empty());
            if (together) continue; // together some of them wait in the same script
            for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
                for (const GraphProblem& p : check_graph(g, compile_graph(g, catalogue(), game), {&catalogue(), game, &names, {}, {}, {}})) {
                    INFO(p.message);
                    CHECK(p.severity < Severity::warning);
                }
            }
        }
    }
}
