#include "core/file_io.h"
#include "temp_dir.h"

#include <catch2/catch_test_macros.hpp>

using namespace spline;
namespace fs = std::filesystem;

TEST_CASE("Saving replaces a file and rotates backups", "[core][save]") {
    TempDir dir;
    const auto file = dir / "\xC3\xBC map.map";
    for (int i = 0; i < 8; ++i) REQUIRE(save_file(file, "version " + std::to_string(i), {.backups = 3}));
    CHECK(*read_file(file, 100) == "version 7");
    CHECK(*read_file(backup_path(file, 1), 100) == "version 6");
    CHECK(*read_file(backup_path(file, 3), 100) == "version 4");
    CHECK_FALSE(fs::exists(backup_path(file, 4)));
    // Only the file and the backup folder are left.
    CHECK(std::distance(fs::directory_iterator(dir.path()), {}) == 2);
}

TEST_CASE("A crash at any stage of a save keeps a complete file", "[core][save]") {
    for (const SaveStage stage : {SaveStage::temp_written, SaveStage::temp_flushed, SaveStage::backup_made, SaveStage::before_replace}) {
        TempDir dir;
        const auto file = dir / "a.map";
        REQUIRE(save_file(file, "first"));
        REQUIRE(save_file(file, "second"));
        SaveOptions crash;
        crash.crash_test = [&](SaveStage at) { return at != stage; };
        CHECK_FALSE(save_file(file, "third", crash));
        CHECK(*read_file(file, 100) == "second");
        // The leftovers of the crash must not get in the way of the next save.
        REQUIRE(save_file(file, "fourth"));
        CHECK(*read_file(file, 100) == "fourth");
        CHECK(*read_file(backup_path(file, 1), 100) == "second");
    }
}

TEST_CASE("Saving notices that another program changed the file", "[core][save]") {
    TempDir dir;
    const auto file = dir / "a.map";
    REQUIRE(save_file(file, "mine"));
    const FileStamp stamp = stamp_of("mine");
    CHECK(*stamp_file(file, 100) == stamp);
    dir.write("a.map", "them"); // same length
    const auto result = save_file(file, "newer", {.expected = &stamp});
    REQUIRE_FALSE(result);
    CHECK(result.error().code == ErrorCode::conflict);
    CHECK(dir.read("a.map") == "them");

    const FileStamp none;
    CHECK(save_file(file, "x", {.expected = &none}).error().code == ErrorCode::conflict);
    fs::remove(file);
    CHECK(save_file(file, "x", {.expected = &stamp}).error().code == ErrorCode::conflict);
    CHECK(save_file(file, "x", {.expected = &none}));
}

TEST_CASE("Saving to a place that does not work says so", "[core][save]") {
    TempDir dir;
    const auto missing = save_file(dir / "no/such/folder/a.map", "x");
    REQUIRE_FALSE(missing);
    CHECK_FALSE(missing.error().message.empty());
    fs::create_directories(dir / "folder.map");
    CHECK_FALSE(save_file(dir / "folder.map", "x"));
    CHECK(fs::is_directory(dir / "folder.map"));
}

TEST_CASE("Reading checks size and existence", "[core]") {
    TempDir dir;
    dir.write("big", std::string(1000, 'x'));
    CHECK(read_file(dir / "big", 999).error().code == ErrorCode::too_large);
    CHECK(read_file(dir / "big", 1000)->size() == 1000);
    CHECK(read_file(dir / "none", 10).error().code == ErrorCode::not_found);
    CHECK_FALSE(read_file(dir.path(), 10));
    CHECK_FALSE(stamp_file(dir / "none", 10)->exists);
    const auto file = RandomAccessFile::open(dir / "big");
    REQUIRE(file);
    std::vector<unsigned char> buffer(10);
    CHECK((*file)->read(990, buffer));
    CHECK_FALSE((*file)->read(991, buffer));
    CHECK_FALSE((*file)->read(UINT64_MAX - 4, buffer));
}
