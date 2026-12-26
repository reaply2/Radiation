// Writing a script as text: the text and the graph stay in step, and the
// editor knows what stands where.
#include "core/file_io.h"
#include "core/platform.h"
#include "script/node_list.h"
#include "script/text_code.h"
#include "script/text_sync.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <random>
#include <set>

using namespace spline;
namespace fs = std::filesystem;

namespace {

const ScriptCatalogue& catalogue() {
    static const ScriptCatalogue loaded = [] {
        auto result = ScriptCatalogue::load(fs::path(SPLINE_DATA) / "catalogue");
        if (!result) FAIL(result.error().text());
        return std::move(*result);
    }();
    return loaded;
}

const std::string plain = R"(// The gate
game_manager
{
	spawn
	{
		wm_axis_respawntime 30 // seconds
		wm_allied_respawntime 20
		wait 500
	}

	trigger opened
	{
		wm_announce "The gate is open!"
		wm_setwinner 1
	}
}

gate
{
	trigger open
	{
		// slowly
		faceangles 0 90 0 2000
		playsound sound/gate.wav
		wait 2000
		trigger game_manager opened
	}
}
)";

std::string written(const Graph& g) { return compile_graph(g, catalogue(), GameKind::etlegacy).text; }

std::string changed(std::string text, std::string_view from, std::string_view to) {
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

TextSync sync(const Graph& g, const std::string& text, bool apart = false) { return sync_text(g, text, catalogue(), GameKind::etlegacy, apart); }

const GraphNode* named(const Graph& g, std::string_view name, std::size_t which = 0) {
    for (const auto& n : g.nodes) if (n->name == name && which-- == 0) return n.get();
    return nullptr;
}

std::set<NodeId> ids(const Graph& g) {
    std::set<NodeId> out;
    for (const auto& n : g.nodes) out.insert(n->id);
    return out;
}

// The gate with an If, a named number and a group.
Graph with_nodes() {
    Graph g = import_script(parse_script(plain).script);
    g.variables.push_back({"hits", "gate", 0, ""});
    const NodeId sound = named(g, "playsound")->id, wait = named(g, "wait", 1)->id;
    const auto put = [&](NodeKind kind, std::string name, std::vector<std::string> args) {
        GraphNode n;
        n.kind = kind, n.name = std::move(name), n.args = std::move(args);
        return g.add(std::move(n));
    };
    const NodeId count = put(NodeKind::action, "accum", {"$hits", "inc", "1"});
    const NodeId branch = put(NodeKind::flow, "branch", {"$hits", "==", "3"});
    const NodeId yes = put(NodeKind::action, "wm_announce", {"Three times!"});
    const NodeId no = put(NodeKind::action, "stopsound", {});
    REQUIRE(g.connect({sound, count, 0, 0}));
    REQUIRE(g.connect({count, branch, 0, 0}));
    REQUIRE(g.connect({branch, yes, 0, 0}));
    REQUIRE(g.connect({branch, no, 1, 0}));
    REQUIRE(g.connect({yes, wait, 0, 0}));
    REQUIRE(g.connect({no, wait, 0, 0}));
    arrange(g);
    add_group(g, {count, branch, yes, no}, "Counting");
    return g;
}

} // namespace

TEST_CASE("Text changes only the nodes it is about", "[text][sync]") {
    const Graph g = import_script(parse_script(plain).script);
    REQUIRE(written(g) == plain);
    const auto try_it = [&](const std::string& text) {
        const TextSync s = sync(g, text);
        INFO(text);
        REQUIRE(s.state == TextSync::State::done);
        CHECK_FALSE(s.replaced);
        CHECK(s.compiled.text == text); // to the last space
        return s.graph;
    };
    SECTION("nothing") { CHECK(ids(try_it(plain)) == ids(g)); }
    SECTION("a setting") {
        const Graph now = try_it(changed(plain, "wait 2000", "wait 2500"));
        CHECK(ids(now) == ids(g));
        CHECK(now.find(named(g, "wait", 1)->id)->args == std::vector<std::string>{"2500"});
    }
    SECTION("only spaces and comments") {
        CHECK(ids(try_it(changed(plain, "\t\twait 2000\n", "\n\n\t\twait    2000   \n"))) == ids(g));
        const Graph now = try_it(changed(plain, "// slowly", "// fast"));
        CHECK(ids(now) == ids(g));
        CHECK(named(now, "faceangles")->comments == std::vector<std::string>{"// fast"});
    }
    SECTION("a new line in the middle, at the start and at the end") {
        for (const auto& [before, name] : {std::pair<const char*, const char*>{"\t\twait 2000", "playsound"}, {"\t\t// slowly", ""}, {"\t}\n}\n", "trigger"}}) {
            std::string text = plain;
            text.insert(text.rfind(before), "\t\thalt\n");
            const Graph now = try_it(text);
            CHECK(now.nodes.size() == g.nodes.size() + 1);
            const NodeId made = named(now, "halt")->id;
            const auto from = std::find_if(now.wires.begin(), now.wires.end(), [&](const GraphWire& w) { return w.to == made; });
            REQUIRE(from != now.wires.end());
            if (*name) CHECK(now.find(from->from)->name == name);
            else CHECK(now.find(from->from)->kind == NodeKind::event);
            // Nodes do not lie on each other.
            for (const auto& n : now.nodes) if (n->id != made) CHECK((n->x != now.find(made)->x || n->y >= now.find(made)->y + 30 || n->y + node_size(*n).h <= now.find(made)->y));
        }
    }
    SECTION("a line goes") {
        const Graph now = try_it(changed(plain, "\t\tplaysound sound/gate.wav\n", ""));
        CHECK(now.nodes.size() == g.nodes.size() - 1);
        CHECK(now.next(named(g, "faceangles")->id) == named(g, "wait", 1)->id);
    }
    SECTION("lines change places") {
        const Graph now = try_it(changed(changed(plain, "\t\tplaysound sound/gate.wav\n", ""), "\t\twait 2000\n", "\t\twait 2000\n\t\tplaysound sound/gate.wav\n"));
        CHECK(now.nodes.size() == g.nodes.size());
    }
    SECTION("a name while it is written") {
        // Each letter is one step, and the node stays the same one.
        Graph now = g;
        const NodeId id = named(g, "playsound")->id;
        std::string text = changed(plain, "playsound sound/gate.wav", "x");
        for (const char* name : {"s", "st", "stop", "stopsound"}) {
            const TextSync s = sync(now, changed(text, "\t\tx\n", "\t\t" + std::string(name) + "\n"));
            REQUIRE(s.state == TextSync::State::done);
            now = s.graph;
            REQUIRE(now.find(id));
            CHECK(now.find(id)->name == name);
        }
    }
    SECTION("events and scripts with other names") {
        const NodeId event = named(g, "trigger")->id;
        Graph now = try_it(changed(plain, "trigger open\n", "trigger open_it\n"));
        CHECK(ids(now) == ids(g));
        now = try_it(changed(plain, "\ngate\n", "\ndoor\n"));
        CHECK(ids(now) == ids(g));
        CHECK(now.find(named(g, "faceangles")->id));
        CHECK(now.find(event));
    }
    SECTION("new events and scripts") {
        const Graph now = try_it(changed(plain, "\ngate\n{", "\nlift\n{\n\tspawn\n\t{\n\t\twait 50\n\t}\n}\n\ngate\n{\n\tdeath\n\t{\n\t\tremove\n\t}\n"));
        CHECK(now.nodes.size() == g.nodes.size() + 4);
        for (const NodeId id : ids(g)) CHECK(now.find(id));
        CHECK(now.blocks.size() == 3);
    }
    SECTION("an event and a script go") {
        CHECK(try_it(plain.substr(0, plain.find("\ngate"))).nodes.size() == 7);
        CHECK(try_it(changed(plain, "\n\ttrigger opened\n\t{\n\t\twm_announce \"The gate is open!\"\n\t\twm_setwinner 1\n\t}\n", "")).nodes.size() == g.nodes.size() - 3);
        CHECK(try_it("").nodes.empty());
    }
    SECTION("the order counts") {
        const std::string twice = changed(plain, "\tspawn\n\t{\n", "\tdeath\n\t{\n\t}\n\n\tspawn\n\t{\n");
        const Graph now = try_it(twice);
        CHECK(now.nodes[0]->name == "death");
    }
    SECTION("other line ends") {
        std::string dos;
        for (const char c : plain) dos += c == '\n' ? "\r\n" : std::string(1, c);
        const Graph from = import_script(parse_script(dos).script);
        const std::string text = changed(dos, "wait 2000", "wait 1");
        const TextSync s = sync(from, text);
        REQUIRE(s.state == TextSync::State::done);
        CHECK(s.compiled.text == text);
    }
    SECTION("an empty script") {
        const TextSync s = sync(Graph(), plain);
        REQUIRE(s.state == TextSync::State::done);
        CHECK(s.compiled.text == plain);
    }
}

TEST_CASE("Unfinished text changes nothing and says where", "[text][sync]") {
    const Graph g = import_script(parse_script(plain).script);
    const TextSync s = sync(g, changed(plain, "gate is open!\"", "gate is open!"));
    CHECK(s.state == TextSync::State::broken);
    REQUIRE(!s.problems.empty());
    CHECK(s.problems[0].line > 0);
    CHECK(sync(g, plain.substr(0, plain.size() - 2)).state == TextSync::State::broken);
}

TEST_CASE("Logic nodes, named numbers and groups stay when text changes around them", "[text][sync]") {
    const Graph g = with_nodes();
    const std::string text = written(g);
    INFO(text);
    const auto flow = [&](const Graph& now) {
        REQUIRE(named(now, "branch"));
        CHECK(named(now, "branch")->id == named(g, "branch")->id);
        CHECK(named(now, "accum")->args[0] == "$hits");
        CHECK(std::any_of(now.nodes.begin(), now.nodes.end(), [](const auto& n) { return n->kind == NodeKind::frame && n->text == "Counting"; }));
    };
    REQUIRE(sync(g, text).state == TextSync::State::done);
    SECTION("settings on both sides of an If") {
        const TextSync s = sync(g, changed(changed(changed(text, "Three times!", "Three!"), "wait 2000", "wait 3000"), "inc 1", "inc 2"));
        REQUIRE(s.state == TextSync::State::done);
        flow(s.graph);
        CHECK(ids(s.graph) == ids(g));
        CHECK(named(s.graph, "wm_announce", 1)->args[0] == "Three!");
        CHECK(named(s.graph, "accum")->args == std::vector<std::string>{"$hits", "inc", "2"});
    }
    SECTION("new lines on both sides of an If") {
        for (const char* where : {"\t\twm_announce \"Three times!\"\n", "\t\tstopsound\n", "\t\twait 2000\n", "\t\taccum 0 inc 1\n"}) {
            const TextSync s = sync(g, changed(text, where, "\t\thalt\n" + std::string(where)));
            INFO(where);
            REQUIRE(s.state == TextSync::State::done);
            flow(s.graph);
            CHECK(s.graph.nodes.size() == g.nodes.size() + 1);
        }
    }
    SECTION("the number of a buffer means the number with that name") {
        const TextSync s = sync(g, changed(text, "\t\tstopsound\n", "\t\tstopsound\n\t\taccum 0 set 0\n"));
        REQUIRE(s.state == TextSync::State::done);
        CHECK(named(s.graph, "accum", 1)->args == std::vector<std::string>{"$hits", "set", "0"});
    }
    SECTION("lines that a node writes") {
        const TextSync s = sync(g, changed(text, "abort_if_not_equal 3", "abort_if_not_equal 4"));
        CHECK(s.state == TextSync::State::owned);
        CHECK(s.owner == named(g, "branch")->id);
        CHECK(s.line > 0);
        CHECK(s.can_take_apart);
        const TextSync apart = sync(g, changed(text, "abort_if_not_equal 3", "abort_if_not_equal 4"), true);
        REQUIRE(apart.state == TextSync::State::done);
        CHECK(apart.compiled.text.find("abort_if_not_equal 4") != std::string::npos);
        CHECK_FALSE(named(apart.graph, "branch"));
        // The other script keeps its nodes.
        CHECK(apart.graph.find(named(g, "wm_setwinner")->id));
    }
    SECTION("a script gets another name with everything in it") {
        const TextSync s = sync(g, changed(text, "\ngate\n", "\ndoor\n"));
        REQUIRE(s.state == TextSync::State::done);
        flow(s.graph);
        CHECK(s.graph.variables[0].owner == "door");
    }
    SECTION("the event goes with everything in it") {
        const TextSync s = sync(g, text.substr(0, text.find("\ngate")));
        REQUIRE(s.state == TextSync::State::done);
        CHECK_FALSE(named(s.graph, "branch"));
    }
    SECTION("each line knows its node") {
        const TextSync s = sync(g, text);
        const auto line_of = [&](std::string_view what) { return static_cast<std::size_t>(1 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(text.find(what)), '\n')); };
        CHECK(s.lines[line_of("Three times!")].node == named(g, "wm_announce", 1)->id);
        CHECK_FALSE(s.lines[line_of("Three times!")].made);
        CHECK(s.lines[line_of("abort_if_not_equal 3")].node == named(g, "branch")->id);
        CHECK(s.lines[line_of("abort_if_not_equal 3")].made);
    }
}

TEST_CASE("Events by place and time stay nodes, and what they do can be written", "[text][sync]") {
    Graph g;
    GraphNode event, action;
    event.kind = NodeKind::event, event.name = "after", event.args = {"5"};
    action.name = "wm_announce", action.args = {"Go!"};
    const NodeId a = g.add(event), b = g.add(action);
    REQUIRE(g.connect({a, b, 0, 0}));
    const std::string text = written(g);
    INFO(text);
    const TextSync s = sync(g, changed(text, "\t\twm_announce Go!\n", "\t\twm_announce \"Go on!\"\n\t\twm_setwinner 0\n"));
    REQUIRE(s.state == TextSync::State::done);
    CHECK(s.graph.nodes.size() == 3);
    CHECK(s.graph.find(b)->args[0] == "Go on!");
    const TextSync no = sync(g, changed(text, "wait 5000", "wait 6000"));
    CHECK(no.state == TextSync::State::owned);
    CHECK_FALSE(no.can_take_apart); // nothing would start it
}

TEST_CASE("Changes of the text and of the nodes at the same time", "[text][sync]") {
    CHECK(join_texts("a\nb\nc\nd\n", "a\nB\nc\nd\n", "a\nb\nc\nD\n") == "a\nB\nc\nD\n");
    CHECK(join_texts("a\nb\nc\nd\n", "a\nb\nc\nD\n", "x\na\nb\nc\nd\n") == "x\na\nb\nc\nD\n");
    CHECK(join_texts("a\nb\n", "a\nb\n", "c\n") == "c\n");
    CHECK_FALSE(join_texts("a\nb\nc\n", "a\nX\nc\n", "a\nY\nc\n"));
}

TEST_CASE("Any text is taken as it is, or refused", "[text][sync][fuzz]") {
    std::mt19937 random(7);
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(random()) % n; };
    const Graph graphs[] = {import_script(parse_script(plain).script), with_nodes()};
    std::size_t done = 0, exact = 0;
    for (int turn = 0; turn < 1500; ++turn) {
        const Graph& g = graphs[turn % 2];
        std::string text = written(g);
        std::vector<std::string> lines;
        for (std::size_t at = 0; at < text.size();) {
            const std::size_t end = text.find('\n', at);
            lines.push_back(text.substr(at, end - at + 1));
            at = end + 1;
        }
        for (std::size_t n = 1 + pick(3); n > 0; --n) {
            const std::size_t at = pick(lines.size()), to = pick(lines.size());
            switch (pick(5)) {
            case 0: lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(at)); break;
            case 1: lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), lines[to]); break;
            case 2: std::swap(lines[at], lines[to]); break;
            case 3: lines[at].insert(pick(lines[at].size()), 1, " \"ax0{}/$\t"[pick(10)]); break;
            case 4: lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), "\t\taccum 1 inc 1\n"); break;
            }
        }
        text.clear();
        for (const std::string& l : lines) text += l;
        INFO(text);
        const bool apart = pick(2) == 0;
        const TextSync s = sync(g, text, apart);
        if (s.state != TextSync::State::done) {
            CHECK((s.state == TextSync::State::owned || parse_script(text).script.broken));
            CHECK((turn % 2 == 1 || s.state == TextSync::State::broken)); // plain nodes can say everything
            continue;
        }
        ++done;
        exact += s.compiled.text == text;
        CHECK(written(s.graph) == s.compiled.text);
        if (!s.replaced) {
            CHECK(s.text == text);
            if (turn % 2 == 0) CHECK(s.compiled.text == text);
        } else {
            CHECK(s.text == s.compiled.text);
        }
        // Once more changes nothing.
        const TextSync again = sync(s.graph, s.text);
        CHECK(again.state == TextSync::State::done);
        CHECK(ids(again.graph) == ids(s.graph));
        std::set<NodeId> seen;
        for (const auto& n : s.graph.nodes) CHECK(seen.insert(n->id).second);
        for (const GraphWire& w : s.graph.wires) CHECK((s.graph.find(w.from) && s.graph.find(w.to)));
    }
    CHECK(done > 400);
    CHECK(exact > 300);
}

// ---- The editor

namespace {

using Level = TextPlace::Level;

struct Words { // as the game reads them, and as the editor does
    std::vector<std::string> list;
    explicit Words(const Script& s) {
        for (const ScriptBlock& b : s.blocks) {
            list.push_back("script " + b.name);
            for (const ScriptHandler& h : b.handlers) {
                list.push_back("event " + h.event + " " + std::to_string(h.line));
                for (const std::string& p : h.params) list.push_back("param " + p);
                for (const ScriptAction& a : h.actions) {
                    list.push_back("action " + a.name + " " + std::to_string(a.line));
                    for (const std::string& v : a.args) list.push_back("arg " + v);
                }
            }
        }
    }
    explicit Words(const TextBuffer& b) {
        std::vector<TextPiece> pieces;
        for (std::size_t i = 0; i < b.lines(); ++i) {
            read_text_line(b.line(i), b.place(i), &pieces);
            for (const TextPiece& p : pieces) {
                if (p.ink == Ink::comment || p.ink == Ink::brace) continue;
                const std::string raw(b.line(i).substr(p.begin, p.end - p.begin));
                const auto words = split_script_words(raw);
                const std::string word = words.empty() ? "" : words[0], line = " " + std::to_string(i + 1);
                switch (p.level) {
                case Level::script: if (!iequals(word, "entity")) list.push_back("script " + word); break;
                case Level::event: list.push_back("event " + word + line); break;
                case Level::event_open: list.push_back("param " + word); break;
                case Level::action: list.push_back("action " + word + line); break;
                case Level::args: if (!word.empty()) list.push_back("arg " + word); break;
                case Level::key:
                case Level::value: list.push_back("arg " + word); break;
                default: break;
                }
            }
        }
    }
};

struct Typist { // writes where | stands
    TextBuffer b;
    TextCaret c;
    explicit Typist(std::string text) {
        const std::size_t at = text.find('|');
        if (at != std::string::npos) text.erase(at, 1);
        b.set(std::move(text));
        c.at = c.anchor = std::min(at, b.size());
    }
    Typist& type(std::string_view text) {
        for (const char k : text) k == '\n' ? type_enter(b, c) : type_text(b, c, std::string_view(&k, 1));
        return *this;
    }
    std::string shown() const { return std::string(b.text()).insert(c.at, 1, '|'); }
};

struct Asked {
    TextBuffer b;
    std::vector<TextEntry> outline;
    MapNames names;
    TextHelp help;
    std::size_t at;
    explicit Asked(const std::string& text, GameKind game = GameKind::etlegacy) {
        const Typist t(text);
        b.set(t.b.text());
        at = t.c.at;
        outline = text_outline(b);
        names.scriptnames = {{"door", "func_door_rotating", 0}, {"wall", "func_explosive", 0}};
        names.targetnames = {{"lift_bottom", "path_corner", 0}, {"lift_top", "path_corner", 0}};
        help.catalogue = &catalogue(), help.game = game, help.names = &names, help.outline = &outline;
    }
    std::vector<TextOffer> list() const { return suggest(b, at, help); }
    std::string first() const {
        const auto l = list();
        return l.empty() ? "" : l[0].word;
    }
    bool has(const std::string& word) const {
        const auto l = list();
        return std::any_of(l.begin(), l.end(), [&](const TextOffer& s) { return s.word == word; });
    }
};

std::string in_event(const std::string& line) { return "gate\n{\n\ttrigger open\n\t{\n" + line + "\n\t}\n\n\tspawn\n\t{\n\t}\n}\n\ngame_manager\n{\n\tspawn\n\t{\n\t}\n\n\ttrigger opened\n\t{\n\t}\n}\n"; }

} // namespace

TEST_CASE("The editor reads words as the game does", "[text][code][fuzz]") {
    const std::string seeds[] = {plain, "// c\nentity Wall { SPAWN { set\n{\n\torigin \"0 0 8\"\n\thealth 10\n}\n} pain 100\n{\n} }\n/* a\n b */ x\n{ trigger a { wm_announce \"a \\\"b \\\" c\" wait\n accum 1 \"\" wait 5 /* x\n y */ 6\n } }\n", written(with_nodes())};
    std::mt19937 random(3);
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(random()) % n; };
    std::size_t read = 0;
    for (int turn = 0; turn < 3000; ++turn) {
        TextBuffer b;
        b.set(seeds[turn % 3]);
        for (std::size_t n = turn < 3 ? 0 : 1 + pick(5); n > 0; --n) {
            const std::size_t at = pick(b.size() + 1), end = std::min(b.size(), at + (pick(2) ? pick(12) : 0));
            const char* with[] = {"\"", "{", "}", " ", "\n", "//", "/*", "*/", "\\\"", "set", "x", "\t", "\xE9", "\n\n", ""};
            b.replace(at, end, with[pick(std::size(with))], at, at);
        }
        // Reading only what changed gives the same as reading all of it.
        TextBuffer fresh;
        fresh.set(b.text());
        REQUIRE(fresh.lines() == b.lines());
        for (std::size_t i = 0; i < b.lines(); ++i) {
            REQUIRE(fresh.begin(i) == b.begin(i));
            REQUIRE(fresh.place(i) == b.place(i));
        }
        INFO(b.text());
        const ParsedScript parsed = parse_script(b.text());
        // A text over several lines has a piece on each of them.
        bool long_text = false;
        for (std::size_t i = 0; i < b.lines(); ++i) long_text |= b.place(i).quote;
        if (!parsed.script.broken && !long_text && b.text().find('\xE9') == std::string::npos) {
            ++read;
            CHECK(Words(b).list == Words(parsed.script).list);
        }
        // Tidy keeps every word and comment.
        const std::string tidy = tidy_script(b.text());
        const ParsedScript again = parse_script(tidy);
        CHECK(again.script.broken == parsed.script.broken);
        if (!parsed.script.broken) CHECK(same_meaning(parsed.script, again.script));
        CHECK(tidy_script(tidy) == tidy);
        // Nothing can be asked that makes it fall over.
        const auto outline = text_outline(b);
        MapNames names;
        TextHelp help{&catalogue(), GameKind::etlegacy, &names, &outline, {}, {}, {}};
        for (int i = 0; i < 6; ++i) {
            const std::size_t at = pick(b.size() + 1);
            const TextSpot spot = text_spot(b, at);
            CHECK(spot.begin <= at);
            CHECK(spot.end >= at);
            static_cast<void>(suggest(b, at, help, 5));
            static_cast<void>(arg_help(b, at, help));
            static_cast<void>(word_help(b, at, help));
            static_cast<void>(find_meaning(b, at, help));
            static_cast<void>(other_bracket(b, at));
            CHECK(b.next(b.before(at)) >= std::min(at, b.size()));
        }
        const std::string now = b.text();
        std::size_t caret = 0;
        while (b.undo(caret)) {}
        CHECK(b.text() == seeds[turn % 3]);
        while (b.redo(caret)) {}
        CHECK(b.text() == now);
    }
    CHECK(read > 300);
}

TEST_CASE("Typing puts brackets, quotes and depth where they belong", "[text][code]") {
    CHECK(Typist("|").type("gate\nspawn\nwait 5").shown() == "gate\n{\n\tspawn\n\t{\n\t\twait 5|\n\t}\n}");
    CHECK(Typist("a\n{\n\tspawn\n|\n}\n").type("{").shown() == "a\n{\n\tspawn\n\t{\n\t\t|\n\t}\n}\n");
    CHECK(Typist("a\n{\n\tspawn\n\t{\n\t\twait 5|\n\t}\n}\n").type("\nhalt").shown() == "a\n{\n\tspawn\n\t{\n\t\twait 5\n\t\thalt|\n\t}\n}\n");
    CHECK(Typist("a\n{\n\tspawn\n\t{\n\t\tset|\n\t}\n}\n").type("\norigin").shown() == "a\n{\n\tspawn\n\t{\n\t\tset\n\t\t{\n\t\t\torigin|\n\t\t}\n\t}\n}\n");
    CHECK(Typist("a\n{\n\tspawn\n\t{\n\t\twm_announce |\n\t}\n}\n").type("\"Hi there\"").shown() == "a\n{\n\tspawn\n\t{\n\t\twm_announce \"Hi there\"|\n\t}\n}\n");
    CHECK(Typist("a\n{\n\tspawn\n\t{\n\t\twait 5\n\t\t\t\t|\n").type("}").shown() == "a\n{\n\tspawn\n\t{\n\t\twait 5\n\t}|\n");
    // Quotes in a comment are only letters.
    CHECK(Typist("// |").type("\"a{").shown() == "// \"a{|");

    Typist t("a\nb\nc|\n");
    move_lines(t.b, t.c, false);
    CHECK(t.shown() == "a\nc|\nb\n");
    move_lines(t.b, t.c, true);
    CHECK(t.shown() == "a\nb\nc|\n");
    copy_lines(t.b, t.c);
    CHECK(t.shown() == "a\nb\nc\nc|\n");
    delete_lines(t.b, t.c);
    CHECK(t.shown() == "a\nb\nc\n|");
    t.c = {0, 3};
    comment_lines(t.b, t.c);
    CHECK(t.b.text() == "// a\n// b\nc\n");
    comment_lines(t.b, t.c);
    CHECK(t.b.text() == "a\nb\nc\n");
    CHECK(t.c.low() == 0);
    CHECK(t.c.high() == 3);
    indent_lines(t.b, t.c, false);
    CHECK(t.b.text() == "\ta\n\tb\nc\n");
    indent_lines(t.b, t.c, true);
    CHECK(t.b.text() == "a\nb\nc\n");
    // Each of these was one step.
    std::size_t caret = 0;
    int steps = 0;
    while (t.b.undo(caret)) ++steps;
    CHECK(steps == 8);
    CHECK(t.b.text() == "a\nb\nc\n");

    Typist words("|");
    words.type("wait 500");
    CHECK(words.b.undo(caret));
    CHECK(words.b.text() == "wait");
    CHECK(tidy_script("a   \n{\nspawn\n  {\nwait 5  \n\n\n\n   halt\n}\n}\n\n\n") == "a\n{\n\tspawn\n\t{\n\t\twait 5\n\n\t\thalt\n\t}\n}\n");
}

TEST_CASE("Suggestions fit the place, the game and the map", "[text][code]") {
    SECTION("actions") {
        CHECK(Asked(in_event("\t\twm_ann|")).first() == "wm_announce");
        CHECK(Asked(in_event("\t\tgotm|")).first() == "gotomarker");
        CHECK(Asked(in_event("\t\twma|")).has("wm_announce"));
        CHECK(Asked(in_event("\t\tMove to|")).list().empty()); // two words are an action with a setting
        CHECK(Asked(in_event("\t\t|")).list().size() > 80);
        Asked usual(in_event("\t\t|"));
        usual.help.usual = {"wm_setwinner", "wait"};
        CHECK(usual.first() == "wm_setwinner");
        // Nothing left to add.
        CHECK(Asked(in_event("\t\thalt|")).list().empty());
        // Only what this game knows.
        for (const auto& [name, info] : catalogue().actions()) {
            if (info.original != info.legacy) CHECK(Asked(in_event("\t\t" + name.substr(0, name.size() - 1) + "|"), GameKind::et260b).has(name) == info.original);
        }
    }
    SECTION("settings") {
        CHECK(Asked(in_event("\t\tgotomarker |")).has("lift_top"));
        CHECK(Asked(in_event("\t\tgotomarker lift_t|")).first() == "lift_top");
        CHECK(Asked(in_event("\t\tgotomarker lift_top 100 |")).has("wait"));
        CHECK(Asked(in_event("\t\tgotomarker lift_top 100 wait |")).has("accel"));
        CHECK_FALSE(Asked(in_event("\t\tgotomarker lift_top 100 wait |")).has("wait"));
        CHECK(Asked(in_event("\t\ttrigger |")).first() == "self");
        CHECK(Asked(in_event("\t\ttrigger |")).has("game_manager"));
        CHECK(Asked(in_event("\t\ttrigger game_manager |")).first() == "opened");
        CHECK(Asked(in_event("\t\ttrigger self |")).first() == "open");
        CHECK(Asked(in_event("\t\taccum 1 |")).has("abort_if_equal"));
        CHECK(Asked(in_event("\t\taccum 1 ab|")).has("abort_if_equal"));
        CHECK_FALSE(Asked(in_event("\t\taccum 1 ab|")).has("inc"));
        CHECK(Asked(in_event("\t\twm_setwinner |")).list().size() >= 2);
        CHECK(Asked(in_event("\t\twait |")).first() == "1000");
        CHECK(Asked(in_event("\t\twm_announce \"wa|\"")).list().empty());
        Asked files(in_event("\t\tplaysound gate|"));
        const std::vector<std::string> sounds{"sound/movers/gate_open.wav", "sound/music.wav"};
        files.help.files = [&](ArgType t) { return t == ArgType::sound ? &sounds : nullptr; };
        CHECK(files.list().size() == 1);
        CHECK(files.first() == "sound/movers/gate_open.wav");
    }
    SECTION("events and scripts") {
        CHECK(Asked("door\n{\n\tsp|\n}\n").first() == "spawn");
        CHECK(Asked("door\n{\n\tspawn\n\t{\n\t}\n\n\t|\n}\n").has("trigger"));
        CHECK_FALSE(Asked("door\n{\n\tspawn\n\t{\n\t}\n\n\t|\n}\n").has("spawn"));
        CHECK(Asked("|").first() == "game_manager");
        CHECK(Asked("do|").first() == "door");
        // What another script calls and nobody listens to comes first.
        const Asked missing("door\n{\n\t|\n}\n\ngame_manager\n{\n\tspawn\n\t{\n\t\ttrigger door unlock\n\t}\n}\n");
        CHECK(missing.first() == "trigger unlock");
        CHECK(missing.list()[0].after == "\n\t{\n\t\t|\n\t}");
    }
    SECTION("nothing in comments") { CHECK(Asked(in_event("\t\t// wm_ann|")).list().empty()); }
}

TEST_CASE("The editor explains settings and finds what a name means", "[text][code]") {
    const auto at = arg_help(Asked(in_event("\t\tgotomarker lift_top 10|")).b, 0, {});
    CHECK_FALSE(at);
    const Asked a(in_event("\t\tgotomarker lift_top 10|"));
    const auto args = arg_help(a.b, a.at, a.help);
    REQUIRE(args);
    CHECK(args->now == 2);
    CHECK(args->parts[0] == "gotomarker");
    const Asked wait(in_event("\t\twait 15|00"));
    const auto word = word_help(wait.b, wait.at, wait.help);
    REQUIRE(word);
    CHECK(word->text.find("1.5 s") != std::string::npos);
    const Asked call(in_event("\t\ttrigger game_manager ope|ned"));
    const auto target = find_meaning(call.b, call.at, call.help);
    REQUIRE(target.line);
    CHECK(call.b.line(*target.line) == "\ttrigger opened");
    const Asked marker(in_event("\t\tgotomarker lift|_top 10"));
    CHECK(find_meaning(marker.b, marker.at, marker.help).thing == "lift_top");
    // Back to the place that calls it.
    const Asked back("a\n{\n\tspawn\n\t{\n\t\ttrigger a go\n\t}\n\ttrigger g|o\n\t{\n\t}\n}\n");
    CHECK(find_meaning(back.b, back.at, back.help).line == 4u);
    const std::size_t open = plain.find('{');
    TextBuffer b;
    b.set(plain);
    CHECK(other_bracket(b, open) == plain.find("\n}\n") + 1);
    CHECK(other_bracket(b, plain.find("\n}\n") + 1) == open);
}
