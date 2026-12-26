// Map scripts: the reader, the catalogue, the checks, the simulator and the graph.
#include "core/file_io.h"
#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/check.h"
#include "map/io.h"
#include "script/map_helpers.h"
#include "script/node_list.h"
#include "script/simulate.h"
#include "script/text_sync.h"
#include "map/site.h"
#include "map/scene.h"
#include "map/terrain.h"
#include "script/mission.h"
#include "script/vehicle.h"
#include "script/templates.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>

using namespace spline;
using json = nlohmann::json;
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

const char* const sample = R"(// My map

game_manager
{
	spawn
	{
		// Two objectives
		wm_number_of_objectives 2 // the wall and the documents
		wait 50
		/* a
		   long one */
		wm_announce "The \"big\" wall!"
	}

	trigger wall destroyed twice
	{
		accum 1 inc 1
		accum 1 abort_if_not_equal 2
		wm_setwinner 1
		// nothing after this
	}
}

entity Wall { SPAWN { set
{
	origin "0 0 8"
	health 10
}
} pain 100
{
} }
// the end
)";

} // namespace

TEST_CASE("A script is read as the game reads it", "[script]") {
    const ParsedScript parsed = parse_script(sample);
    CHECK(parsed.problems.empty());
    REQUIRE(parsed.script.blocks.size() == 2);
    const ScriptBlock& manager = parsed.script.blocks[0];
    CHECK(manager.name == "game_manager");
    CHECK(manager.line == 3);
    REQUIRE(manager.handlers.size() == 2);
    const ScriptHandler& spawn = manager.handlers[0];
    CHECK(spawn.param().empty());
    REQUIRE(spawn.actions.size() == 3);
    CHECK(spawn.actions[0].args == std::vector<std::string>{"2"});
    CHECK(spawn.actions[0].comments == std::vector<std::string>{"// Two objectives"});
    CHECK(spawn.actions[0].side_comment == "// the wall and the documents");
    CHECK(spawn.actions[2].args == std::vector<std::string>{"The \"big\" wall!"});
    CHECK(spawn.actions[2].comments.size() == 1);
    CHECK(manager.handlers[1].param() == "wall destroyed twice");
    CHECK(manager.handlers[1].end_comments.size() == 1);
    const ScriptBlock& wall = parsed.script.blocks[1];
    CHECK(wall.name == "Wall");
    REQUIRE(wall.handlers.size() == 2);
    CHECK(wall.handlers[0].actions.at(0).args == std::vector<std::string>{"origin", "0 0 8", "health", "10"});
    CHECK(parsed.script.find("WALL") == &wall);
}

TEST_CASE("An unedited script is written back byte for byte", "[script]") {
    for (std::string text : {std::string(sample), std::string(), std::string("a { spawn { wait 50 \n } }"), std::string("  // only a comment"), std::string("a\r\n{\r\n\tspawn\r\n\t{\r\n\t}\r\n}\r\n")}) {
        CHECK(write_script(parse_script(text).script) == text);
    }
}

TEST_CASE("An edited script keeps its meaning and its comments", "[script]") {
    Script script = parse_script(sample).script;
    for (ScriptBlock& block : script.blocks) {
        block.head.clear();
        for (ScriptHandler& handler : block.handlers) handler.raw.clear(), handler.lead.clear();
    }
    std::vector<ScriptLines> lines;
    const std::string text = write_script(script, &lines);
    INFO(text);
    const ParsedScript again = parse_script(text);
    std::string reason;
    CHECK(again.problems.empty());
    CHECK((same_meaning(script, again.script, &reason) || (UNSCOPED_INFO(reason), false)));
    for (std::size_t b = 0; b < again.script.blocks.size(); ++b) {
        for (std::size_t h = 0; h < again.script.blocks[b].handlers.size(); ++h) {
            const ScriptHandler& handler = again.script.blocks[b].handlers[h];
            for (std::size_t a = 0; a < handler.actions.size(); ++a) {
                const ScriptLines& at = lines.at(handler.actions[a].line);
                CHECK((at.block == b && at.handler == h && at.action == static_cast<std::int32_t>(a)));
            }
        }
    }
}

TEST_CASE("Words are quoted so that the game reads them back", "[script]") {
    for (const char* word : {"plain", "two words", "with \"quotes\" inside", "//not a comment", "", "a\"b", "tab\there"}) {
        const std::string text = "a { spawn { wm_announce " + quote_script_word(word) + "\n } }";
        const ParsedScript parsed = parse_script(text);
        INFO(text);
        if (!*word) {
            CHECK(parsed.script.blocks.at(0).handlers.at(0).actions.at(0).args.empty()); // the game cannot hold one
        } else {
            CHECK(parsed.script.blocks.at(0).handlers.at(0).actions.at(0).args == std::vector<std::string>{word});
        }
    }
}

TEST_CASE("A damaged script says where, and loses nothing", "[script]") {
    struct Case {
        const char* text;
        std::uint32_t line;
    };
    for (const Case& c : {Case{"a\n{\n spawn\n {\n  wait 50\n }\n", 1}, Case{"a\nspawn\n", 1}, Case{"a {\n{", 2}, Case{"}", 1}, Case{"a { spawn { set x } }", 1}, Case{"a { spawn { wm_announce \"open } }", 1}, Case{"a { spawn", 1}}) {
        INFO(c.text);
        const ParsedScript parsed = parse_script(std::string("ok { spawn { } }\n") + c.text);
        REQUIRE_FALSE(parsed.problems.empty());
        CHECK(parsed.problems[0].severity == Severity::error);
        CHECK(parsed.problems[0].line == c.line + 1);
        CHECK(parsed.script.broken);
        CHECK(parsed.script.blocks.size() == 1);
        CHECK(write_script(parsed.script) == std::string("ok { spawn { } }\n") + c.text);
    }
    CHECK(parse_script("a { spawn { wait 50 }\n } }").problems.size() == 1); // the brace is a setting of wait
}

// The rest of the promise that the catalogue agrees with the games is kept by
// spline_script_source --check, which needs their source.
TEST_CASE("The catalogue has every event and action of both games", "[script][catalogue]") {
    const json source = json::parse(*read_file(fs::path(SPLINE_DATA) / "catalogue/script_source.json", 4 << 20));
    const json text = json::parse(*read_file(fs::path(SPLINE_DATA) / "catalogue/script.json", 4 << 20));
    std::set<std::string> events, actions;
    for (const char* game : {"et260b", "etlegacy"}) {
        for (const auto& [name, x] : source[game]["events"].items()) events.insert(name);
        for (const auto& [name, x] : source[game]["actions"].items()) actions.insert(name);
    }
    CHECK(source["etlegacy"]["actions"].size() == 86);
    CHECK(source["et260b"]["actions"].size() == 94);
    CHECK(catalogue().events().size() == events.size());
    CHECK(catalogue().actions().size() == actions.size());
    for (const std::string& name : events) CHECK((catalogue().event(name) != nullptr || (UNSCOPED_INFO(name), false)));
    for (const std::string& name : actions) {
        INFO(name);
        const ActionInfo* info = catalogue().action(name);
        REQUIRE(info);
        // The words the code looks for are the ones we offer, and no others.
        std::set<std::string> known, ours;
        for (const char* game : {"et260b", "etlegacy"}) {
            if (!source[game]["actions"].contains(name)) continue;
            for (const json& w : source[game]["actions"][name]["words"]) known.insert(w.get<std::string>());
        }
        for (const ScriptOption& o : info->options) ours.insert(o.word);
        for (const ScriptForm& form : info->forms) {
            for (const ScriptArg& arg : form.args) {
                if (arg.type == ArgType::word || arg.type == ArgType::choice) {
                    for (const std::string& w : arg.words) ours.insert(ascii_lower(w));
                }
            }
        }
        // Words that are no fixed words of the settings: they are explained in the text or belong to an entity.
        const std::set<std::string> elsewhere{"self", "global", "player", "activator", "gototime", "forever", "untilreachmarker", "classname", "classname_nospawn", "targetname", "trigger_objective_info", "origin", "func_static", "misc_mg42", "abort_if_equals", "yes", "on"};
        for (const std::string& w : known) CHECK((ours.contains(w) || elsewhere.contains(w) || (UNSCOPED_INFO("the game knows " << w), false)));
        for (const std::string& w : ours) {
            const bool value = w.find_first_not_of("-0123456789()") == std::string::npos || w == "no" || w == "off" || w.starts_with("sys_");
            CHECK((value || known.contains(w) || (UNSCOPED_INFO("the game does not know " << w), false)));
        }
    }
}

TEST_CASE("Every event and action has a title, help and an example that is right", "[script][catalogue]") {
    std::set<std::string> titles;
    for (const auto& [name, event] : catalogue().events()) {
        INFO(name);
        CHECK_FALSE(event.title.empty());
        CHECK(titles.insert(event.title).second);
        CHECK(event.text.size() > 15);
        const ParsedScript parsed = parse_script("x {\n" + event.example + "\n}");
        REQUIRE(parsed.problems.empty());
        CHECK(parsed.script.blocks[0].handlers.at(0).event == name);
        CHECK((event.original || event.legacy));
    }
    for (const auto& [name, action] : catalogue().actions()) {
        INFO(name);
        CHECK(action.text.size() > 10);
        const ParsedScript parsed = parse_script("x { spawn {\n" + action.example + "\n} }");
        REQUIRE(parsed.problems.empty());
        const ScriptAction& example = parsed.script.blocks[0].handlers[0].actions.at(0);
        CHECK(example.name == name);
        const ReadArgs read = ScriptCatalogue::read_args(action, example.args);
        CHECK(read.missing == nullptr);
        for (const ReadArgs::Part& part : read.parts) CHECK((part.arg || part.option));
        for (const ScriptForm& form : action.forms) {
            INFO(form.title);
            CHECK_FALSE(form.title.empty());
            CHECK(titles.insert(form.title).second);
            // A new node made from the presets is read back as the same form.
            std::vector<std::string> args;
            for (const ScriptArg& arg : form.args) args.push_back(arg.preset.empty() ? "x" : arg.preset);
            CHECK(&action.forms[action.form_of(args)] == &form);
        }
    }
}

// With SPLINE_REFS set to the folder of the game sources, all their scripts are read.
// With SPLINE_GAME, those in the pk3 files of that game too.
TEST_CASE("Real map scripts survive", "[script][real]") {
    std::vector<std::pair<std::string, std::string>> files; // name and text
    if (const char* refs = std::getenv("SPLINE_REFS")) {
        for (const auto& entry : fs::recursive_directory_iterator(path_from_utf8(refs), fs::directory_options::skip_permission_denied)) {
            const std::string folder = path_to_utf8(entry.path().parent_path().filename());
            if (entry.path().extension() == ".script" && (folder == "maps" || folder == "mapscripts")) files.emplace_back(path_to_utf8(entry.path()), *read_file(entry.path(), max_script_size));
        }
    }
    if (const char* game = std::getenv("SPLINE_GAME")) {
        GameProfile profile;
        profile.base_path = path_from_utf8(game);
        const auto vfs = Vfs::mount(profile);
        REQUIRE(vfs);
        for (const std::string& name : (*vfs)->names()) {
            if (!name.starts_with("maps/") || !name.ends_with(".script")) continue;
            const auto text = (*vfs)->read(name);
            REQUIRE(text);
            files.emplace_back(name, *text);
        }
    }
    if (files.empty()) SKIP("SPLINE_REFS and SPLINE_GAME are not set");
    WARN(files.size() << " scripts");
    // The maps of the game run, so the checks may find no error in them.
    if (const char* game = std::getenv("SPLINE_GAME")) {
        GameProfile profile;
        profile.base_path = path_from_utf8(game);
        const auto vfs = Vfs::mount(profile);
        REQUIRE(vfs);
        for (const std::string& name : (*vfs)->names()) {
            if (!name.starts_with("maps/") || !name.ends_with(".bsp")) continue;
            const std::string base = name.substr(5, name.size() - 9);
            if (!(*vfs)->contains("maps/" + base + ".script")) continue;
            const auto bsp = (*vfs)->read(name), text = (*vfs)->read("maps/" + base + ".script");
            REQUIRE(bsp);
            REQUIRE(text);
            // dheader_t in qfiles.h: the first lump holds the entities.
            std::uint32_t place = 0, size = 0;
            REQUIRE(bsp->size() > 16);
            std::memcpy(&place, bsp->data() + 8, 4), std::memcpy(&size, bsp->data() + 12, 4);
            REQUIRE((place <= bsp->size() && size <= bsp->size() - place));
            std::string entities = bsp->substr(place, size);
            while (!entities.empty() && entities.back() == '\0') entities.pop_back();
            const auto map = parse_map(entities);
            REQUIRE(map);
            MapNames names = MapNames::from(map->map);
            const std::string speakers = "sound/maps/" + base + ".sps";
            const auto file = (*vfs)->contains(speakers) ? (*vfs)->read(speakers) : Result<std::string>(std::string());
            REQUIRE(file);
            names.read_speakers(*file);
            WARN(base << ": " << map->map.entities.size() << " entities, " << names.speakers.size() << " named speakers");
            for (const ScriptProblem& p : check_script(parse_script(*text).script, {&catalogue(), GameKind::etlegacy, &names, {}, {}, {}})) {
                if (std::getenv("SPLINE_SHOW")) WARN(base << " " << p.line << " " << to_string(p.severity) << ": " << p.message);
                CHECK((p.severity != Severity::error || (UNSCOPED_INFO(base << " line " << p.line << ": " << p.message), false)));
            }
        }
    }
    for (const auto& [file, text] : files) {
        INFO(file);
        ParsedScript parsed = parse_script(text);
        CHECK_FALSE(parsed.script.broken);
        CHECK(write_script(parsed.script) == text);
        const Graph graph = import_script(parsed.script);
        const CompiledGraph same = compile_graph(graph, catalogue(), GameKind::etlegacy);
        CHECK(same.problems.empty());
        CHECK((same.text == text));
        // Written on in the text editor: one more action, and the rest stays letter by letter.
        if (const std::size_t at = text.find("\twait "); at != std::string::npos && graph.newline.size()) {
            const std::size_t end = text.find('\n', at);
            const std::string typed = text.substr(0, end + 1) + "\t\tresetscript" + graph.newline + text.substr(end + 1);
            const TextSync sync = sync_text(graph, typed, catalogue(), GameKind::etlegacy);
            CHECK((sync.state == TextSync::State::done || (UNSCOPED_INFO("line " << sync.line << " " << (sync.problems.empty() ? "" : sync.problems[0].message)), false)));
            CHECK((sync.text == typed || sync.state != TextSync::State::done));
            CHECK(sync.graph.nodes.size() == graph.nodes.size() + 1);
        }
        const auto saved = read_graph_file(write_graph_file(graph, text));
        REQUIRE(saved);
        CHECK((compile_graph(saved->graph, catalogue(), GameKind::etlegacy).text == text));
        const Script before = parsed.script;
        for (ScriptBlock& block : parsed.script.blocks) {
            block.head.clear();
            for (ScriptHandler& handler : block.handlers) handler.raw.clear();
        }
        std::string reason;
        const ParsedScript again = parse_script(write_script(parsed.script));
        CHECK((same_meaning(before, again.script, &reason) || (UNSCOPED_INFO(reason), false)));
    }
}

// ---- Checks

namespace {

std::string problems_of(const std::string& text, GameKind game = GameKind::etlegacy, const MapNames* names = nullptr) {
    const Script script = parse_script(text).script;
    std::string out;
    for (const ScriptProblem& p : check_script(script, {&catalogue(), game, names, {}, {}, {}})) out += std::to_string(p.line) + " " + to_string(p.severity) + ": " + p.message + "\n";
    return out;
}

std::string in_spawn(const std::string& action) { return "x {\nspawn {\n" + action + "\n} }"; }

} // namespace

TEST_CASE("Checks find what stops the game", "[script][check]") {
    const auto has = [](const std::string& text, const char* part) {
        INFO(text);
        CHECK(text.find(part) != std::string::npos);
    };
    has(problems_of(in_spawn("waitt 50")), "3 error: The game has no action 'waitt'");
    has(problems_of("x { begin { } }"), "error: The game has no event 'begin'");
    has(problems_of(in_spawn("wait")), "3 error: 'wait' needs a setting: time");
    has(problems_of(in_spawn("wait soon")), "'soon' is not a number");
    has(problems_of(in_spawn("accum 10 inc 1")), "outside 0 to 9");
    has(problems_of(in_spawn("accum 1 plus 1")), "does not know 'plus'");
    has(problems_of(in_spawn("globalaccum 8 inc 1"), GameKind::et260b), "outside 0 to 7");
    CHECK(problems_of(in_spawn("globalaccum 8 inc 1")).empty());
    has(problems_of(in_spawn("create {\n classname x\n }"), GameKind::et260b), "This game has no action 'create'");
    has(problems_of(in_spawn("stopcam")), "This game has no action 'stopcam'");
    has(problems_of("x { exploded { } }", GameKind::et260b), "This game has no event 'exploded'");
    has(problems_of(in_spawn("setstate a gone")), "'gone' is not possible");
    has(problems_of(in_spawn("trigger nobody hello")), "'nobody' has no script");
    has(problems_of(in_spawn("trigger self hello")), "'self' has no event 'trigger hello'");
    has(problems_of("x { trigger a {\n trigger self a\n } }"), "runs itself again at once");
    has(problems_of("x { trigger a {\n trigger self b\n } trigger b {\n trigger x a\n } }"), "runs itself again at once");
    CHECK(problems_of("x { trigger a {\n wait 50\n trigger self a\n } }").empty());
    has(problems_of("x { spawn { } spawn { } }"), "This never runs, because the same event in line 1");
    has(problems_of("x { trigger { } trigger a { } }"), "This never runs");
    CHECK(problems_of("x { built stage1 { } built final { } pain 100 { } pain 50 { } }").empty());
    has(problems_of("x { stopcam { } }"), "never sends");
    has(problems_of("x { built stage9 { } }"), "never sent with");
    std::string many = "x { spawn {\n";
    for (int i = 0; i < 195; ++i) many += "resetscript\n";
    CHECK(problems_of(many + "} }").find("196") == std::string::npos);
    has(problems_of(many + "resetscript\n} }"), "error: This event has 196 actions");
    has(problems_of(in_spawn("gotomarker a 10\ngotomarker b 10")), "4 warning: The game skips this move");
    CHECK(problems_of(in_spawn("gotomarker a 10 wait\ngotomarker b 10 wait")).empty());
    has(problems_of("x { trigger a {\n wait 100\n remove\n } trigger b {\n wait 100\n } }"), "info: While 'trigger a' waits here, the rest of it is lost if this happens: trigger b");
}

TEST_CASE("Checks compare a script with its map", "[script][check]") {
    const char* map = R"({
"classname" "worldspawn"
}
{
"classname" "script_multiplayer"
"scriptname" "game_manager"
}
{
"classname" "func_static"
"scriptname" "lift"
"targetname" "lift_shape"
"origin" "0 0 0"
}
{
"classname" "path_corner"
"targetname" "top"
"origin" "0 0 300"
}
)";
    const MapNames names = MapNames::from(parse_map(map)->map);
    CHECK(problems_of("game_manager { spawn {\n setstate lift_shape invisible\n } }\nlift { spawn {\n gotomarker top 100 wait\n } }", GameKind::etlegacy, &names).empty());
    const std::string wrong = problems_of("Lft { spawn {\n gotomarker bottom 100 wait\n alertentity wall\n followspline 0 top 10 wait\n } }", GameKind::etlegacy, &names);
    INFO(wrong);
    CHECK(wrong.find("1 warning: Nothing in the map has the script name 'Lft'") != std::string::npos);
    CHECK(wrong.find("2 error: The map has no marker or entity 'bottom'") != std::string::npos);
    CHECK(wrong.find("3 error: The map has no entity with the targetname 'wall'") != std::string::npos);
    CHECK(wrong.find("4 error: The map has no spline 'top'") != std::string::npos);
}

TEST_CASE("Values that stop the game are found", "[script][check]") {
    // As in a graph, where a setting can be empty: a file loses it when it is read.
    const auto empty = [](const std::string& name, std::vector<std::string> args, const char* part) {
        Script script = parse_script(in_spawn("remapshaderflush")).script;
        ScriptAction& action = script.blocks.at(0).handlers.at(0).actions.at(0);
        action.name = name, action.args = std::move(args);
        std::string found;
        for (const ScriptProblem& p : check_script(script, {&catalogue(), GameKind::etlegacy, nullptr, {}, {}, {}})) found += std::string(to_string(p.severity)) + ": " + p.message + "\n";
        INFO(name << "\n" << found);
        CHECK(found.find(part) != std::string::npos);
    };
    empty("wm_announce", {""}, "error: This message is empty");
    empty("wm_announce_icon", {"5", ""}, "error: This message is empty");
    empty("setstate", {"", "invisible"}, "and it is empty");
    empty("print", {"//hello"}, "error: The game takes '//hello' for a remark");
    empty("create", {"classname", "misc_mg42", "origin", ""}, "'origin' has an empty value");
    const auto finds = [](const std::string& action, const char* part, GameKind game = GameKind::etlegacy) {
        const std::string found = problems_of(in_spawn(action), game);
        INFO(action << "\n" << found);
        CHECK(found.find(part) != std::string::npos);
        CHECK(found.find("error: ") != std::string::npos);
    };
    const auto fine = [](const std::string& action, GameKind game = GameKind::etlegacy) {
        const std::string found = problems_of(in_spawn(action), game);
        INFO(action << "\n" << found);
        CHECK((found.find("error") == std::string::npos && found.find("warning") == std::string::npos));
    };
    for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
        finds("wm_announce \"\"", "needs a setting: text", game);
        finds("wm_announce_icon 15 hello", "'15' is not possible", game);
        finds("wait random 1000 1050", "divides by zero", game);
        finds("wait random 5000 1000", "divides by zero", game);
        fine("wait random 1000 1051", game);
        finds("startanimation 0 0 15", "at least 1", game);
        finds("startanimation 0 20 0", "at least 1", game);
        finds("fadeallsounds down 0", "at least 1", game);
        finds("mu_fade 1 1000", "less than 1", game);
        finds("mu_fade -0.5 1000", "at least 0", game);
        finds("mu_fade 0.5 -1", "at least 0", game);
        fine("mu_fade 0 1000", game);
        finds("gotomarker a 0", "more than 0", game);
        finds("followspline 0 a -5 wait", "more than 0", game);
        finds("followpath 0 a 0 wait", "more than 0", game);
        finds("faceangles 0 90 0 0 accel", "divides by it", game);
        fine("faceangles 0 90 0 gototime accel", game);
        finds("setglobalfog 0 1000 0.5 0.5 0.5 4096", "in brackets", game);
        fine("setglobalfog 0 1000 ( 0.5 0.5 0.5 ) 4096", game);
        fine("setglobalfog 1 1000", game);
        finds("constructible_health 0", "at least 1", game);
        finds("constructible_duration -1", "at least 0", game);
        finds("constructible_class 4", "'4' is not possible", game);
        finds("wm_axis_respawntime 0", "at least 1", game);
        finds("wm_allied_respawntime 2.5", "whole seconds", game);
        finds("wm_setwinner 2", "'2' is not possible", game);
        finds("wm_objective_status 9 0 1", "outside 1 to 8", game);
        finds("setstate " + std::string(64, 'a') + " default", "cuts it after 63", game);
    }
    finds("wm_announce_icon 8 hello", "only the pictures 0 to 7", GameKind::et260b);
    fine("wm_announce_icon 8 hello");
    finds("wm_voiceannounce 0 SYS_NeedLT", "no message SYS_NeedLT");
    finds("wm_voiceannounce 0 SYS_NeedFieldops", "no message SYS_NeedFieldops", GameKind::et260b);
    fine("wm_voiceannounce 0 SYS_NeedLT", GameKind::et260b);
    finds("delete\n{\n targetnam a\n }", "cannot look for the key 'targetnam'");
    finds("wait 50\ncreate\n{\n classname misc_mg42\n }", "only create something while the map starts");
    CHECK(problems_of("a\n{\n trigger x\n {\n create\n {\n classname misc_mg42\n }\n }\n}\n").find("only create something while the map starts") != std::string::npos);
    CHECK(problems_of("a\n{\n spawn\n {\n trigger self x\n }\n trigger x\n {\n create\n {\n classname misc_mg42\n }\n }\n}\n").find("while the map starts") == std::string::npos);
    finds("wm_announce_icon 14 hello", "'14' is not possible"); // newer than the released 2.83.2
    finds("create\n{\n origin \"0 0 0\"\n }", "no classname");
    finds("create\n{\n classname misc_mg42\n origin \"\"\n }", "empty value");
    fine("create\n{\n classname misc_mg42\n origin \"0 0 0\"\n }");
    CHECK(problems_of(in_spawn("create\n{\n classname light\n }")).find("removes a light") != std::string::npos);
    CHECK(problems_of(in_spawn("setchargetimefactor 0 medic 2")).find("takes 1 instead") != std::string::npos);
}

TEST_CASE("Checks know what the things in the map can do", "[script][check]") {
    std::string map = "{\n\"classname\" \"worldspawn\"\n}\n";
    const auto thing = [&](const char* classname, const char* name, const std::string& more = {}) { map += std::string("{\n\"classname\" \"") + classname + "\"\n\"targetname\" \"" + name + "\"\n\"scriptname\" \"" + name + "\"\n" + more + "}\n"; };
    thing("light", "lamp"), thing("trigger_objective_info", "goal", "\"target\" \"wall\"\n"), thing("func_explosive", "wall"), thing("target_kill", "killer");
    thing("target_relay", "relay", "\"target\" \"killer\"\n"), thing("target_relay", "good_relay", "\"target\" \"wall\"\n"), thing("target_print", "one_player", "\"spawnflags\" \"4\"\n"), thing("target_print", "all_players");
    thing("func_constructible", "bridge"), thing("func_constructible", "tower", "\"desstages\" \"a;b\"\n"), thing("func_static", "crate"), thing("script_mover", "tank"), thing("func_brushmodel", "shape"), thing("misc_mg42", "gun"), thing("path_corner", "spot"), thing("path_corner_2", "bend");
    thing("target_speaker", "siren"), thing("trigger_multiple", "zone"), thing("func_button", "knob"), thing("func_debris", "rubble"), thing("script_multiplayer", "game_manager");
    MapNames names = MapNames::from(parse_map(map)->map);
    names.read_speakers("speakerScript\n{\n\tspeakerDef {\n\t\tnoise \"sound/a.wav\"\n\t\ttargetname \"Alarm\" // the loud one\n\t}\n}\n");
    CHECK(names.speakers.size() == 1);
    const auto says = [&](const std::string& script, GameKind game = GameKind::etlegacy) { return problems_of(script, game, &names); };
    const auto finds = [&](const std::string& script, const char* part, GameKind game = GameKind::etlegacy) {
        const std::string found = says(script, game);
        INFO(script << "\n" << found);
        CHECK(found.find(part) != std::string::npos);
    };
    const auto tank = [](const std::string& action) { return "tank { spawn {\n" + action + "\n} }"; };
    for (const char* good : {"alertentity wall", "alertentity good_relay", "alertentity all_players", "alertentity siren", "alertentity crate", "construct bridge", "settankammo tank 5", "repairmg42 gun", "setmodelfrombrushmodel shape", "gotomarker spot 50", "gotomarker bend 50", "spawnrubble rubble", "enablespeaker alarm", "wm_set_main_objective wall 0", "setstate crate invisible"}) {
        INFO(good);
        CHECK(says(tank(good)).empty());
    }
    finds(tank("alertentity goal"), "error: 'goal' is a trigger_objective_info, which nobody can use");
    finds(tank("alertentity killer"), "error: 'killer' is a target_kill. It works on the player");
    finds(tank("alertentity relay"), "error: 'relay' sets off 'killer', which is a target_kill");
    finds(tank("alertentity one_player"), "error: 'one_player' is a target_print");
    finds(tank("alertentity lamp"), "error: The game removes a light");
    finds(tank("setstate lamp invisible"), "warning: The game removes a light");
    finds(tank("gotomarker lamp 50"), "error: The game removes a light");
    finds(tank("construct crate"), "error: 'crate' is a func_static, and only a func_constructible");
    finds(tank("settankammo crate 5"), "warning: 'crate' is a func_static and no tank");
    finds(tank("settankammo goal 5"), "error: 'goal' is a trigger_objective_info and no tank");
    finds(tank("repairmg42 crate"), "warning: 'crate' is a func_static");
    finds(tank("setmodelfrombrushmodel crate"), "error: 'crate' is a func_static");
    finds(tank("spawnrubble crate"), "warning: 'crate' is a func_static");
    finds(tank("enablespeaker siren"), "warning: 'siren' is a target_speaker");
    finds(tank("enablespeaker alam"), "warning: The map has no speaker 'alam'");
    finds("lamp { spawn {\nremapshaderflush\n} }", "the game runs no script for that");
    finds("knob { activate { } }", "never sends 'activate' to a func_button");
    finds("crate { built final { } }", "never sends 'built' to a func_static");
    finds("gun { mg42 mount { } }", "never sends 'mg42' to a misc_mg42");
    finds("wall { exploded { } }", "constructible_constructxpbonus 5");
    CHECK(says("wall { spawn { constructible_constructxpbonus 5\n } exploded { } }").empty());
    finds("goal { destroyed final { } }", "gets this without a stage");
    finds("goal { destroyed { } }", "does not send 'destroyed'", GameKind::et260b);
    finds("bridge { destroyed final { } }", "only to a construction with the key desstages");
    CHECK(says("bridge { death { } }").empty());
    CHECK(says("tower { destroyed stage2 { } }").empty());
    finds("goal { defused { } }", "never sends 'defused' to a trigger_objective_info");
    finds("game_manager { death { } }", "Nothing can damage a script_multiplayer");
    finds("zone { activate allies { } }", "does not say which team", GameKind::et260b);
    CHECK(says("zone { activate allies { } }").empty());
    CHECK(says("zone { activate { } }", GameKind::et260b).empty());
    CHECK(says("tank { mg42 mount { } death { } }\nwall { death { } defused { } }\ngoal { dynamited { } destroyed { } death { } }\nbridge { built final { } }").empty());
}

// ---- Simulator

namespace {

std::string run_of(const Script& script, std::vector<SimEvent> events = {}, int end = 60000) {
    SimOptions options;
    options.with.catalogue = &catalogue();
    options.events = std::move(events);
    options.end = end;
    const SimResult result = simulate_script(script, options);
    std::string out;
    for (const SimStep& s : result.steps) {
        if (s.kind == SimStep::Kind::note && s.text.starts_with("Everyone reads: ")) out += std::to_string(s.time) + " " + s.text.substr(16) + "\n";
        if (s.kind == SimStep::Kind::discarded) out += std::to_string(s.time) + " lost\n";
        if (s.kind == SimStep::Kind::error) out += "ERROR " + s.text + "\n";
    }
    return out;
}
std::string run_of(const std::string& text, std::vector<SimEvent> events = {}, int end = 60000) { return run_of(parse_script(text).script, std::move(events), end); }

} // namespace

TEST_CASE("The simulator follows the rules of the game", "[script][simulate]") {
    // An event that ends at once gives control back.
    CHECK(run_of("a { spawn {\n wm_announce 1\n trigger self b\n wm_announce 3\n } trigger b {\n wm_announce 2\n } }") == "0 1\n0 2\n0 3\n");
    // One that waits throws the rest away.
    CHECK(run_of("a { spawn {\n wm_announce 1\n trigger self b\n wm_announce 3\n } trigger b {\n wait 100\n wm_announce 2\n } }") == "0 1\n0 lost\n150 2\n");
    // Also when it comes while the first one waits.
    CHECK(run_of("a { spawn {\n wait 1000\n wm_announce late\n } trigger b {\n wm_announce quick\n } }", {{500, "a", "trigger", "b"}}) == "500 quick\n1050 late\n");
    CHECK(run_of("a { spawn {\n wait 1000\n wm_announce late\n } trigger b {\n wait 10\n wm_announce slow\n } }", {{500, "a", "trigger", "b"}}) == "500 lost\n550 slow\n");
    // Another entity is not disturbed.
    CHECK(run_of("a { spawn {\n trigger b go\n wm_announce first\n } }\nb { trigger go {\n wait 10\n wm_announce second\n } }") == "0 first\n50 second\n");
    // abort_if ends the whole event. Matching ignores capitals, and an event without a name takes all.
    CHECK(run_of("a { spawn {\n accum 1 set 3\n accum 1 abort_if_equal 3\n wm_announce no\n } }").empty());
    CHECK(run_of("a { trigger {\n wm_announce any\n } trigger b {\n wm_announce b\n } }", {{0, "A", "Trigger", "B"}}) == "0 any\n");
    // resetscript drops what was running.
    CHECK(run_of("a { spawn {\n trigger self b\n wm_announce no\n } trigger b {\n resetscript\n wm_announce yes\n } }") == "0 lost\n50 yes\n");
    // A move without wait goes on beside the script, and the game skips the next move.
    CHECK(run_of("a { spawn {\n gotomarker m 10\n gotomarker n 10 wait\n wm_announce there\n } }") == "1000 there\n");
    // pain fires when the health passes the value.
    CHECK(run_of("a { pain 50 {\n wm_announce ouch\n } }", {{0, "a", "pain", "60 100"}, {50, "a", "pain", "40 60"}}) == "50 ouch\n");
    CHECK(run_of("a { trigger b {\n trigger self b\n } }", {{0, "a", "trigger", "b"}}).starts_with("ERROR"));
}

TEST_CASE("The simulator stops at a breakpoint and knows the numbers", "[script][simulate]") {
    const Script script = parse_script("a { spawn {\n accum 2 set 5\n wait 100\n accum 2 inc 1\n globalaccum 1 set 7\n } }").script;
    SimOptions options;
    options.with.catalogue = &catalogue();
    options.breakpoints = {{0, 0, 2}};
    const SimResult stopped = simulate_script(script, options);
    CHECK(stopped.at_break);
    CHECK(stopped.time == 150);
    CHECK(stopped.numbers.accum[0][2] == 5);
    options.skip_breaks = 1;
    const SimResult done = simulate_script(script, options);
    CHECK_FALSE(done.at_break);
    CHECK(done.numbers.accum[0][2] == 6);
    CHECK(done.numbers.global[1] == 7);
    CHECK(done.at(1).accum[0][2] == 0);
    CHECK(done.at(done.steps.size()).accum[0][2] == 6);
}

// ---- Graph

namespace {

// A small way to write graphs: each call adds a node after the one before.
struct Builder {
    Graph graph;
    NodeId event(const std::string& block, const std::string& name, std::vector<std::string> args = {}) {
        GraphNode n;
        n.kind = NodeKind::event, n.block = block, n.name = name, n.args = std::move(args);
        return graph.add(std::move(n));
    }
    NodeId add(NodeId after, int pin, NodeKind kind, const std::string& name, std::vector<std::string> args = {}, const std::string& function = {}) {
        GraphNode n;
        n.kind = kind, n.name = name, n.args = std::move(args), n.function = function;
        const NodeId id = graph.add(std::move(n));
        if (after) REQUIRE(graph.connect({after, id, static_cast<std::uint8_t>(pin), 0}));
        return id;
    }
    NodeId say(NodeId after, int pin, const std::string& text) { return add(after, pin, NodeKind::action, "wm_announce", {text}); }
    std::string run(std::vector<SimEvent> events = {}, int end = 60000, bool clean = true) {
        const CompiledGraph c = compile_graph(graph, catalogue(), GameKind::etlegacy);
        INFO(c.text);
        for (const GraphProblem& p : c.problems) UNSCOPED_INFO(p.message);
        if (clean) {
            CHECK(c.problems.empty());
            for (const GraphProblem& p : check_graph(graph, c, {&catalogue(), GameKind::etlegacy, nullptr, {}, {}, {}})) CHECK((p.severity != Severity::error || (UNSCOPED_INFO(p.message), false)));
        }
        CHECK(parse_script(c.text).problems.empty());
        std::string out = run_of(c.script, std::move(events), end), kept;
        // The construct may throw its own helpers away. Only what players see counts here.
        for (std::size_t at = 0; at < out.size();) {
            const std::size_t e = out.find('\n', at);
            const std::string line = out.substr(at, e - at);
            if (!line.ends_with(" lost")) kept += line.substr(line.starts_with("ERROR") ? 0 : line.find(' ') + 1) + " ";
            at = e + 1;
        }
        return kept;
    }
};

} // namespace

TEST_CASE("A script that is imported and written is the same file", "[script][graph]") {
    for (const std::string& text : {std::string(sample), std::string("a { spawn { wait 50 \n } }"), std::string(), std::string("a { spawn {\n } }\nb { }\nA { spawn {\n halt\n } }\n"), std::string("ok { spawn {\n wait 1\n }\n}\nbad {")}) {
        const Graph graph = import_script(parse_script(text).script);
        const CompiledGraph c = compile_graph(graph, catalogue(), GameKind::etlegacy);
        CHECK(c.text == text);
        CHECK(c.problems.empty());
        // And through the file beside it.
        const auto file = read_graph_file(write_graph_file(graph, text));
        REQUIRE(file);
        CHECK(file->script == text);
        CHECK(compile_graph(file->graph, catalogue(), GameKind::etlegacy).text == text);
    }
    // Bytes that are not UTF-8, as in many old maps.
    const std::string old = "// caf\xe9\na { spawn {\n wm_announce \"T\xfcr offen\"\n } }";
    const auto file = read_graph_file(write_graph_file(import_script(parse_script(old).script), old));
    REQUIRE(file);
    CHECK(compile_graph(file->graph, catalogue(), GameKind::etlegacy).text == old);
}

TEST_CASE("A change to one node changes only its event", "[script][graph]") {
    Graph graph = import_script(parse_script(sample).script);
    for (const auto& n : graph.nodes) {
        if (n->name == "wm_setwinner") {
            graph.change(n->id)->args = {"0"};
            break;
        }
    }
    const CompiledGraph c = compile_graph(graph, catalogue(), GameKind::etlegacy);
    const std::string text = sample;
    const std::size_t at = text.find("\ttrigger wall");
    CHECK(c.text.substr(0, at) == text.substr(0, at));
    CHECK(c.text.find("wm_setwinner 0") != std::string::npos);
    CHECK(c.text.find("// nothing after this") != std::string::npos);
    CHECK(c.text.substr(c.text.find("entity Wall")) == text.substr(text.find("entity Wall")));
    // Lines lead back to their nodes.
    std::uint32_t line = 1 + static_cast<std::uint32_t>(std::count(c.text.begin(), c.text.begin() + static_cast<std::ptrdiff_t>(c.text.find("wm_setwinner")), '\n'));
    const ScriptLines& l = c.lines.at(line);
    CHECK(graph.find(c.node_at({l.block, l.handler, l.action}))->name == "wm_setwinner");
}

TEST_CASE("Flow nodes do what they say", "[script][graph]") {
    Builder b;
    const NodeId spawn = b.event("a", "spawn");
    b.graph.variables.push_back({"hits", "a", 0, ""});
    b.graph.variables.push_back({"power", "", 0, ""});

    SECTION("If") {
        for (const char* is : {"==", "!=", "<", ">", "<=", ">="}) {
            for (int value = 0; value < 3; ++value) {
                Builder t;
                t.graph.variables = b.graph.variables;
                const NodeId start = t.event("a", "spawn");
                const NodeId set = t.add(start, 0, NodeKind::action, "accum", {"$hits", "set", "1"});
                const NodeId iff = t.add(set, 0, NodeKind::flow, "branch", {"$hits", is, std::to_string(value)});
                // The yes side changes the number, which must not make the no side run too.
                const NodeId yes = t.say(iff, 0, "yes");
                t.add(yes, 0, NodeKind::action, "accum", {"$hits", "set", std::to_string(1 - value)});
                t.say(iff, 1, "no");
                const std::string op = is;
                const bool expected = op == "==" ? 1 == value : op == "!=" ? 1 != value : op == "<" ? 1 < value : op == ">" ? 1 > value : op == "<=" ? 1 <= value : 1 >= value;
                INFO(op << " " << value);
                CHECK(t.run() == (expected ? "yes " : "no "));
            }
        }
    }
    SECTION("If with only one side") {
        const NodeId iff = b.add(spawn, 0, NodeKind::flow, "branch", {"globalaccum 3", "bit on", "2"});
        b.say(iff, 1, "off");
        CHECK(b.run() == "off ");
        b.graph.change(iff)->args = {"globalaccum 3", "bit off", "2"};
        CHECK(b.run().empty());
    }
    SECTION("One after the other, with waits and an If inside") {
        const NodeId seq = b.add(spawn, 0, NodeKind::flow, "sequence", {"3"});
        const NodeId iff = b.add(seq, 0, NodeKind::flow, "branch", {"$hits", "==", "1"});
        b.say(iff, 0, "never");
        b.say(b.add(seq, 1, NodeKind::action, "wait", {"500"}), 0, "two");
        b.say(seq, 2, "three");
        CHECK(b.run() == "two three ");
        b.graph.variables[0].start = 1;
        CHECK(b.run() == "never two three ");
    }
    SECTION("Repeat") {
        const NodeId loop = b.add(spawn, 0, NodeKind::flow, "loop", {"3", "100"});
        b.say(loop, 0, "tick");
        b.say(loop, 1, "end");
        CHECK(b.run() == "tick tick tick end ");
        b.graph.change(loop)->args[0] = "0";
        CHECK(b.run() == "end ");
        b.graph.disconnect(loop, 1);
        b.graph.change(loop)->args = {"forever", "1000"};
        CHECK(b.run({}, 4900) == "tick tick tick tick tick ");
    }
    SECTION("Repeat inside Repeat, with a wait") {
        const NodeId outer = b.add(spawn, 0, NodeKind::flow, "loop", {"2", "100"});
        const NodeId inner = b.add(outer, 0, NodeKind::flow, "loop", {"2", "100"});
        b.say(b.add(inner, 0, NodeKind::action, "wait", {"70"}), 0, "in");
        b.say(inner, 1, "out");
        b.say(outer, 1, "end");
        CHECK(b.run() == "in in out in in out end ");
    }
    SECTION("Count, once and gate") {
        const NodeId hit = b.event("a", "trigger", {"hit"});
        const NodeId counter = b.add(hit, 0, NodeKind::flow, "counter", {"3", "yes"});
        const NodeId once = b.add(counter, 0, NodeKind::flow, "once");
        b.say(once, 0, "first");
        b.say(counter, 1, "more");
        std::vector<SimEvent> events;
        for (int i = 1; i <= 6; ++i) events.push_back({i * 1000, "a", "trigger", "hit"});
        CHECK(b.run(events) == "more more first more more ");
        b.graph.change(counter)->args = {"3", "no"};
        b.graph.disconnect(counter, 0);
        b.say(counter, 0, "enough");
        const auto unconnected = once; // the Once node now has nothing before it
        b.graph.remove(unconnected);
        CHECK(b.run(events) == "more more enough enough enough enough ");
    }
    SECTION("Gate") {
        const NodeId gate = b.add(b.event("a", "trigger", {"go"}), 0, NodeKind::flow, "gate", {"closed"});
        b.say(gate, 0, "through");
        REQUIRE(b.graph.connect({b.event("a", "trigger", {"open"}), gate, 0, 1}));
        REQUIRE(b.graph.connect({b.event("a", "trigger", {"close"}), gate, 0, 2}));
        const auto at = [](int t, const char* n) { return SimEvent{t, "a", "trigger", n}; };
        CHECK(b.run({at(100, "go"), at(200, "open"), at(300, "go"), at(400, "close"), at(500, "go")}) == "through ");
        b.graph.change(gate)->args = {"open"};
        CHECK(b.run({at(100, "go"), at(200, "close"), at(300, "go"), at(400, "open"), at(500, "go")}) == "through through ");
    }
    SECTION("One at random") {
        const NodeId random = b.add(spawn, 0, NodeKind::flow, "random", {"3"});
        for (int i = 0; i < 3; ++i) b.say(random, i, std::to_string(i));
        const CompiledGraph c = compile_graph(b.graph, catalogue(), GameKind::etlegacy);
        INFO(c.text);
        std::map<std::string, int> seen;
        for (std::uint32_t seed = 1; seed <= 300; ++seed) {
            SimOptions options;
            options.with.catalogue = &catalogue();
            options.seed = seed * 7919;
            std::string said;
            for (const SimStep& s : simulate_script(c.script, options).steps) {
                if (s.text.starts_with("Everyone")) said += s.text.back();
            }
            ++seen[said];
        }
        CHECK(seen.size() == 3);
        for (int i = 0; i < 3; ++i) CHECK(seen[std::to_string(i)] > 50);
    }
    SECTION("If several") {
        const NodeId set = b.add(spawn, 0, NodeKind::action, "accum", {"$hits", "set", "1"});
        const NodeId check = b.add(set, 0, NodeKind::flow, "check", {"all", "$hits", "==", "1", "$power", "==", "0", "$hits", "<", "5"});
        // The yes side changes a number, which must not make the no side run too.
        const NodeId yes = b.say(check, 0, "yes");
        b.add(yes, 0, NodeKind::action, "accum", {"$hits", "set", "9"});
        b.say(check, 1, "no");
        CHECK(b.run() == "yes ");
        b.graph.change(check)->args = {"all", "$hits", "==", "1", "$power", "==", "1"};
        CHECK(b.run() == "no ");
        b.graph.change(check)->args = {"any", "$hits", "==", "7", "$power", "==", "0"};
        CHECK(b.run() == "yes ");
        b.graph.change(check)->args = {"any", "$hits", "==", "7", "$power", "==", "3"};
        CHECK(b.run() == "no ");
        // Every line of the script leads back to this node or to one that exists.
        const CompiledGraph c = compile_graph(b.graph, catalogue(), GameKind::etlegacy);
        for (const auto& block : c.nodes) for (const auto& handler : block) for (const NodeId id : handler) CHECK(b.graph.find(id));
    }
    SECTION("Choose by number") {
        const NodeId set = b.add(spawn, 0, NodeKind::action, "accum", {"$hits", "set", "2"});
        const NodeId choose = b.add(set, 0, NodeKind::flow, "switch", {"$hits", "1, 2 4"});
        REQUIRE(output_count(*b.graph.find(choose)) == 4);
        CHECK(output_name(*b.graph.find(choose), 1) == "2");
        CHECK(output_name(*b.graph.find(choose), 3) == "Other");
        for (int i = 0; i < 4; ++i) b.say(choose, i, output_name(*b.graph.find(choose), i));
        const char* expected[] = {"Other ", "1 ", "2 ", "Other ", "4 ", "Other "};
        for (int i = 0; i < 6; ++i) {
            b.graph.change(set)->args[2] = std::to_string(i);
            CHECK(b.run() == expected[i]);
        }
        b.graph.change(choose)->args = {"$hits", ""};
        CHECK_FALSE(compile_graph(b.graph, catalogue(), GameKind::etlegacy).problems.empty());
    }
    SECTION("Wait until") {
        const NodeId until = b.add(spawn, 0, NodeKind::flow, "until", {"$power", ">=", "2", "500"});
        b.say(until, 0, "power");
        b.add(b.event("switch", "trigger", {"on"}), 0, NodeKind::action, "globalaccum", {"$power", "inc", "1"});
        CHECK(b.run({{2000, "switch", "trigger", "on"}}).empty());
        CHECK(b.run({{2000, "switch", "trigger", "on"}, {4000, "switch", "trigger", "on"}}) == "power ");
        b.graph.change(until)->args[3] = "0";
        CHECK_FALSE(compile_graph(b.graph, catalogue(), GameKind::etlegacy).problems.empty());
    }
    SECTION("When all have happened") {
        const NodeId all = b.add(0, 0, NodeKind::flow, "all", {"3", "no"});
        CHECK(input_count(*b.graph.find(all)) == 3);
        b.say(all, 0, "won");
        // From different things, so it needs a shared number.
        const char* names[] = {"radar", "fuel", "gun"};
        for (int i = 0; i < 3; ++i) REQUIRE(b.graph.connect({b.event(names[i], "trigger", {"gone"}), all, 0, static_cast<std::uint8_t>(i)}));
        const auto at = [&](int t, int which) { return SimEvent{t, names[which], "trigger", "gone"}; };
        CHECK(b.run({at(100, 2), at(200, 0), at(300, 2)}).empty());
        CHECK(b.run({at(100, 2), at(200, 0), at(300, 2), at(400, 1), at(500, 1), at(600, 0), at(700, 2)}) == "won ");
        b.graph.change(all)->args[1] = "yes";
        CHECK(b.run({at(100, 2), at(200, 0), at(400, 1), at(500, 1), at(600, 0), at(700, 2)}) == "won won ");
    }
    SECTION("By chance") {
        const NodeId chance = b.add(spawn, 0, NodeKind::flow, "chance", {"100"});
        b.say(chance, 0, "yes");
        b.say(chance, 1, "no");
        CHECK(b.run() == "yes ");
        b.graph.change(chance)->args[0] = "0";
        CHECK(b.run() == "no ");
        b.graph.change(chance)->args[0] = "101";
        CHECK_FALSE(compile_graph(b.graph, catalogue(), GameKind::etlegacy).problems.empty());
    }
    SECTION("Two wires into one node") {
        const NodeId iff = b.add(spawn, 0, NodeKind::flow, "branch", {"$hits", "==", "0"});
        const NodeId yes = b.say(iff, 0, "yes"), no = b.say(iff, 1, "no");
        const NodeId both = b.say(yes, 0, "both");
        REQUIRE(b.graph.connect({no, both, 0, 0}));
        CHECK(b.run() == "yes both ");
        b.graph.variables[0].start = 5;
        CHECK(b.run() == "no both ");
    }
    SECTION("A wire that leads back") {
        const NodeId say = b.say(spawn, 0, "tick");
        const NodeId wait = b.add(say, 0, NodeKind::action, "wait", {"900"});
        REQUIRE(b.graph.connect({wait, say, 0, 0}));
        CHECK(b.run({}, 3000) == "tick tick tick tick ");
        // Without a wait the game would crash, and the check says so.
        b.graph.change(wait)->name = "wm_endround";
        b.graph.change(wait)->args.clear();
        const CompiledGraph c = compile_graph(b.graph, catalogue(), GameKind::etlegacy);
        bool found = false;
        for (const GraphProblem& p : check_graph(b.graph, c, {&catalogue(), GameKind::etlegacy, nullptr, {}, {}, {}})) found |= p.severity == Severity::error && p.message.find("runs itself") != std::string::npos;
        CHECK(found);
    }
}

TEST_CASE("Functions are written out where they are called", "[script][graph]") {
    Builder b;
    b.graph.functions.push_back({"greet", "", {"who", "time"}});
    GraphNode entry;
    entry.kind = NodeKind::entry, entry.name = "greet", entry.function = "greet";
    const NodeId start = b.graph.add(entry);
    const NodeId wait = b.add(start, 0, NodeKind::action, "wait", {"$time"}, "greet");
    b.add(wait, 0, NodeKind::action, "wm_announce", {"Hello ${who}"}, "greet");
    const NodeId spawn = b.event("a", "spawn");
    const NodeId one = b.add(spawn, 0, NodeKind::call, "greet", {"Axis", "100"});
    const NodeId two = b.add(one, 0, NodeKind::call, "greet", {"Allies", "200"});
    b.say(two, 0, "done");
    CHECK(b.run() == "Hello Axis Hello Allies done ");
    CHECK_FALSE(b.graph.connect({two, wait, 0, 0})); // not into the function
    // A function that runs itself has no end.
    REQUIRE(b.graph.connect({b.graph.chain(start).back(), b.add(0, 0, NodeKind::call, "greet", {"x", "1"}, "greet"), 0, 0}));
    CHECK(compile_graph(b.graph, catalogue(), GameKind::etlegacy).problems.at(0).message.find("runs itself") != std::string::npos);
}

TEST_CASE("Named numbers get free places", "[script][graph]") {
    Graph graph = import_script(parse_script("a { spawn {\n accum 0 set 1\n accum 2 set 1\n } }").script);
    graph.variables = {{"one", "a", 0, ""}, {"two", "a", 0, ""}, {"all", "", 0, ""}};
    GraphNode event;
    event.kind = NodeKind::event, event.block = "a", event.name = "death";
    const NodeId first = graph.add(event);
    GraphNode set;
    set.name = "accum", set.args = {"$one", "set", "1"};
    const NodeId a = graph.add(set);
    set.args = {"$two", "set", "2"};
    const NodeId c = graph.add(set);
    set.args = {"$all", "set", "3"}; // shared, so it becomes globalaccum
    const NodeId d = graph.add(set);
    REQUIRE((graph.connect({first, a, 0, 0}) && graph.connect({a, c, 0, 0}) && graph.connect({c, d, 0, 0})));
    CompiledGraph done = compile_graph(graph, catalogue(), GameKind::etlegacy);
    INFO(done.text);
    CHECK(done.problems.empty());
    CHECK(done.text.find("accum 1 set 1") != std::string::npos);
    CHECK(done.text.find("accum 3 set 2") != std::string::npos);
    CHECK(done.text.find("globalaccum 0 set 3") != std::string::npos);
    CHECK(done.free_accum.at(0) == std::pair<std::string, int>{"a", 6});
    CHECK(done.free_global == 9);
    for (int i = 0; i < 7; ++i) graph.variables.push_back({"more" + std::to_string(i), "a", 0, ""});
    CHECK(compile_graph(graph, catalogue(), GameKind::etlegacy).problems.at(0).message.find("needs 1 more") != std::string::npos);
}

TEST_CASE("Edits made outside are merged into the graph", "[script][graph]") {
    const std::string base = "a\n{\n\tspawn\n\t{\n\t\twait 50\n\t}\n\n\tdeath\n\t{\n\t\tremove\n\t}\n}\n";
    Graph graph = import_script(parse_script(base).script);
    // Here: the wait of spawn is longer. Outside: death does something else, and there is a new block.
    for (const auto& n : graph.nodes) {
        if (n->name == "wait") {
            graph.change(n->id)->args = {"99"};
            break;
        }
    }
    const std::string outside = "a\n{\n\tspawn\n\t{\n\t\twait 50\n\t}\n\n\tdeath\n\t{\n\t\tstopsound\n\t}\n}\n\nb\n{\n\tspawn\n\t{\n\t\thalt\n\t}\n}\n";
    std::vector<std::string> both;
    const Graph merged = merge_script(graph, parse_script(base).script, parse_script(outside).script, compile_graph(graph, catalogue(), GameKind::etlegacy), &both);
    const std::string text = compile_graph(merged, catalogue(), GameKind::etlegacy).text;
    INFO(text);
    CHECK(both.empty());
    CHECK(text.find("wait 99") != std::string::npos);
    CHECK(text.find("stopsound") != std::string::npos);
    CHECK(text.find("remove") == std::string::npos);
    CHECK(text.find("halt") != std::string::npos);
    // Changed on both sides: the file wins, and we hear about it.
    const std::string clash = "a\n{\n\tspawn\n\t{\n\t\twait 7\n\t}\n}\n";
    const Graph taken = merge_script(graph, parse_script(base).script, parse_script(clash).script, compile_graph(graph, catalogue(), GameKind::etlegacy), &both);
    CHECK(both.size() == 1);
    CHECK(compile_graph(taken, catalogue(), GameKind::etlegacy).text.find("wait 7") != std::string::npos);
}

TEST_CASE("Edits of a graph can be undone", "[script][graph]") {
    GraphDocument document;
    document.replace(import_script(parse_script(sample).script));
    const auto text = [&] { return compile_graph(document.graph(), catalogue(), GameKind::etlegacy).text; };
    REQUIRE(document.edit("Delete node", [](Graph& g) {
        g.remove(g.nodes[1]->id);
        return Status{};
    }));
    CHECK(document.history().modified());
    CHECK(text() != sample);
    document.undo();
    CHECK(text() == sample);
    CHECK_FALSE(document.history().modified());
    document.redo();
    CHECK(text() != sample);
    document.undo();
    CHECK_FALSE(document.edit("Bad", [](Graph& g) {
        g.nodes.clear();
        return Status(Error{ErrorCode::internal, "no", {}, {}});
    }));
    CHECK(text() == sample);
    REQUIRE(document.edit("Nothing", [](Graph&) { return Status{}; }));
    CHECK_FALSE(document.history().can_undo());
}

TEST_CASE("Every event and action can be written and is accepted", "[script][graph][catalogue]") {
    for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
        for (const auto& [name, action] : catalogue().actions()) {
            if (!action.in(game)) continue;
            for (const ScriptForm& form : action.forms) {
                INFO(name << ": " << form.title);
                Builder b;
                std::vector<std::string> args;
                for (const ScriptArg& arg : form.args) args.push_back(arg.preset.empty() ? "x" : arg.preset);
                if (action.keys) args = {name == "create" ? "classname" : "targetname", "misc_mg42"};
                b.add(b.event("x", "spawn"), 0, NodeKind::action, name, args);
                const CompiledGraph c = compile_graph(b.graph, catalogue(), game);
                CHECK(c.problems.empty());
                const ParsedScript back = parse_script(c.text);
                REQUIRE(back.problems.empty());
                CHECK(back.script.blocks.at(0).handlers.at(0).actions.at(0).args == args);
                for (const ScriptProblem& p : check_script(back.script, {&catalogue(), game, nullptr, {}, {}, {}})) CHECK((p.severity != Severity::error || (UNSCOPED_INFO(p.message), false)));
            }
        }
        for (const auto& [name, event] : catalogue().events()) {
            if (!event.in(game)) continue;
            INFO(name);
            Builder b;
            b.say(b.event("x", name, event.has_param && !event.param.preset.empty() ? std::vector<std::string>{event.param.preset} : std::vector<std::string>()), 0, "ok");
            const CompiledGraph c = compile_graph(b.graph, catalogue(), game);
            CHECK(parse_script(c.text).script.blocks.at(0).handlers.at(0).event == name);
            for (const ScriptProblem& p : check_script(c.script, {&catalogue(), game, nullptr, {}, {}, {}})) CHECK((p.severity != Severity::error || (UNSCOPED_INFO(p.message), false)));
        }
    }
}

TEST_CASE("Nodes are found by plain words", "[script][nodes]") {
    const std::vector<NodeOffer> offers = node_offers(catalogue());
    const auto first = [&](const char* query) {
        const auto found = search_nodes(offers, query);
        INFO(query);
        REQUIRE_FALSE(found.empty());
        return found[0]->name;
    };
    CHECK(first("When dynamite is planted") == "dynamited");
    CHECK(first("dynamite planted") == "dynamited");
    CHECK(first("wait") == "wait");
    CHECK(first("play sound") == "playsound");
    CHECK(first("gotomarker") == "gotomarker");
    CHECK(first("hide") == "setstate");
    CHECK(first("map starts") == "spawn");
    CHECK(first("repeat") == "loop");
    CHECK(first("set winner") == "wm_setwinner");
    CHECK(search_nodes(offers, "xyzzy").empty());
    CHECK(search_nodes(offers, "").size() == offers.size());
    // Each has words to read, and a node that is what it says.
    for (const NodeOffer& o : offers) {
        INFO(o.name);
        CHECK_FALSE(o.title.empty());
        CHECK_FALSE(o.text.empty());
    }
}

TEST_CASE("Groups of nodes are named, coloured, collapsed and saved, and the game never sees them", "[script][nodes][groups]") {
    GraphDocument document;
    document.replace(import_script(parse_script(sample).script));
    const auto text = [&] { return compile_graph(document.graph(), catalogue(), GameKind::etlegacy).text; };
    const auto near_to = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    NodeId event = 0;
    for (const auto& n : document.graph().nodes) if (n->kind == NodeKind::event && document.graph().chain(n->id).size() >= 3) event = n->id;
    REQUIRE(event);
    const std::vector<NodeId> all = connected_nodes(document.graph(), event);
    REQUIRE(all.size() >= 3);
    CHECK(connected_nodes(document.graph(), all.back()).size() == all.size()); // also upwards

    // Around everything that is connected.
    NodeId group = 0;
    REQUIRE(document.edit("Group", [&](Graph& g) { group = add_group(g, all, "Gate"); return Status{}; }));
    CHECK(text() == sample);
    const auto frame = [&] { return *document.graph().find(group); };
    CHECK(frame().text == "Gate");
    CHECK(is_color(frame().color));
    CHECK(group_content(document.graph(), group).size() == all.size());
    const auto fits = [&](NodeId box) {
        const GraphNode f = *document.graph().find(box);
        for (const NodeId id : group_content(document.graph(), box)) {
            const GraphNode& n = *document.graph().find(id);
            const NodeSize s = node_size(n);
            if (n.x < f.x || n.y < f.y || n.x + s.w > f.x + f.w || n.y + s.h > f.y + f.h) return false;
        }
        return true;
    };
    CHECK(fits(group));
    // The box follows its nodes.
    REQUIRE(document.edit("Move", [&](Graph& g) { g.change(all.back())->x += 900; return Status{}; }));
    CHECK(fits(group));
    document.undo();

    // A smaller one in it. Collapsing moves up what comes after, and expanding puts it back.
    const NodeId first = document.graph().next(event), second = document.graph().next(first);
    REQUIRE(second);
    NodeId inner = 0;
    REQUIRE(document.edit("Group", [&](Graph& g) { inner = add_group(g, {first}, "In"); return Status{}; }));
    CHECK(document.graph().find(inner)->group == group);
    CHECK(group_content(document.graph(), group).size() == all.size() + 1);
    CHECK(document.graph().find(second)->y >= document.graph().find(inner)->y + document.graph().find(inner)->h);
    std::vector<std::pair<float, float>> before;
    for (const auto& n : document.graph().nodes) before.emplace_back(n->x, n->y);
    REQUIRE(document.edit("Collapse", [&](Graph& g) { set_group_open(g, inner, false); return Status{}; }));
    CHECK(document.graph().find(inner)->closed);
    CHECK(node_size(*document.graph().find(inner)).h == closed_group.h);
    CHECK(document.graph().find(second)->y > document.graph().find(inner)->y + closed_group.h);
    CHECK(text() == sample);
    REQUIRE(document.edit("Colour", [&](Graph& g) { g.change(inner)->color = "#12abEF"; return Status{}; }));

    // The file keeps all of it.
    const auto read = read_graph_file(write_graph_file(document.graph(), "x"));
    REQUIRE(read);
    CHECK(read->graph.find(inner)->closed);
    CHECK(read->graph.find(inner)->color == "#12abEF");
    CHECK(read->graph.find(inner)->group == group);
    CHECK(read->graph.find(first)->group == inner);
    CHECK(write_graph_file(read->graph, "x") == write_graph_file(document.graph(), "x"));

    // Arrange keeps the groups together and what is collapsed small.
    Graph tidy = document.graph();
    arrange(tidy);
    fit_groups(tidy);
    CHECK(tidy.find(second)->y > tidy.find(inner)->y + closed_group.h);
    CHECK(tidy.find(second)->y < tidy.find(inner)->y + closed_group.h + 120);

    REQUIRE(document.edit("Expand", [&](Graph& g) { set_group_open(g, inner, true); return Status{}; }));
    bool same = true;
    for (std::size_t i = 0; i < before.size(); ++i) same &= near_to(document.graph().nodes[i]->x, before[i].first) && near_to(document.graph().nodes[i]->y, before[i].second);
    CHECK(same);

    // Copies have groups of their own.
    Graph copied = document.graph();
    const auto pasted = paste_nodes(copied, copy_nodes(copied, with_group_content(copied, {group})), 5000, 0, "");
    REQUIRE(pasted);
    CHECK(pasted->size() == all.size() + 2);
    fit_groups(copied);
    std::size_t boxes = 0;
    for (const NodeId id : *pasted) boxes += copied.find(id)->kind == NodeKind::frame && !group_content(copied, id).empty();
    CHECK(boxes == 2);
    CHECK(group_content(copied, group).size() == all.size() + 1);

    // Ungrouping leaves the nodes, and those of the inner group in the outer one.
    REQUIRE(document.edit("Ungroup", [&](Graph& g) { ungroup(g, inner); return Status{}; }));
    CHECK_FALSE(document.graph().find(inner));
    CHECK(document.graph().find(first)->group == group);
    REQUIRE(document.edit("Ungroup", [&](Graph& g) { ungroup(g, group); return Status{}; }));
    CHECK(document.graph().find(first)->group == 0);
    CHECK(text() == sample);
    document.undo(), document.undo();
    CHECK(document.graph().find(first)->group == inner);

    // A node that is dropped into the box belongs to it.
    Graph dropped = document.graph();
    GraphNode note;
    note.kind = NodeKind::comment, note.name = "comment", note.w = 100, note.h = 50, note.x = frame().x + 5, note.y = frame().y + 60;
    const NodeId added = dropped.add(note);
    drop_in_groups(dropped, {added});
    CHECK(dropped.find(added)->group != 0);
}

TEST_CASE("Damaged and old files with groups of nodes can be read", "[script][nodes][groups]") {
    // Boxes of older versions held what lay in them.
    Graph old;
    GraphNode n;
    n.kind = NodeKind::action, n.name = "wait", n.args = {"50"}, n.x = 40, n.y = 60;
    const NodeId inside = old.add(n);
    n.x = 2000;
    const NodeId outside = old.add(n);
    n.kind = NodeKind::frame, n.name = "frame", n.args.clear(), n.text = "Old", n.x = 0, n.y = 0, n.w = 600, n.h = 400;
    const NodeId box = old.add(n);
    std::string file = write_graph_file(old, "x");
    const std::string mark = "\"groups\"";
    REQUIRE(file.find(mark) != std::string::npos);
    file.replace(file.find(mark), mark.size(), "\"gruops\"");
    const auto read = read_graph_file(file);
    REQUIRE(read);
    CHECK(read->graph.find(inside)->group == box);
    CHECK(read->graph.find(outside)->group == 0);
    // Rings, groups that do not exist and bad colours.
    Graph bad = old;
    bad.change(box)->group = box;
    bad.change(box)->color = "red; or worse";
    bad.change(inside)->group = 4000000000u;
    bad.change(outside)->group = inside;
    GraphNode ring = *bad.find(box);
    ring.id = 0, ring.group = box;
    const NodeId other = bad.add(ring);
    bad.change(box)->group = other;
    const auto healed = read_graph_file(write_graph_file(bad, "x"));
    REQUIRE(healed);
    CHECK(healed->graph.find(inside)->group == 0);
    CHECK(healed->graph.find(outside)->group == 0);
    CHECK(healed->graph.find(box)->color.empty());
    for (const auto& node : healed->graph.nodes) {
        int up = 0;
        for (const GraphNode* g = node.get(); g && g->group && up < 100; g = healed->graph.find(g->group)) ++up;
        CHECK(up < 100);
    }
}

TEST_CASE("Nodes become a function, and can be taken out of a chain", "[script][nodes]") {
    Builder b;
    const NodeId spawn = b.event("a", "spawn");
    const NodeId one = b.say(spawn, 0, "one"), two = b.say(one, 0, "two"), three = b.say(two, 0, "three"), four = b.say(three, 0, "four");
    const std::string before = b.run();
    CHECK_FALSE(make_function(b.graph, {spawn, one}, "f"));
    CHECK_FALSE(make_function(b.graph, {one, three}, "f"));
    CHECK_FALSE(make_function(b.graph, {two, three}, "not good"));
    const auto call = make_function(b.graph, {two, three}, "middle");
    REQUIRE(call);
    CHECK(b.graph.find(two)->function == "middle");
    CHECK(b.run() == before);
    remove_and_join(b.graph, {*call});
    CHECK(b.graph.next(one) == four);
    CHECK(b.run() == "one four ");
    // The clipboard keeps wires.
    const auto pasted = paste_nodes(b.graph, copy_nodes(b.graph, {one, four}), 500, 500, "");
    REQUIRE(pasted);
    REQUIRE(pasted->size() == 2);
    CHECK(b.graph.next((*pasted)[0]) == (*pasted)[1]);
    CHECK_FALSE(paste_nodes(b.graph, "hello", 0, 0, ""));
}

namespace {
struct Built {
    MapDocument map{MapContent{}};
    Graph graph;
    std::vector<std::string> next;
    Status add(TemplateOptions options) {
        static const Catalogue entities = *Catalogue::load(path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
        MapEdit edit(map, "Add objective");
        Graph changed = graph;
        auto made = add_template(options, map, edit, entities, changed);
        if (!made) return made.error();
        graph = std::move(changed);
        next.push_back(made->next);
        edit.commit();
        return {};
    }
    SimResult run(std::vector<SimEvent> events) {
        const CompiledGraph c = compile_graph(graph, catalogue(), GameKind::etlegacy);
        names = MapNames::from(map.content());
        SimOptions options;
        options.with.catalogue = &catalogue();
        options.with.map = &names;
        options.events = std::move(events);
        options.end = 120000;
        return simulate_script(c.script, options);
    }
    MapNames names;
};
bool has_step(const SimResult& r, std::string_view text) {
    return std::any_of(r.steps.begin(), r.steps.end(), [&](const SimStep& s) { return s.text.find(text) != std::string::npos; });
}
} // namespace

TEST_CASE("A plan opens one stage after the other and ends the match", "[script][templates][mission]") {
    const Catalogue entities = *Catalogue::load(path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
    for (const bool allies : {true, false}) {
        Built b;
        MissionSpec s;
        s.allies_attack = allies, s.from = {0, 0, 0}, s.to = {6000, 200, 0};
        s.stages = {{"bridge", "River Bridge", {}, {}, true}, {"dynamite", "Main Gate", {}, {}, true}, {"flag", "Old City", {}, {}, false}, {"vehicle", "Truck", {}, {}, false}, {"documents", "Secret Plans", {}, {}, false}};
        MapEdit edit(b.map, "Plan");
        const auto made = add_mission(s, b.map, edit, entities, b.graph);
        REQUIRE((made || (UNSCOPED_INFO(made.error().text()), false)));
        edit.commit();
        for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
            const CompiledGraph c = compile_graph(b.graph, catalogue(), game);
            const MapNames names = MapNames::from(b.map.content());
            for (const GraphProblem& p : check_graph(b.graph, c, {&catalogue(), game, &names, {}, {}, {}})) {
                INFO(p.message);
                CHECK(p.severity != Severity::error);
            }
        }
        const char* capture = allies ? "allied_capture" : "axis_capture";
        std::vector<SimEvent> all{{2000, "river_bridge_1", "built", "final"}, {4000, "river_bridge_1", "death", ""}, {5000, "river_bridge_1", "built", "final"}, {6000, "main_gate_1", "death", ""}, {7000, "old_city_1", "trigger", capture},
                                        {100000, "secret_plans_1_goal", "death", ""}};
        for (int t = 3000; t < 90000; t += 1000) all.push_back({t, "truck_1_area", "activate", "allies"}); // somebody walks beside it all the time
        std::stable_sort(all.begin(), all.end(), [](const SimEvent& x, const SimEvent& y) { return x.time < y.time; });
        SimResult r = b.run(all);
        const auto count = [&](std::string_view text) { return std::count_if(r.steps.begin(), r.steps.end(), [&](const SimStep& x) { return x.kind == SimStep::Kind::action && x.text.find(text) != std::string::npos; }); };
        const auto when = [&](std::string_view text) { for (const SimStep& x : r.steps) if (x.kind == SimStep::Kind::action && x.text.find(text) != std::string::npos) return x.time; return -1; };
        for (const SimStep& x : r.steps) UNSCOPED_INFO(x.time << " " << to_string(x.kind) << " " << x.text);
        CHECK(when("setstate main_gate_1_area invisible") >= 500);
        CHECK(when("setstate main_gate_1_area invisible") < 2000);
        CHECK(when("setstate main_gate_1_area default") >= 2000);
        CHECK(when("setstate main_gate_1_area default") < 4000);
        CHECK(count("setstate main_gate_1_area default") == 1); // the second bridge opens nothing again
        CHECK(count("alertentity river_bridge_1_forward") == 1);
        CHECK(when("setstate old_city_1 default") >= 6000);
        CHECK(when("followspline 0 truck_1_way1") >= 7000);
        CHECK(when("setstate secret_plans_1_goal default") >= 9000);
        CHECK(count("wm_endround") == 1);
        CHECK(when("wm_endround") >= 100000);
        CHECK_FALSE(r.stopped);
        // Every stage is a part of the list, and only three count for winning.
        CHECK(made->bases.size() == 5);
        s.stages.pop_back(), s.stages.pop_back();
        CHECK_FALSE(mission_problem(s).empty()); // a flag cannot end it
    }
}

TEST_CASE("Ready-made objectives fit both games", "[script][templates]") {
    for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
        for (const bool allies : {true, false}) {
            Built all; // one after the other in one map
            for (const TemplateInfo& t : script_templates()) {
                INFO(t.id << " for " << (allies ? "Allies" : "Axis"));
                Built one;
                for (Built* b : {&one, &all}) {
                    TemplateOptions options;
                    options.id = t.id;
                    options.allies_attack = allies;
                    options.place = {512, 0, 0};
                    const Status made = b->add(options);
                    REQUIRE((made || (UNSCOPED_INFO(made.error().text()), false)));
                    const CompiledGraph c = compile_graph(b->graph, catalogue(), game);
                    const MapNames names = MapNames::from(b->map.content());
                    for (const GraphProblem& p : check_graph(b->graph, c, {&catalogue(), game, &names, {}, {}, {}})) {
                        UNSCOPED_INFO(p.line << ": " << p.message << "\n" << c.text);
                        CHECK(p.severity == Severity::info);
                    }
                    // Undo takes all of it out of the map again.
                    if (b == &one) {
                        b->map.history().undo();
                        CHECK(b->map.content().entities.size() <= 1);
                    }
                }
            }
        }
    }
}

TEST_CASE("The attackers win when all objectives that count are done", "[script][templates]") {
    Built b;
    TemplateOptions wall, truck;
    wall.id = "dynamite", truck.id = "vehicle";
    truck.place = {2000, 0, 0};
    REQUIRE(b.add(wall));
    CHECK(has_step(b.run({{1000, "old_wall_1", "death", ""}}), "wm_endround"));
    REQUIRE(b.add(truck));
    CHECK_FALSE(has_step(b.run({{1000, "old_wall_1", "death", ""}}), "wm_endround"));
    std::vector<SimEvent> ride{{1000, "old_wall_1", "death", ""}};
    for (int t = 2000; t < 60000; t += 500) ride.push_back({t, "truck_1_area", "activate", "allies"});
    CHECK(has_step(b.run(ride), "wm_endround"));
    // Axis standing beside it do not move it. The trigger itself keeps them out (Touch_Multi in
    // g_trigger.c), because the original game does not tell the script which team it was.
    int areas = 0;
    for (const Entity& e : b.map.content().entities) {
        const std::string* name = e.find("scriptname");
        if (!name || *name != "truck_1_area") continue;
        ++areas;
        CHECK((e.find("spawnflags") && *e.find("spawnflags") == "2"));
    }
    CHECK(areas == 1);
    for (int i = 0; i < 6; ++i) REQUIRE(b.add(wall));
    CHECK_FALSE(b.add(wall)); // the game lists eight
}

// ---- Nodes that add things to the map

namespace {
std::vector<SimEvent> spawned(NodeId event, std::vector<int> times) {
    std::vector<SimEvent> out;
    for (const int t : times) out.push_back({t, holder_name(event), "trigger", holder_trigger});
    return out;
}
std::vector<const Entity*> of_class(const MapContent& map, std::string_view name) {
    std::vector<const Entity*> out;
    for (const Entity& e : map.entities) {
        if (iequals(e.classname(), name)) out.push_back(&e);
    }
    return out;
}
std::string value(const Entity* e, const char* key) { return e && e->find(key) ? *e->find(key) : "-"; }
const char* const small_map = R"({
"classname" "worldspawn"
}
{
"classname" "team_CTF_redspawn"
"origin" "0 0 32"
}
{
"classname" "team_CTF_redspawn"
"origin" "64 0 32"
"target" "look_here"
}
{
"classname" "team_CTF_bluespawn"
"origin" "128 0 32"
}
{
"classname" "info_notnull"
"targetname" "look_here"
"origin" "500 60 7"
}
{
"classname" "target_relay"
"targetname" "button_done"
"origin" "1 2 3"
}
)";
} // namespace

TEST_CASE("Spawn points start the event for spawning players", "[script][graph][helpers]") {
    Builder b;
    const NodeId event = b.event(map_event_block, "player_spawned", {"axis", "Hold the \"gate\""});
    b.say(b.add(event, 0, NodeKind::action, "wait", {"1000"}), 0, "Welcome");
    CHECK(b.run(spawned(event, {100, 5000}), 60000, false) == "Welcome Welcome ");
    const CompiledGraph c = compile_graph(b.graph, catalogue(), GameKind::et260b);
    MapContent map = parse_map(small_map)->map;
    const std::size_t old = map.entities.size();
    CHECK(add_map_helpers(map, c).empty());
    const std::string holder = holder_name(event);
    // The one with a target keeps it, so that players still look there.
    CHECK(value(&map.entities[1], "target") == "_sp_axis");
    CHECK(value(&map.entities[2], "target") == "look_here");
    CHECK(value(&map.entities[3], "target") == "-");
    std::set<std::string> relays;
    for (const Entity* e : of_class(map, "target_relay")) relays.insert(value(e, "targetname") + ">" + value(e, "target"));
    CHECK(relays == std::set<std::string>{"button_done>-", "_sp_axis>" + holder + "_go", "look_here>" + holder + "_go"});
    const auto script = of_class(map, "target_script_trigger");
    REQUIRE(script.size() == 1);
    CHECK(value(script[0], "scriptname") == holder);
    CHECK(value(script[0], "target") == holder_trigger);
    REQUIRE(of_class(map, "target_print").size() == 1);
    CHECK(value(of_class(map, "target_print")[0], "message") == "Hold the 'gate'");
    CHECK(value(of_class(map, "target_print")[0], "spawnflags") == "4");
    // Behind all others, because spawn points look for their target when they appear.
    for (std::size_t i = 0; i < old; ++i) CHECK_FALSE(value(&map.entities[i], "targetname").starts_with("_sp_"));
    CHECK(c.script.find(holder));

    // It is still a node after saving, also when another program changed the script.
    const auto file = read_graph_file(write_graph_file(b.graph, c.text));
    REQUIRE(file);
    REQUIRE(file->graph.find(event));
    CHECK(file->graph.find(event)->name == "player_spawned");
    CHECK(compile_graph(file->graph, catalogue(), GameKind::et260b).text == c.text);
    const Graph merged = merge_script(file->graph, parse_script(c.text).script, parse_script(c.text + "\nother\n{\n\tspawn\n\t{\n\t\twait 50\n\t}\n}\n").script, compile_graph(file->graph, catalogue(), GameKind::et260b));
    REQUIRE(merged.find(event));
    CHECK(merged.find(event)->name == "player_spawned");
    CHECK(std::count_if(merged.nodes.begin(), merged.nodes.end(), [](const Graph::NodePtr& n) { return n->kind == NodeKind::event; }) == 2);
}

TEST_CASE("A map without script_multiplayer gets one for the block game_manager", "[script][helpers]") {
    Builder b;
    b.say(b.event("game_manager", "spawn"), 0, "hello");
    const CompiledGraph c = compile_graph(b.graph, catalogue(), GameKind::et260b);
    MapContent map = parse_map(small_map)->map;
    add_map_helpers(map, c);
    REQUIRE(of_class(map, "script_multiplayer").size() == 1);
    add_map_helpers(map, c);
    CHECK(of_class(map, "script_multiplayer").size() == 1);
}

TEST_CASE("Events by place, time, use and number", "[script][graph][helpers]") {
    MapContent map = parse_map(small_map)->map;
    SECTION("near") {
        Builder b;
        const NodeId event = b.event(map_event_block, "player_near", {"look_here", "100", "allies", "medic", "-1", ""});
        b.say(event, 0, "near");
        add_map_helpers(map, compile_graph(b.graph, catalogue(), GameKind::et260b));
        const auto box = of_class(map, "trigger_multiple");
        REQUIRE(box.size() == 1);
        CHECK(value(box[0], "spawnflags") == "66");
        CHECK(value(box[0], "wait") == "-1");
        CHECK(value(box[0], "target") == holder_name(event) + "_go");
        REQUIRE(box[0]->primitives.size() == 1);
        CHECK(length(bounds_of(*box[0]->primitives[0]).center() - Vec3{500, 60, 7}) < 0.01);
        CHECK(std::abs(bounds_of(*box[0]->primitives[0]).size().x - 200) < 0.01);
    }
    SECTION("used") {
        Builder b;
        const NodeId event = b.event(map_event_block, "thing_used", {"button_done"});
        b.say(event, 0, "used");
        add_map_helpers(map, compile_graph(b.graph, catalogue(), GameKind::et260b));
        CHECK(value(&map.entities[5], "target") == holder_name(event) + "_go");
    }
    SECTION("time") {
        Builder b;
        b.say(b.event(map_event_block, "after", {"3"}), 0, "after");
        b.say(b.event(map_event_block, "every", {"10"}), 0, "tick");
        CHECK(b.run({}, 35000) == "after tick tick tick ");
    }
    SECTION("number") {
        Builder b;
        b.graph.variables = {{"points", "", 0, ""}};
        b.say(b.event(map_event_block, "number_becomes", {"$points", ">=", "2"}), 0, "enough");
        const NodeId add = b.event("a", "trigger", {"add"});
        b.add(add, 0, NodeKind::action, "globalaccum", {"$points", "inc", "1"});
        const NodeId clear = b.event("a", "trigger", {"clear"});
        b.add(clear, 0, NodeKind::action, "globalaccum", {"$points", "set", "0"});
        CHECK(b.run({{1000, "a", "trigger", "add"}}, 20000) == "");
        CHECK(b.run({{1000, "a", "trigger", "add"}, {3000, "a", "trigger", "add"}, {5000, "a", "trigger", "add"}}, 20000) == "enough ");
        CHECK(b.run({{1000, "a", "trigger", "add"}, {2000, "a", "trigger", "add"}, {5000, "a", "trigger", "clear"}, {8000, "a", "trigger", "add"}, {9000, "a", "trigger", "add"}}, 20000) == "enough enough ");
    }
}

TEST_CASE("Turns, side by side, later, not too often and counting down", "[script][graph][helpers]") {
    Builder b;
    const NodeId event = b.event("a", "trigger", {"go"});
    const auto go = [](std::vector<int> times) {
        std::vector<SimEvent> out;
        for (const int t : times) out.push_back({t, "a", "trigger", "go"});
        return out;
    };
    SECTION("turns") {
        const NodeId turn = b.add(event, 0, NodeKind::flow, "in_turns", {"3"});
        for (int i = 0; i < 3; ++i) b.say(turn, i, std::to_string(i));
        CHECK(b.run(go({100, 200, 300, 400, 500})) == "0 1 2 0 1 ");
    }
    SECTION("side by side") {
        const NodeId split = b.add(event, 0, NodeKind::flow, "parallel", {"3"});
        for (int i = 0; i < 3; ++i) b.say(b.add(split, i, NodeKind::action, "wait", {std::to_string(3000 - i * 1000)}), 0, std::to_string(i));
        CHECK(b.run(go({100})) == "2 1 0 ");
    }
    SECTION("later") {
        const NodeId later = b.add(event, 0, NodeKind::flow, "later", {"5"});
        b.say(later, 0, "now");
        b.say(later, 1, "later");
        CHECK(b.run(go({100})) == "now later ");
    }
    SECTION("not too often") {
        const NodeId once = b.add(event, 0, NodeKind::flow, "cooldown", {"5"});
        b.say(once, 0, "yes");
        b.say(once, 1, "soon");
        CHECK(b.run(go({100, 1000, 4000, 7000})) == "yes soon soon yes ");
    }
    SECTION("counting down") {
        b.say(b.add(event, 0, NodeKind::flow, "countdown", {"4", "#s"}), 0, "end");
        CHECK(b.run(go({100})) == "4s 3s 2s 1s end ");
    }
    SECTION("memory that two scripts share") {
        const NodeId split = b.add(event, 0, NodeKind::flow, "parallel", {"2"});
        const NodeId once = b.add(split, 0, NodeKind::flow, "once");
        REQUIRE(b.graph.connect({split, once, 1, 0}));
        b.say(once, 0, "one");
        CHECK(b.run(go({100, 900})) == "one ");
    }
}

TEST_CASE("Numbers can be compared and calculated with each other", "[script][graph][helpers]") {
    for (const bool shared : {true, false}) {
        for (const auto& [x, y] : {std::pair{5, 3}, {3, 5}, {4095, 4095}, {0, 2048}, {0, 0}}) {
            Builder b;
            const char* action = shared ? "globalaccum" : "accum";
            b.graph.variables = {{"x", shared ? "" : "a", 0, ""}, {"y", shared ? "" : "a", 0, ""}};
            NodeId at = b.event("a", "trigger", {"go"});
            at = b.add(at, 0, NodeKind::action, action, {"$x", "set", std::to_string(x)});
            at = b.add(at, 0, NodeKind::action, action, {"$y", "set", std::to_string(y)});
            const NodeId more = b.add(at, 0, NodeKind::flow, "compare", {"$x", ">", "$y"});
            const NodeId yes = b.say(more, 0, "more"), no = b.say(more, 1, "not");
            // x = x - y + 7, and then it must be that.
            const NodeId minus = b.add(yes, 0, NodeKind::flow, "calc", {"$x", "-", "$y"});
            REQUIRE(b.graph.connect({no, minus, 0, 0}));
            const NodeId plus = b.add(minus, 0, NodeKind::flow, "calc", {"$x", "+", "7"});
            const NodeId is = b.add(plus, 0, NodeKind::flow, "branch", {"$x", "==", std::to_string(x - y + 7)});
            b.say(is, 0, "right"), b.say(is, 1, "wrong");
            INFO(x << " " << y << " " << shared);
            CHECK(b.run({{100, "a", "trigger", "go"}}) == std::string(x > y ? "more " : "not ") + "right ");
        }
    }
}

TEST_CASE("Messages, sounds and effects become entities", "[script][graph][helpers]") {
    Builder b;
    NodeId at = b.event("game_manager", "spawn");
    for (const auto& [name, args] : std::vector<std::pair<const char*, std::vector<std::string>>>{
             {"big_message", {"Hurry up", "allies"}}, {"sound_all", {"sound/a.wav", "axis"}}, {"sound_at", {"sound/a.wav", "look_here", "900"}}, {"explosion", {"look_here", "50", "wood"}}, {"smoke", {"look_here", "96"}}, {"shake", {"2", "5"}}, {"hurt", {"look_here", "128", "10"}}, {"win", {"allies"}}}) at = b.add(at, 0, NodeKind::flow, name, args);
    MapContent map = parse_map(small_map)->map;
    const CompiledGraph c = compile_graph(b.graph, catalogue(), GameKind::et260b);
    CHECK(c.problems.empty());
    CHECK(add_map_helpers(map, c).empty());
    const MapNames names = MapNames::from(map);
    for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
        for (const GraphProblem& p : check_graph(b.graph, c, {&catalogue(), game, &names, {}, {}, {}})) {
            UNSCOPED_INFO(p.message << "\n" << c.text);
            CHECK(p.severity != Severity::error);
        }
    }
    CHECK(value(of_class(map, "target_print").at(0), "spawnflags") == "2");
    CHECK(value(of_class(map, "target_effect").at(0), "origin") == "500 60 7");
    CHECK(value(of_class(map, "target_speaker").at(0), "radius") == "900");
    CHECK(value(of_class(map, "trigger_hurt").at(0), "spawnflags") == "17");
    CHECK(of_class(map, "trigger_hurt").at(0)->primitives.size() == 1);
    CHECK(c.text.find("wm_teamvoiceannounce 0 sound/a.wav") != std::string::npos);
    CHECK(c.text.find("wm_teamvoiceannounce 1") == std::string::npos);
    CHECK(c.text.find("wm_setwinner 1") != std::string::npos);
    // The written map can be read again.
    MapContent again = parse_map(write_map(map))->map;
    CHECK(again.entities.size() == map.entities.size());
}

TEST_CASE("Mistakes with these nodes are explained", "[script][graph][helpers]") {
    const auto said = [](const Graph& graph, const char* words) {
        const MapContent map = parse_map(small_map)->map;
        const MapNames names = MapNames::from(map);
        const CompiledGraph c = compile_graph(graph, catalogue(), GameKind::et260b);
        for (const GraphProblem& p : check_graph(graph, c, {&catalogue(), GameKind::et260b, &names, {}, {}, {}})) {
            if (p.message.find(words) != std::string::npos) return true;
            UNSCOPED_INFO(p.message);
        }
        return false;
    };
    Builder b;
    const NodeId event = b.event(map_event_block, "player_near", {"nowhere", "128", "everybody", "any", "2", ""});
    CHECK(said(b.graph, "called 'nowhere'"));
    b.graph.change(event)->args[0].clear();
    CHECK(said(b.graph, "does not say which thing"));
    b.graph.change(event)->args[0] = "look_here";
    b.add(event, 0, NodeKind::action, "remove");
    CHECK(said(b.graph, "belongs to nothing"));
    Builder empty;
    empty.say(empty.event("game_manager", "spawn"), 0, "");
    CHECK(said(empty.graph, "message is empty"));
}

TEST_CASE("Any block or model can become something that engineers build", "[script][templates][site]") {
    Built b;
    ObjectId model = 0;
    {
        MapEdit e(b.map, "Model");
        REQUIRE(e.add_entity("info_null")); // the first one is the world
        model = *e.add_entity("misc_model");
        REQUIRE(e.set_key(model, "origin", "500 0 0"));
        REQUIRE(e.set_key(model, "model", "models/tower.md3"));
        e.commit();
    }
    TemplateOptions options;
    options.id = "bridge", options.name = "Tower", options.brushes = {model}, options.crates = Vec3{0, 0, 0}, options.listed = false, options.can_be_destroyed = false, options.seconds = 8;
    REQUIRE(b.add(options));
    const auto site = building_site(b.map, model);
    REQUIRE(site);
    CHECK(site->crates.size() == 2);
    const Entity& built = b.map.content().entities[b.map.locate(site->built).entity];
    CHECK(*built.find("spawnflags") == "10");
    CHECK(*built.find("constructible_duration") == "8000");
    CHECK(b.map.content().entities[b.map.locate(site->area).entity].primitives.size() == 2);
    const std::string text = compile_graph(b.graph, catalogue(), GameKind::etlegacy).text;
    CHECK(text.find("built final") != std::string::npos);
    CHECK(text.find("destroyed") == std::string::npos);
    CHECK(text.find("\tdeath") == std::string::npos);
    CHECK(text.find("wm_objective_status") == std::string::npos);
}

// ---- Vehicles

namespace {
const Entity* named(const MapContent& map, std::string_view name) {
    for (const Entity& e : map.entities) if (const std::string* t = e.find("targetname"); t && *t == name) return &e;
    return nullptr;
}
Vec3 vector_of(const Entity& e, const char* key) {
    Vec3 v;
    REQUIRE(e.find(key));
    REQUIRE(parse_vector(*e.find(key), v));
    return v;
}
} // namespace

TEST_CASE("The way of a vehicle is round, follows the ground and ends where its front arrives", "[script][vehicle]") {
    const VehicleKind& truck = *find_vehicle_kind("truck");
    const std::vector<Vec3> corners{{0, 0, 0}, {1500, 0, 0}, {1500, 1500, 0}};
    const Floor hill = [](double x, double, double) { return std::optional(x > 400 && x < 1000 ? std::min(x - 400, 1000 - x) * 0.4 : 0.0); };
    const auto route = plan_route(corners, truck, hill);
    REQUIRE(route);
    REQUIRE(route->stop > 4);
    REQUIRE(route->stop + 1 < route->points.size());
    CHECK(route->points.front().at == Vec3{0, 0, 0});
    CHECK(route->points.back().at == Vec3{1500, 1500, 0});
    CHECK(length(route->points.back().at - route->points[route->stop].at) == Catch::Approx(truck.length).margin(3));
    int seen = 0;
    double highest = 0;
    for (std::size_t i = 0; i < route->points.size(); ++i) {
        if (route->points[i].corner >= 0) CHECK(route->points[i].corner == seen++);
        highest = std::max(highest, route->points[i].at.z);
        if (i) CHECK(length(route->points[i].at - route->points[i - 1].at) <= 290);
    }
    CHECK(seen == 3);
    CHECK(highest > 80); // over the hill, not through it
    CHECK_FALSE(plan_route(std::vector<Vec3>{{0, 0, 0}}, truck));
    CHECK_FALSE(plan_route(std::vector<Vec3>{{0, 0, 0}, {200, 0, 0}}, truck));
    CHECK_FALSE(plan_route(std::vector<Vec3>{{0, 0, 0}, {10, 0, 0}, {900, 0, 0}}, truck));
    CHECK_FALSE(plan_route(std::vector<Vec3>{{0, 0, 0}, {60000, 0, 0}, {-60000, 0, 0}, {60000, 100, 0}}, truck));
    // On a bridge it does not fall down to the river.
    const Floor bridge = [](double x, double, double z) { return std::optional(z > 250 || x < 500 || x > 1000 ? 256.0 : 0.0); };
    const auto over = plan_route(std::vector<Vec3>{{0, 0, 256}, {1500, 0, 256}}, truck, bridge);
    REQUIRE(over);
    for (const RoutePoint& p : over->points) CHECK(p.at.z == 256);
}

TEST_CASE("Every vehicle has its model, parts and script, and its way can be changed", "[script][vehicle]") {
    static const Catalogue entities = *Catalogue::load(path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
    for (const VehicleKind& kind : vehicle_kinds()) {
        for (const bool escorted : {true, false}) {
            INFO(kind.id << escorted);
            Built b;
            TemplateOptions o;
            o.id = "vehicle", o.vehicle = kind.id, o.escorted = escorted, o.listed = escorted, o.route = {{0, 0, 0}, {0, 1200, 0}, {900, 1200, 0}};
            const Status made = b.add(o);
            REQUIRE((made || (UNSCOPED_INFO(made.error().text()), false)));
            const Entity* body = named(b.map.content(), "truck_1");
            REQUIRE(body);
            CHECK(body->classname() == "script_mover");
            CHECK(*body->find("model2") == kind.model);
            CHECK(vector_of(*body, "angles").y == Catch::Approx(90).margin(1));
            CHECK(length(*origin_of_brushes(b.map.content(), *body) - Vec3{0, 0, kind.height}) < 0.01);
            if (std::string_view(kind.id) == "truck") {
                // Its back is a tray: one can stand in it, and not walk through its sides.
                const auto hit = [&](const Entity& e, Vec3 at) {
                    return std::any_of(e.primitives.begin(), e.primitives.end(), [&](const PrimitivePtr& p) {
                        const Aabb box = bounds_of(*p);
                        const Vec3 q = at + Vec3{0, 0, kind.height};
                        return length(box.max - box.min) > 20 && q.x > box.min.x && q.y > box.min.y && q.z > box.min.z && q.x < box.max.x && q.y < box.max.y && q.z < box.max.z;
                    });
                };
                const auto tray = [&](const Entity& e) {
                    for (const double x : {5.0, 80.0, 155.0}) {
                        CHECK(hit(e, {x, 54, 80}));
                        CHECK(hit(e, {x, -54, 80}));
                        CHECK_FALSE(hit(e, {x, 0, 60}));
                        CHECK(hit(e, {x, 0, 53}));
                    }
                    CHECK(hit(e, {163, 0, 80}));
                };
                tray(*body);
                // An older map gets the sides when it is compiled.
                MapContent older = b.map.content();
                for (Entity& e : older.entities) {
                    if (!e.find("_vehicle")) continue;
                    CHECK_FALSE(renew_truck_body(older, e));
                    std::vector<PrimitivePtr> flat;
                    for (const PrimitivePtr& p : e.primitives) if (length(bounds_of(*p).max - bounds_of(*p).min) < 20) flat.push_back(p);
                    REQUIRE(flat.size() == 1);
                    const Vec3 up{0, 0, kind.height};
                    for (const Aabb& box : {Aabb{{0, -56, 8}, {164, 56, 50}}, Aabb{{164, -56, 8}, {228, 56, 108}}, Aabb{{228, -54, 8}, {280, 54, 80}}}) {
                        auto p = std::make_shared<Primitive>();
                        p->id = older.next_id++;
                        p->data = make_box(box.min + up, box.max + up, older.shaders.intern("common/clipweap_metal"), older.brush_format);
                        flat.push_back(std::move(p));
                    }
                    e.primitives = flat;
                    CHECK_FALSE(hit(e, {80, 54, 80}));
                }
                add_map_helpers(older, CompiledGraph{});
                tray(*named(older, "truck_1"));
            }
            CHECK(named(b.map.content(), "truck_1_area"));
            const auto found = find_vehicle(b.map.content(), named(b.map.content(), "truck_1_way2")->id);
            REQUIRE(found);
            CHECK(found->objects.size() == 2 + kind.parts.size() + found->points.size());
            REQUIRE(found->corners.size() == 3);
            for (std::size_t i = 0; i < 3; ++i) CHECK(length(found->corners[i] - o.route[i]) < 0.3);
            for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
                const CompiledGraph c = compile_graph(b.graph, catalogue(), game);
                const MapNames names = MapNames::from(b.map.content());
                for (const GraphProblem& p : check_graph(b.graph, c, {&catalogue(), game, &names, {}, {}, {}})) {
                    UNSCOPED_INFO(p.line << ": " << p.message << "\n" << c.text);
                    CHECK(p.severity == Severity::info);
                }
            }
            // It drives while somebody is near, stands when they leave, and goes on when they come back.
            const auto legs = [](const SimResult& r) { return static_cast<std::size_t>(std::count_if(r.steps.begin(), r.steps.end(), [](const SimStep& s) { return s.kind == SimStep::Kind::action && s.text.find("followspline") != std::string::npos; })); };
            CHECK(legs(b.run({})) == 0);
            CHECK(legs(b.run({{2000, "truck_1_area", "activate", "allies"}})) == (escorted ? 1 : find_vehicle_drive(b.graph, "truck_1")->legs));
            std::vector<SimEvent> all;
            for (int t = 2000; t < 90000; t += 300) if (t < 6000 || t > 20000) all.push_back({t, "truck_1_area", "activate", "allies"});
            const SimResult ride = b.run(all);
            CHECK(legs(ride) == find_vehicle_drive(b.graph, "truck_1")->legs);
            CHECK(has_step(ride, "brought the Truck through"));
            CHECK(has_step(ride, "wm_endround") == escorted);

            // A node between two parts stays there when the way changes, and names stay whole.
            const auto drive = find_vehicle_drive(b.graph, "truck_1");
            REQUIRE(drive);
            CHECK(drive->escorted == escorted);
            NodeId second = 0;
            for (const auto& n : b.graph.nodes) if (n->name == "followspline" && n->args[1] == "truck_1_way2") second = n->id;
            REQUIRE(second);
            GraphNode note;
            note.name = "wm_announce", note.args = {"Halfway"};
            const NodeId rest = b.graph.next(second), mine = b.graph.add(note);
            b.graph.disconnect(second, 0);
            REQUIRE(b.graph.connect({second, mine, 0, 0}));
            REQUIRE(b.graph.connect({mine, rest, 0, 0}));
            MapEdit edit(b.map, "Longer");
            const std::vector<Vec3> longer{{100, 0, 0}, {4000, 0, 0}, {4000, 12000, 0}};
            const auto changed = change_vehicle_route(*found, longer, {}, b.map, edit, entities);
            REQUIRE((changed || (UNSCOPED_INFO(changed.error().text()), false)));
            VehicleDrive next = *drive;
            next.legs = changed->legs;
            REQUIRE(next.legs > 60);
            REQUIRE(set_vehicle_legs(b.graph, kind, next));
            edit.commit();
            CHECK(find_vehicle_drive(b.graph, "truck_1")->legs == next.legs);
            body = named(b.map.content(), "truck_1");
            CHECK(length(*origin_of_brushes(b.map.content(), *body) - Vec3{100, 0, kind.height}) < 0.01);
            CHECK(vector_of(*body, "angles").y == Catch::Approx(0).margin(1));
            for (std::size_t i = 0; i < b.graph.nodes.size(); ++i) if (b.graph.nodes[i]->name == "followspline" && b.graph.nodes[i]->args[1] == "truck_1_way2") second = b.graph.nodes[i]->id;
            CHECK(b.graph.next(second) == mine);
            const CompiledGraph c = compile_graph(b.graph, catalogue(), GameKind::et260b);
            const MapNames names = MapNames::from(b.map.content());
            for (const GraphProblem& p : check_graph(b.graph, c, {&catalogue(), GameKind::et260b, &names, {}, {}, {}})) {
                UNSCOPED_INFO(p.line << ": " << p.message);
                CHECK(p.severity == Severity::info);
            }
            // The other habit, and faster: the script is still whole.
            next.escorted = !escorted, next.speed = 200;
            REQUIRE(set_vehicle_legs(b.graph, kind, next));
            CHECK(find_vehicle_drive(b.graph, "truck_1")->escorted == !escorted);
            CHECK(find_vehicle_drive(b.graph, "truck_1")->speed == 200);
            const CompiledGraph other = compile_graph(b.graph, catalogue(), GameKind::et260b);
            for (const GraphProblem& p : check_graph(b.graph, other, {&catalogue(), GameKind::et260b, &names, {}, {}, {}})) {
                UNSCOPED_INFO(p.line << ": " << p.message);
                CHECK(p.severity == Severity::info);
            }
            // Turned as a whole, the model turns and its brushes only move, because the game turns them.
            const Vehicle whole = *find_vehicle(b.map.content(), body->id);
            MapEdit turn(b.map, "Turn");
            Transform quarter;
            quarter.rows[0] = {0, -1, 0}, quarter.rows[1] = {1, 0, 0};
            REQUIRE(turn.transform(whole.objects, quarter, true));
            turn.commit();
            body = named(b.map.content(), "truck_1");
            CHECK(vector_of(*body, "angles").y == Catch::Approx(90).margin(1));
            CHECK(length(*origin_of_brushes(b.map.content(), *body) - Vec3{0, 100, kind.height}) < 0.01);
            const Vehicle turned = *find_vehicle(b.map.content(), body->id);
            REQUIRE(turned.corners.size() == 3);
            CHECK(length(turned.corners[1] - Vec3{0, 4000, 0}) < 0.5);
            CHECK(length(turned.corners[2] - Vec3{-12000, 4000, 0}) < 0.5);
            // Shorter again: the second event goes away.
            next.legs = 3;
            REQUIRE(set_vehicle_legs(b.graph, kind, next));
            CHECK(find_vehicle_drive(b.graph, "truck_1")->legs == 3);
            CHECK(std::count_if(b.graph.nodes.begin(), b.graph.nodes.end(), [](const auto& n) { return n->kind == NodeKind::event && !n->args.empty() && n->args[0] == "drive2"; }) == 0);
        }
    }
}

namespace {
// The same lines, in any order: events may stand somewhere else.
bool same_lines(const std::string& a, const std::string& b) {
    const auto lines = [](const std::string& text) {
        std::vector<std::string> out;
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) if (!line.empty()) out.push_back(line);
        std::sort(out.begin(), out.end());
        return out;
    };
    const auto x = lines(a), y = lines(b);
    std::vector<std::string> more, less;
    std::set_difference(y.begin(), y.end(), x.begin(), x.end(), std::back_inserter(more));
    std::set_difference(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(less));
    for (const auto& s : more) UNSCOPED_INFO("+" << s);
    for (const auto& s : less) UNSCOPED_INFO("-" << s);
    return x == y;
}
} // namespace

TEST_CASE("A vehicle can be damaged and repaired, stopped by roadblocks and loaded", "[script][vehicle]") {
    static const Catalogue entities = *Catalogue::load(path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
    for (const VehicleKind& kind : vehicle_kinds()) {
        for (const bool escorted : {true, false}) {
            INFO(kind.id << escorted);
            Built b;
            TemplateOptions o;
            o.id = "vehicle", o.vehicle = kind.id, o.escorted = escorted, o.route = {{0, 0, 0}, {0, 2400, 0}, {1500, 2400, 0}};
            REQUIRE(b.add(o));
            const auto vehicle = [&] { return *find_vehicle(b.map.content(), named(b.map.content(), "truck_1")->id); };
            const auto change = [&](const std::function<Status(const VehicleWork&)>& what) {
                MapEdit edit(b.map, "Change");
                Graph graph = b.graph;
                const Status s = what({b.map, edit, graph, entities, {}});
                if (!s) UNSCOPED_INFO(s.error().text());
                if (s) edit.commit(), b.graph = std::move(graph);
                return bool(s);
            };
            const auto settings = [&] { return *vehicle_settings(vehicle(), b.graph); };
            const auto sound = [&] {
                for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
                    const CompiledGraph c = compile_graph(b.graph, catalogue(), game);
                    const MapNames names = MapNames::from(b.map.content());
                    for (const GraphProblem& p : check_graph(b.graph, c, {&catalogue(), game, &names, {}, {}, {}})) {
                        UNSCOPED_INFO(p.line << ": " << p.message << "\n" << c.text);
                        CHECK(p.severity == Severity::info);
                    }
                }
            };
            const auto text = [&] { return compile_graph(b.graph, catalogue(), GameKind::etlegacy).text; };
            const std::string plain = text();
            const std::size_t objects = b.map.content().entities.size();

            // Something of the user, inside an event that is written again.
            NodeId near = 0;
            for (const auto& n : b.graph.nodes) if (n->kind == NodeKind::event && n->block == "truck_1" && !n->args.empty() && n->args[0] == "halt") near = b.graph.next(n->id);
            REQUIRE(near);
            GraphNode note;
            note.name = "wm_announce", note.args = {"My words"};
            const NodeId rest = b.graph.next(near), mine = b.graph.add(note);
            b.graph.disconnect(near, 0);
            REQUIRE(b.graph.connect({near, mine, 0, 0}));
            REQUIRE(b.graph.connect({mine, rest, 0, 0}));

            VehicleSettings s = settings();
            CHECK(s.name == "Truck");
            CHECK(s.health == 0);
            s.health = kind.health;
            REQUIRE(change([&](const VehicleWork& w) { return change_vehicle(w, vehicle(), s); }));
            CHECK(vehicle().health == kind.health);
            CHECK(*named(b.map.content(), "truck_1")->find("spawnflags") == (*kind.gun ? "190" : "62")); // as in goldrush and fueldump
            REQUIRE(named(b.map.content(), "truck_1_repair"));
            sound();
            RoadblockSpec wall;
            wall.base = "wall_1", wall.at = {60, 1300, 0};
            REQUIRE(change([&](const VehicleWork& w) { const auto r = block_vehicle(w, vehicle(), wall); return r ? Status() : Status(r.error()); }));
            sound();
            {
                const Vehicle v = vehicle();
                REQUIRE(v.blocks.size() == 1);
                CHECK(length(v.blocks[0].at - Vec3{0, 1300, 0}) < 2);
                CHECK(std::abs(std::remainder(v.blocks[0].yaw - 90, 360.0)) < 2);
                CHECK(v.blocks[0].objects.size() >= 6);
                CHECK(*named(b.map.content(), "wall_1")->find("constructible_class") == "3");
                const auto drive = find_vehicle_drive(b.graph, "truck_1");
                REQUIRE(drive->blocks.size() == 1);
                CHECK(drive->damage);
                CHECK(drive->escorted == escorted);
                // Its front stands before the roadblock.
                const Entity* stop = named(b.map.content(), ("truck_1_way" + std::to_string(drive->blocks[0].leg + 1)).c_str());
                REQUIRE(stop);
                double front = 0;
                for (const Aabb& box : kind.solid) front = std::max(front, box.max.x);
                CHECK(vector_of(*stop, "origin").y + front < 1300 - 24);
                CHECK(vector_of(*stop, "origin").y + front > 1300 - 140);
            }
            const auto count = [](const SimResult& r, std::string_view what) { return std::count_if(r.steps.begin(), r.steps.end(), [&](const SimStep& x) { return x.kind == SimStep::Kind::action && x.text.find(what) != std::string::npos; }); };
            const std::size_t legs = find_vehicle_drive(b.graph, "truck_1")->legs, before = find_vehicle_drive(b.graph, "truck_1")->blocks[0].leg;
            const auto ride = [&](std::vector<SimEvent> more, bool beside = true) {
                if (beside) for (int t = 2000; t < 110000; t += 300) more.push_back({t, "truck_1_area", "activate", "allies"});
                else more.push_back({2000, "truck_1_area", "activate", "allies"});
                std::stable_sort(more.begin(), more.end(), [](const SimEvent& x, const SimEvent& y) { return x.time < y.time; });
                return b.run(more);
            };
            CHECK(count(ride({}), "followspline") == static_cast<long long>(legs));
            // Built before it comes: it waits there, and goes on after the dynamite.
            const SimEvent built{1500, "wall_1", "built", "final"}, gone{60000, "wall_1", "death", ""};
            SimResult r = ride({built}, escorted);
            CHECK(count(r, "followspline") == static_cast<long long>(before));
            CHECK(count(r, "A roadblock stops") == 1);
            r = ride({built, gone}, escorted);
            CHECK(count(r, "followspline") == static_cast<long long>(legs));
            CHECK(count(r, "remove") >= 1); // past it, so nobody can build it again
            CHECK(count(r, "brought the Truck through") == 1);
            // Blown up and built again before it comes.
            r = ride({built, {1700, "wall_1", "death", ""}, {1900, "wall_1", "built", "final"}}, escorted);
            CHECK(count(r, "followspline") == static_cast<long long>(before));
            // Damaged on its way: it stops at the next point, until somebody has repaired it.
            r = ride({{3000, "truck_1", "death", ""}}, escorted);
            CHECK(count(r, "followspline") < 4);
            CHECK(count(r, "has been damaged") == 1);
            CHECK(count(r, "My words") >= 1);
            r = ride({{3000, "truck_1", "death", ""}, {20000, "truck_1", "rebirth", ""}}, escorted);
            CHECK(count(r, "followspline") == static_cast<long long>(legs));
            // Both at once: only one of the two is not enough.
            r = ride({built, {30000, "truck_1", "death", ""}, gone}, escorted);
            CHECK(count(r, "followspline") <= static_cast<long long>(before));

            // Loads
            const bool room = !kind.cargo.empty();
            CHECK(change([&](const VehicleWork& w) { return load_vehicle(w, vehicle(), 2, {-900, 0, 0}, "Gold Crate"); }) == room);
            if (room) {
                sound();
                const Vehicle v = vehicle();
                CHECK(v.crates == 2);
                CHECK(v.crate_name == "Gold Crate");
                CHECK(count(ride({}), "followspline") == 0);
                CHECK(count(ride({{2500, "truck_1_load", "death", ""}}), "followspline") == 0);
                r = ride({{2500, "truck_1_load", "death", ""}, {9000, "truck_1_load", "death", ""}});
                CHECK(count(r, "followspline") == static_cast<long long>(legs));
                CHECK(count(r, "setstate truck_1_glow1 invisible") == 1);
                CHECK(count(r, "setstate truck_1_gold2 default") == 1);
                // A tank has no room for it.
                VehicleSettings tank = settings();
                tank.kind = "churchill";
                CHECK_FALSE(change([&](const VehicleWork& w) { return change_vehicle(w, vehicle(), tank); }));
                REQUIRE(change([&](const VehicleWork& w) { return load_vehicle(w, vehicle(), 0, {}, ""); }));
            }
            // Another kind on the same way, and back.
            const std::string all = text();
            for (const VehicleKind& other : vehicle_kinds()) {
                if (&other == &kind) continue;
                INFO("as " << other.id);
                VehicleSettings to = settings();
                to.kind = other.id;
                REQUIRE(change([&](const VehicleWork& w) { return change_vehicle(w, vehicle(), to); }));
                CHECK(*named(b.map.content(), "truck_1")->find("model2") == other.model);
                CHECK(vehicle().health == other.health);
                {
                    // The gun is on the part that has a place for a player, and not in the middle of the tank.
                    const Entity* body = named(b.map.content(), "truck_1");
                    const std::string* on = body->find("tagent");
                    CHECK(vehicle().gun == (*other.gun != 0));
                    CHECK((on != nullptr) == (*other.gun != 0));
                    if (on) {
                        REQUIRE(named(b.map.content(), on->c_str()));
                        CHECK(*named(b.map.content(), on->c_str())->find("model") == other.parts[0].model);
                        VehicleSettings none = settings();
                        none.gun = false;
                        REQUIRE(change([&](const VehicleWork& w) { return change_vehicle(w, vehicle(), none); }));
                        CHECK_FALSE(vehicle().gun);
                        none.gun = true;
                        REQUIRE(change([&](const VehicleWork& w) { return change_vehicle(w, vehicle(), none); }));
                        CHECK(vehicle().gun);
                        // A map of an older version, where somebody ticked MOUNTED_GUN.
                        MapContent older = b.map.content();
                        for (Entity& e : older.entities) if (e.find("_vehicle")) std::erase_if(e.keys, [](const KeyValue& k) { return k.key == "tagent" || k.key == "gun"; });
                        add_map_helpers(older, CompiledGraph{});
                        CHECK(*named(older, "truck_1")->find("tagent") == "truck_1_part1");
                        CHECK(*named(older, "truck_1")->find("gun") == other.gun);
                    }
                }
                CHECK(vehicle().blocks.size() == 1);
                CHECK(text().find("My words") != std::string::npos);
                sound();
                CHECK(count(ride({built, gone}, escorted), "followspline") == static_cast<long long>(find_vehicle_drive(b.graph, "truck_1")->legs));
                to.kind = kind.id;
                REQUIRE(change([&](const VehicleWork& w) { return change_vehicle(w, vehicle(), to); }));
                CHECK(vehicle().health == kind.health);
                CHECK(same_lines(all, text()));
            }
            // Another way: the roadblock goes along. Another name and speed.
            VehicleSettings fast = settings();
            fast.speed = 200, fast.name = "Old Lorry";
            const std::vector<Vec3> way{{0, 0, 0}, {3000, 0, 0}};
            REQUIRE(change([&](const VehicleWork& w) { return change_vehicle(w, vehicle(), fast, way); }));
            CHECK(std::abs(vehicle().blocks[0].at.y) < 2);
            CHECK(settings().name == "Old Lorry");
            CHECK(settings().speed == 200);
            sound();
            // A roadblock that somebody dragged along the way, and beside it.
            const Vec3 there = vehicle().blocks[0].at;
            REQUIRE(change([&](const VehicleWork& w) { return w.edit.translate(vehicle().blocks[0].objects, {300, 60, 0}); }));
            REQUIRE(change([&](const VehicleWork& w) { const Vehicle v = vehicle(); return change_vehicle(w, v, settings(), v.corners); }));
            CHECK(std::abs(vehicle().blocks[0].at.y) < 2);
            CHECK(std::abs(vehicle().blocks[0].at.x - there.x - 300) < 40);
            sound();
            CHECK(count(ride({built, gone}, escorted), "followspline") == static_cast<long long>(find_vehicle_drive(b.graph, "truck_1")->legs));
            // Without all of it, it is what it was at first.
            fast.speed = 120, fast.name = "Truck", fast.health = 0;
            REQUIRE(change([&](const VehicleWork& w) { return unblock_vehicle(w, vehicle(), 1); }));
            REQUIRE(change([&](const VehicleWork& w) { return change_vehicle(w, vehicle(), fast, o.route); }));
            CHECK(b.map.content().entities.size() == objects);
            for (const auto& n : b.graph.nodes) if (n->name == "wm_announce" && n->args[0] == "My words") near = n->id;
            NodeId from = 0;
            for (const GraphWire& w : b.graph.wires) if (w.to == near) from = w.from;
            const NodeId after = b.graph.next(near);
            b.graph.remove(near);
            REQUIRE(b.graph.connect({from, after, 0, 0}));
            CHECK(same_lines(plain, text()));
        }
    }
    // Places that do not work are refused.
    Built b;
    TemplateOptions o;
    o.id = "vehicle", o.route = {{0, 0, 0}, {2000, 0, 0}};
    REQUIRE(b.add(o));
    const Vehicle v = *find_vehicle(b.map.content(), named(b.map.content(), "truck_1")->id);
    for (const double x : {100.0, 1995.0}) {
        MapEdit edit(b.map, "Too close");
        Graph graph = b.graph;
        RoadblockSpec wall;
        wall.base = "wall_1", wall.at = {x, 0, 0};
        CHECK(bool(block_vehicle({b.map, edit, graph, entities, {}}, v, wall)) == (x > 1000));
    }
}

TEST_CASE("A nest on painted ground has a solid floor, and a lost team comes back", "[script][building][posts]") {
    const Catalogue entities = *Catalogue::load(path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
    for (const bool slope : {false, true}) for (const bool ready : {false, true}) {
        Built b;
        {
            MapEdit e(b.map, "Ground");
            REQUIRE(static_cast<bool>(e.add_entity("info_notnull"))); // takes the place of the world, which every real map has first
            TerrainSpec land;
            land.x0 = -512, land.y0 = -512, land.x1 = 512, land.y1 = 512, land.z = 40, land.texture = "test/red";
            const auto made = add_terrain(b.map, e, land);
            REQUIRE(made);
            if (slope) {
                std::map<ObjectId, Patch> patches;
                for (const ObjectId id : *made) if (const auto at = b.map.locate(id); at.found() && !at.is_primitive()) for (const PrimitivePtr& p : b.map.content().entities[at.entity].primitives) if (p->patch()) patches[p->id] = *p->patch();
                REQUIRE(!patches.empty());
                sculpt(patches, {SculptMode::raise, {150, 0, 40}, 300, 40});
                for (auto& [id, patch] : patches) {
                    const auto put = e.replace(id, {patch});
                    REQUIRE(static_cast<bool>(put));
                }
            }
            e.commit();
        }
        MapEdit e(b.map, "Nest");
        PostSpec spec;
        spec.kind = PostKind::nest, spec.ready = ready, spec.who = Builders::both, spec.place = {0, 0, slope ? 50.0 : 40.0};
        const auto made = add_post(spec, b.map, e, entities, b.graph);
        INFO((made ? std::string() : made.error().text()));
        REQUIRE(made);
        e.commit();
        std::vector<ObjectId> floors, built;
        for (const Entity& x : b.map.content().entities) {
            if (const std::string* part = x.find("_part"); part && *part == "floor") floors.push_back(x.id);
            if (iequals(x.classname(), "func_constructible")) built.push_back(x.id);
        }
        REQUIRE(floors.size() == 1);
        const Aabb floor = bounds_of(b.map, floors);
        if (!slope) CHECK(floor.max.z == 40);
        CHECK(floor.max.z >= 40);
        CHECK(floor.max.z == std::round(floor.max.z));
        CHECK(floor.min.x <= -60);
        CHECK(floor.max.x >= 60);
        // Changed, it still has one.
        const auto found = find_post(b.map, b.graph, floors[0]);
        REQUIRE(found);
        PostSpec wish = found->spec;
        wish.arc = 90;
        MapEdit again(b.map, "Change");
        REQUIRE(change_post(*found, wish, b.map, again, entities, b.graph));
        again.commit();
        built.clear();
        int count = 0;
        for (const Entity& x : b.map.content().entities) {
            if (const std::string* part = x.find("_part")) count += *part == "floor";
            if (iequals(x.classname(), "func_constructible")) built.push_back(x.id);
        }
        CHECK(count == 1);
        // What an earlier version let happen: one check mark for all parts.
        MapEdit broken(b.map, "Break");
        for (const ObjectId id : built) REQUIRE(broken.set_key(id, "spawnflags", "1"));
        broken.commit();
        std::size_t fixed = 0;
        MapEdit fix(b.map, "Fix");
        for (const MapProblem& p : check_map(b.map.content(), {}, &entities)) if (p.fix == Fix::give_team) {
            const Status done = apply_fix(fix, p.object, p.fix);
            REQUIRE(done);
            ++fixed;
        }
        fix.commit();
        CHECK(fixed == built.size());
        for (const ObjectId id : built) {
            const Entity& x = b.map.content().entities[b.map.locate(id).entity];
            CHECK(*x.find("spawnflags") == (*x.find("_part") == "built_axis" ? "4" : "8"));
        }
    }
}

TEST_CASE("Command posts and nests have what the game needs, and change later", "[script][building][posts]") {
    const Catalogue entities = *Catalogue::load(path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
    const auto any = [](const Built& b) {
        const auto& all = b.map.content().entities;
        return find_post(b.map, b.graph, std::find_if(all.begin(), all.end(), [](const Entity& e) { return e.find("_post"); })->id);
    };
    const auto entity = [](const Built& b, const std::string& name, std::string_view kind = {}) -> const Entity* {
        for (const Entity& e : b.map.content().entities) if (const std::string* n = e.find("targetname"); n && *n == name && (kind.empty() || iequals(e.classname(), kind))) return &e;
        return nullptr;
    };
    const auto count = [](const Built& b, std::string_view kind) {
        const auto& all = b.map.content().entities;
        return std::count_if(all.begin(), all.end(), [&](const Entity& e) { return iequals(e.classname(), kind); });
    };
    const auto blocks = [](const Built& b) {
        std::set<std::string> out;
        for (const auto& n : b.graph.nodes) if (n->kind == NodeKind::event) out.insert(n->block);
        return out;
    };
    const auto clean = [](const Built& b) {
        for (const GameKind game : {GameKind::et260b, GameKind::etlegacy}) {
            const CompiledGraph c = compile_graph(b.graph, catalogue(), game);
            const MapNames names = MapNames::from(b.map.content());
            for (const GraphProblem& p : check_graph(b.graph, c, {&catalogue(), game, &names, {}, {}, {}})) {
                INFO(p.message << "\n" << c.text);
                CHECK(p.severity == Severity::info);
            }
        }
    };
    const auto change = [](Built& b, const std::function<Result<MadePost>(MapEdit&, Graph&)>& f) {
        MapEdit e(b.map, "Test");
        Graph g = b.graph;
        const auto made = f(e, g);
        INFO((made ? "" : made.error().text()));
        REQUIRE(made);
        e.commit();
        b.graph = std::move(g);
        return made->objects;
    };
    for (const PostKind kind : {PostKind::command_post, PostKind::nest}) for (const Builders who : {Builders::axis, Builders::allies, Builders::both}) {
        Built b;
        PostSpec spec;
        spec.kind = kind, spec.who = who, spec.ready = false, spec.name = "Old \"Mill\"", spec.place = {100, 200, 16}, spec.yaw = 90;
        const auto ids = change(b, [&](MapEdit& e, Graph& g) { return add_post(spec, b.map, e, entities, g); });
        clean(b);
        const bool nest = kind == PostKind::nest;
        CHECK(count(b, "func_constructible") == (who == Builders::both ? 2 : 1));
        const Entity* area = entity(b, "old_mill_1_area");
        REQUIRE(area);
        CHECK((std::atoi(area->find("spawnflags")->c_str()) & 67) == (who == Builders::both ? 3 : who == Builders::allies ? 2 : 1) + (nest ? 0 : 64));
        CHECK(blocks(b).size() == (who == Builders::both ? 3 : 2)); // with the manager
        // What an engineer brings about
        const std::string base = area->find("target")->c_str();
        const std::string block = base + (who == Builders::axis ? "_axis" : "_allies");
        const auto steps = b.run({{1000, block, "buildstart", "final"}, {2000, block, "built", "final"}, {9000, block, "death", ""}});
        CHECK(has_step(steps, nest ? "setstate " + base + "_gun default" : "sethqstatus 1 1") == (nest || who != Builders::axis));
        CHECK(has_step(steps, nest ? "repairmg42 " + base + "_gun" : "setstate " + base + "_closed default"));
        for (const Entity& e : b.map.content().entities) {
            if (iequals(e.classname(), "func_constructible")) CHECK((std::atoi(e.find("spawnflags")->c_str()) & 12) == (*e.find("_part") == "built_axis" ? 4 : 8));
            CHECK(!(e.find("_part") && *e.find("_part") == "floor")); // there is no ground below
        }
        // Everything is found again from any part
        const auto found = find_post(b.map, b.graph, ids.back());
        REQUIRE(found);
        CHECK(found->spec.who == who);
        CHECK(found->spec.name == "Old Mill");
        CHECK(found->spec.yaw == 90);
        CHECK(length(found->spec.place - spec.place) < 0.01);
        CHECK(found->parts.size() == ids.size());
        CHECK(found->script);
        CHECK(found->base == base);
        // Another team, and back to both
        for (const Builders next : {Builders::allies, Builders::axis, Builders::both}) {
            const auto it = any(b);
            REQUIRE(it);
            PostSpec wish = it->spec;
            wish.who = next, wish.name = "New Mill", wish.can_be_destroyed = next != Builders::axis;
            change(b, [&](MapEdit& e, Graph& g) { return change_post(*it, wish, b.map, e, entities, g); });
            clean(b);
            CHECK(count(b, "func_constructible") == (next == Builders::both ? 2 : 1));
            CHECK(count(b, "trigger_objective_info") == 1);
            CHECK(blocks(b).size() == (next == Builders::both ? 3 : 2));
            const auto check = any(b);
            REQUIRE(check);
            CHECK(check->spec.who == next);
            CHECK(check->spec.name == "New Mill");
            CHECK(check->spec.can_be_destroyed == wish.can_be_destroyed);
            CHECK(check->base == base);
        }
        if (nest) {
            // Ready from the start: nothing to build, and no script about it.
            const auto gun = entity(b, base + "_gun", "misc_mg42");
            REQUIRE(gun);
            const ObjectId id = gun->id;
            auto now = find_post(b.map, b.graph, id);
            PostSpec wish = now->spec;
            wish.ready = true, wish.arc = 90;
            change(b, [&](MapEdit& e, Graph& g) { return change_post(*now, wish, b.map, e, entities, g); });
            clean(b);
            CHECK(count(b, "func_constructible") + count(b, "trigger_objective_info") + count(b, "misc_constructiblemarker") == 0);
            CHECK(count(b, "misc_gamemodel") == 2);
            CHECK(blocks(b) == std::set<std::string>{"game_manager"});
            now = find_post(b.map, b.graph, id);
            REQUIRE(now);
            CHECK(now->spec.ready);
            CHECK(now->spec.arc == 90);
            CHECK(now->script);
        }
        // A copy has no script until it gets its own.
        std::vector<ObjectId> all;
        for (const Entity& e : b.map.content().entities) if (e.find("_post")) all.push_back(e.id);
        PostSpec again = find_post(b.map, b.graph, all[0])->spec;
        std::vector<ObjectId> copy;
        {
            MapEdit e(b.map, "Copy");
            const auto made = e.insert(copy_objects(b.map.content(), all), {512, 0, 0});
            REQUIRE(made);
            copy = *made;
            e.commit();
        }
        const auto other = find_post(b.map, b.graph, copy[0]);
        REQUIRE(other);
        CHECK(other->base.empty());
        CHECK(other->script == (nest && again.ready));
        PostSpec wish = other->spec;
        wish.ready = false, wish.who = who;
        change(b, [&](MapEdit& e, Graph& g) { return change_post(*other, wish, b.map, e, entities, g); });
        clean(b);
        const auto one = find_post(b.map, b.graph, all[0]);
        CHECK((one && one->base == base));
        std::set<std::string> gone;
        for (const Entity& e : b.map.content().entities) if (e.find("_post")) if (const std::string* n = e.find("targetname")) gone.insert(n->substr(0, base.size() + 1));
        CHECK(gone.size() >= 2);
    }
}
