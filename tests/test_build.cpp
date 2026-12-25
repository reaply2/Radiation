#include "build/bot_install.h"
#include "build/compile.h"
#include "build/launch.h"
#include "map/building.h"
#include "map/check.h"
#include "map/io.h"
#include "temp_dir.h"
#include "vfs/profiles.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <thread>

using namespace spline;
namespace fs = std::filesystem;

extern fs::path test_program; // main.cpp

namespace {

MapContent parse(const std::string& text) {
    auto parsed = parse_map(text);
    REQUIRE(parsed);
    return std::move(parsed->map);
}

std::string box(int x0, int y0, int z0, int x1, int y1, int z1, const char* texture = "test/wall", int flag = 0) {
    char out[1024];
    const auto end = [&] { return std::string(" ") + texture + " 0 0 0 0.5 0.5 " + std::to_string(flag) + " 0 0\n"; };
    std::string text = "{\n";
    const auto plane = [&](int ax, int ay, int az, int bx, int by, int bz, int cx, int cy, int cz) {
        std::snprintf(out, sizeof out, "( %d %d %d ) ( %d %d %d ) ( %d %d %d )", ax, ay, az, bx, by, bz, cx, cy, cz);
        text += out + end();
    };
    plane(x0, y0, z1, x0, y1, z1, x1, y0, z1);
    plane(x0, y0, z0, x1, y0, z0, x0, y1, z0);
    plane(x0, y0, z0, x0, y0, z1, x1, y0, z0);
    plane(x0, y1, z0, x1, y1, z0, x0, y1, z1);
    plane(x0, y0, z0, x0, y1, z0, x0, y0, z1);
    plane(x1, y0, z0, x1, y0, z1, x1, y1, z0);
    return text + "}\n";
}

// A closed room around a spawn point, or one without a roof.
std::string room(bool roof, const std::string& more = "", const char* spawn_at = "0 0 32") {
    std::string text = "{\n\"classname\" \"worldspawn\"\n";
    text += box(-256, -256, -16, 256, 256, 0) + box(-272, -256, -16, -256, 256, 192) + box(256, -256, -16, 272, 256, 192) + box(-272, -272, -16, 272, -256, 192) + box(-272, 256, -16, 272, 272, 192);
    if (roof) text += box(-272, -272, 192, 272, 272, 208);
    text += "}\n{\n\"classname\" \"team_CTF_bluespawn\"\n\"origin\" \"" + std::string(spawn_at) + "\"\n\"spawnflags\" \"2\"\n}\n";
    return text + "{\n\"classname\" \"light\"\n\"origin\" \"0 0 128\"\n\"light\" \"300\"\n}\n" + more;
}

struct RunJob {
    JobSystem jobs{2};
    Result<CompileResult> operator()(const CompileRequest& request, std::string* printed = nullptr) {
        std::optional<Result<CompileResult>> out;
        const auto job = jobs.submit("compile", [&](Job& own) { out = compile_map(request, own, [&](std::string_view text) { if (printed) *printed += text; }); });
        job->wait();
        REQUIRE(out);
        return *out;
    }
};

} // namespace

TEST_CASE("Programs get their arguments unchanged", "[build][process]") {
    ProcessOptions options{test_program, {"--child", "two words", "", "a\"b", "c:\\dir with space\\", "\\\\\"", "t\xC3\xA9st", "$HOME;%PATH%&|"}, {}, true, true};
    std::string text;
    const auto code = run_process(options, [&](std::string_view part) { text += part; }, {});
    REQUIRE(code);
    CHECK(*code == 7);
    std::erase(text, '\r');
    CHECK(text == "[two words]\n[]\n[a\"b]\n[c:\\dir with space\\]\n[\\\\\"]\n[t\xC3\xA9st]\n[$HOME;%PATH%&|]\n");
    CHECK(shown_command({path_from_utf8("a b/q3map2"), {"-game", "et", "x y"}, {}, true, false}) == "\"a b/q3map2\" -game et \"x y\"");

    options.program = "there is no such program";
    const auto missing = run_process(options, {}, {});
    REQUIRE_FALSE(missing);
    CHECK(missing.error().message.find("no such file") != std::string::npos);
}

TEST_CASE("A running program can be stopped", "[build][process]") {
    const ProcessOptions options{test_program, {"--child", "sleep"}, {}, true, false};
    std::string text;
    const auto start = std::chrono::steady_clock::now();
    const auto code = run_process(options, [&](std::string_view part) { text += part; }, [&] { return text.find("sleep") != std::string::npos; });
    REQUIRE_FALSE(code);
    CHECK(code.error().code == ErrorCode::cancelled);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(20));

    auto process = Process::start(options);
    REQUIRE(process);
    CHECK((*process)->running());
    CHECK((*process)->id() != 0);
    (*process)->stop();
    CHECK_FALSE((*process)->running());
}

TEST_CASE("The compiler's messages lead to the objects", "[build]") {
    CompileLog log;
    // In pieces, as a pipe delivers them.
    const std::string text = "--- BSP ---\r\nWARNING: Couldn't find image for shader textures/test/wall\r\nWARNING: Couldn't find image for shader textures/test/wall\n"
                             "Entity 0, Brush 2: duplicate plane\n0...1...2...3...4...";
    for (std::size_t i = 0; i < text.size(); i += 7) log.add(std::string_view(text).substr(i, 7));
    CHECK(log.step() == "BSP");
    CHECK(log.progress() > 0.1f);
    const float before = log.progress();
    log.add("\n******* leaked *******\nEntity 1, Brush 0: Entity leaked\n************ ERROR ************\nMAX_THINGS exceeded (1 -2.5 3)\n");
    log.finish();
    CHECK(log.progress() >= before);
    CHECK(log.leaked());
    CHECK(log.failed());
    auto items = log.items();
    REQUIRE(items.size() == 4);
    CHECK(items[0].severity == Severity::warning);
    CHECK_FALSE(items[0].hint.empty());
    CHECK(items[1].entity == 0);
    CHECK(items[1].brush == 2);
    CHECK(items[2].severity == Severity::error);
    REQUIRE(items[3].point);
    CHECK(items[3].point->y == -2.5);

    CompileLog light; // thousands of these are one message
    light.add("0WARNING: plane[lm->axisNum] == 0\n.WARNING: plane[lm->axisNum] == 0\nWARNING: plane[lm->axisNum] == 0\n");
    REQUIRE(light.items().size() == 1);
    CHECK_FALSE(light.items()[0].hint.empty());

    const MapContent map = parse(room(true));
    locate(items, map);
    CHECK(items[0].object == 0);
    CHECK(items[1].object == map.entities[0].primitives[2]->id);
    CHECK(items[2].object == map.entities[1].id);

    const auto line = read_leak_line("1 2 3\r\nbroken\n4.5 5 nan\n-1 0 6\n");
    REQUIRE(line.size() == 2);
    CHECK(line[1] == Vec3{-1, 0, 6});
}

TEST_CASE("Only what a change needs is compiled again", "[build]") {
    CompileRequest request;
    request.name = "a";
    request.preset = standard_presets()[1];
    request.map = parse(room(true));
    const CompileState first = describe(request);
    const auto need = [&](const std::string& map, bool open = true) {
        CompileRequest next = request;
        next.map = parse(map);
        return plan_compile(describe(next), &first, [&](Vec3) { return open; }).need;
    };
    CHECK(plan_compile(first, nullptr, {}).need == CompileNeed::everything);
    CHECK(need(room(true)) == CompileNeed::nothing);
    CHECK(need("// a comment\n" + room(true)) == CompileNeed::nothing);
    // A spawn point that moved inside the walls, and one that may be outside.
    CHECK(need(room(true, "", "64 0 32")) == CompileNeed::entities);
    CHECK(need(room(true, "", "64 0 32"), false) == CompileNeed::everything);
    CHECK(need(room(true, "{\n\"classname\" \"script_multiplayer\"\n\"origin\" \"0 0 32\"\n\"scriptname\" \"game_manager\"\n}\n")) == CompileNeed::entities);
    CHECK(need(room(true, "{\n\"classname\" \"light\"\n\"origin\" \"0 0 32\"\n}\n")) == CompileNeed::everything);
    CHECK(need(room(false)) == CompileNeed::everything);
    CompileRequest other = request;
    other.preset = standard_presets()[0];
    CHECK(plan_compile(describe(other), &first, [](Vec3) { return true; }).need == CompileNeed::everything);
    CompileState leaking = first;
    leaking.leaked = true;
    CompileRequest moved = request;
    moved.map = parse(room(true, "", "64 0 32"));
    CHECK(plan_compile(describe(moved), &leaking, [](Vec3) { return true; }).need == CompileNeed::everything);
}

TEST_CASE("The compile commands follow the profile", "[build]") {
    CompileRequest request;
    request.name = "a";
    request.compiler = path_from_utf8("tools dir/q3map2");
    request.work_folder = "work";
    request.profile.base_path = "game";
    request.profile.mod = "legacy";
    request.profile.extra_folders = {"more"};
    request.preset = {"mine", "-meta -samplesize 8", "", "-light \"two words\""};
    const auto commands = compile_commands(request);
    REQUIRE(commands.size() == 2);
    const auto& a = commands[0].arguments;
    CHECK(a[0] == "-game");
    CHECK(a[1] == "et");
    CHECK(std::find(a.begin(), a.end(), "-fs_pakpath") != a.end());
    CHECK(std::find(a.begin(), a.end(), "legacy") != a.end());
    CHECK(a[a.size() - 2] == "8");
    CHECK(a.back() == "work/etmain/maps/a.map");
    CHECK(commands[1].arguments[commands[1].arguments.size() - 2] == "two words");
    CHECK(map_name(path_from_utf8("My M\xC3\xA4p (2).map")) == "my_m__p__2_");
    CHECK(map_name("") == "untitled");
}

TEST_CASE("The game starts in the map", "[build][launch]") {
    TempDir dir;
    dir.write("game/etl.exe", "x");
    GameProfile profile;
    profile.base_path = dir / "game";
    profile.executable = dir / "game/etl.exe";
    profile.mod = "legacy";
    LaunchOptions options;
    options.bots = 6;
    options.arguments = "+set g_gravity 200";
    const auto command = launch_command(profile, "beach", dir / "home", options);
    REQUIRE(command);
    const auto& a = command->arguments;
    const auto at = [&](const char* word) { return std::find(a.begin(), a.end(), word) - a.begin(); };
    CHECK(a[static_cast<std::size_t>(at("fs_homepath")) + 1] == path_to_utf8(dir / "home"));
    CHECK(a[static_cast<std::size_t>(at("sv_pure")) + 1] == "0");
    CHECK(at("r_fullscreen") == static_cast<std::ptrdiff_t>(a.size())); // the game would save it over the player's own
    CHECK(at("g_gravity") < at("+devmap")); // settings only count before the map
    CHECK(a[static_cast<std::size_t>(at("+devmap")) + 1] == "beach");
    // ET: Legacy refuses this.
    CHECK_FALSE(launch_command(profile, "beach", dir / "game", options));
    profile.executable.clear();
    CHECK_FALSE(launch_command(profile, "beach", dir / "home", options));

    options.team = 2;
    options.player_class = 2;
    REQUIRE(write_join_file(profile, "beach", dir / "home", options));
    CHECK(dir.read("home/legacy/autoexec_devmap_beach.cfg").ends_with("\nteam b 2\n"));
    options.team = 0;
    REQUIRE(write_join_file(profile, "beach", dir / "home", options));
    CHECK_FALSE(fs::exists(dir / "home/legacy/autoexec_devmap_beach.cfg"));
    // A file that the player wrote stays.
    dir.write("home/legacy/autoexec_devmap_beach.cfg", "say hello\n");
    options.team = 1;
    REQUIRE(write_join_file(profile, "beach", dir / "home", options));
    CHECK(dir.read("home/legacy/autoexec_devmap_beach.cfg") == "say hello\n");
}

TEST_CASE("The game's log says what is wrong with the map", "[build][launch]") {
    const auto errors = game_errors("       0 ^1ERROR No 'script_multiplayer' found in map\n    2000 ^1G_Script_ScriptParse():^7 Error (line 3)\n      50 loaded\n    2100 ^1G_Script_ScriptParse():^7 Error (line 3)\n^3ERROR: last^");
    REQUIRE(errors.size() == 2);
    CHECK(errors[0] == "G_Script_ScriptParse(): Error (line 3)");
    CHECK(errors[1] == "ERROR: last^");
}

TEST_CASE("A finished map goes where the game finds it", "[build][launch]") {
    TempDir dir;
    dir.write("game/etmain/pak0.pk3", "");
    dir.write("work/etmain/maps/beach.bsp", "new map");
    dir.write("work/etmain/maps/beach/lm_0000.tga", "light");
    dir.write("work/etmain/scripts/q3map2_beach.shader", "shader");
    dir.write("mine/Beach.map", "map");
    dir.write("mine/Beach.script", "new script");
    dir.write("home/etmain/maps/beach.bsp", "old map");
    dir.write("home/etmain/maps/beach.script", "old script");
    GameProfile profile;
    profile.base_path = dir / "game";
    profile.mod = "legacy";
    const auto install = [&] { return install_map(dir / "work/etmain/maps/beach.bsp", "beach", dir / "mine/Beach.map", profile, dir / "home"); };
    auto warnings = install();
    REQUIRE(warnings);
    CHECK(warnings->empty());
    CHECK(dir.read("home/etmain/maps/beach.bsp") == "new map");
    CHECK(dir.read("home/etmain/maps/beach.script") == "new script");
    CHECK(dir.read("home/etmain/maps/beach/lm_0000.tga") == "light");
    CHECK(dir.read("home/etmain/scripts/q3map2_beach.shader") == "shader");
    CHECK(read_file(backup_path(dir / "home/etmain/maps/beach.script", 1), 100).operator*() == "old script");
    CHECK(dir.read("mine/Beach.map") == "map");
    // The game complains when a map has no arena file. A map may bring its own.
    CHECK(dir.read("home/etmain/scripts/beach.arena").find("\"beach\"") != std::string::npos);
    dir.write("mine/Beach.arena", "{ map \"Beach\" timelimit \"15\" longname \"The Beach\" }");
    REQUIRE(install());
    CHECK(dir.read("home/etmain/scripts/beach.arena") == "{ map \"beach\" timelimit 15 longname \"The Beach\" }");
    CHECK(dir.read("home/etmain/sound/scripts/beach.sounds").starts_with("//"));
    // The mod folder comes before etmain, so this one would win.
    dir.write("home/legacy/maps/beach.bsp", "in the way");
    warnings = install();
    REQUIRE(warnings);
    REQUIRE(warnings->size() == 1);
    CHECK((*warnings)[0].find("older maps/beach.bsp") != std::string::npos);
}

TEST_CASE("Play here starts both teams at the camera", "[build][launch]") {
    const MapContent map = parse(room(true));
    const std::string before = write_map(map);
    const MapContent copy = start_here(map, {100.4, 50, 72}, 90);
    CHECK(write_map(map) == before);
    int active = 0;
    for (const Entity& e : copy.entities) {
        if (!e.classname().starts_with("team_CTF_")) continue;
        if (*e.find("spawnflags") == "2") {
            ++active;
            CHECK(*e.find("origin") == "100 50 32");
            CHECK(*e.find("angle") == "90");
        }
    }
    CHECK(active == 2);
    CHECK(parse_map(write_map(copy)));

    // The game ends without a spawn area, so the copy gets one.
    MapContent playable = map;
    CHECK(make_playable(playable, {}, 0).size() == 2); // and a view for spectators
    CHECK(playable.entities[playable.entities.size() - 2].classname() == "team_WOLF_objective");
    CHECK(has_view(playable));
    CHECK(make_playable(playable, {}, 0).empty());
    MapContent empty = parse("{\n\"classname\" \"worldspawn\"\n}\n");
    CHECK(make_playable(empty, {0, 0, 64}, 0).size() == 3);
}

// Needs a real q3map2: the one that tools/q3map2 builds, or SPLINE_Q3MAP2.
TEST_CASE("q3map2 compiles a room and finds a hole", "[build][q3map2]") {
    fs::path compiler = test_program.parent_path().parent_path().parent_path() / "q3map2" / "q3map2.exe";
    if (!fs::exists(compiler)) compiler.replace_extension();
    if (const char* chosen = std::getenv("SPLINE_Q3MAP2")) compiler = path_from_utf8(chosen);
    if (!fs::exists(compiler)) SKIP("There is no q3map2. tools/q3map2 builds one.");
    TempDir dir;
    // The picture has another name than the shader, so only the shader file leads to it.
    fs::create_directories(dir / "game/etmain/scripts");
    fs::create_directories(dir / "game/etmain/pictures");
    REQUIRE(save_file(dir / "game/etmain/scripts/shaderlist.txt", "test\n", {.backups = 0}));
    REQUIRE(save_file(dir / "game/etmain/scripts/test.shader", "textures/test/wall\n{\n\tqer_editorimage pictures/stone.tga\n\t{\n\t\tmap pictures/stone.tga\n\t}\n}\n", {.backups = 0}));
    REQUIRE(save_file(dir / "game/etmain/pictures/stone.tga", std::string("\0\0\2\0\0\0\0\0\0\0\0\0\1\0\1\0\x18\0abc", 21), {.backups = 0}));
    CompileRequest request;
    request.name = "room";
    request.compiler = compiler;
    request.work_folder = dir / "work";
    request.profile.base_path = dir / "game";
    request.preset = standard_presets()[0];
    request.map = parse(room(true));
    RunJob run;
    std::string printed;
    auto result = run(request, &printed);
    INFO(printed);
    REQUIRE(result);
    CHECK_FALSE(result->leaked);
    CHECK(result->commands.size() == 3);
    CHECK(std::none_of(result->items.begin(), result->items.end(), [](const LogItem& i) { return i.severity == Severity::error; }));
    const auto bsp = read_file(result->bsp, 1 << 26);
    REQUIRE(bsp);
    CHECK(bsp->substr(0, 4) == "IBSP");
    CHECK((*bsp)[4] == 47);
    CHECK(open_place(*bsp, {0, 0, 64}));
    CHECK_FALSE(open_place(*bsp, {0, 0, 1000}));
    CHECK_FALSE(open_place(*bsp, {0, 0, -8}));
    const bool full_has_no_picture = printed.find("Couldn't find image for shader") != std::string::npos;
    INFO(printed);

    result = run(request);
    REQUIRE(result);
    CHECK(result->plan.need == CompileNeed::nothing);

    // Only the place of the spawn point is new.
    request.map = parse(room(true, "", "64 32 40"));
    printed.clear();
    result = run(request, &printed);
    REQUIRE(result);
    CHECK(result->plan.need == CompileNeed::entities);
    CHECK(result->commands.size() == 1);
    CHECK(read_file(result->bsp, 1 << 26)->find("64 32 40") != std::string::npos);
    // It has to read the shader files before it looks for their pictures, see tools/q3map2/CMakeLists.txt.
    CHECK_FALSE(full_has_no_picture);
    CHECK(
        printed.find("Couldn't find image for shader") == std::string::npos);

    request.map = parse(room(false));
    printed.clear();
    result = run(request, &printed);
    REQUIRE(result);
    CHECK(result->leaked);
    CHECK(result->commands.size() == 2); // no visibility
    REQUIRE(result->leak_line.size() > 1);
    CHECK(result->leak_line.back() == Vec3{0, 0, 128}); // the light is nearest to the hole
    REQUIRE(std::any_of(result->items.begin(), result->items.end(), [&](const LogItem& i) { return i.object == request.map.entities[2].id && i.severity == Severity::error; }));
    // The hole is still known when nothing is compiled.
    result = run(request);
    REQUIRE(result);
    CHECK(result->leaked);
    CHECK(result->leak_line.size() > 1);
}

TEST_CASE("Bots are installed beside the game and not in it", "[build][bots]") {
    TempDir dir;
    const std::string cfg = "[Log]\nMinBots = 3\n[ServerManager]\nMaxBots = 20\nOther = 1\n";
    dir.write("game/legacy/omni-bot/omnibot_et.dll", "x");
    dir.write("game/legacy/omni-bot/et/user/omni-bot.cfg", cfg);
    dir.write("own bots/omnibot_et.dll", "x");
    GameProfile profile;
    profile.base_path = dir / "game";
    BotData data;
    auto w = std::make_shared<Waypoint>();
    w->id = 1;
    data.nav.points.push_back(w);
    // Found by the editor, and chosen by the user: a folder in the game is only copied from.
    for (const bool chosen : {false, true}) {
        if (chosen) profile.omnibot_path = dir / "game/legacy/omni-bot";
        const auto to = install_bots(data, "", "beach", profile, 6, dir / (chosen ? "copy 2" : "copy 1"));
        REQUIRE(to);
        CHECK(*to == dir / (chosen ? "copy 2" : "copy 1"));
        CHECK(fs::exists(*to / "omnibot_et.dll"));
        CHECK(fs::exists(*to / "et" / "nav" / "beach.way"));
        const auto text = read_file(*to / "et" / "user" / "omni-bot.cfg", 10000);
        REQUIRE(text);
        CHECK(*text == "[Log]\nMinBots = 3\n[ServerManager]\nMinBots = 6\nMaxBots = 6\nOther = 1\n");
        CHECK(dir.read("game/legacy/omni-bot/et/user/omni-bot.cfg") == cfg);
        CHECK_FALSE(fs::exists(dir / "game/legacy/omni-bot/et/nav"));
    }
    profile.omnibot_path = dir / "own bots";
    const auto own = install_bots(data, "", "beach", profile, 6, dir / "copy 3");
    REQUIRE(own);
    CHECK(*own == dir / "own bots");
    CHECK(fs::exists(dir / "own bots/et/nav/beach.way"));
}
