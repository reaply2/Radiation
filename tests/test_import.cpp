// Files of the user that become assets.
#include "build/launch.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "model_builder.h"
#include "temp_dir.h"
#include "vfs/image.h"
#include "vfs/import.h"
#include "vfs/pk3.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <random>

using namespace spline;
namespace fs = std::filesystem;

namespace {
Image paint(int width, int height, int alpha = 255, bool holes = false) {
    Image image;
    image.width = width, image.height = height;
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        const bool hole = holes && (x / 8 + y / 8) % 2 == 0;
        for (const int v : {x * 255 / width, y * 255 / height, 90, hole ? 0 : alpha}) image.rgba.push_back(static_cast<std::uint8_t>(v));
    }
    image.has_alpha = holes || alpha < 255;
    return image;
}
struct Library {
    TempDir dir;
    GameProfile profile;
    std::shared_ptr<const Vfs> vfs;
    ShaderIndex shaders;
    Library() {
        dir.write("game/etmain/pak0.pk3", "");
        dir.write("game/etmain/textures/stock/wall.tga", encode_tga(paint(8, 8)));
        dir.write("game/etmain/scripts/stock.shader", "textures/stock/glass\n{\n\t{\n\t\tmap textures/stock/wall.tga\n\t}\n}\n");
        profile.base_path = dir / "game", profile.imported = dir / "data/imported";
        mount();
    }
    void mount() {
        const auto made = Vfs::mount(profile);
        REQUIRE(made);
        vfs = *made;
        shaders = ShaderIndex::build(*vfs, profile.kind);
    }
    ImportReport add(const std::vector<const char*>& names) {
        std::vector<fs::path> files;
        for (const char* n : names) files.push_back(dir / n);
        auto report = import_files(files, {profile.imported, vfs.get(), &shaders, [](const std::string& data) -> Result<std::string> {
            if (data.starts_with("bad")) return Error{ErrorCode::corrupt, "damaged.", "", ""};
            return "RIFF" + data;
        }});
        mount();
        return report;
    }
    Image image(const std::string& name) {
        const auto data = vfs->read(name);
        INFO(name);
        REQUIRE(data);
        const auto decoded = decode_image(*data);
        REQUIRE(decoded);
        return *decoded;
    }
};
constexpr const char* cube = "mtllib crate.mtl\no Crate\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nv 1 0 1\nv 1 1 1\nv 0 1 1\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl Wood Planks\nf 5/1 6/2 7/3 8/4\nf 2/1 1/2 4/3 3/4\nusemtl Metal\nf 8/1 7/2 3/3 4/4\nf -8/1 -7/2 -3/3 -4/4\n";
} // namespace

TEST_CASE("Pictures are imported in the form that the games need", "[import][quick]") {
    Library lib;
    lib.dir.write("my files/Alte Wand (1).png", encode_png(paint(300, 200)));
    lib.dir.write("my files/Fence.PNG", encode_png(paint(64, 64, 255, true)));
    lib.dir.write("my files/glass.tga", encode_tga(paint(64, 64, 120), true));
    lib.dir.write("my files/photo.jpg", encode_jpg(paint(100, 100)));
    lib.dir.write("my files/huge.png", encode_png(paint(4000, 40)));
    const auto report = lib.add({"my files/Alte Wand (1).png", "my files/Fence.PNG", "my files/glass.tga", "my files/photo.jpg", "my files/huge.png"});
    for (const Error& e : report.problems) FAIL_CHECK(e.text());
    REQUIRE(report.added.size() == 5);
    CHECK(report.notes.size() == 1); // the large one
    const Image wall = lib.image("textures/imported/alte_wand_1.tga");
    CHECK(wall.width == 256);
    CHECK(wall.height == 256);
    CHECK(!wall.has_alpha);
    // Left is dark in red, right is bright, and the top is dark in green.
    CHECK(wall.rgba[0] < 5);
    CHECK(wall.rgba[255 * 4] > 245);
    CHECK(wall.rgba[1] < 5);
    CHECK(cut_out(lib.image("textures/imported/fence.tga")));
    const auto* fence = lib.shaders.find("textures/imported/fence");
    REQUIRE(fence);
    CHECK(fence->def.main_stage()->alpha_above > 0);
    CHECK(fence->def.two_sided);
    const auto* glass = lib.shaders.find("textures/imported/glass");
    REQUIRE(glass);
    CHECK(glass->def.blend() == BlendMode::alpha);
    CHECK(!lib.shaders.find("textures/imported/alte_wand_1"));
    CHECK(*lib.vfs->read("textures/imported/photo.jpg") == lib.dir.read("my files/photo.jpg"));
    CHECK(lib.image("textures/imported/huge.tga").width == 2048);
    // The files of the user are as they were.
    CHECK(lib.dir.read("my files/Fence.PNG") == encode_png(paint(64, 64, 255, true)));
}

TEST_CASE("The same file again replaces its asset, and another one of that name does not", "[import][quick]") {
    Library lib;
    lib.dir.write("a/wall.png", encode_png(paint(64, 64)));
    lib.dir.write("b/wall.png", encode_png(paint(128, 128)));
    CHECK(lib.add({"a/wall.png"}).added[0].name == "textures/imported/wall");
    CHECK(lib.add({"b/wall.png"}).added[0].name == "textures/imported/wall_2");
    lib.dir.write("a/wall.png", encode_png(paint(32, 32)));
    CHECK(lib.add({"a/wall.png"}).added[0].name == "textures/imported/wall");
    CHECK(lib.image("textures/imported/wall.tga").width == 32);
    CHECK(lib.image("textures/imported/wall_2.tga").width == 128);
    CHECK(read_imported(lib.profile.imported).size() == 2);
    // Whole folders keep theirs.
    const auto all = lib.add({"a", "b"});
    REQUIRE(all.added.size() == 2);
    CHECK(all.added[0].name == "textures/imported/a/wall");
    CHECK(all.added[1].name == "textures/imported/b/wall");
}

TEST_CASE("Models come with their pictures", "[import][quick]") {
    Library lib;
    lib.dir.write("old/models/test/Thing.md3", make_model(false, "models/test/plate.tga"));
    lib.dir.write("old/models/test/plate.jpg", encode_jpg(paint(64, 64)));
    lib.dir.write("new/crate.obj", cube);
    lib.dir.write("new/crate.mtl", "newmtl Wood Planks\nKd 1 1 1\nmap_Kd -s 1 1 1 C:\\work\\my wood.png\nnewmtl Metal\nKd 0.5 0 1\n");
    lib.dir.write("new/my wood.png", encode_png(paint(64, 64)));
    lib.dir.write("new/lost.mdc", make_model(true, "models/none/lost.tga"));
    lib.dir.write("new/stock.md3", make_model(false, "textures/stock/wall.tga"));
    const auto report = lib.add({"old/models/test/Thing.md3", "new"});
    for (const Error& e : report.problems) FAIL_CHECK(e.text());
    REQUIRE(report.added.size() == 4); // the pictures belong to the models
    const auto thing = lib.vfs->read("models/imported/thing/thing.md3");
    REQUIRE(thing);
    CHECK(parse_model(*thing)->surfaces[0].shader == "models/imported/thing/plate");
    CHECK(lib.vfs->contains("models/imported/thing/plate.jpg"));
    const auto stock = parse_model(*lib.vfs->read("models/imported/stock/stock.md3"));
    CHECK(stock->surfaces[0].shader == "textures/stock/wall.tga"); // the game has it
    const auto crate = lib.vfs->read("models/imported/crate/crate.md3");
    REQUIRE(crate);
    const auto model = parse_model(*crate);
    REQUIRE(model);
    REQUIRE(model->surfaces.size() == 2);
    CHECK(model->surfaces[0].shader == "models/imported/crate/my_wood");
    CHECK(model->surfaces[1].shader == "models/imported/crate/metal");
    CHECK(lib.image("models/imported/crate/my_wood.tga").width == 64);
    CHECK(lib.image("models/imported/crate/metal.tga").rgba[2] == 255);
    // One metre, and what was up is up. The first side looked along +Z there, which is south here.
    CHECK(model->bounds.size().z == Catch::Approx(39.37).margin(0.05));
    CHECK(model->bounds.min.y == Catch::Approx(-39.37).margin(0.05));
    const auto& s = model->surfaces[0];
    CHECK(s.vertices[s.indices[0]].normal[1] < -0.5f);
    const auto at = [&](std::size_t i) { const auto& p = s.vertices[s.indices[i]].position; return Vec3{p[0], p[1], p[2]}; };
    CHECK(cross(at(1) - at(0), at(2) - at(0)).y < 0);
    // What was not found is said.
    CHECK(std::any_of(report.notes.begin(), report.notes.end(), [](const std::string& n) { return n.find("models/none/lost") != std::string::npos; }));
    CHECK(lib.vfs->contains("models/imported/lost/lost.mdc"));
}

TEST_CASE("Shader files bring the pictures they name", "[import][quick]") {
    Library lib;
    lib.dir.write("in/my.shader", "textures/mine/sign\n{\n\tqer_editorimage textures/mine/sign_ed.tga\n\t{\n\t\tanimMap 2 textures/mine/a.tga textures/mine/b.jpg\n\t}\n\t{\n\t\tmap textures/stock/wall.tga\n\t}\n\t{\n\t\tmap ../../evil.tga\n\t}\n}\n// textures/mine/no\ntextures/stock/glass\n{\n\t{\n\t\tmap $lightmap\n\t}\n}\n");
    lib.dir.write("in/textures/mine/sign_ed.tga", encode_tga(paint(16, 16)));
    lib.dir.write("in/a.png", encode_png(paint(16, 16)));
    lib.dir.write("in/b.png", encode_png(paint(16, 16)));
    const auto report = lib.add({"in"});
    for (const Error& e : report.problems) FAIL_CHECK(e.text());
    REQUIRE(report.added.size() == 1);
    CHECK(report.added[0].name == "scripts/imported_my.shader");
    REQUIRE(lib.shaders.find("textures/mine/sign"));
    CHECK(lib.vfs->contains("textures/mine/sign_ed.tga"));
    CHECK(lib.vfs->contains("textures/mine/a.tga"));
    CHECK(lib.vfs->contains("textures/mine/b.jpg"));
    REQUIRE(report.notes.size() == 2);
    CHECK(report.notes[0].find("evil") != std::string::npos);
    CHECK(report.notes[1].find("textures/stock/glass") != std::string::npos);
    // Back out again, and nothing is lost.
    REQUIRE(remove_imported(lib.profile.imported, "scripts/imported_my.shader", lib.dir / "data/removed"));
    lib.mount();
    CHECK(!lib.shaders.find("textures/mine/sign"));
    CHECK(!lib.vfs->contains("textures/mine/a.tga"));
    CHECK(fs::exists(lib.dir / "data/removed/textures/mine/a.tga"));
    CHECK(!remove_imported(lib.profile.imported, "scripts/imported_my.shader", lib.dir / "data/removed"));
}

TEST_CASE("The game gets one archive with everything that was imported", "[import][quick]") {
    Library lib;
    lib.dir.write("in/wall.png", encode_png(paint(64, 64)));
    lib.dir.write("in/bell.ogg", "sound");
    REQUIRE(lib.add({"in"}).added.size() == 2);
    CHECK(*lib.vfs->read("sound/imported/in/bell.wav") == "RIFFsound");
    const fs::path game = lib.dir / "home/etmain", pk3 = game / imported_pk3;
    REQUIRE(write_imported_pk3(lib.profile.imported, game));
    {
        const auto made = Pk3::open(pk3);
        REQUIRE(made);
        std::vector<std::string> names;
        for (const Pk3Entry& e : (*made)->entries()) names.push_back(e.name);
        CHECK(std::find(names.begin(), names.end(), "textures/imported/in/wall.tga") != names.end());
        CHECK(std::find(names.begin(), names.end(), "sound/imported/in/bell.wav") != names.end());
    }
    const auto before = fs::last_write_time(pk3);
    REQUIRE(write_imported_pk3(lib.profile.imported, game));
    CHECK(fs::last_write_time(pk3) == before);
    // The editor has the folder, and does not show what is in the archive.
    lib.profile.home_path = lib.dir / "home";
    lib.mount();
    CHECK(lib.vfs->find_all("textures/imported/in/wall.tga").size() == 1);
    REQUIRE(remove_imported(lib.profile.imported, "textures/imported/in/wall.tga", lib.dir / "data/removed"));
    REQUIRE(remove_imported(lib.profile.imported, "sound/imported/in/bell.wav", lib.dir / "data/removed"));
    REQUIRE(write_imported_pk3(lib.profile.imported, game));
    CHECK(!fs::exists(pk3));
}

TEST_CASE("What cannot be imported is said, and changes nothing", "[import][quick]") {
    Library lib;
    lib.dir.write("in/readme.txt", "hello");
    lib.dir.write("in/broken.png", "\x89PNG nothing");
    lib.dir.write("in/broken.md3", "IDP3");
    lib.dir.write("in/broken.obj", "f 1 2 3\n");
    lib.dir.write("in/broken.wav", "bad");
    lib.dir.write("in/empty.shader", "// nothing\n");
    lib.dir.write("in/pack.pk3", "");
    const auto report = lib.add({"in/readme.txt", "in/broken.png", "in/broken.md3", "in/broken.obj", "in/broken.wav", "in/empty.shader", "in/pack.pk3", "in/none.png"});
    CHECK(report.added.empty());
    CHECK(report.problems.size() == 8);
    for (const Error& e : report.problems) CHECK(!e.hint.empty());
    CHECK(!fs::exists(lib.profile.imported / "imported.txt"));
}

TEST_CASE("Damaged OBJ files and models never crash", "[fuzz][import]") {
    std::mt19937 random(7);
    const std::string seeds[] = {cube, make_model(), make_model(true)};
    for (int i = 0; i < 6000; ++i) {
        std::string data = seeds[static_cast<std::size_t>(i) % 3];
        for (unsigned n = 1 + random() % 5; n > 0; --n) {
            const std::size_t at = random() % data.size();
            if (random() % 3 == 0) data.erase(at, 1 + random() % 9);
            else data[at] = i % 3 == 0 ? "0123456789-/. vfnt\nue"[random() % 21] : static_cast<char>(random());
            if (data.empty()) data = "v";
        }
        if (i % 3 == 0) {
            if (const auto m = parse_obj(data)) for (const auto& s : m->surfaces) for (const auto v : s.indices) REQUIRE(v < s.vertices.size());
            static_cast<void>(parse_mtl(data));
        } else {
            rename_shaders(data, [](const std::string&) { return std::optional<std::string>("models/x"); });
            static_cast<void>(parse_model(data));
        }
    }
}
