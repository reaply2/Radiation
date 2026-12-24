// The part of the editor that works with prefabs. Their files are in the
// data folder, so all maps can use them.
#include "core/file_io.h"
#include "core/platform.h"
#include "map/building.h"
#include "map/io.h"
#include "map/prefab.h"
#include "ui/editor.h"

#include <algorithm>
#include <cmath>

namespace fs = std::filesystem;

namespace spline {
namespace {
constexpr std::string_view folder_name = "prefabs/";
constexpr std::uint64_t max_prefab = 64u << 20;
std::string plain_name(std::string_view asset) { return std::string(asset.starts_with(folder_name) ? asset.substr(folder_name.size()) : asset); }
Result<PrefabFile> read_prefab(const fs::path& folder, const std::string& name) {
    if (!is_prefab_name(name)) return Error{ErrorCode::invalid_argument, "this is not the name of a prefab.", name, ""};
    auto text = read_file(folder / (name + ".map"), max_prefab);
    if (!text) return Error{ErrorCode::not_found, "the prefab \"" + name + "\" cannot be read.", text.error().text(), "Its copies in the map still work."};
    return parse_prefab(name, std::move(*text));
}
} // namespace

fs::path Editor::prefab_folder() const { return data_folder.empty() ? fs::path() : data_folder / "prefabs"; }

// Looks which files there are, and puts them into the asset list.
void Editor::find_prefab_files() {
    if (data_folder.empty()) return;
    jobs.submit("Look for prefabs", [this, folder = prefab_folder(), list = asset_list, &back = jobs](Job&) {
        auto versions = std::make_shared<std::map<std::string, std::string>>();
        std::error_code ec;
        for (fs::directory_iterator at(folder, ec), end; !ec && at != end; at.increment(ec)) {
            const std::string name = path_to_utf8(at->path().stem());
            if (at->path().extension() != ".map" || !is_prefab_name(name)) continue;
            if (const auto text = read_file(at->path(), max_prefab)) (*versions)[name] = prefab_version(*text);
        }
        auto fresh = std::make_shared<AssetList>();
        fresh->reserve(list->size() + versions->size());
        for (const AssetItem& i : *list) {
            if (i.kind != AssetKind::prefab) fresh->push_back(i);
        }
        for (const auto& [name, version] : *versions) fresh->push_back({std::string(folder_name) + name, name + ".map", AssetKind::prefab});
        back.post_to_main([this, versions, fresh, list] {
            if (asset_list != list) return find_prefab_files(); // the game files came meanwhile
            asset_list = fresh;
            prefab_versions_ = *versions;
            ++assets_version;
            if (on_prefabs) on_prefabs();
            look_for_old_prefabs();
        });
    });
}

void Editor::look_for_old_prefabs() {
    std::size_t old = 0;
    for (const PrefabCopy& c : find_prefabs(document_->content())) {
        const auto it = prefab_versions_.find(c.name);
        old += it != prefab_versions_.end() && it->second != c.version;
    }
    if (old != 0) report(Severity::info, std::to_string(old) + (old == 1 ? " prefab in this map is" : " prefabs in this map are") + " older than the file. Change, Refresh prefabs brings the new version in.");
}

std::optional<PrefabCopy> Editor::selected_prefab() const {
    if (selection_.empty()) return std::nullopt;
    const auto at = document_->locate(selection_.front());
    if (!at.found() || at.entity == 0) return std::nullopt;
    if (!document_->content().entities[at.entity].find("_prefab_id")) return std::nullopt;
    const ObjectId id = document_->content().entities[at.entity].id;
    for (PrefabCopy& c : find_prefabs(document_->content())) {
        if (std::find(c.parts.begin(), c.parts.end(), id) != c.parts.end()) return std::move(c);
    }
    return std::nullopt;
}

void Editor::save_prefab(const std::string& typed) {
    const auto ids = targets("make a prefab of");
    if (ids.empty()) return;
    const std::string name = prefab_name(typed);
    if (name.empty()) return report(Severity::error, "Give the prefab a name first.");
    if (data_folder.empty()) return report(Severity::error, "There is no folder for prefabs.");
    if (prefab_versions_.contains(name)) return report(Severity::error, "There is a prefab called \"" + name + "\" already. Choose another name, or change one of its copies and press Update prefab.");
    // Its middle is the middle of its bottom, on the grid.
    const Aabb box = selection_bounds();
    Transform at;
    at.origin = {box.center().x, box.center().y, box.min.z};
    for (int i = 0; i < 3; ++i) at.origin[i] = std::round(at.origin[i] / settings.grid_size) * settings.grid_size;
    write_prefab(name, std::vector<ObjectId>(ids.begin(), ids.end()), at, true);
}

void Editor::update_prefab() {
    const auto copy = selected_prefab();
    if (!copy) return report(Severity::info, "Select a copy of a prefab first.");
    write_prefab(copy->name, copy->parts, copy->at, false);
}

// The file first. When it is safe, the map follows as one undo step.
void Editor::write_prefab(const std::string& name, std::vector<ObjectId> ids, const Transform& at, bool fresh) {
    auto content = make_prefab(document_->content(), ids, at);
    if (!content) return report(content.error());
    jobs.submit("Save prefab", [this, name, ids = std::move(ids), at, fresh, version = document_version, content = std::make_shared<MapContent>(std::move(*content)), folder = prefab_folder(), &back = jobs](Job&) {
        std::error_code ec;
        fs::create_directories(folder, ec);
        const std::string text = write_map(*content);
        const FileStamp none;
        const Status saved = save_file(folder / (name + ".map"), text, {.backups = 10, .expected = fresh ? &none : nullptr});
        auto file = std::make_shared<Result<PrefabFile>>(saved ? parse_prefab(name, text) : Result<PrefabFile>(saved.error()));
        back.post_to_main([this, ids, at, fresh, version, file, name] {
            if (!*file) return report(file->error());
            find_prefab_files();
            if (on_prefab_saved) on_prefab_saved(name);
            if (version != document_version) return;
            if (!fresh) {
                int count = 0;
                if (edit("Update prefab", [&](MapEdit& e) -> Status {
                        const auto n = update_prefabs(e, **file);
                        if (!n) return n.error();
                        count = *n;
                        return {};
                    })) {
                    select({});
                    report(Severity::info, "Saved the prefab \"" + name + "\" and updated " + std::to_string(count) + (count == 1 ? " copy." : " copies.") + " Undo changes this map only. Older files are in the .spline-backup folder.");
                }
                return;
            }
            std::vector<ObjectId> made;
            if (edit("Make prefab", [&](MapEdit& e) -> Status {
                    if (auto s = e.remove(ids); !s) return s;
                    auto parts = spline::place_prefab(e, **file, at);
                    if (!parts) return parts.error();
                    made = std::move(*parts);
                    return {};
                })) {
                select(std::move(made));
                report(Severity::info, "Made the prefab \"" + name + "\". It is in Assets under Prefabs.");
            }
        });
    });
}

void Editor::place_prefab(const std::string& asset, Vec3 place) {
    jobs.submit("Read prefab", [this, name = plain_name(asset), place, version = document_version, folder = prefab_folder(), &back = jobs](Job&) {
        auto file = std::make_shared<Result<PrefabFile>>(read_prefab(folder, name));
        back.post_to_main([this, file, place, version] {
            if (!*file) return report(file->error());
            if (version != document_version) return;
            std::vector<ObjectId> made;
            if (edit("Place prefab", [&](MapEdit& e) -> Status {
                    auto parts = spline::place_prefab(e, **file, Transform::move(place));
                    if (!parts) return parts.error();
                    made = std::move(*parts);
                    return {};
                })) select(std::move(made));
        });
    });
}

void Editor::refresh_prefabs() {
    std::vector<std::string> names;
    for (const PrefabCopy& c : find_prefabs(document_->content())) names.push_back(c.name);
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    if (names.empty()) return report(Severity::info, "This map has no prefabs.");
    jobs.submit("Read prefabs", [this, names, version = document_version, folder = prefab_folder(), &back = jobs](Job&) {
        auto files = std::make_shared<std::vector<PrefabFile>>();
        auto errors = std::make_shared<std::vector<Error>>();
        for (const std::string& name : names) {
            auto file = read_prefab(folder, name);
            if (file) files->push_back(std::move(*file));
            else errors->push_back(file.error());
        }
        back.post_to_main([this, files, errors, version] {
            for (const Error& e : *errors) report(Severity::warning, e.text());
            if (version != document_version) return;
            int count = 0;
            if (edit("Refresh prefabs", [&](MapEdit& e) -> Status {
                    for (const PrefabFile& f : *files) {
                        const auto copies = find_prefabs(e.document().content());
                        if (std::none_of(copies.begin(), copies.end(), [&](const PrefabCopy& c) { return c.name == f.name && c.version != f.version; })) continue;
                        const auto n = update_prefabs(e, f);
                        if (!n) return n.error();
                        count += *n;
                    }
                    return {};
                })) {
                if (count) select({});
                report(Severity::info, count ? "Refreshed " + std::to_string(count) + (count == 1 ? " prefab." : " prefabs.") : "All prefabs are up to date.");
            }
        });
    });
}

void Editor::unlink_selected_prefab() {
    const auto copy = selected_prefab();
    if (!copy) return report(Severity::info, "Select a copy of a prefab first.");
    edit("Unlink prefab", [&](MapEdit& e) { return unlink_prefab(e, copy->parts); });
}

} // namespace spline
