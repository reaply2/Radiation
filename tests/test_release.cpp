// What is needed to finish a map: ground, prefabs, the compiled map, the
// running script, and the release.
#include "build/blend.h"
#include "build/compile.h"
#include "build/objdata.h"
#include "build/package.h"
#include "map/bsp.h"
#include "map/io.h"
#include "map/prefab.h"
#include "map/scene.h"
#include "map/sky.h"
#include "map/sky_flight.h"
#include "map/terrain.h"
#include "script/trace.h"
#include "model_builder.h"
#include "temp_dir.h"
#include "vfs/image.h"
#include "vfs/pk3.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <random>

using namespace spline;
namespace fs = std::filesystem;
extern fs::path test_program; // main.cpp

namespace {

struct Ground {
    MapDocument document;
    std::vector<ObjectId> patches;
    explicit Ground(const TerrainSpec& spec) {
        MapEdit edit(document, "Add ground");
        const auto made = add_terrain(document, edit, spec);
        REQUIRE(made);
        edit.commit();
        const auto at = document.locate(made->front());
        for (const PrimitivePtr& p : document.content().entities[at.entity].primitives) {
            if (p->patch()) patches.push_back(p->id);
        }
    }
    const Patch& patch(std::size_t i) const {
        const auto at = document.locate(patches[i]);
        return *document.content().entities[at.entity].primitives[at.primitive]->patch();
    }
};

} // namespace

TEST_CASE("Ground is made of small patches that stay joined", "[terrain]") {
    Ground g({0, 0, 1024, 1024, 0, 64, "test/grass"});
    REQUIRE(g.patches.size() == 4);
    CHECK(g.patch(0).width == 9);
    std::map<ObjectId, Patch> work;
    for (std::size_t i = 0; i < 4; ++i) work[g.patches[i]] = g.patch(i);
    sculpt(work, {SculptMode::raise, {512, 512, 0}, 300, 100});
    sculpt(work, {SculptMode::smooth, {512, 480, 0}, 200, 0.5});
    sculpt(work, {SculptMode::lower, {100, 100, 0}, 200, 5000, -200});
    std::map<std::pair<double, double>, double> heights;
    double top = 0, low = 0;
    for (const auto& [id, p] : work) {
        for (const PatchPoint& point : p.points) {
            const auto [it, fresh] = heights.emplace(std::pair(point.position.x, point.position.y), point.position.z);
            CHECK(it->second == Catch::Approx(point.position.z).margin(1e-9));
            top = std::max(top, point.position.z), low = std::min(low, point.position.z);
        }
    }
    CHECK(top > 50);
    CHECK(low == -200);
    CHECK(heights.size() == 17 * 17);
}

TEST_CASE("Paint on the ground is kept in the file and becomes shaders for the compiler", "[terrain][build]") {
    Ground g({0, 0, 512, 512, 0, 64, "test/grass"});
    Patch p = g.patch(0);
    CHECK_FALSE(blend_of(p));
    CHECK(paint_blend(p, {0, 0, 0}, 100, "test/rock"));
    const auto blend = blend_of(p);
    REQUIRE(blend);
    CHECK(std::count(blend->on.begin(), blend->on.end(), 1) == 4);
    MapContent map = g.document.content();
    for (Entity& e : map.entities) {
        for (PrimitivePtr& q : e.primitives) {
            if (!q->patch()) continue;
            auto fresh = std::make_shared<Primitive>(*q);
            fresh->data = p, fresh->raw = {};
            q = fresh;
        }
    }
    const auto again = parse_map(write_map(map));
    REQUIRE(again);
    MapContent read = again->map;
    const BlendFiles files = prepare_blends(read, [](const std::string& t) { return BlendSource{"textures/" + t + ".tga", {"grasssteps"}}; });
    REQUIRE(files.pictures.size() == 1);
    CHECK(files.notes.empty());
    CHECK(files.shader.find("q3map_indexed") != std::string::npos);
    CHECK(files.shader.find("_0to1") != std::string::npos);
    CHECK(files.shader.find("surfaceparm grasssteps") != std::string::npos);
    const Entity& own = read.entities.back();
    CHECK(own.primitives.size() == 1);
    REQUIRE(own.find("_indexmap"));
    CHECK(files.pictures.contains(*own.find("_indexmap")));
    CHECK(own.primitives[0]->patch()->comments.empty());
    // Erasing all of it leaves nothing behind.
    CHECK(paint_blend(p, {0, 0, 0}, 5000, ""));
    CHECK(p.comments.empty());
}

TEST_CASE("A picture beside the map that says where textures go is found", "[build][indexmap]") {
    TempDir dir;
    // The old way to paint ground, with a picture beside the map.
    dir.write("maps/Old.PCX", "a picture");
    CompileRequest old;
    old.source_folder = dir / "maps";
    old.work_folder = dir / "work_old";
    old.map = Ground({0, 0, 1024, 1024, 0, 64, "test/grass", 256, true, "test/sky", 512}).document.content();
    Entity& ground = *std::find_if(old.map.entities.begin(), old.map.entities.end(), [](const Entity& e) { return !e.primitives.empty(); });
    ground.keys.push_back({"alphamap", "old.pcx", {}, {}, {}});
    CHECK(add_index_maps(old, nullptr).empty());
    const std::string first = *ground.find("alphamap");
    CHECK(dir.read("work_old/etmain/" + first) == "a picture");
    dir.write("maps/Old.PCX", "another");
    ground.keys.back().value = "C:\\somewhere\\old.pcx";
    CHECK(add_index_maps(old, nullptr).empty());
    CHECK(*ground.find("alphamap") != first);
    // One that is nowhere does not stop the compiler, and is said.
    ground.keys.back().value = "../secret.pcx";
    dir.write("secret.pcx", "x");
    const auto notes = add_index_maps(old, nullptr);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].find("secret.pcx") != std::string::npos);
    CHECK_FALSE(ground.find("alphamap"));
}

TEST_CASE("The compiled ground can be read with its light, portals and visibility", "[terrain][build][q3map2]") {
    fs::path compiler = test_program.parent_path().parent_path().parent_path() / "q3map2" / "q3map2.exe";
    if (!fs::exists(compiler)) compiler.replace_extension();
    if (!fs::exists(compiler)) SKIP("There is no q3map2. tools/q3map2 builds one.");
    TempDir dir;
    std::string picture("\0\0\2\0\0\0\0\0\0\0\0\0\x10\0\x10\0\x18\x00", 18);
    picture += std::string(768, '\x70');
    for (const char* name : {"grass", "rock", "sky"}) dir.write("game/etmain/textures/test/" + std::string(name) + ".tga", picture);
    dir.write("game/etmain/scripts/test.shader", "textures/test/sky\n{\n surfaceparm sky\n surfaceparm noimpact\n surfaceparm nolightmap\n q3map_skylight 200 3\n}\n");
    dir.write("game/etmain/scripts/shaderlist.txt", "test\n");
    Ground g({0, 0, 1024, 1024, 0, 64, "test/grass", 256, true, "test/sky", 512});
    CompileRequest r;
    r.map = g.document.content();
    for (Entity& e : r.map.entities) {
        for (PrimitivePtr& q : e.primitives) {
            if (!q->patch()) continue;
            auto fresh = std::make_shared<Primitive>(*q);
            paint_blend(std::get<Patch>(fresh->data), {512, 512, 0}, 300, "test/rock");
            fresh->raw = {};
            q = fresh;
        }
    }
    Entity spawn;
    spawn.id = r.map.next_id++;
    for (const auto& [k, v] : {std::pair("classname", "team_CTF_bluespawn"), std::pair("origin", "512 512 64"), std::pair("spawnflags", "2")}) spawn.keys.push_back({k, v, {}, {}, {}});
    r.map.entities.push_back(spawn);
    // A roof above a part of the sky.
    auto roof = std::make_shared<Primitive>();
    roof->id = r.map.next_id++;
    roof->data = make_box({0, 0, 900}, {256, 1024, 916}, r.map.shaders.intern("test/rock"));
    r.map.entities[0].primitives.push_back(roof);
    r.name = "ground";
    r.compiler = compiler;
    r.profile.base_path = dir / "game";
    r.work_folder = dir / "work";
    r.preset = standard_presets()[0];
    CHECK(add_blends(r).empty());
    std::string printed;
    JobSystem jobs(2);
    std::optional<Result<CompileResult>> out;
    jobs.submit("compile", [&](Job& own) { out = compile_map(r, own, [&](std::string_view text) { printed += text; }); })->wait();
    INFO(printed);
    REQUIRE(*out);
    CHECK_FALSE((*out)->leaked);
    CHECK(printed.find("Couldn't find image for shader textures/spline") == std::string::npos);
    const auto data = read_file((*out)->bsp, 1 << 28);
    REQUIRE(data);
    CHECK(data->find("_0to1") != std::string::npos);
    const auto bsp = parse_bsp(*data);
    REQUIRE(bsp);
    CHECK(bsp->indices.size() > 1000);
    CHECK(bsp->light_count > 0);
    CHECK(std::any_of(bsp->surfaces.begin(), bsp->surfaces.end(), [](const BspSurface& s) { return s.sky; }));
    CHECK(bsp->visible_indices(-1).size() < bsp->indices.size());
    CHECK(std::any_of(bsp->shaders.begin(), bsp->shaders.end(), [](const std::string& s) { return s.ends_with("_0to1"); }));
    CHECK_FALSE(bsp->grid.empty());
    CHECK(bsp->light_at({512, 512, 200}) > 0.05f);
    CHECK(bsp->cluster_at({512, 512, 100}) >= 0);
    CHECK(bsp->cluster_at({5000, 0, 0}) == -1);
    if (bsp->clusters > 0) {
        const int here = bsp->cluster_at({512, 512, 100});
        CHECK(bsp->sees(here, here));
        CHECK(bsp->visible_indices(here).size() <= bsp->indices.size());
        const auto text = read_file(fs::path((*out)->bsp).replace_extension(".prt"), 1 << 24);
        REQUIRE(text);
        CHECK(parse_portals(*text));
    }
    // The way of a mortar shell above the sky.
    const auto area = area_of(r.map.entities[0]);
    REQUIRE(area);
    CHECK(area->valid());
    CHECK(area->right - area->left == area->top - area->bottom);
    CHECK((area->left < 0 && area->right > 1024 && area->bottom < 0 && area->top > 1024));
    const auto heights = read_sky_heights(*data);
    REQUIRE(heights);
    const auto cell = [&](double x, double y) { return static_cast<std::size_t>(std::lround((area->top - y) / (area->top - area->bottom) * 256) * 256 + std::lround((x - area->left) / (area->right - area->left) * 256)); };
    CHECK(heights->sky[cell(512, 512)] == Catch::Approx(512).margin(1));
    CHECK(heights->ground[cell(512, 512)] == Catch::Approx(0).margin(1));
    CHECK(heights->sky[cell(area->left + 4, 512)] == SkyHeights::none);
    CHECK(heights->covered > heights->open / 6);
    CHECK(heights->covered < heights->open / 3);
    CHECK(heights->cover.z == Catch::Approx(900));
    // Read as BG_LoadTraceMap in bg_tracemap.c does.
    const std::string picture_of = write_tracemap(*heights);
    REQUIRE(picture_of.size() == 18 + 256 * 256 * 4 + 26);
    CHECK(static_cast<int>(picture_of[2]) == 2);
    CHECK(static_cast<int>(picture_of[16]) == 32);
    std::int32_t numbers[6];
    std::memcpy(numbers, picture_of.data() + 18, sizeof numbers);
    const std::size_t from = 18 + ((255 - cell(512, 512) / 256) * 256 + cell(512, 512) % 256) * 4;
    const float seen = static_cast<float>(numbers[4]) + static_cast<float>(static_cast<unsigned char>(picture_of[from])) * static_cast<float>(numbers[5] - numbers[4]) / 254;
    CHECK(seen <= 512.01f);
    CHECK(seen > 500);
    CHECK(static_cast<unsigned char>(picture_of[from + 3]) == 255);
    // Damaged ones never crash.
    std::mt19937 random(7);
    for (int i = 0; i < 300; ++i) {
        std::string bad = *data;
        for (int k = 0; k < 4; ++k) {
            const std::uint32_t v = random() % 3 ? random() : random() % 4096;
            std::memcpy(bad.data() + (k == 0 ? random() % 140 : random() % (bad.size() - 4)), &v, 4);
        }
        if (random() % 4 == 0) bad.resize(random() % bad.size());
        if (const auto read = parse_bsp(bad)) {
            static_cast<void>(read->cluster_at({1, 2, 3}));
            if (i % 5 == 0) static_cast<void>(read_sky_heights(bad));
            static_cast<void>(read->light_at({1, 2, 3}));
            for (const int c : {-1, 0, 1, 100000}) static_cast<void>(read->visible_indices(c));
        }
    }
}

TEST_CASE("A damaged portal file never crashes", "[build]") {
    const std::string good = "PRT1\n2\n1\n0\n4 0 1 0 (0 0 0 ) (64 0 0 ) (64 64 0 ) (0 64 0 ) \n";
    const auto read = parse_portals(good);
    REQUIRE(read);
    REQUIRE(read->size() == 1);
    CHECK(read->front().points[2] == Vec3{64, 64, 0});
    std::mt19937 random(8);
    for (int i = 0; i < 2000; ++i) {
        std::string bad = good;
        for (int k = 0; k < 3; ++k) bad[random() % bad.size()] = "0987654321-.() \nPe"[random() % 18];
        static_cast<void>(parse_portals(bad));
    }
}

TEST_CASE("A prefab is placed, changed and updated", "[prefab]") {
    MapDocument document;
    MapEdit first(document, "first");
    const auto made = first.add_entity("light");
    REQUIRE(made);
    REQUIRE(first.set_key(*made, "origin", "100 0 0"));
    REQUIRE(first.set_key(*made, "light", "300"));
    first.commit();
    const std::vector<ObjectId> ids{*made};
    Transform at;
    at.origin = {100, 0, 0};
    const auto part = make_prefab(document.content(), ids, at);
    REQUIRE(part);
    const auto file = parse_prefab("lamp", write_map(*part));
    REQUIRE(file);
    MapEdit second(document, "second");
    Transform to;
    to.origin = {500, 0, 0};
    REQUIRE(place_prefab(second, *file, to));
    second.commit();
    REQUIRE(find_prefabs(document.content()).size() == 1);
    CHECK(*document.content().entities.back().find("origin") == "500 0 0");
    std::string text = write_map(*part);
    text.replace(text.find("300"), 3, "700");
    const auto newer = parse_prefab("lamp", text);
    REQUIRE(newer);
    MapEdit third(document, "third");
    const auto count = update_prefabs(third, *newer);
    REQUIRE(count);
    CHECK(*count == 1);
    third.commit();
    CHECK(*document.content().entities.back().find("light") == "700");
    CHECK(*document.content().entities.back().find("origin") == "500 0 0");
    const auto read = parse_map(write_map(document.content()));
    REQUIRE(read);
    CHECK(find_prefabs(read->map).size() == 1);
}

TEST_CASE("The log of the game leads back to the script", "[script][trace]") {
    const Script script = parse_script("game_manager\n{\n\tspawn\n\t{\n\t\tglobalaccum 1 set 0\n\t\twait 500\n\t\twm_announce \"Hello there!\"\n\t}\n\ttrigger go\n\t{\n\t\twait 500\n\t\twm_announce \"Gone\"\n\t}\n}\n").script;
    ScriptTrace trace(script);
    auto steps = trace.add("   100 ^71000 : (^5game_manager^7) ^9GScript Event: ^5spawn \n   100 ^71000 : (^5game_manager^7) ^9GScript Action: ^dglobalaccum 1 set 0\nnoise\n   1");
    REQUIRE(steps.size() == 2);
    CHECK(steps[0].place == ScriptPlace{0, 0, -1});
    CHECK(steps[1].place == ScriptPlace{0, 0, 0});
    CHECK(steps[1].time == 1000);
    steps = trace.add("00 ^72000 : (^5game_manager^7) ^9GScript Event: ^5trigger go\n 9 ^72000 : (^5game_manager^7) ^9GScript Action: ^dwait 500\n 9 ^72000 : (^5game_manager^7) ^9GScript Action: ^dwm_announce \"Hello there!\"\n 9 ^72000 : (^5door^7) ^3GScript Event Not Handled: death \n");
    REQUIRE(steps.size() == 4);
    CHECK(steps[0].place == ScriptPlace{0, 1, -1});
    CHECK(steps[1].place == ScriptPlace{0, 1, 0});
    CHECK(steps[2].place == ScriptPlace{0, 0, 2}); // the first event goes on
    CHECK_FALSE(steps[3].handled);
    CHECK_FALSE(steps[3].place);
}

TEST_CASE("The texts of the limbo screen are read and changed as the game reads them", "[package][objdata]") {
    // As maps have it: comments, a tab, texts in two parts, and words that nobody knows.
    const std::string file = "// Mine\r\nwm_mapdescription\tallied \"Steal the \" /* and */ \"gold.*Now.\"\r\nWM_objective_axis_desc 2 \"Say \\\"no\\\"\" // two\nsomething 3 \"else\"\nwm_mapdescription nobody \"x\"\nwm_objective_axis_desc 2 \"Stop them\"";
    const auto texts = read_objdata(file);
    REQUIRE(texts);
    CHECK(texts->at({Readers::allies, 0}) == "Steal the gold.*Now.");
    CHECK(texts->at({Readers::axis, 2}) == "Stop them"); // the last one counts
    CHECK(texts->at({Readers::spectators, 0}).empty());
    // One text changes, and the rest stays letter by letter.
    auto now = change_objdata(file, {Readers::axis, 2}, "Hold\nthe \"bank\"\\");
    REQUIRE(now);
    std::string wanted = file;
    wanted.replace(wanted.rfind("\"Stop them\""), 11, "\"Hold*the 'bank'/\"");
    CHECK(*now == wanted);
    now = change_objdata(*now, {Readers::allies, 0}, "Go");
    now = change_objdata(*now, {Readers::spectators, 0}, "Watch");
    now = change_objdata(*now, {Readers::allies, 8}, "Last");
    REQUIRE(now);
    CHECK(now->find("wm_mapdescription\tallied \"Go\"\r\nWM_") != std::string::npos);
    CHECK(now->ends_with("\nwm_mapdescription neutral \"Watch\"\nwm_objective_allied_desc 8 \"Last\"\n"));
    CHECK(read_objdata(*now)->at({Readers::axis, 2}) == "Hold*the 'bank'/");
    // Nothing to write makes no file. No such objective, and files where the game stops, are not touched.
    CHECK(change_objdata("", {Readers::axis, 1}, "")->empty());
    CHECK_FALSE(change_objdata("", {Readers::axis, 9}, "a"));
    CHECK_FALSE(change_objdata("", {Readers::spectators, 1}, "a"));
    for (const char* bad : {"wm_mapdescription axis \"open", "wm_mapdescription axis \"new\nline\"", "wm_objective_axis_desc 9 \"a\"", "wm_objective_axis_desc \"1\" \"a\"", "wm_objective_axis_desc 1", "/* open", "wm_mapdescription \"axis\" \"one text\""}) {
        CAPTURE(bad);
        CHECK_FALSE(read_objdata(bad));
        CHECK_FALSE(change_objdata(bad, {Readers::axis, 0}, "a"));
    }
    std::mt19937 random(7);
    for (int i = 0; i < 20000; ++i) {
        std::string s = file;
        for (int k = 0; k < 5; ++k) s[random() % s.size()] = "\"\\/*\n 19wa"[random() % 10];
        s.resize(random() % (s.size() + 1));
        if (const auto changed = change_objdata(s, {Readers::axis, 1}, "new")) CHECK(read_objdata(*changed)->at({Readers::axis, 1}) == "new");
    }
}

TEST_CASE("A release holds what the map needs, and tells what is missing", "[package]") {
    TempDir dir;
    ArenaInfo info = new_arena("beach");
    CHECK(info.get("map") == "beach");
    const auto again = parse_arena(write_arena(info));
    REQUIRE(again);
    CHECK(*again == info);
    CHECK(write_arena(info).find("timelimit 20\n") != std::string::npos);
    // As an older version of the editor wrote it, and as people write it.
    CHECK(playable_arena("{\n\tmap \"a\"\n\ttimelimit \"20\"\n\taxisRespawnTime \"\"\n\tbriefing \"30\" // timelimit \"5\"\n\tmapposition_x \"-7.5\"\n\talliedRespawnTime 20\n}\n") ==
          "{\n\tmap \"a\"\n\ttimelimit 20\n\t\n\tbriefing \"30\" // timelimit \"5\"\n\tmapposition_x -7.5\n\talliedRespawnTime 20\n}\n");
    CHECK(playable_arena("{ timelimit \"") == "{ ");
    dir.write("beach.map", "{\n\"classname\" \"worldspawn\"\n}\n{\n\"classname\" \"target_speaker\"\n\"noise\" \"sound/beach/wave.wav\"\n}\n{\n\"classname\" \"target_speaker\"\n\"noise\" \"sound/beach/gone.wav\"\n}\n");
    dir.write("home/etmain/scripts/beach.arena", write_arena(info));
    dir.write("beach.script", "game_manager\n{\n}\n");
    // Only the entities, which are the first part.
    const std::string entities = "{\n\"classname\" \"worldspawn\"\n}\n{\n\"classname\" \"target_speaker\"\n\"noise\" \"sound/beach/wave.wav\"\n}\n{\n\"classname\" \"target_speaker\"\n\"noise\" \"sound/beach/gone.wav\"\n}\n";
    std::string ground = "textures/spline/ab_0to1"; // painted ground, whose shader the editor wrote
    ground.resize(72);
    std::string bsp = std::string("IBSP\x2f\0\0\0", 8) + std::string(136, '\0') + ground + entities;
    bsp[8] = static_cast<char>(144 + 72), bsp[12] = static_cast<char>(entities.size()), bsp[16] = static_cast<char>(144), bsp[20] = 72;
    dir.write("home/etmain/scripts/spline_beach.shader", "textures/spline/ab_0to1\n{\n{\nmap textures/beach/sand.tga\n}\n{\nmap textures/beach/rock.tga\nblendFunc blend\nalphaGen vertex\n}\n}\n");
    dir.write("home/etmain/textures/beach/sand.tga", "x");
    dir.write("home/etmain/maps/beach.bsp", bsp);
    dir.write("home/etmain/maps/beach.script", "game_manager\n{\n}\n");
    dir.write("home/etmain/sound/beach/wave.wav", "RIFF");
    dir.write("home/etmain/maps/beach.objdata", "wm_mapdescription axis \"Hold the beach\"\n");
    dir.write("game/etmain/pak0.pk3", "");
    PackageRequest r;
    r.name = "beach";
    r.source_map = dir / "beach.map";
    r.home = dir / "home";
    r.profile.base_path = dir / "game";
    r.profile.home_path = dir / "home";
    r.to = dir / "release/beach.pk3";
    const auto made = make_package(r);
    REQUIRE(made);
    const auto pk3 = Pk3::open(r.to);
    REQUIRE(pk3);
    const auto has = [&](const char* name) { return std::any_of((*pk3)->entries().begin(), (*pk3)->entries().end(), [&](const Pk3Entry& e) { return e.name == name; }); };
    CHECK(has("maps/beach.bsp"));
    CHECK(has("maps/beach.script"));
    CHECK(has("maps/beach.objdata"));
    CHECK(has("scripts/beach.arena"));
    CHECK(has("scripts/spline_beach.shader"));
    CHECK(has("textures/beach/sand.tga"));
    std::string missing;
    for (const std::string& m : made->missing) missing += m + "\n";
    INFO(missing);
    CHECK(missing.find("sound/beach/gone") != std::string::npos);
    CHECK(missing.find("textures/beach/rock") != std::string::npos);
    CHECK(missing.find("sound/beach/wave") == std::string::npos);
}

TEST_CASE("Pictures from outside of the texture folder work on a brush", "[build]") {
    TempDir dir;
    dir.write("game/etmain/pak0.pk3", "");
    dir.write("game/etmain/models/crate/side.tga", encode_tga(Image{2, 2, std::vector<std::uint8_t>(16, 255), false}));
    GameProfile profile;
    profile.base_path = dir / "game";
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    const ShaderIndex shaders = ShaderIndex::build(**vfs, profile.kind);
    CHECK(shaders.exists(**vfs, "textures/pak/models/crate/side"));
    CHECK_FALSE(shaders.exists(**vfs, "textures/pak/models/crate/top"));
    auto parsed = parse_map("{\n\"classname\" \"worldspawn\"\n{\n( 0 0 64 ) ( 0 1 64 ) ( 1 0 64 ) pak/models/crate/side 0 0 0 0.5 0.5 0 0 0\n( 0 0 0 ) ( 1 0 0 ) ( 0 1 0 ) common/caulk 0 0 0 0.5 0.5 0 0 0\n}\n}\n");
    REQUIRE(parsed);
    const BlendFiles files = prepare_blends(parsed->map, look_up_in(*vfs, &shaders));
    CHECK(files.shader.find("textures/pak/models/crate/side\n{") != std::string::npos);
    CHECK(files.shader.find("map models/crate/side.tga") != std::string::npos);
    CHECK(files.shader.find("caulk") == std::string::npos);
    CHECK_FALSE(files.smooth);
}

TEST_CASE("Models that are lit as they move get light from the compiler", "[release][models]") {
    TempDir dir;
    dir.write("etmain/models/plate.md3", make_model(false, "models/test/plate.tga"));
    dir.write("etmain/models/plain.md3", make_model(false, "models/test/plain.tga"));
    dir.write("etmain/scripts/m.shader", "models/test/plate\n{\n\t{\n\t\tmap models/test/plate.tga\n\t\trgbGen lightingDiffuse\n\t}\n}\nmodels/test/plain\n{\n\t{\n\t\tmap models/test/plain.tga\n\t\trgbGen vertex\n\t}\n}\n");
    GameProfile profile;
    profile.base_path = dir.path();
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    const ShaderIndex shaders = ShaderIndex::build(**vfs, GameKind::et260b);
    auto map = parse_map("{\n\"classname\" \"worldspawn\"\n}\n{\n\"classname\" \"misc_model\"\n\"model\" \"models/plate.md3\"\n}\n{\n\"classname\" \"misc_model\"\n\"model\" \"models/plain.md3\"\n}\n");
    REQUIRE(map);
    const std::string text = prepare_models(map->map, **vfs, shaders);
    CHECK(text.starts_with("// copy of models/test/plate\ntextures/spline/model_"));
    CHECK(text.find("rgbGen exactVertex") != std::string::npos);
    CHECK(text.find("plain") == std::string::npos);
    const std::string* remap = map->map.entities[1].find("_remap1");
    REQUIRE(remap);
    CHECK(remap->starts_with("models/test/plate;textures/spline/model_"));
    CHECK_FALSE(map->map.entities[2].find("_remap1"));
}

TEST_CASE("The light of a sky can be changed", "[sky]") {
    const std::string shader = "{\n\tqer_editorimage textures/skies/a.tga // { q3map_sun 1 1 1 5 5 5\n\tsurfaceparm sky\n\tq3map_sun 1 .9 .5 60 30 40\n\tq3map_sunExt 0.5 0.5 1 200 +90 50 2 16\n\tq3map_skylight 80 3\n\tq3map_surfacelight 45\n\tskyparms env/x 512 -\n\t{\n\t\tmap textures/skies/a.tga\n\t}\n}\n";
    const SkyShader read = read_sky("skies/a", shader);
    CHECK(read.suns == 2);
    CHECK(read.light.sun_amount == 200); // the strongest
    CHECK(read.light.direction == 90);
    CHECK(read.light.softness == 2);
    CHECK(read.light.sky == 80);
    CHECK(read.light.glow == 45);
    SkyLight light = read.light;
    light.sun_color = {1, 0.5, 0.25}, light.sun_amount = 120, light.direction = 200, light.height = 12, light.softness = 0;
    light.own_color = true, light.sky_color = {0.2, 0.3, 1}, light.sky = 33, light.glow = 0;
    const std::string changed = change_sky(shader, light);
    CHECK(changed.find("q3map_sun 1 0.5 0.25 120 200 12\n") != std::string::npos);
    CHECK(changed.find("q3map_sun 1 .9 .5 60 30 40") != std::string::npos); // the weaker one stays
    CHECK(changed.find("+90") == std::string::npos);
    CHECK(changed.find("surfacelight") == std::string::npos);
    CHECK(changed.find("skyparms env/x 512 -") != std::string::npos);
    CHECK(read_sky("skies/a", changed).light == light);
    CHECK(parse_shader_script("textures/skies/a\n" + changed));
    light.other_suns = false, light.sun = false;
    CHECK(read_sky("skies/a", change_sky(shader, light)).suns == 0);
    // On one line, and damaged.
    CHECK(read_sky("x", change_sky("{ surfaceparm sky }", read.light)).light.sun_amount == 200);
    for (std::size_t i = 0; i < shader.size(); ++i) static_cast<void>(change_sky(std::string_view(shader).substr(i), light));

    // In the map it is a key of the world, and the compiler gets a copy of the shader.
    Ground g({0, 0, 512, 512, 0, 64, "test/grass", 256, true, "test/sky", 512});
    light = read.light;
    light.texture = "test/sky", light.direction = 270;
    {
        MapEdit edit(g.document, "Sky");
        REQUIRE(set_sky_light(edit, light));
        light.height = 33;
        REQUIRE(set_sky_light(edit, light));
        edit.commit();
    }
    REQUIRE(sky_lights(g.document.content()).size() == 1);
    CHECK(sky_lights(g.document.content())[0] == light);
    TempDir dir;
    dir.write("etmain/scripts/sky.shader", "textures/test/sky\n" + shader);
    GameProfile profile;
    profile.base_path = dir.path();
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    const ShaderIndex shaders = ShaderIndex::build(**vfs, GameKind::et260b);
    MapContent copy = g.document.content();
    std::vector<std::string> notes;
    const std::string text = prepare_skies(copy, &shaders, notes);
    CHECK(notes.empty());
    CHECK(text.starts_with("// copy of textures/test/sky\ntextures/spline/sky_"));
    CHECK(text.find("q3map_sunExt 0.5 0.5 1 200 270 33 2 16") != std::string::npos);
    int used = 0;
    for (const Entity& e : copy.entities) {
        for (const PrimitivePtr& p : e.primitives) {
            if (!p->brush()) continue;
            for (const Face& f : p->brush()->faces) {
                CHECK(copy.shaders.name(f.shader) != "test/sky");
                used += copy.shaders.name(f.shader).starts_with("spline/sky_");
            }
        }
    }
    CHECK(used > 0);
    MapEdit edit(g.document, "Reset");
    REQUIRE(reset_sky_light(edit, "test/sky"));
    CHECK(sky_lights(g.document.content()).empty());
}

TEST_CASE("The compiler gets an area for the map unless it has one", "[build]") {
    MapDocument document;
    MapContent map = document.content();
    REQUIRE_FALSE(add_map_area(map)); // nothing in it
    auto box = std::make_shared<Primitive>();
    box->id = map.next_id++;
    box->data = make_box({-100, 0, 0}, {900, 300, 64}, map.shaders.intern("test/wall"));
    map.entities[0].primitives.push_back(box);
    REQUIRE(add_map_area(map));
    CHECK(*map.entities[0].find("mapcoordsmins") == "-192 704");
    CHECK(*map.entities[0].find("mapcoordsmaxs") == "960 -448");
    CHECK_FALSE(add_map_area(map));
    // One that is upside down is no area.
    for (KeyValue& kv : map.entities[0].keys) if (kv.key == "mapcoordsmins") kv.value = "-192 -704";
    CHECK(add_map_area(map));
}

// Tells what a shell meets above the sky of any compiled map.
TEST_CASE("The sky of a given map", "[.][skyof]") {
    const char* file = std::getenv("SPLINE_BSP");
    if (!file) SKIP("SPLINE_BSP is not set.");
    const auto data = read_file(path_from_utf8(file), 1 << 29);
    REQUIRE(data);
    const auto start = std::chrono::steady_clock::now();
    const auto heights = read_sky_heights(*data);
    INFO((heights ? std::string() : heights.error().text()));
    REQUIRE(heights);
    const auto range = [](const std::vector<float>& all) {
        float low = SkyHeights::none, high = -SkyHeights::none;
        for (const float v : all) if (v != SkyHeights::none) low = std::min(low, v), high = std::max(high, v);
        return std::to_string(low) + " to " + std::to_string(high);
    };
    std::printf("open %zu, covered %zu near %g %g %g, sky %s, ground %s, %lld ms\n", heights->open, heights->covered, heights->cover.x, heights->cover.y, heights->cover.z, range(heights->sky).c_str(), range(heights->ground).c_str(), static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
}

TEST_CASE("A picture of any shape becomes a loading picture", "[package][picture]") {
    // Red on the left, green in the middle, blue on the right.
    const auto stripes = [](int w, int h, int alpha = 255) {
        Image i{w, h, {}, alpha < 255};
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) for (const int v : {x < w / 8 ? 200 : 0, x >= w / 8 && x < w - w / 8 ? 200 : 0, x >= w - w / 8 ? 200 : 0, alpha}) i.rgba.push_back(static_cast<std::uint8_t>(v));
        return i;
    };
    const auto at = [](const Image& i, int x, int y) { const std::size_t n = static_cast<std::size_t>(y * i.width + x) * 4; return std::array<int, 4>{i.rgba[n], i.rgba[n + 1], i.rgba[n + 2], i.rgba[n + 3]}; };
    using Color = std::array<int, 4>;
    const Color red{200, 0, 0, 255}, green{0, 200, 0, 255}, blue{0, 0, 200, 255}, black{0, 0, 0, 255};
    const Image wide = stripes(1920, 1080);
    const Image cut = fit_picture(wide, 4.0 / 3, 512, PictureFit::cut);
    REQUIRE((cut.width == 512 && cut.height == 512 && cut.rgba.size() == 512 * 512 * 4));
    CHECK(at(cut, 0, 100) == green); // the stripes are 240 wide, and so is what is cut off
    CHECK(at(cut, 511, 100) == green);
    const Image whole = fit_picture(wide, 4.0 / 3, 512, PictureFit::whole);
    CHECK(at(whole, 0, 0) == black);
    CHECK(at(whole, 0, 511) == black);
    CHECK(at(whole, 0, 256) == red);
    CHECK(at(whole, 511, 256) == blue);
    CHECK(at(whole, 256, 60) == black); // 1080 of 1440 lines are the picture
    CHECK(at(whole, 256, 70) == green);
    const Image pulled = fit_picture(wide, 4.0 / 3, 512, PictureFit::stretch);
    CHECK(at(pulled, 0, 0) == red);
    CHECK(at(pulled, 511, 511) == blue);
    CHECK(at(fit_picture(stripes(600, 1200), 4.0 / 3, 512, PictureFit::whole), 0, 256) == black);
    CHECK(at(fit_picture(stripes(400, 300, 0), 4.0 / 3, 256, PictureFit::cut), 128, 128) == black);
    CHECK(fit_picture(stripes(300, 200), 4.0 / 3, 512, PictureFit::cut).width == 256);
    for (const auto& [w, h] : {std::pair(1, 1), std::pair(8192, 1), std::pair(1, 8192), std::pair(3, 7)}) {
        for (const PictureFit fit : {PictureFit::cut, PictureFit::whole, PictureFit::stretch}) {
            const Image i = fit_picture(stripes(w, h), 4.0 / 3, 512, fit);
            CHECK(i.rgba.size() == static_cast<std::size_t>(i.width) * static_cast<std::size_t>(i.height) * 4);
            CHECK(i.width >= 64);
        }
    }
    CHECK(fit_picture({}, 4.0 / 3, 512, PictureFit::cut).rgba.empty());
}

// SPLINE_REAL_MAP=<map file> SPLINE_GAME=<folder with etmain> spline_tests "[realcompile]"
TEST_CASE("A real map is compiled", "[.][realcompile]") {
    const char *file = std::getenv("SPLINE_REAL_MAP"), *game = std::getenv("SPLINE_GAME");
    if (!file || !game) SKIP("Set SPLINE_REAL_MAP and SPLINE_GAME.");
    TempDir dir;
    const std::filesystem::path source = path_from_utf8(file);
    const auto text = read_file(source, 256u << 20);
    REQUIRE(text);
    auto map = parse_map(*text);
    REQUIRE(map);
    CompileRequest r;
    r.map = map->map;
    r.name = map_name(source);
    r.source_folder = source.parent_path();
    r.compiler = test_program.parent_path().parent_path().parent_path() / "q3map2" / "q3map2.exe";
    r.profile.base_path = path_from_utf8(game);
    r.work_folder = dir / "work";
    r.preset = standard_presets()[0];
    r.small_detail = !std::getenv("SPLINE_NO_DETAIL");
    for (const std::string& note : add_blends(r)) WARN(note);
    std::string printed;
    JobSystem jobs(4);
    std::optional<Result<CompileResult>> out;
    jobs.submit("compile", [&](Job& own) { out = compile_map(r, own, [&](std::string_view t) { printed += t; }); })->wait();
    WARN(printed.substr(printed.size() > 1500 ? printed.size() - 1500 : 0));
    if (!*out) FAIL(out->error().text());
    for (const LogItem& i : (*out)->items) if (i.severity == Severity::error) WARN(i.text);
    if (!(*out)->leak_line.empty()) for (const Vec3 p : {(*out)->leak_line.front(), (*out)->leak_line.back()}) WARN("hole line " << p.x << " " << p.y << " " << p.z);
    CHECK((*out)->too_much == "");
    WARN((*out)->seconds << " s, leaked " << (*out)->leaked << ", " << path_to_utf8((*out)->bsp));
}

// SPLINE_REAL_MAP=<map file> SPLINE_GAME=<folder with etmain> spline_tests "[realconvert]"
TEST_CASE("A real map compiles to the same surfaces after converting to Valve 220", "[.][realconvert]") {
    const char *file = std::getenv("SPLINE_REAL_MAP"), *game = std::getenv("SPLINE_GAME");
    if (!file || !game) SKIP("Set SPLINE_REAL_MAP and SPLINE_GAME.");
    TempDir dir;
    const std::filesystem::path source = path_from_utf8(file);
    const auto text = read_file(source, 256u << 20);
    REQUIRE(text);
    auto map = parse_map(*text);
    REQUIRE(map);
    REQUIRE(map->map.brush_format == FaceFormat::quake);
    MapDocument document(map->map);
    MapEdit edit(document, "Convert");
    REQUIRE(edit.set_brush_format(FaceFormat::valve220));
    edit.commit();
    JobSystem jobs(4);
    const auto compiled = [&](const MapContent& content, const char* folder) {
        CompileRequest r;
        r.map = content;
        r.name = map_name(source);
        r.source_folder = source.parent_path();
        r.compiler = test_program.parent_path().parent_path().parent_path() / "q3map2" / "q3map2.exe";
        r.profile.base_path = path_from_utf8(game);
        r.work_folder = dir / folder;
        r.preset = standard_presets()[0];
        for (const std::string& note : add_blends(r)) WARN(note);
        std::string printed;
        std::optional<Result<CompileResult>> out;
        jobs.submit("compile", [&](Job& own) { out = compile_map(r, own, [&](std::string_view t) { printed += t; }); })->wait();
        if (!*out) FAIL(out->error().text() << printed.substr(printed.size() > 1500 ? printed.size() - 1500 : 0));
        const auto data = read_file((*out)->bsp, 512u << 20);
        REQUIRE(data);
        auto bsp = parse_bsp(*data);
        REQUIRE(bsp);
        WARN(folder << ": " << bsp->surfaces.size() << " surfaces, " << bsp->vertices.size() << " corners, " << (*out)->items.size() << " messages, leaked " << (*out)->leaked);
        return std::move(*bsp);
    };
    const BspMap a = compiled(document.content(), "valve"), b = compiled(map->map, "classic");
    // By texture and place. The classic format drops whole repeats of a texture, which nobody sees.
    using Key = std::pair<std::string, std::array<long, 3>>;
    const auto corners = [](const BspMap& bsp) {
        std::map<Key, std::vector<std::array<float, 2>>> out;
        for (const BspSurface& s : bsp.surfaces) {
            for (std::uint32_t i = s.first; i < s.first + s.count; ++i) {
                const BspVertex& v = bsp.vertices[bsp.indices[i]];
                out[{bsp.shaders[s.shader], {std::lround(v.position[0] * 4), std::lround(v.position[1] * 4), std::lround(v.position[2] * 4)}}].push_back({v.st[0], v.st[1]});
            }
        }
        return out;
    };
    const auto now = corners(a), before = corners(b);
    std::size_t same = 0, other = 0, missing = 0;
    for (const auto& [key, places] : before) {
        const auto found = now.find(key);
        for (const auto& st : places) {
            if (found == now.end()) {
                ++missing;
                continue;
            }
            const bool good = std::any_of(found->second.begin(), found->second.end(), [&](const auto& q) {
                const float s = q[0] - st[0], t = q[1] - st[1];
                return std::abs(s - std::round(s)) < 0.02f && std::abs(t - std::round(t)) < 0.02f;
            });
            if (good) ++same;
            else if (++other < 6) WARN(key.first << " at " << key.second[0] / 4 << " " << key.second[1] / 4 << " " << key.second[2] / 4 << ": " << st[0] << " " << st[1] << ", now " << found->second[0][0] << " " << found->second[0][1]);
        }
    }
    WARN(same << " corners the same, " << other << " with another place in the texture, " << missing << " not found");
    CHECK(other == 0);
    CHECK(missing == 0);
}
