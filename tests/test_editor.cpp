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

TEST_CASE("Settings of SplineEditor come over to Radiation", "[settings]") {
    TempDir dir;
    const auto old = dir.path() / "SplineEditor", now = dir.path() / "Radiation";
    std::filesystem::create_directories(now);
    CHECK(take_over_settings(now, old) == now); // nothing there
    for (const char* folder : {"imported/textures", "prefabs", "thumbnails"}) std::filesystem::create_directories(old / folder);
    REQUIRE(save_file(old / "settings.json", R"({"key_preset": "SplineEditor", "text_size": 20})", {.backups = 0}));
    REQUIRE(save_file(old / "imported/textures/wall.tga", "own", {.backups = 0}));
    REQUIRE(save_file(old / "thumbnails/a.bin", "x", {.backups = 0}));
    CHECK(take_over_settings(now, old) == now);
    CHECK(*read_file(now / "imported/textures/wall.tga", 10) == "own");
    CHECK_FALSE(std::filesystem::exists(now / "thumbnails"));
    CHECK(std::filesystem::exists(old / "settings.json"));
    const auto settings = load_settings(now);
    REQUIRE(settings);
    CHECK(settings->key_preset == "Radiation");
    // Only once: what was changed since then stays.
    REQUIRE(save_file(now / "settings.json", "{}", {.backups = 0}));
    CHECK(take_over_settings(now, old) == now);
    CHECK(*read_file(now / "settings.json", 10) == "{}");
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
    s.window = {-1500, 40, 1200, 800, true};
    s.picture_fit = "whole";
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
    CHECK(again->window == s.window);
    CHECK(again->picture_fit == "whole");
    dir.write("odd/settings.json", "{\"window\": {\"x\": 1e300, \"y\": \"a\", \"width\": -5, \"maximized\": 3}, \"grid_size\": 4}");
    const auto odd = load_settings(dir / "odd");
    REQUIRE(odd);
    CHECK(odd->window == WindowPlace{1000000, 0, 0, 0, false});
    CHECK(odd->grid_size == 4);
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

namespace {

struct Bench {
    explicit Bench(Settings settings = {}) : editor(jobs, dir / "data", std::move(settings)) {
        auto loaded = Catalogue::load(std::filesystem::path(SPLINE_TEST_DATA) / "../../data/catalogue/entities.json");
        REQUIRE(loaded);
        editor.set_catalogue(std::move(*loaded));
        editor.texture_size = [](const std::string&) { return TextureSize{128, 128}; };
    }
    const MapContent& map() const { return editor.document().content(); }
    ObjectId block(Aabb box) {
        ObjectId id = 0;
        REQUIRE(editor.edit("Add", [&](MapEdit& e) -> Status {
            const auto made = add_shape(editor.document(), e, {.box = box}, {"test/a", "", ""});
            if (!made) return made.error();
            id = made->front();
            return {};
        }));
        editor.select({id});
        return id;
    }
    std::size_t brushes() const { return count_objects(map()).brushes; }
    TempDir dir;
    JobSystem jobs;
    Editor editor;
};

} // namespace

TEST_CASE("Every change to the selection is one step that can be undone", "[editor][edit]") {
    Bench b;
    Editor& e = b.editor;
    const ObjectId one = b.block({{0, 0, 0}, {64, 64, 64}});
    const std::string before = write_map(b.map());
    const std::size_t steps = e.document().history().size();
    const auto undone = [&] {
        CHECK(e.document().history().size() == steps + 1);
        e.undo();
        CHECK(write_map(b.map()) == before);
    };
    SECTION("nudge") {
        e.nudge({8, 0, 0});
        CHECK(e.selection_bounds().min.x == 8);
        undone();
    }
    SECTION("duplicate selects the copy") {
        e.duplicate({128, 0, 0});
        CHECK(b.brushes() == 2);
        CHECK_FALSE(e.selected(one));
        CHECK(e.selection_bounds().min.x == 128);
        undone();
    }
    SECTION("copy and paste keep the place") {
        const std::string text = e.copy();
        e.paste(text, {});
        CHECK(b.brushes() == 2);
        CHECK(e.selection_bounds().min == Vec3{0, 0, 0});
        undone();
    }
    SECTION("paste at a place stands on it") {
        e.paste(e.copy(), Vec3{512, 512, 0});
        CHECK(e.selection_bounds().min.z == Approx(0));
        CHECK(e.selection_bounds().center().x == Approx(512));
        undone();
    }
    SECTION("nonsense on the clipboard changes nothing") {
        e.paste("hello { world", {});
        CHECK(e.document().history().size() == steps);
        CHECK(e.notes().back().severity != Severity::info);
    }
    SECTION("turn and mirror") {
        e.turn({0, 0, 1}, 90);
        undone();
    }
    SECTION("hollow") {
        e.hollow();
        CHECK(b.brushes() == 6);
        undone();
    }
    SECTION("make it a door, and connect a trigger to it") {
        e.make_entity("func_door");
        REQUIRE(b.map().entities.size() == 2);
        CHECK(b.map().entities[1].classname() == "func_door");
        const ObjectId door = b.map().entities[1].id;
        CHECK(e.whole(one) == door);
        e.set_key("speed", "200");
        CHECK(*b.map().entities[1].find("speed") == "200");
        e.set_key("speed", "");
        CHECK_FALSE(b.map().entities[1].find("speed"));
        const ObjectId other = b.block({{200, 0, 0}, {264, 64, 64}});
        e.select({other});
        e.make_entity("trigger_multiple");
        const ObjectId trigger = b.map().entities[2].id;
        e.select({trigger, door});
        e.connect_selection();
        REQUIRE(b.map().entities[2].find("target"));
        CHECK(*b.map().entities[2].find("target") == *b.map().entities[1].find("targetname"));
    }
    SECTION("group and ungroup") {
        const ObjectId two = b.block({{128, 0, 0}, {192, 64, 64}});
        e.select({one, two});
        e.group();
        REQUIRE(b.map().entities.size() == 2);
        const Ray down{{32, 32, 500}, {0, 0, -1}};
        CHECK(e.pick(down, true) == b.map().entities[1].id); // first the group
        e.select({b.map().entities[1].id});
        CHECK(e.pick(down, true) == one); // then the part
        e.select({b.map().entities[1].id});
        e.ungroup();
        CHECK(b.map().entities.size() == 1);
        CHECK(b.map().entities[0].primitives.size() == 2);
    }
    SECTION("delete") {
        e.delete_selection();
        CHECK(b.brushes() == 0);
        CHECK(e.selection().empty());
        undone();
    }
    SECTION("the history goes to any step") {
        e.nudge({8, 0, 0});
        e.nudge({8, 0, 0});
        e.go_to_step(0);
        CHECK(b.brushes() == 0);
        e.go_to_step(steps + 2);
        CHECK(e.scene().bounds().min.x == 16);
    }
}

TEST_CASE("A change that follows the mouse is one step, or none", "[editor][edit]") {
    Bench b;
    Editor& e = b.editor;
    const ObjectId id = b.block({{0, 0, 0}, {64, 64, 64}});
    const std::size_t steps = e.document().history().size();
    const auto move = [&](double x) { return e.live("Move", [&](MapEdit& edit) { return edit.translate(std::vector<ObjectId>{id}, {x, 0, 0}); }); };
    CHECK(move(8));
    CHECK(move(40));
    CHECK(e.scene().bounds().min.x == 40);
    CHECK_FALSE(e.live("Move", [](MapEdit&) -> Status { return Error{ErrorCode::invalid_argument, "no.", "", ""}; }));
    CHECK(e.scene().bounds().min.x == 0);
    CHECK_FALSE(e.live_error().empty());
    CHECK(move(24));
    CHECK(e.finish_live());
    CHECK(e.document().history().size() == steps + 1);
    CHECK(e.scene().bounds().min.x == 24);
    CHECK(move(100));
    e.cancel_live();
    CHECK(e.scene().bounds().min.x == 24);
    CHECK(e.document().history().size() == steps + 1);
    // Undo during a drag must not mix up the two.
    CHECK(move(100));
    e.undo();
    CHECK_FALSE(e.live_active());
    CHECK(e.scene().bounds().min.x <= 24);
}

TEST_CASE("Textures go on sides and objects", "[editor][edit]") {
    Bench b;
    Editor& e = b.editor;
    const ObjectId id = b.block({{0, 0, 0}, {64, 64, 64}});
    const auto count = [&](const char* name) {
        int n = 0;
        for (const Face& f : b.map().entities[0].primitives[0]->brush()->faces) n += b.map().shaders.name(f.shader) == name;
        return n;
    };
    e.select_face({id, 0}, false);
    e.select_face({id, 1}, true);
    e.apply_texture("test/b");
    CHECK(count("test/b") == 2);
    e.select({id});
    CHECK(e.faces().empty());
    CHECK(e.chosen_faces().size() == 6);
    e.apply_texture("test/c");
    CHECK(count("test/c") == 6);
    const std::size_t steps = e.document().history().size();
    e.edit_faces("Fit texture", [](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize s) { fit_texture(f, format, p, s, 1, 1); });
    CHECK(e.document().history().size() == steps + 1);
    const Brush& brush = *b.map().entities[0].primitives[0]->brush();
    const auto outline = texture_outline(brush.faces[0], brush.format, build_shape(brush).sides[0], {128, 128});
    double low = 1e9, high = -1e9;
    for (const auto& p : outline) low = std::min(low, p[0]), high = std::max(high, p[0]);
    CHECK(high - low == Approx(1).margin(0.01));
}

TEST_CASE("Hidden and locked things cannot be clicked", "[editor][edit]") {
    Bench b;
    Editor& e = b.editor;
    const ObjectId low = b.block({{0, 0, 0}, {64, 64, 64}}), high = b.block({{0, 0, 100}, {64, 64, 164}});
    const Ray down{{32, 32, 500}, {0, 0, -1}};
    CHECK(e.pick(down, false) == high);
    e.select({high});
    e.hide_selection();
    CHECK(e.anything_hidden());
    CHECK(e.selection().empty());
    CHECK(e.pick(down, false) == low);
    e.show_all();
    CHECK(e.pick(down, false) == high);
    e.set_object_locked(high, true);
    CHECK(e.pick(down, false) == low);
    e.select({low});
    e.hide_others();
    CHECK(e.object_hidden(high));
    CHECK(b.brushes() == 2); // hiding is not deleting
}

TEST_CASE("One click fixes simple problems", "[editor][check]") {
    Bench b;
    Editor& e = b.editor;
    const ObjectId id = b.block({{0, 0, 0}, {64, 64, 64}});
    e.duplicate({0, 0, 0}); // two brushes in one place
    REQUIRE(e.edit("Light", [&](MapEdit& edit) -> Status {
        const auto light = edit.add_entity("light");
        if (!light) return light.error();
        if (auto s = edit.set_key(*light, "origin", "0 0 200"); !s) return s;
        return edit.set_key(*light, "target", "nobody");
    }));
    e.check_soon();
    wait(e);
    const auto fixable = [&] { return std::count_if(e.problems().begin(), e.problems().end(), [](const Problem& p) { return p.fix != Fix::none; }); };
    CHECK(fixable() == 2);
    e.fix_all();
    e.check_soon();
    wait(e);
    CHECK(fixable() == 0);
    CHECK(b.brushes() == 1);
    CHECK_FALSE(b.map().entities[1].find("target"));
    CHECK(e.document().locate(id).found());
}

TEST_CASE("A ready room can be walked in", "[editor][edit]") {
    Bench b;
    b.editor.ready_room();
    b.editor.check_soon();
    wait(b.editor);
    for (const Problem& p : b.editor.problems()) CHECK(p.text == "");
    CHECK(b.editor.document().history().size() == 1);
    int spawns = 0;
    for (const Entity& entity : b.map().entities) spawns += entity.classname().starts_with("team_CTF_");
    CHECK(spawns == 6); // three for each team
}

TEST_CASE("Unsaved work is kept for after a crash", "[editor][autosave]") {
    TempDir dir;
    dir.write("a.map", cube_map());
    const std::string script = "door\n{\n\tspawn\n\t{\n\t\twait 100\n\t}\n}\n";
    dir.write("a.script", script);
    auto loaded = ScriptCatalogue::load(SPLINE_DATA "/catalogue");
    REQUIRE(loaded);
    const auto catalogue = std::make_shared<const ScriptCatalogue>(std::move(*loaded));
    JobSystem jobs;
    const std::filesystem::path copies = dir / "data" / "autosave";
    const auto files = [&] {
        std::error_code ec;
        std::size_t n = 0;
        for (auto it = std::filesystem::directory_iterator(copies, ec); !ec && it != std::filesystem::directory_iterator(); ++it) ++n;
        return n;
    };
    const auto until = [&](Editor& editor, auto done) {
        for (int i = 0; i < 2000 && !done(); ++i) {
            editor.jobs.run_main_queue();
            editor.update();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(done());
    };
    {
        Settings settings;
        settings.autosave_minutes = 0.0001;
        Editor editor(jobs, dir / "data", settings);
        editor.script.catalogue = catalogue;
        editor.open(dir / "a.map");
        wait(editor);
        CHECK(editor.seconds_to_autosave() < 0); // nothing changed yet
        REQUIRE(editor.script.graph().nodes.size() == 2);
        editor.script.edit("Change", [](Graph& g) -> Status {
            g.change(g.nodes[1]->id)->args = {"250"};
            return {};
        });
        // And text that is not finished yet, so it is not in the graph.
        editor.script.text.show_now();
        until(editor, [&] { return editor.script.text.buffer.text().find("wait 250") != std::string::npos; });
        editor.script.text.edit([](TextBuffer& b, TextCaret& c) { b.replace(b.size(), b.size(), "gate", c.at, b.size()); });
        until(editor, [&] { return editor.script.text.unfinished(); });
        editor.select_all();
        editor.nudge({8, 0, 0});
        CHECK(editor.seconds_to_autosave() >= 0);
        until(editor, [&] { return files() == 5; });
        wait(editor);
        CHECK(dir.read("a.map") == cube_map()); // the map itself did not change
        CHECK(dir.read("a.script") == script);
        // As if the editor had crashed: the copy is still there, under the number of a program that is gone.
        for (const auto& file : std::filesystem::directory_iterator(copies)) std::filesystem::copy_file(file.path(), dir / ("kept" + file.path().filename().string().substr(file.path().filename().string().find('.'))));
    }
    CHECK(files() == 0); // a normal end leaves nothing behind
    for (const char* kind : {".map", ".json", ".script", ".script.graph", ".typed"}) std::filesystem::rename(dir / (std::string("kept") + kind), copies / (std::string("4294967") + kind));

    Editor editor(jobs, dir / "data", {});
    editor.script.catalogue = catalogue;
    until(editor, [&] { return !editor.recovered.empty(); });
    REQUIRE(editor.recovered.size() == 1);
    CHECK(editor.recovered[0].original == dir / "a.map");
    editor.open_recovered(editor.recovered[0]);
    wait(editor);
    CHECK(editor.scene().bounds().min.x == Approx(8));
    CHECK(editor.path() == dir / "a.map");
    CHECK(editor.modified()); // it is not in the file yet
    until(editor, [&] { return editor.script.text.state() == ScriptText::State::broken; });
    CHECK(editor.script.text.buffer.text().ends_with("}\ngate"));
    bool saved = false;
    editor.save({}, false, [&] { saved = true; });
    wait(editor);
    CHECK_FALSE(saved); // what comes after it, such as the end of the program, would lose the text
    CHECK(editor.modified());
    editor.script.text.edit([](TextBuffer& b, TextCaret& c) { b.replace(b.size() - 4, b.size(), "", c.at, 0), c = {}; });
    editor.save({}, false, [&] { saved = true; });
    until(editor, [&] { return saved; });
    wait(editor);
    CHECK_FALSE(editor.modified());
    CHECK(dir.read("a.map") != cube_map());
    CHECK(dir.read("a.script") == "door\n{\n\tspawn\n\t{\n\t\twait 250\n\t}\n}\n");
}

TEST_CASE("The NetRadiant shortcuts have no doubles", "[actions]") {
    for (const auto& [id, text] : netradiant_keys()) {
        INFO(id << " " << text);
        CHECK(key_from_text(text) != 0);
        for (const auto& [other, keys] : netradiant_keys()) CHECK((other == id || keys != text));
    }
}

TEST_CASE("Things of any kind can be in a group", "[editor][group]") {
    Bench b;
    Editor& e = b.editor;
    const ObjectId wall = b.block({{0, 0, 0}, {64, 64, 64}}), other = b.block({{128, 0, 0}, {192, 64, 64}}), third = b.block({{256, 0, 0}, {320, 64, 64}});
    e.select({other});
    e.make_entity("func_door");
    const ObjectId door = b.map().entities[1].id;
    e.select({wall, door});
    e.group();
    REQUIRE(find_groups(b.map()).size() == 1);
    CHECK(find_groups(b.map())[0].name == "Group 1");
    CHECK(find_groups(b.map())[0].parts.size() == 2);
    CHECK(b.map().entities[1].classname() == "func_door"); // still a door
    CHECK(e.selection().size() == 2);
    // Ctrl+click takes and leaves all of it.
    e.select({});
    e.toggle(door);
    CHECK(e.selection().size() == 2);
    e.toggle(door);
    CHECK(e.selection().empty());
    // A copy is a group of its own.
    e.toggle(door);
    e.duplicate({16, 0, 0});
    REQUIRE(find_groups(b.map()).size() == 2);
    CHECK(find_groups(b.map())[0].parts.size() == 2);
    CHECK(find_groups(b.map())[1].parts.size() == 2);
    e.undo();
    REQUIRE(find_groups(b.map()).size() == 1);
    // It survives the file.
    const auto again = parse_map(write_map(b.map()));
    REQUIRE(again);
    CHECK(find_groups(again->map).size() == 1);
    CHECK(e.edit("Rename", [&](MapEdit& edit) { return rename_group(edit, "Group 1", "Gate \"A\""); }));
    CHECK(find_groups(b.map())[0].name == "Gate A");
    // Adding to it makes one group of all.
    e.select({door, third});
    e.group();
    REQUIRE(find_groups(b.map()).size() == 1);
    e.ungroup();
    CHECK(find_groups(b.map()).empty());
    CHECK(b.map().entities.size() == 2);
    CHECK(b.map().entities[0].primitives.size() == 2);
    CHECK_FALSE(b.map().entities[1].find("_group"));
    e.undo();
    CHECK(find_groups(b.map()).size() == 1);
    // One thing alone is no group.
    e.ungroup();
    e.select({door});
    e.group();
    CHECK(find_groups(b.map()).empty());
}
