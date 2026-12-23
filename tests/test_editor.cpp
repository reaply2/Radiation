// The editor without a window.
#include "render/camera.h"
#include "temp_dir.h"
#include "ui/actions.h"
#include "ui/audio.h"
#include "ui/editor.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstring>
#include <numbers>
#include <thread>

using namespace spline;
using Catch::Approx;

namespace {

void wait(Editor& editor) {
    for (int i = 0; i < 2000; ++i) {
        editor.jobs.run_main_queue();
        editor.update();
        if (!editor.busy()) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    FAIL("the editor did not finish");
}

std::string cube_map(const std::string& texture = "test/a") {
    const std::string t = " " + texture + " 0 0 0 0.5 0.5 0 0 0\n";
    return "{\n\"classname\" \"worldspawn\"\n{\n"
           "( 64 0 0 ) ( 0 64 0 ) ( 0 0 0 )" + t + "( 0 64 64 ) ( 64 0 64 ) ( 0 0 64 )" + t + "( 0 0 64 ) ( 64 0 0 ) ( 0 0 0 )" + t +
           "( 64 0 64 ) ( 64 64 0 ) ( 64 0 0 )" + t + "( 64 64 64 ) ( 0 64 0 ) ( 64 64 0 )" + t + "( 0 64 64 ) ( 0 0 0 ) ( 0 64 0 )" + t + "}\n}\n";
}

} // namespace

TEST_CASE("Cameras turn pixels into rays and back", "[camera]") {
    Camera camera;
    camera.position = {100, -50, 20};
    camera.look_at({500, 300, -40});
    const View view = camera.view(800, 600);
    const Ray ahead = view.ray(400, 300);
    CHECK(dot(ahead.direction, camera.forward()) == Approx(1));
    for (const auto& [x, y] : {std::pair(0.0, 0.0), std::pair(799.0, 10.0), std::pair(123.0, 456.0)}) {
        const Ray ray = view.ray(x, y);
        double px = 0, py = 0;
        REQUIRE(view.project(ray.origin + ray.direction * 700, px, py));
        CHECK(px == Approx(x).margin(0.01));
        CHECK(py == Approx(y).margin(0.01));
    }
    double px = 0, py = 0;
    CHECK_FALSE(view.project(camera.position - camera.forward() * 10, px, py));
    // What the camera shows of a box is all of it.
    const Aabb box{{-100, -200, 0}, {300, 900, 50}};
    camera.frame(box, 800.0 / 600);
    const View framed = camera.view(800, 600);
    for (int i = 0; i < 8; ++i) {
        REQUIRE(framed.project({i & 1 ? 300.0 : -100.0, i & 2 ? 900.0 : -200.0, i & 4 ? 50.0 : 0.0}, px, py));
        CHECK(px >= 0);
        CHECK(px <= 800);
        CHECK(py >= 0);
        CHECK(py <= 600);
    }
}

TEST_CASE("Flat views zoom around the mouse", "[camera]") {
    FlatCamera camera;
    camera.kind = GENERATE(ViewKind::top, ViewKind::front, ViewKind::side);
    const Ray before = camera.view(400, 300).ray(50, 60);
    camera.zoom(0.5, 50, 60, 400, 300);
    const View after = camera.view(400, 300);
    double x = 0, y = 0;
    REQUIRE(after.project(before.origin, x, y));
    CHECK(x == Approx(50).margin(0.01));
    CHECK(y == Approx(60).margin(0.01));
    CHECK(camera.units_per_pixel == Approx(1));
}

TEST_CASE("Settings round trip, and a damaged file is kept", "[settings]") {
    TempDir dir;
    Settings s;
    s.profiles.push_back({});
    s.profiles[0].name = "Game";
    s.profiles[0].base_path = dir.path();
    s.profile = "Game";
    s.recent = {"C:/maps/\xC3\xA4.map"};
    s.favourites = {"textures/a"};
    s.tags["textures/a"] = "wall old";
    s.shortcuts["file.save"] = "Ctrl+W";
    s.view_mode = "lit";
    s.four_views = true;
    s.grid_size = 0.25;
    s.brightness = 2;
    s.layout = "[Window]\nSize=1,2\n";
    REQUIRE(save_settings(dir / "data", write_settings(s)));
    const auto again = load_settings(dir / "data");
    REQUIRE(again);
    REQUIRE(again->active());
    CHECK(again->active()->base_path == dir.path());
    CHECK(again->recent == s.recent);
    CHECK(again->favourites == s.favourites);
    CHECK(again->tags == s.tags);
    CHECK(again->shortcuts == s.shortcuts);
    CHECK(again->view_mode == "lit");
    CHECK(again->four_views);
    CHECK(again->grid_size == 0.25);
    CHECK(again->brightness == 2);
    CHECK(again->layout == s.layout);
    CHECK(load_settings(dir / "nothing here"));
    dir.write("data/settings.json", "{ broken");
    CHECK_FALSE(load_settings(dir / "data"));
    CHECK(dir.read("data/settings.json") == "{ broken");
}

TEST_CASE("Shortcuts can be changed and are remembered as text", "[actions]") {
    Actions actions;
    int saved = 0;
    actions.add({"file.save", "Save map", "", ImGuiMod_Ctrl | ImGuiKey_S, 0, [&] { ++saved; }, {}, {}});
    actions.add({"view.grid", "Grid", "", ImGuiKey_G, 0, [] {}, [] { return false; }, {}});
    CHECK(actions.changed_keys().empty());
    for (const ImGuiKeyChord keys : {static_cast<ImGuiKeyChord>(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_F5), static_cast<ImGuiKeyChord>(ImGuiKey_LeftBracket), static_cast<ImGuiKeyChord>(ImGuiMod_Alt | ImGuiKey_1)})
        CHECK(key_from_text(key_text(keys)) == keys);
    CHECK(key_from_text("Ctrl+Nonsense") == 0);
    actions.set_changed_keys({{"file.save", "G"}, {"no.such.action", "Ctrl+X"}});
    CHECK(actions.find("file.save")->keys == ImGuiKey_G);
    REQUIRE(actions.clash(*actions.find("file.save")));
    CHECK(actions.clash(*actions.find("file.save"))->id == "view.grid");
    CHECK(actions.changed_keys() == std::map<std::string, std::string>{{"file.save", "G"}});
    actions.run("file.save");
    actions.run("view.grid");
    CHECK(saved == 1);
}

TEST_CASE("The editor opens, edits, saves and notices other programs", "[editor]") {
    TempDir dir;
    dir.write("a.map", cube_map());
    JobSystem jobs;
    Editor editor(jobs, dir / "data", {});
    std::size_t scenes = 0;
    editor.on_scene = [&](const Scene::Changes&) { ++scenes; };
    editor.open(dir / "a.map");
    wait(editor);
    REQUIRE(editor.scene().objects().size() == 1);
    CHECK(scenes >= 1);
    CHECK(editor.title() == "a.map");
    CHECK_FALSE(editor.modified());
    CHECK(editor.settings.recent.size() == 1);

    const Ray down{{32, 32, 500}, {0, 0, -1}};
    REQUIRE(editor.visible_hits(down).size() == 1);
    CHECK(editor.visible_hits(down)[0].distance == Approx(436));
    const auto hit = editor.pick(down, false);
    REQUIRE(hit);
    const ObjectId cube = *hit;
    CHECK(to_text(cube, editor.document()) == "brush 0 in worldspawn");
    editor.select({cube});
    REQUIRE(editor.edit("Move", [&](MapEdit& e) { return e.translate(std::vector<ObjectId>{cube}, {8, 0, 0}); }));
    CHECK(editor.modified());
    CHECK(editor.selection_bounds().min.x == Approx(8));
    editor.undo();
    CHECK_FALSE(editor.modified());
    CHECK(editor.selection_bounds().min.x == Approx(0));
    editor.redo();

    bool done = false;
    editor.save({}, false, [&] { done = true; });
    wait(editor);
    CHECK(done);
    CHECK_FALSE(editor.modified());
    CHECK(parse_map(dir.read("a.map")));

    // Another program writes the file.
    dir.write("a.map", cube_map("test/other") + "\n");
    editor.undo();
    bool asked = false;
    editor.on_conflict = [&](std::filesystem::path path, std::function<void()>) { asked = path == dir / "a.map"; };
    editor.save();
    wait(editor);
    CHECK(asked);
    CHECK(editor.modified());
    CHECK(dir.read("a.map").find("test/other") != std::string::npos);
    editor.save(dir / "a.map", true);
    wait(editor);
    CHECK_FALSE(editor.modified());
    CHECK(dir.read("a.map").find("test/other") == std::string::npos);

    // A map that cannot be read leaves the open one alone.
    dir.write("bad.map", "{ \"classname");
    editor.open(dir / "bad.map");
    wait(editor);
    CHECK(editor.title() == "a.map");
    CHECK(editor.notes().back().severity == Severity::error);
}

TEST_CASE("Assets can be dropped into the map and undone", "[editor]") {
    TempDir dir;
    dir.write("a.map", cube_map());
    JobSystem jobs;
    Editor editor(jobs, {}, {});
    editor.open(dir / "a.map");
    wait(editor);
    const Ray down{{32, 32, 500}, {0, 0, -1}};
    const auto shaders = [&] {
        std::vector<std::string> names;
        for (const Face& f : editor.document().content().entities[0].primitives[0]->brush()->faces) names.push_back(editor.document().content().shaders.name(f.shader));
        return names;
    };
    editor.drop_asset({"textures/test/new", {}, AssetKind::texture}, down);
    const auto one = shaders();
    CHECK(std::count(one.begin(), one.end(), "test/new") == 1);
    editor.select({editor.scene().objects()[0].id});
    editor.drop_asset({"textures/test/all", {}, AssetKind::texture}, down);
    const auto all = shaders();
    CHECK(std::count(all.begin(), all.end(), "test/all") == 6);
    editor.undo();
    CHECK(shaders() == one);
    editor.drop_asset({"models/test/plate.md3", {}, AssetKind::model}, down);
    REQUIRE(editor.document().content().entities.size() == 2);
    CHECK(*editor.document().content().entities[1].find("model") == "models/test/plate.md3");
    CHECK(*editor.document().content().entities[1].find("origin") == "32 32 64");
    editor.undo();
    CHECK(editor.document().content().entities.size() == 1);
    // Models have no place in textures/.
    editor.drop_asset({"models/test/skin", {}, AssetKind::shader}, down);
    CHECK(shaders() == one);
}

TEST_CASE("The editor lists game files and what is missing", "[editor]") {
    TempDir dir;
    dir.write("game/etmain/pak0.pk3", "");
    dir.write("game/etmain/textures/test/b.tga", "x");
    dir.write("game/etmain/sound/test/hit.wav", "x");
    dir.write("a.map", cube_map());
    JobSystem jobs;
    Settings settings;
    settings.profiles = {profile_from_folder(dir / "game")};
    settings.profile = settings.profiles[0].name;
    Editor editor(jobs, {}, settings);
    editor.mount();
    editor.open(dir / "a.map");
    wait(editor);
    REQUIRE(editor.assets);
    CHECK(editor.asset_list->size() == 2);
    CHECK(editor.used->contains("textures/test/a"));
    REQUIRE(editor.missing().size() == 1);
    CHECK(editor.missing()[0].name == "test/a");
    // A new file appears without a restart.
    dir.write("game/etmain/textures/test/a.tga", "x");
    for (int i = 0; i < 200 && !editor.missing().empty(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        wait(editor);
    }
    CHECK(editor.missing().empty());
}

TEST_CASE("Sounds are decoded, and damaged ones are refused", "[audio]") {
    std::string wav = "RIFF";
    const auto i32 = [&](std::uint32_t v) { wav.append(reinterpret_cast<const char*>(&v), 4); };
    const auto i16 = [&](std::uint16_t v) { wav.append(reinterpret_cast<const char*>(&v), 2); };
    constexpr std::uint32_t frames = 2205;
    i32(36 + frames * 2);
    wav += "WAVEfmt ";
    i32(16), i16(1), i16(1), i32(22050), i32(44100), i16(2), i16(16);
    wav += "data";
    i32(frames * 2);
    for (std::uint32_t i = 0; i < frames; ++i) i16(static_cast<std::uint16_t>(static_cast<std::int16_t>(16000 * std::sin(i * 0.1))));
    const auto sound = decode_sound(wav);
    REQUIRE(sound);
    CHECK(sound->seconds() == Approx(0.1).margin(0.005));
    CHECK_FALSE(decode_sound(""));
    CHECK_FALSE(decode_sound("not a sound"));
    CHECK_FALSE(decode_sound("OggS but not really"));
}
