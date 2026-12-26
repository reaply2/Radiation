// Profiles, thumbnails, the folder watcher, and shader and light details.
#include "core/undo.h"
#include "map/asset_check.h"
#include "map/edit.h"
#include "map/io.h"
#include "map/scene.h"
#include "model_builder.h"
#include "temp_dir.h"
#include "vfs/map_sets.h"
#include "vfs/profiles.h"
#include "vfs/asset_groups.h"
#include "vfs/thumbnail.h"
#include "vfs/tool_picture.h"
#include "vfs/watch.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <thread>

using namespace spline;

namespace {

struct Step final : Command {
    Step() : Command("step") {}
    void undo() override {}
    void redo() override {}
    std::size_t memory_bytes() const override { return 1; }
};

std::string picture(int width, int height, std::uint8_t red, std::uint8_t green, std::uint8_t blue) {
    Image image{width, height, {}, false};
    for (int i = 0; i < width * height; ++i) image.rgba.insert(image.rgba.end(), {red, green, blue, 255});
    return encode_png(image);
}

} // namespace

TEST_CASE("A state of the undo history keeps its number", "[undo]") {
    UndoStack undo;
    const auto start = undo.state();
    undo.push(std::make_unique<Step>());
    const auto first = undo.state();
    CHECK(first != start);
    CHECK(undo.modified());
    undo.push(std::make_unique<Step>());
    // A save that began at the first step ends now.
    undo.mark_saved(first);
    CHECK(undo.modified());
    undo.undo();
    CHECK_FALSE(undo.modified());
    undo.undo();
    CHECK(undo.state() == start);
    CHECK(undo.modified());
    // Another edit from here is a new state, although it is again the first step.
    undo.push(std::make_unique<Step>());
    CHECK(undo.state() != first);
    CHECK(undo.modified());
}

TEST_CASE("Game profiles round trip", "[vfs][profiles]") {
    GameProfile p;
    p.name = "My \"game\"";
    p.kind = GameKind::et260b;
    p.base_path = path_from_utf8("C:/Spiele \xC3\xBC/ET");
    p.home_path = path_from_utf8("D:/home");
    p.mod = "legacy";
    p.executable = path_from_utf8("C:/ET/ET.exe");
    p.compiler = path_from_utf8("C:/q3map2.exe");
    p.omnibot_path = path_from_utf8("C:/omni-bot");
    p.extra_folders = {path_from_utf8("E:/a"), path_from_utf8("E:/b")};
    GameProfile small;
    small.name = "Small";
    small.base_path = path_from_utf8("C:/x");
    const auto again = parse_profiles(write_profiles({p, small}), "test");
    REQUIRE(again);
    REQUIRE(again->size() == 2);
    const GameProfile& q = (*again)[0];
    CHECK(q.name == p.name);
    CHECK(q.kind == p.kind);
    CHECK(q.base_path == p.base_path);
    CHECK(q.home_path == p.home_path);
    CHECK(q.mod == p.mod);
    CHECK(q.executable == p.executable);
    CHECK(q.compiler == p.compiler);
    CHECK(q.omnibot_path == p.omnibot_path);
    CHECK(q.extra_folders == p.extra_folders);
    CHECK((*again)[1].home_path.empty());
    CHECK_FALSE(parse_profiles("{\"profiles\": 5}", "test"));
    CHECK_FALSE(parse_profiles("nonsense", "test"));
}

TEST_CASE("A folder tells which game it holds", "[vfs][profiles]") {
    TempDir dir;
    dir.write("old/etmain/pak0.pk3", "x");
    dir.write("old/ET.exe", "x");
    dir.write("new/etmain/pak0.pk3", "x");
    dir.write("new/legacy/legacy_v2.83.2.pk3", "x");
    const GameProfile old = profile_from_folder(dir / "old"), fresh = profile_from_folder(dir / "new");
    CHECK(old.kind == GameKind::et260b);
    CHECK(fresh.kind == GameKind::etlegacy);
    CHECK(old.name != fresh.name);
    // Picking etmain itself is a natural mistake.
    CHECK(profile_from_folder(dir / "old/etmain").base_path == old.base_path);
}

TEST_CASE("Thumbnails show pictures and models, and are kept on disk", "[assets][thumbnail]") {
    TempDir dir;
    dir.write("game/etmain/pak0.pk3", "");
    dir.write("game/etmain/textures/test/red.png", picture(256, 64, 200, 0, 0));
    dir.write("game/etmain/models/test/plate.png", picture(8, 8, 0, 200, 0));
    dir.write("game/etmain/models/test/plate.md3", make_model());
    dir.write("game/etmain/scripts/test.shader", "textures/test/named\n{\n qer_editorimage textures/test/gone.tga\n { map $lightmap }\n { map textures/test/red.tga }\n}\n");
    GameProfile profile;
    profile.base_path = dir / "game";
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    const ShaderIndex shaders = ShaderIndex::build(**vfs, profile.kind);
    const auto red = make_thumbnail(**vfs, shaders, "textures/test/red", dir / "cache");
    REQUIRE(red);
    CHECK(red->width == 128);
    CHECK(red->height == 32);
    CHECK(red->rgba[0] == 200);
    CHECK(std::distance(std::filesystem::directory_iterator(dir / "cache"), std::filesystem::directory_iterator()) == 1);
    CHECK(make_thumbnail(**vfs, shaders, "textures/test/red", dir / "cache")->rgba == red->rgba);
    // The editor image is gone, so a stage takes its place.
    CHECK(shaders.picture(**vfs, "textures/test/named") == "textures/test/red.png");
    const auto model = make_thumbnail(**vfs, shaders, "models/test/plate.md3", {});
    REQUIRE(model);
    std::size_t green = 0;
    for (std::size_t i = 0; i < model->rgba.size(); i += 4) green += model->rgba[i + 3] > 0 && model->rgba[i + 1] > 40 && model->rgba[i] < 40;
    CHECK(green > 500);
    CHECK_FALSE(make_thumbnail(**vfs, shaders, "textures/test/nothing", {}));
}

TEST_CASE("Assets are sorted by what they show", "[assets][groups]") {
    const auto look = [](const char* name, const char* script = nullptr) {
        ShaderScript read;
        if (script) {
            auto parsed = parse_shader_script(std::string(name) + "\n{\n" + script + "\n}\n");
            REQUIRE(parsed);
            read = std::move(*parsed);
        }
        return std::string(texture_groups()[texture_group(name, script ? &read.shaders.at(0) : nullptr)].name);
    };
    CHECK(look("textures/wood/planks_01") == "Wood");
    CHECK(look("textures/egypt_walls_sd/stucco03") == "Walls");
    CHECK(look("textures/egypt_floor_sd/wood_c1") == "Wood");
    CHECK(look("textures/doors/wood_c15") == "Doors");
    CHECK(look("textures/skies_sd/siwa", "surfaceparm sky") == "Skies");
    CHECK(look("textures/swf/anything", "surfaceparm nodraw") == "Invisible");
    CHECK(look("textures/swf/anything", "surfaceparm snowsteps") == "Snow and ice");
    CHECK(look("textures/common/clip") == "Invisible");
    CHECK(look("textures/pak/models/players/wood") == "Pictures of models");
    CHECK(look("textures/zz/zz") == "Other");
    CHECK(std::string(model_groups()[model_group("models/mapobjects/tree_desert_sd/palm.md3")].name) == "Trees and plants");
    CHECK(std::string(model_groups()[model_group("models/weapons2/mp40/mp40.md3")].name) == "Weapons");
    CHECK(std::string(model_groups()[model_group("x.md3")].name) == "Other");
    CHECK(std::string(sound_groups()[sound_group("sound/vo/general/allies/x.wav")].name) == "Voices");
    CHECK(std::string(sound_groups()[sound_group("x.wav")].name) == "Other");
    CHECK(folder_title("egypt_walls_sd") == "Egypt walls");
    CHECK(folder_title("_sd") == " sd");
    CHECK(folder_title("").empty());
}

TEST_CASE("Invisible surfaces get a picture that tells them apart", "[assets][thumbnail]") {
    const auto script = parse_shader_script("textures/common/clip\n{\n surfaceparm nodraw\n}\ntextures/common/clipshot\n{\n surfaceparm nodraw\n}\ntextures/x/fog\n{\n surfaceparm fog\n fogparms ( .5 .5 .5 ) 500\n}\ntextures/x/wall\n{\n { map textures/x/wall.tga }\n}\n");
    REQUIRE(script);
    REQUIRE(script->shaders.size() == 4);
    const auto clip = tool_picture("textures/common/clip", &script->shaders[0]), shot = tool_picture("textures/common/clipshot", &script->shaders[1]);
    REQUIRE(clip);
    REQUIRE(shot);
    CHECK(clip->width == 128);
    CHECK(clip->rgba.size() == 128u * 128 * 4);
    CHECK(clip->rgba != shot->rgba);
    CHECK(tool_picture("textures/x/fog", &script->shaders[2]));
    CHECK_FALSE(tool_picture("textures/x/wall", &script->shaders[3]));
    CHECK_FALSE(tool_picture("textures/x/none", nullptr));
}

TEST_CASE("Missing pictures are found, but tool surfaces need none", "[assets]") {
    TempDir dir;
    dir.write("etmain/pak0.pk3", "");
    dir.write("etmain/textures/test/there.png", picture(4, 4, 1, 2, 3));
    dir.write("etmain/scripts/test.shader",
              "textures/test/tool\n{\n surfaceparm nodraw\n}\n"
              "textures/test/lost\n{\n { map textures/test/gone.tga }\n}\n"
              "textures/test/good\n{\n { map textures/test/there.tga }\n}\n");
    GameProfile profile;
    profile.base_path = dir.path();
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    std::string text = "{\n\"classname\" \"worldspawn\"\n";
    for (const char* name : {"tool", "lost", "good", "there", "unknown"}) {
        text += std::string("{\npatchDef2\n{\ntest/") + name + "\n( 3 3 0 0 0 )\n(\n";
        for (int i = 0; i < 3; ++i) text += "( ( 0 0 0 0 0 ) ( 0 8 0 0 0 ) ( 0 16 8 0 0 ) )\n";
        text += ")\n}\n}\n";
    }
    const auto map = parse_map(text + "}\n{\n\"classname\" \"misc_model\"\n\"model\" \"models/gone.md3\"\n}\n");
    REQUIRE(map);
    const auto missing = find_missing_assets(map->map, **vfs, ShaderIndex::build(**vfs, profile.kind));
    REQUIRE(missing.size() == 3);
    CHECK(missing[0].name == "test/lost");
    CHECK(missing[0].has_shader);
    CHECK(missing[1].name == "test/unknown");
    CHECK_FALSE(missing[1].has_shader);
    CHECK(missing[1].object != 0);
    CHECK(missing[2].model);
}

TEST_CASE("The watcher tells about changes once", "[vfs][watch]") {
    TempDir dir;
    std::atomic<int> calls{0};
    {
        const FolderWatcher watcher({dir.path(), dir / "is not there"}, [&] { ++calls; });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        for (int i = 0; i < 5; ++i) dir.write("textures/new" + std::to_string(i) + ".tga", "x");
        for (int i = 0; i < 100 && calls == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    CHECK(calls >= 1);
    CHECK(calls <= 2);
}

TEST_CASE("Sky and fog shaders keep what the preview needs", "[assets][shader]") {
    const auto script = parse_shader_script(
        "textures/sky/box\n{\n surfaceparm sky\n skyparms env/night 512 -\n}\n"
        "textures/sky/clouds\n{\n surfaceparm sky\n skyparms - 200 -\n { map clouds.tga }\n}\n"
        "textures/fog/red\n{\n surfaceparm fog\n fogparms ( .5 0.25 0 ) 512\n}\n");
    REQUIRE(script);
    REQUIRE(script->shaders.size() == 3);
    CHECK(script->shaders[0].sky);
    CHECK(script->shaders[0].sky_box == "env/night");
    CHECK(script->shaders[1].sky_box.empty());
    CHECK(script->shaders[2].fog);
    CHECK(script->shaders[2].fog_color == std::array<double, 3>{0.5, 0.25, 0});
}

TEST_CASE("Lights follow q3map2's rules for ET", "[scene]") {
    auto map = parse_map("{\n\"classname\" \"worldspawn\"\n}\n"
                               "{\n\"classname\" \"light\"\n\"origin\" \"1 2 3\"\n}\n"
                               "{\n\"classname\" \"light\"\n\"light\" \"500\"\n\"fade\" \"2\"\n\"_color\" \"1 0 0\"\n}\n"
                               "{\n\"classname\" \"light\"\n\"spawnflags\" \"1\"\n}\n");
    REQUIRE(map);
    MapDocument doc(std::move(map->map));
    Scene scene;
    scene.sync(doc.content());
    std::vector<SceneObject> lights;
    for (const SceneObject& o : scene.objects()) {
        if (o.light > 0) lights.push_back(o);
    }
    std::sort(lights.begin(), lights.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    REQUIRE(lights.size() == 3);
    CHECK(lights[0].light == 300);
    CHECK_FALSE(lights[0].light_squared);
    CHECK(lights[1].light == 500);
    CHECK(lights[1].light_fade == 2);
    CHECK(lights[1].color[1] < 0.01f);
    CHECK(lights[2].light_squared);
}

namespace {

std::string make_bsp(const std::string& entities, const std::vector<std::string>& surfaces) {
    std::string lump;
    for (std::string name : surfaces) {
        name.resize(72, '\0');
        lump += name;
    }
    const auto number = [](std::size_t v) {
        const auto n = static_cast<std::int32_t>(v);
        return std::string(reinterpret_cast<const char*>(&n), 4);
    };
    std::string out = "IBSP" + number(47) + number(152) + number(entities.size()) + number(152 + entities.size()) + number(lump.size());
    out.resize(152, '\0');
    return out + entities + lump;
}

} // namespace

TEST_CASE("Each compiled map gets the assets that it uses", "[assets]") {
    TempDir dir;
    const std::string folder = "game/etmain/";
    dir.write(folder + "pak0.pk3", "");
    dir.write(folder + "maps/beach.bsp", make_bsp("{\n\"classname\" \"misc_gamemodel\"\n\"model\" \"models/crate.md3\"\n\"noise\" \"Sound\\World\\Sea.wav\"\n}\n", {"textures/sand/dune", "models/plate/skin"}));
    dir.write(folder + "maps/beach.script", "game_manager\n{\n spawn\n {\n  playsound sound/horn.wav\n  wm_announce beach_allies_win\n }\n}\n");
    dir.write(folder + "maps/city.bsp", make_bsp("{\n\"classname\" \"worldspawn\"\n}\n", {"textures/brick/red"}));
    dir.write(folder + "maps/broken.bsp", "IBSP....");
    dir.write(folder + "sound/scripts/beach.sounds", "// voices\nbeach_allies_win\n{\n sound sound/voice/win.wav\n}\n");
    dir.write(folder + "sound/vo/city/bells.wav", "x");
    GameProfile profile;
    profile.base_path = dir / "game";
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    const ShaderIndex shaders = ShaderIndex::build(**vfs, GameKind::etlegacy);
    for (int round = 0; round < 2; ++round) { // the second time from the cache
        const auto sets = find_map_sets(**vfs, shaders, dir / "maps.json");
        REQUIRE(sets.size() == 3);
        CHECK(sets[0].name == "beach");
        for (const char* name : {"textures/sand/dune", "models/crate", "sound/world/sea", "sound/horn", "sound/voice/win"}) {
            INFO(name);
            CHECK(sets[0].names.contains(name));
            CHECK_FALSE(sets[2].names.contains(name));
        }
        CHECK(sets[2].name == "city");
        CHECK(sets[2].names.contains("textures/brick/red"));
        CHECK(sets[2].names.contains("sound/vo/city/bells"));
        CHECK_FALSE(sets[0].names.contains("textures/brick/red"));
    }
    CHECK(std::filesystem::exists(dir / "maps.json"));
    CHECK_FALSE(read_bsp_names("IBSP"));
}
