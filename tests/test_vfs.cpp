#include "core/platform.h"
#include "temp_dir.h"
#include "vfs/pk3.h"
#include "vfs/pk3_writer.h"
#include "vfs/profiles.h"
#include "vfs/vfs.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace spline;

namespace {
std::string pk3(std::initializer_list<std::pair<std::string, std::string>> files) {
    Pk3Writer writer;
    for (const auto& [name, contents] : files) REQUIRE(writer.add(name, contents));
    return writer.finish();
}
GameProfile game(const TempDir& dir, GameKind kind = GameKind::etlegacy, std::string mod = "") {
    GameProfile profile;
    profile.kind = kind;
    profile.base_path = dir.path();
    profile.mod = std::move(mod);
    return profile;
}
} // namespace

TEST_CASE("pk3 files round trip", "[vfs][pk3]") {
    TempDir dir;
    const std::string big(200000, 'a');
    dir.write("a.pk3", pk3({{"scripts/a.shader", "short"}, {"maps/big.bsp", big}, {"empty.txt", ""}}));
    const auto archive = Pk3::open(dir / "a.pk3");
    REQUIRE(archive);
    REQUIRE((*archive)->entries().size() == 3);
    CHECK((*archive)->entries()[1].method == 8);
    CHECK(*(*archive)->read((*archive)->entries()[0]) == "short");
    CHECK(*(*archive)->read((*archive)->entries()[1]) == big);
    CHECK((*archive)->read((*archive)->entries()[2])->empty());
}

TEST_CASE("Damaged pk3 files give errors", "[vfs][pk3]") {
    TempDir dir;
    const std::string good = pk3({{"scripts/a.shader", std::string(5000, 'q')}});
    CHECK_FALSE(Pk3::open(dir / "missing.pk3"));
    for (const std::size_t size : {std::size_t{0}, std::size_t{10}, good.size() / 2, good.size() - 1}) {
        dir.write("cut.pk3", good.substr(0, size));
        CHECK_FALSE(Pk3::open(dir / "cut.pk3"));
    }
    std::string flipped = good;
    flipped[50] = static_cast<char>(flipped[50] ^ 0x55); // inside the packed data
    dir.write("flipped.pk3", flipped);
    const auto archive = Pk3::open(dir / "flipped.pk3");
    REQUIRE(archive);
    CHECK_FALSE((*archive)->read((*archive)->entries()[0]));

    CHECK_FALSE(is_safe_asset_name("../autoexec.cfg"));
    CHECK_FALSE(is_safe_asset_name("maps/../../x"));
    CHECK_FALSE(is_safe_asset_name("C:/windows/x"));
    CHECK_FALSE(is_safe_asset_name("/etc/passwd"));
    CHECK(is_safe_asset_name("maps/a..b.map") == false); // the game refuses any ".."
    CHECK(is_safe_asset_name("textures/a b.tga"));
}

TEST_CASE("Archives win over folders in the original game, and lose in ET: Legacy", "[vfs]") {
    TempDir dir;
    dir.write("etmain/pak0.pk3", pk3({{"scripts/a.shader", "pak0"}, {"scripts/only.shader", "only"}}));
    dir.write("etmain/PAK1.pk3", pk3({{"Scripts/A.shader", "pak1"}}));
    dir.write("etmain/scripts/a.shader", "loose");
    const auto legacy = Vfs::mount(game(dir, GameKind::etlegacy));
    const auto original = Vfs::mount(game(dir, GameKind::et260b));
    REQUIRE(legacy);
    REQUIRE(original);
    CHECK(*(*legacy)->read("scripts/a.shader") == "loose");
    CHECK(*(*original)->read("SCRIPTS\\a.SHADER") == "pak1");
    CHECK((*legacy)->find_all("scripts/a.shader").size() == 3);
    CHECK((*legacy)->file_count() == 2);
    CHECK((*legacy)->contains("/scripts/only.shader"));
    CHECK_FALSE((*legacy)->contains("scripts/none.shader"));
    CHECK((*legacy)->read("scripts/none.shader").error().code == ErrorCode::not_found);
}

TEST_CASE("The mod folder and the home folder win", "[vfs]") {
    TempDir dir;
    dir.write("base/etmain/pak0.pk3", pk3({{"a.cfg", "base etmain"}}));
    dir.write("base/legacy/z.pk3", pk3({{"a.cfg", "base mod"}, {"b.cfg", "base mod"}}));
    dir.write("home/etmain/zz.pk3", pk3({{"a.cfg", "home etmain"}, {"b.cfg", "home etmain"}, {"c.cfg", "home etmain"}}));
    dir.write("home/legacy/a.pk3", pk3({{"a.cfg", "home mod"}}));
    dir.write("extra/c.cfg", "extra");
    dir.write("extra/d.cfg", "extra");
    GameProfile profile = game(dir, GameKind::etlegacy, "legacy");
    profile.base_path = dir / "base";
    profile.home_path = dir / "home";
    profile.extra_folders = {dir / "extra"};
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    CHECK(*(*vfs)->read("a.cfg") == "home mod");
    CHECK(*(*vfs)->read("b.cfg") == "base mod");
    CHECK(*(*vfs)->read("c.cfg") == "home etmain");
    CHECK(*(*vfs)->read("d.cfg") == "extra");
}

TEST_CASE("A damaged archive is reported and the rest still loads", "[vfs]") {
    TempDir dir;
    dir.write("etmain/pak0.pk3", pk3({{"a.cfg", "ok"}}));
    dir.write("etmain/broken.pk3", "this is not a zip file");
    const auto vfs = Vfs::mount(game(dir));
    REQUIRE(vfs);
    CHECK(*(*vfs)->read("a.cfg") == "ok");
    REQUIRE((*vfs)->problems().size() == 1);
    CHECK((*vfs)->problems()[0].text().find("broken.pk3") != std::string::npos);
}

TEST_CASE("A wrong game folder is explained", "[vfs]") {
    TempDir dir;
    CHECK_FALSE(check_game_folder(game(dir)));
    dir.write("pak0.pk3", pk3({{"a", "b"}}));
    const auto status = check_game_folder(game(dir)); // the user picked etmain itself
    REQUIRE_FALSE(status);
    CHECK_FALSE(status.error().hint.empty());
    dir.write("etmain/pak0.pk3", pk3({{"a", "b"}}));
    CHECK(check_game_folder(game(dir)));
}

TEST_CASE("The standard archives of the game are found", "[vfs]") {
    TempDir dir;
    dir.write("base/etmain/PAK1.PK3", pk3({{"one.cfg", "1"}, {"both.cfg", "1"}}));
    GameProfile profile = game(dir);
    profile.base_path = dir / "base";
    CHECK_FALSE(check_game_folder(profile));
    // The game also reads pak0 from its home folder.
    profile.home_path = dir / "home";
    dir.write("home/etmain/pak0.pk3", pk3({{"zero.cfg", "0"}}));
    CHECK(check_game_folder(profile));
    auto paks = find_standard_paks(profile);
    REQUIRE(paks.size() == 3);
    CHECK(paks[0].path == dir / "home/etmain/pak0.pk3");
    CHECK_FALSE(paks[1].path.empty());
    CHECK(paks[2].path.empty());
    dir.write("base/etmain/pak2.pk3", pk3({{"both.cfg", "2"}}));
    CHECK_FALSE(find_standard_paks(profile)[2].path.empty());
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    CHECK((*vfs)->contains("zero.cfg"));
    CHECK((*vfs)->contains("one.cfg"));
    CHECK(*(*vfs)->read("both.cfg") == "2"); // the later one wins, as in the game
}

// With SPLINE_GAME set to an install: every file of its standard archives can be read by its name.
TEST_CASE("The archives of the real game are all read", "[vfs][real]") {
    const char* folder = std::getenv("SPLINE_GAME");
    if (!folder) SKIP("SPLINE_GAME is not set");
    const GameProfile profile = profile_from_folder(path_from_utf8(folder));
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    CHECK((*vfs)->problems().empty());
    for (const StandardPak& pak : find_standard_paks(profile)) {
        INFO(pak.name);
        REQUIRE_FALSE(pak.path.empty());
        const auto archive = Pk3::open(pak.path);
        REQUIRE(archive);
        std::size_t missing = 0;
        for (const Pk3Entry& e : (*archive)->entries()) missing += !(*vfs)->contains(e.name);
        CHECK(missing == 0);
        WARN(pak.name << ": " << (*archive)->entries().size() << " files");
    }
    for (const AssetSource& s : (*vfs)->sources()) WARN(path_to_utf8(s.path) << ": " << s.file_count);
}

TEST_CASE("Asset search puts the best names first", "[vfs]") {
    TempDir dir;
    dir.write("etmain/pak0.pk3", pk3({{"textures/wood/old_plank.tga", ""}, {"textures/walls/wood_dark.tga", ""}, {"textures/walls/plywood.tga", ""}, {"sound/door.wav", ""}}));
    const auto vfs = Vfs::mount(game(dir));
    REQUIRE(vfs);
    const auto hits = (*vfs)->search("WOOD tga", 10);
    REQUIRE(hits.size() == 3);
    CHECK(hits[0] == "textures/walls/wood_dark.tga");
    CHECK(hits[1] == "textures/walls/plywood.tga");
    CHECK((*vfs)->search("wood", 1).size() == 1);
    CHECK((*vfs)->search("nothing", 10).empty());
}

TEST_CASE("Archives sort the way the game sorts them", "[vfs]") {
    std::vector<std::string> names{"pak1.pk3", "mp_bin.pk3", "PAK0.pk3", "z_map.pk3", "pak10.pk3"};
    std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return compare_pak_names(a, b) < 0; });
    CHECK(names == std::vector<std::string>{"mp_bin.pk3", "PAK0.pk3", "pak1.pk3", "pak10.pk3", "z_map.pk3"});
}
