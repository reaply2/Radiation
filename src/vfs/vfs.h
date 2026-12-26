#pragma once
// The game's view of its files: pk3 archives and loose folders, merged with
// the same priority the game uses.
#include "core/result.h"
#include "vfs/pk3.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace spline {

class Job;

enum class GameKind { et260b, etlegacy };
const char* to_string(GameKind kind);
Result<GameKind> game_kind_from_string(std::string_view text);

struct GameProfile {
    std::string name;
    GameKind kind = GameKind::etlegacy;
    std::filesystem::path base_path;
    std::filesystem::path home_path; // may be empty
    std::string mod;                 // fs_game. Empty or "etmain" for none.
    std::vector<std::filesystem::path> extra_folders; // editor only, lowest priority
    std::filesystem::path imported; // assets that the user imported into the editor, see vfs/import.h. Not saved here
    // Used from milestone 4 on. All may be empty.
    std::filesystem::path executable, compiler, omnibot_path;
};

// The archives that every install of the game has in etmain: pak0.pk3, and
// pak1.pk3 and pak2.pk3 of the patches. The path is empty when one is not there.
struct StandardPak {
    std::string name;
    std::filesystem::path path;
};
std::vector<StandardPak> find_standard_paks(const GameProfile& profile);

// Checks that the game has etmain/pak0.pk3 and explains what is wrong if not.
Status check_game_folder(const GameProfile& profile);

struct AssetSource {
    enum class Type { pk3, folder };
    Type type = Type::folder;
    std::filesystem::path path;
    std::size_t file_count = 0;
};

struct AssetRef {
    std::uint32_t source = 0; // index into Vfs::sources(). Lower wins.
    std::uint32_t entry = 0;
};

class Vfs {
public:
    // Reads all file lists. Damaged archives are skipped and reported in
    // problems(). Runs inside a job when one is given, so it can be cancelled.
    static Result<std::shared_ptr<const Vfs>> mount(const GameProfile& profile, Job* job = nullptr);

    // In priority order, highest first.
    const std::vector<AssetSource>& sources() const { return sources_; }
    const std::vector<Error>& problems() const { return problems_; }
    std::size_t file_count() const { return names_.size(); }

    // Names ignore case and accept either slash, like the game.
    bool contains(std::string_view name) const;
    // Every place that has this file. The first is the one the game loads.
    std::vector<AssetRef> find_all(std::string_view name) const;
    Result<std::string> read(std::string_view name) const;
    Result<std::string> read(const AssetRef& ref) const;
    // Changes when the file changes. Reads no contents, but may ask the disk.
    std::uint64_t stamp(const AssetRef& ref) const;
    const std::vector<std::string>& names() const { return names_; } // sorted, in lower case

    // Names in a folder with an ending, both in lower case, without subfolders.
    std::vector<std::string_view> list(std::string_view folder, std::string_view ending) const;

    // All words must appear in the name. Better matches come first: a word at
    // the start of the file name, then anywhere in the file name, then the folder.
    std::vector<std::string_view> search(std::string_view query, std::size_t limit) const;

private:
    struct LooseFile {
        std::string name;
        std::filesystem::path path; // empty for our own plants, which are made when they are read
    };
    struct Mounted {
        std::shared_ptr<const Pk3> pk3;
        std::vector<LooseFile> loose;
    };
    struct Asset {
        std::uint32_t first; // range in refs_
        std::uint32_t count;
    };
    void build_index();
    void add_plants(); // those with pictures in this game

    std::vector<AssetSource> sources_;
    std::vector<Mounted> mounted_;
    std::vector<Error> problems_;
    std::vector<std::string> names_; // lower case and sorted
    std::vector<Asset> assets_;      // parallel to names_
    std::vector<AssetRef> refs_;
    std::unordered_map<std::string_view, std::uint32_t> lookup_; // views into names_
};

// Lower case with forward slashes and no leading slash.
std::string normalize_asset_name(std::string_view name);

// The order the game sorts archives in (FS_PathCmp in files.c).
int compare_pak_names(std::string_view a, std::string_view b);

} // namespace spline
