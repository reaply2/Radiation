#include "vfs/vfs.h"

#include "core/jobs.h"
#include "core/platform.h"
#include "core/profile.h"
#include "vfs/import.h"
#include "vfs/plants.h"

#include <algorithm>
#include <numeric>

namespace fs = std::filesystem;

namespace spline {
namespace {

constexpr std::size_t max_loose_files = 500'000;
constexpr std::uint64_t max_loose_size = 256u << 20;

struct Candidate {
    AssetSource::Type type;
    fs::path path;
    bool plain_folder = false; // not a .pk3dir
};

bool has_extension(const fs::path& path, std::string_view extension) {
    return iequals(path_to_utf8(path.extension()), extension);
}

// One game folder, highest priority first. Mirrors FS_AddGameDirectory.
void add_game_folder(const fs::path& folder, GameKind kind, std::vector<Candidate>& out) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return;
    std::vector<Candidate> packs;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code type_error;
        if (iequals(path_to_utf8(it->path().filename()), imported_pk3)) continue;
        if (has_extension(it->path(), ".pk3") && it->is_regular_file(type_error)) {
            packs.push_back({AssetSource::Type::pk3, it->path()});
        } else if (kind == GameKind::etlegacy && has_extension(it->path(), ".pk3dir") && it->is_directory(type_error)) {
            packs.push_back({AssetSource::Type::folder, it->path()});
        }
    }
    std::sort(packs.begin(), packs.end(), [](const Candidate& a, const Candidate& b) {
        return compare_pak_names(path_to_utf8(a.path.filename()), path_to_utf8(b.path.filename())) > 0;
    });
    // ET: Legacy adds the folder after its archives, so it ranks above them. The
    // original adds it first, so it ranks below (files.c in both sources).
    if (kind == GameKind::etlegacy) out.push_back({AssetSource::Type::folder, folder, true});
    out.insert(out.end(), packs.begin(), packs.end());
    if (kind == GameKind::et260b) out.push_back({AssetSource::Type::folder, folder, true});
}

std::vector<Candidate> search_order(const GameProfile& profile) {
    std::vector<std::string> games;
    if (!profile.mod.empty() && !iequals(profile.mod, "etmain")) games.push_back(profile.mod);
    games.push_back("etmain");
    std::error_code ec;
    const bool use_home = !profile.home_path.empty() && !fs::equivalent(profile.home_path, profile.base_path, ec);
    std::vector<Candidate> out;
    for (const std::string& game : games) {
        if (use_home) add_game_folder(profile.home_path / path_from_utf8(game), profile.kind, out);
        add_game_folder(profile.base_path / path_from_utf8(game), profile.kind, out);
    }
    // FS_ReorderLocalFoldersToTop
    if (profile.kind == GameKind::etlegacy) {
        std::stable_partition(out.begin(), out.end(), [](const Candidate& c) { return c.plain_folder; });
    }
    for (const fs::path& extra : profile.extra_folders) add_game_folder(extra, profile.kind, out);
    if (!profile.imported.empty() && fs::is_directory(profile.imported, ec)) out.push_back({AssetSource::Type::folder, profile.imported});
    return out;
}

} // namespace

const char* to_string(GameKind kind) { return kind == GameKind::et260b ? "et260b" : "etlegacy"; }

Result<GameKind> game_kind_from_string(std::string_view text) {
    if (text == "et260b") return GameKind::et260b;
    if (text == "etlegacy") return GameKind::etlegacy;
    return Error{ErrorCode::invalid_argument, "unknown game \"" + std::string(text) + "\".", "",
                 "Use \"et260b\" or \"etlegacy\"."};
}

std::string normalize_asset_name(std::string_view name) {
    while (!name.empty() && (name.front() == '/' || name.front() == '\\')) name.remove_prefix(1);
    std::string out(name);
    for (char& c : out) c = c == '\\' ? '/' : ascii_lower(c);
    return out;
}

int compare_pak_names(std::string_view a, std::string_view b) {
    const auto key = [](char c) -> int {
        if (c >= 'a' && c <= 'z') return c - ('a' - 'A');
        return c == '\\' || c == ':' ? '/' : c;
    };
    for (std::size_t i = 0;; ++i) {
        const int ca = i < a.size() ? key(a[i]) : 0;
        const int cb = i < b.size() ? key(b[i]) : 0;
        if (ca != cb) return ca < cb ? -1 : 1;
        if (i >= a.size() || i >= b.size()) return 0;
    }
}

std::vector<StandardPak> find_standard_paks(const GameProfile& profile) {
    std::vector<StandardPak> out{{"pak0.pk3", {}}, {"pak1.pk3", {}}, {"pak2.pk3", {}}};
    // The home folder counts before the game folder, as in search_order.
    for (const fs::path& root : {profile.home_path, profile.base_path}) {
        std::error_code ec;
        if (root.empty()) continue;
        for (fs::directory_iterator it(root / "etmain", ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code ignored;
            for (StandardPak& pak : out) if (pak.path.empty() && iequals(path_to_utf8(it->path().filename()), pak.name) && it->is_regular_file(ignored)) pak.path = it->path();
        }
    }
    return out;
}

Status check_game_folder(const GameProfile& profile) {
    std::error_code ec;
    const std::string where = path_to_utf8(profile.base_path);
    if (profile.base_path.empty() || !fs::is_directory(profile.base_path, ec)) {
        return Error{ErrorCode::not_found, "this game folder does not exist.", where,
                     "Choose the folder that contains \"etmain\"."};
    }
    if (iequals(path_to_utf8(profile.base_path.filename()), "etmain")) {
        return Error{ErrorCode::invalid_argument, "this is the \"etmain\" folder itself.", where,
                     "Choose the folder above it."};
    }
    if (!fs::is_directory(profile.base_path / "etmain", ec)) {
        return Error{ErrorCode::not_found, "there is no \"etmain\" folder here.", where,
                     "Choose the folder where the game is installed."};
    }
    if (find_standard_paks(profile)[0].path.empty()) {
        return Error{ErrorCode::not_found, "\"etmain\" has no pak0.pk3, which holds the game's textures and sounds.", where,
                     "Copy pak0.pk3 from an original Enemy Territory install into \"etmain\"."};
    }
    return {};
}

Result<std::shared_ptr<const Vfs>> Vfs::mount(const GameProfile& profile, Job* job) {
    SPLINE_ZONE("Vfs::mount");
    if (!profile.mod.empty() && (!is_safe_asset_name(profile.mod) || profile.mod.find_first_of("/\\") != std::string::npos)) {
        return Error{ErrorCode::invalid_argument, "\"" + profile.mod + "\" is not a valid mod folder name.", profile.name, ""};
    }
    std::shared_ptr<Vfs> vfs(new Vfs);
    const std::vector<Candidate> order = search_order(profile);
    std::size_t loose_total = 0;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const Candidate& candidate = order[i];
        if (job) {
            if (job->cancel_requested()) return Error{ErrorCode::cancelled, "cancelled.", profile.name, ""};
            job->report(static_cast<float>(i) / static_cast<float>(order.size()), path_to_utf8(candidate.path));
        }
        Mounted mounted;
        AssetSource source{candidate.type, candidate.path, 0};
        if (candidate.type == AssetSource::Type::pk3) {
            auto pk3 = Pk3::open(candidate.path);
            if (!pk3) {
                vfs->problems_.push_back(pk3.error());
                continue;
            }
            for (const std::string& warning : (*pk3)->warnings()) {
                vfs->problems_.push_back({ErrorCode::corrupt, warning, path_to_utf8(candidate.path), ""});
            }
            source.file_count = (*pk3)->entries().size();
            mounted.pk3 = std::move(*pk3);
        } else {
            std::error_code ec;
            // Links to folders are not followed, so a link loop cannot hang this.
            fs::recursive_directory_iterator it(candidate.path, fs::directory_options::skip_permission_denied, ec), end;
            for (; !ec && it != end; it.increment(ec)) {
                std::error_code type_error;
                if (it.depth() == 0 && has_extension(it->path(), ".pk3dir")) {
                    it.disable_recursion_pending();
                    continue;
                }
                if (!it->is_regular_file(type_error) || has_extension(it->path(), ".pk3")) continue;
                if (++loose_total > max_loose_files) {
                    vfs->problems_.push_back({ErrorCode::too_large, "there are too many loose files, so some are ignored.",
                                              path_to_utf8(candidate.path), "Choose a smaller folder."});
                    break;
                }
                mounted.loose.push_back({path_to_utf8(it->path().lexically_relative(candidate.path)), it->path()});
            }
            if (ec) vfs->problems_.push_back({ErrorCode::io, ec.message(), path_to_utf8(candidate.path), ""});
            source.file_count = mounted.loose.size();
        }
        vfs->sources_.push_back(std::move(source));
        vfs->mounted_.push_back(std::move(mounted));
    }
    vfs->build_index();
    vfs->add_plants();
    return std::shared_ptr<const Vfs>(std::move(vfs));
}

void Vfs::build_index() {
    struct Item {
        std::string name;
        AssetRef ref;
    };
    std::vector<Item> items;
    items.reserve(std::accumulate(sources_.begin(), sources_.end(), std::size_t{0},
                                  [](std::size_t n, const AssetSource& s) { return n + s.file_count; }));
    for (std::uint32_t s = 0; s < mounted_.size(); ++s) {
        if (mounted_[s].pk3) {
            const auto& entries = mounted_[s].pk3->entries();
            for (std::uint32_t e = 0; e < entries.size(); ++e) items.push_back({normalize_asset_name(entries[e].name), {s, e}});
        } else {
            const auto& loose = mounted_[s].loose;
            for (std::uint32_t e = 0; e < loose.size(); ++e) items.push_back({normalize_asset_name(loose[e].name), {s, e}});
        }
    }
    // A later entry in one archive hides an earlier one with the same name,
    // because FS_LoadZipFile puts it at the front of the hash chain.
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.name != b.name) return a.name < b.name;
        if (a.ref.source != b.ref.source) return a.ref.source < b.ref.source;
        return a.ref.entry > b.ref.entry;
    });
    refs_.reserve(items.size());
    for (Item& item : items) {
        if (names_.empty() || names_.back() != item.name) {
            names_.push_back(std::move(item.name));
            assets_.push_back({static_cast<std::uint32_t>(refs_.size()), 0});
        }
        refs_.push_back(item.ref);
        ++assets_.back().count;
    }
    lookup_.reserve(names_.size());
    for (std::uint32_t i = 0; i < names_.size(); ++i) lookup_.emplace(names_[i], i);
}

void Vfs::add_plants() {
    Mounted mounted;
    for (const Plant& p : plants()) {
        const std::string name = std::string(plant_folder) + p.file + ".md3";
        if (!lookup_.contains(name) && std::all_of(p.pictures.begin(), p.pictures.end(), [&](const char* picture) { return lookup_.contains(picture); })) mounted.loose.push_back({name, {}});
    }
    if (mounted.loose.empty()) return;
    std::vector<std::pair<std::string, Asset>> added;
    for (std::uint32_t e = 0; e < mounted.loose.size(); ++e) {
        added.push_back({mounted.loose[e].name, {static_cast<std::uint32_t>(refs_.size()), 1}});
        refs_.push_back({static_cast<std::uint32_t>(sources_.size()), e});
    }
    std::sort(added.begin(), added.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    sources_.push_back({AssetSource::Type::folder, "SplineEditor", mounted.loose.size()});
    mounted_.push_back(std::move(mounted));
    // They stand together in the list, because they share a folder that is new.
    lookup_.clear();
    for (auto& [name, asset] : added) {
        const auto at = std::lower_bound(names_.begin(), names_.end(), name) - names_.begin();
        names_.insert(names_.begin() + at, std::move(name));
        assets_.insert(assets_.begin() + at, asset);
    }
    for (std::uint32_t i = 0; i < names_.size(); ++i) lookup_.emplace(names_[i], i);
}

bool Vfs::contains(std::string_view name) const { return lookup_.contains(normalize_asset_name(name)); }

std::vector<AssetRef> Vfs::find_all(std::string_view name) const {
    const auto it = lookup_.find(normalize_asset_name(name));
    if (it == lookup_.end()) return {};
    const Asset& asset = assets_[it->second];
    return {refs_.begin() + asset.first, refs_.begin() + asset.first + asset.count};
}

Result<std::string> Vfs::read(std::string_view name) const {
    const auto refs = find_all(name);
    if (refs.empty()) {
        return Error{ErrorCode::not_found, "no pk3 or folder contains this file.", std::string(name), ""};
    }
    return read(refs.front());
}

Result<std::string> Vfs::read(const AssetRef& ref) const {
    const Mounted& mounted = mounted_[ref.source];
    if (mounted.pk3) return mounted.pk3->read(mounted.pk3->entries()[ref.entry]);
    if (mounted.loose[ref.entry].path.empty()) {
        const Plant* plant = find_plant(mounted.loose[ref.entry].name);
        return plant ? write_model(make_plant(*plant)) : std::string();
    }
    return read_file(mounted.loose[ref.entry].path, max_loose_size);
}

std::uint64_t Vfs::stamp(const AssetRef& ref) const {
    const Mounted& mounted = mounted_[ref.source];
    std::string text = path_to_utf8(sources_[ref.source].path);
    if (mounted.pk3) {
        const Pk3Entry& entry = mounted.pk3->entries()[ref.entry];
        text += "|" + entry.name + "|" + std::to_string(entry.crc) + "|" + std::to_string(entry.size);
    } else {
        const LooseFile& file = mounted.loose[ref.entry];
        if (file.path.empty()) return hash64(write_model(make_plant(*find_plant(file.name))));
        std::error_code ec;
        text += "|" + file.name + "|" + std::to_string(fs::last_write_time(file.path, ec).time_since_epoch().count()) + "|" + std::to_string(fs::file_size(file.path, ec));
    }
    return hash64(text);
}

std::vector<std::string_view> Vfs::list(std::string_view folder, std::string_view ending) const {
    std::vector<std::string_view> out;
    for (auto it = std::lower_bound(names_.begin(), names_.end(), folder); it != names_.end() && it->starts_with(folder); ++it) {
        if (it->ends_with(ending) && it->find('/', folder.size()) == std::string::npos) out.push_back(*it);
    }
    return out;
}

std::vector<std::string_view> Vfs::search(std::string_view query, std::size_t limit) const {
    SPLINE_ZONE("Vfs::search");
    const std::string lowered = normalize_asset_name(query);
    std::vector<std::string_view> words;
    for (std::size_t at = 0; at < lowered.size();) {
        const std::size_t start = lowered.find_first_not_of(" \t", at);
        if (start == std::string::npos) break;
        at = std::min(lowered.find_first_of(" \t", start), lowered.size());
        words.emplace_back(lowered.data() + start, at - start);
    }
    struct Hit {
        int score;
        std::uint32_t index;
    };
    std::vector<Hit> hits;
    for (std::uint32_t i = 0; i < names_.size(); ++i) {
        const std::string_view name = names_[i];
        const std::size_t file = name.rfind('/') == std::string_view::npos ? 0 : name.rfind('/') + 1;
        int score = 0;
        bool all = true;
        for (const std::string_view word : words) {
            const std::size_t at = name.rfind(word);
            if (at == std::string_view::npos) {
                all = false;
                break;
            }
            if (name.compare(file, word.size(), word) == 0) score += 0;
            else score += at + word.size() > file ? 1 : 2;
        }
        if (all) hits.push_back({score, i});
    }
    const std::size_t count = std::min(limit, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(count), hits.end(), [](Hit a, Hit b) {
        return a.score != b.score ? a.score < b.score : a.index < b.index;
    });
    std::vector<std::string_view> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) out.push_back(names_[hits[i].index]);
    return out;
}

} // namespace spline
