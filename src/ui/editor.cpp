#include "ui/editor.h"

#include "core/log.h"
#include "core/platform.h"
#include "core/profile.h"
#include "map/solid.h"
#include "map/fence.h"
#include "map/stairs.h"
#include "ui/audio.h"
#include "vfs/asset_groups.h"
#include "vfs/import.h"
#include "map/check.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <mutex>
#include <set>

namespace fs = std::filesystem;

namespace spline {
namespace {

std::string file_name(const fs::path& path) { return path_to_utf8(path.filename()); }


AssetList list_assets(const Assets& assets, const fs::path& imported) {
    AssetList list;
    std::set<std::string> textures;
    for (const std::string& name : assets.vfs->names()) {
        const std::size_t dot = name.rfind('.');
        if (dot == std::string::npos) continue;
        const std::string_view extension = std::string_view(name).substr(dot);
        if (extension == ".md3" || extension == ".mdc") {
            list.push_back({name, name, AssetKind::model});
        } else if (extension == ".wav" || extension == ".ogg") {
            list.push_back({name, name, AssetKind::sound});
        } else if (extension == ".tga" || extension == ".jpg" || extension == ".jpeg" || extension == ".png") {
            if (!name.starts_with("textures/")) {
                // Lightmaps and letters are of no use on a wall.
                std::string base = std::string(pak_folder) + name.substr(0, dot);
                if (name.starts_with("maps/") || name.starts_with("fonts/") || base.size() > max_texture_name || !textures.insert(base).second) continue;
                std::string file = assets.shaders.image_file(*assets.vfs, base);
                if (!file.empty()) list.push_back({std::move(base), std::move(file), AssetKind::texture});
                continue;
            }
            std::string base = name.substr(0, dot);
            if (!textures.insert(base).second) continue;
            std::string file = assets.shaders.image_file(*assets.vfs, base);
            if (!file.empty() && !assets.shaders.find(base)) list.push_back({std::move(base), std::move(file), AssetKind::texture});
        }
    }
    for (const auto& [name, entry] : assets.shaders.entries()) {
        // These we write ourselves when a map is compiled.
        if (name.starts_with("textures/spline/") || name.starts_with(pak_folder)) continue;
        const std::string& file = assets.shaders.files()[entry.file];
        AssetItem::Picture picture = AssetItem::Picture::found;
        if (assets.shaders.picture(*assets.vfs, name).empty()) picture = entry.def.nodraw || entry.def.sky || entry.def.fog || name.starts_with("textures/common/") ? AssetItem::Picture::tool : AssetItem::Picture::lost;
        // Only shaders under textures/ can go on a brush, so those are textures too.
        if (name.starts_with("textures/")) list.push_back({name, file, AssetKind::texture, picture});
        list.push_back({name, file, AssetKind::shader, picture});
    }
    for (AssetItem& item : list) {
        if (!imported.empty()) {
            const auto places = assets.vfs->find_all(item.file);
            item.imported = !places.empty() && assets.vfs->sources()[places[0].source].path == imported;
        }
        if (item.kind == AssetKind::model) item.group = model_group(item.name);
        else if (item.kind == AssetKind::sound) item.group = sound_group(item.name);
        else {
            const ShaderIndex::Entry* entry = assets.shaders.find(item.name);
            item.group = texture_group(item.name, entry ? &entry->def : nullptr);
        }
    }
    std::sort(list.begin(), list.end(), [](const AssetItem& a, const AssetItem& b) { return a.name != b.name ? a.name < b.name : a.kind < b.kind; });
    return list;
}

} // namespace

std::string to_text(ObjectId id, const MapDocument& document) {
    const auto at = document.locate(id);
    if (!at.found()) return "an object that is gone";
    const Entity& entity = document.content().entities[at.entity];
    if (!at.is_primitive()) return std::string(entity.classname()) + " (entity " + std::to_string(at.entity) + ")";
    const Primitive& p = *entity.primitives[at.primitive];
    return std::string(p.brush() ? "brush " : p.patch() ? "patch " : "block ") + std::to_string(at.primitive) + " in " + std::string(entity.classname());
}

Editor::Editor(JobSystem& job_system, fs::path folder, Settings loaded) : jobs(job_system), data_folder(std::move(folder)), library(data_folder), settings(std::move(loaded)) {
    const SettingsFiles files = write_settings(settings);
    last_settings_ = files.settings + files.profiles;
    document_ = empty_document();
    scene_.sync(document_->content());
    if (data_folder.empty()) return;
    jobs.submit("Look for unsaved maps", [this, folder = data_folder / "autosave", &system = jobs](Job&) {
        std::vector<Recovered> found;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(folder, ec)) {
            if (entry.path().extension() != ".map") continue;
            const std::string id = path_to_utf8(entry.path().stem());
            std::uint32_t owner = 0;
            if (std::from_chars(id.data(), id.data() + id.size(), owner).ec != std::errc() || process_runs(owner)) continue;
            Recovered item{entry.path(), {}};
            fs::path note = entry.path();
            if (const auto text = read_file(note.replace_extension(".json"), 1 << 20)) {
                const auto json = nlohmann::json::parse(*text, nullptr, false);
                if (json.is_object() && json.contains("original") && json["original"].is_string()) item.original = path_from_utf8(json["original"].get<std::string>());
            }
            found.push_back(std::move(item));
        }
        if (!found.empty()) system.post_to_main([this, found] { recovered = found; });
    });
}

Editor::~Editor() {
    // Whoever closes the editor was asked about unsaved work before.
    if (autosave_job_) autosave_job_->wait();
    autosave_job_.reset();
    remove_autosave();
    script.watch({});
    bots.cancel_generate();
    for (const JobPtr& job : {mount_job_, sets_job_, load_job_, check_job_}) {
        if (job) job->cancel();
    }
}

void Editor::report(Severity severity, std::string text) {
    log::write(severity == Severity::error ? log::Level::error : severity == Severity::warning ? log::Level::warning : log::Level::info, "editor", text);
    notes_.push_back({severity, std::move(text)});
    if (notes_.size() > 500) notes_.erase(notes_.begin(), notes_.begin() + 100);
    ++notes_version;
}

void Editor::save_settings_soon() {
    if (data_folder.empty()) return;
    SettingsFiles files = write_settings(settings);
    std::string all = files.settings + files.profiles;
    if (all == last_settings_) return;
    last_settings_ = std::move(all);
    settings_job_ = jobs.submit("Save settings", [this, folder = data_folder, files = std::move(files), &system = jobs](Job&) {
        // Two saves can overlap, and the newer one must win.
        static std::mutex mutex;
        const std::lock_guard lock(mutex);
        if (const auto saved = save_settings(folder, files); !saved) system.post_to_main([this, error = saved.error()] { report(error); });
    });
}

void Editor::save_settings_now() {
    if (data_folder.empty()) return;
    if (settings_job_) settings_job_->wait();
    const SettingsFiles files = write_settings(settings);
    if (const auto saved = save_settings(data_folder, files); !saved) report(saved.error());
    last_settings_ = files.settings + files.profiles;
}

// ---- Game files

GameProfile Editor::with_imported(GameProfile profile) const {
    profile.imported = imported_folder();
    return profile;
}

void Editor::import_assets(std::vector<fs::path> files) {
    if (files.empty()) return;
    if (library.empty()) return report(Severity::error, "There is no folder where imported assets could be kept.");
    if (import_job_) return report(Severity::warning, "An import is still running. Drop the files again when it has finished.");
    import_job_ = jobs.submit("Import assets", [this, files = std::move(files), folder = imported_folder(), known = assets, &back = jobs](Job& job) {
        const ImportOptions options{folder, known ? known->vfs.get() : nullptr, known ? &known->shaders : nullptr, to_game_wav};
        auto made = std::make_shared<ImportReport>(import_files(files, options, &job));
        back.post_to_main([this, made] {
            import_job_.reset();
            for (const Error& e : made->problems) report(e);
            for (const std::string& n : made->notes) report(Severity::warning, n);
            if (made->added.empty()) return;
            const std::size_t count = made->added.size();
            report(Severity::info, "Imported " + (count == 1 ? made->added[0].name : std::to_string(count) + " assets") + ". " + (settings.active() ? "See Assets, Imported Assets." : "Choose your game folder to use them: File, Game folders."));
            if (on_imported) on_imported(made->added[0].name);
            mount();
        });
    });
}

void Editor::remove_imported_asset(const std::string& file, const std::string& name) {
    if (import_job_) return;
    const bool in_map = used && used->contains(name);
    import_job_ = jobs.submit("Remove asset", [this, file, name, in_map, folder = imported_folder(), aside = library / "removed", &back = jobs](Job&) {
        const Status done = remove_imported(folder, file, aside);
        back.post_to_main([this, done, name, in_map, aside] {
            import_job_.reset();
            if (!done) return report(done.error());
            report(in_map ? Severity::warning : Severity::info, "Removed " + name + " from Imported Assets." + (in_map ? " The open map still uses it." : "") + " Its files are now in " + path_to_utf8(aside) + ".");
            mount();
        });
    });
}

void Editor::mount() {
    if (mount_job_) {
        mount_again_ = true;
        return;
    }
    const GameProfile* profile = settings.active();
    if (!profile) return;
    if (const auto status = check_game_folder(*profile); !status) {
        report(status.error());
        return;
    }
    mount_job_ = jobs.submit("Read game files", [this, profile = with_imported(*profile), &system = jobs](Job& job) {
        job.report(0, "Reading the game files");
        auto fresh = std::make_shared<Assets>();
        fresh->kind = profile.kind;
        auto vfs = Vfs::mount(profile, &job);
        std::shared_ptr<const AssetList> list;
        std::optional<Error> error;
        std::string without; // archives that every install should have
        for (const StandardPak& pak : find_standard_paks(profile)) if (pak.path.empty()) without += (without.empty() ? "" : " and ") + pak.name;
        if (vfs) {
            fresh->vfs = *vfs;
            job.report(0.8f, "Reading the shader scripts");
            fresh->shaders = ShaderIndex::build(*fresh->vfs, profile.kind, &job);
            list = std::make_shared<AssetList>(list_assets(*fresh, profile.imported));
        } else {
            error = vfs.error();
        }
        system.post_to_main([this, fresh, list, error, without] {
            mount_job_.reset();
            if (error) {
                report(*error);
                return;
            }
            const bool first = !assets;
            assets = fresh;
            asset_list = list;
            ++assets_version;
            for (const Error& e : assets->vfs->problems()) report(Severity::warning, e.text());
            for (const Error& e : assets->shaders.problems()) report(Severity::warning, e.text());
            if (first) report(Severity::info, std::to_string(assets->vfs->file_count()) + " game files and " + std::to_string(assets->shaders.size()) + " shaders are ready." + (without.empty() ? "" : " etmain has no " + without + ". See File, Game folders."));
            // Models may have changed too.
            requested_models_.clear();
            for (const SceneObject& object : scene_.objects()) {
                if (!object.model.empty()) load_model(object.model);
            }
            find_prefab_files();
            if (on_assets) on_assets();
            script.check_soon();
            bots.map_changed(); // water and ladders come from the shaders
            if (sets_job_) sets_job_->cancel();
            sets_job_ = this->jobs.submit("Read the maps of the game", [this, files = assets, cache = data_folder.empty() ? fs::path() : data_folder / "maps.json", &back = this->jobs](Job& own) {
                own.report(0, "Looking which map uses what");
                auto sets = std::make_shared<std::vector<MapSet>>(find_map_sets(*files->vfs, files->shaders, cache, &own));
                back.post_to_main([this, files, sets] {
                    if (files != assets) return;
                    sets_job_.reset();
                    map_sets = sets;
                });
            });
            check_soon();
            // Watch every folder that can hold files.
            std::vector<fs::path> folders;
            for (const AssetSource& source : assets->vfs->sources()) {
                if (source.path.is_relative()) continue; // our own plants, see Vfs::add_plants
                const fs::path folder = source.type == AssetSource::Type::pk3 ? source.path.parent_path() : source.path;
                if (std::find(folders.begin(), folders.end(), folder) == folders.end()) folders.push_back(folder);
            }
            if (folders != watched_) {
                watched_ = folders;
                watcher_ = std::make_unique<FolderWatcher>(folders, [this, &main = jobs] { main.post_to_main([this] { mount(); }); });
            }
            if (mount_again_) {
                mount_again_ = false;
                mount();
            }
        });
    });
}

void Editor::load_model(const std::string& name) {
    if (!assets || !requested_models_.insert(name).second) return;
    jobs.submit("Load model", [this, name, files = assets, &system = jobs](Job&) {
        if (name == "editor/mg42") {
            // Its tripod and its barrel are two things in the game, 24 below and above the origin.
            Model whole;
            for (const auto& [part, up] : {std::pair("models/mapobjects/weapons/mg42b.md3", -24.0f), std::pair("models/multiplayer/mg42/mg42.md3", 24.0f)}) {
                const std::string found = model_file(*files->vfs, part);
                const auto bytes = found.empty() ? Result<std::string>(Error{}) : files->vfs->read(found);
                auto model = bytes ? parse_model(*bytes) : Result<Model>(bytes.error());
                if (!model) return; // then it is a box
                dress_model(*files->vfs, found, *model);
                for (Model::Surface& s : model->surfaces) {
                    for (Model::Vertex& v : s.vertices) v.position[2] += up;
                    whole.surfaces.push_back(std::move(s));
                }
                whole.bounds.add(model->bounds.min + Vec3{0, 0, up}), whole.bounds.add(model->bounds.max + Vec3{0, 0, up});
            }
            system.post_to_main([this, name, shared = std::make_shared<const Model>(std::move(whole))] { scene_changed(scene_.set_model(name, shared)); });
            return;
        }
        const std::string file = model_file(*files->vfs, name);
        if (file.empty()) return; // the list of missing files tells about it
        const auto bytes = files->vfs->read(file);
        auto model = bytes ? parse_model(*bytes) : Result<Model>(bytes.error());
        if (!model) {
            Error error = model.error();
            if (error.where.empty()) error.where = file;
            system.post_to_main([this, error] { report(Severity::warning, error.text()); });
            return;
        }
        dress_model(*files->vfs, file, *model);
        system.post_to_main([this, name, shared = std::make_shared<const Model>(std::move(*model))] { scene_changed(scene_.set_model(name, shared)); });
    });
}

// ---- The open map

std::string Editor::title() const { return !path_.empty() ? file_name(path_) : practicing() ? "Practice map" : "untitled"; }

void Editor::use_document(std::unique_ptr<MapDocument> document, Scene scene, fs::path path, std::optional<FileStamp> stamp) {
    live_.reset();
    remove_autosave();
    faces_.clear();
    hidden_ = {};
    locked_.clear();
    locked_layers_.clear();
    selection_sets.clear();
    active_layer = 0;
    autosaved_state_ = document->history().state();
    document_ = std::move(document);
    scene_ = std::move(scene);
    path_ = std::move(path);
    stamp_ = stamp;
    requested_models_.clear();
    selection_.clear();
    last_picks_.clear();
    ++selection_version;
    ++document_version;
    Scene::Changes all;
    for (std::uint32_t i = 0; i < scene_.objects().size(); ++i) {
        if (scene_.objects()[i].id != 0) all.updated.push_back(i);
    }
    scene_changed(all);
    check_soon();
}

FaceFormat Editor::new_format() const { return settings.map_format == "valve220" ? FaceFormat::valve220 : FaceFormat::quake; }

std::unique_ptr<MapDocument> Editor::empty_document() const {
    MapContent empty = MapDocument().content();
    empty.brush_format = new_format();
    return std::make_unique<MapDocument>(std::move(empty));
}

void Editor::new_map() {
    parse_problems_.clear();
    Scene scene;
    set_sizes(scene);
    auto document = empty_document();
    scene.sync(document->content());
    use_document(std::move(document), std::move(scene), {}, std::nullopt);
    script.clear();
    bots.use({});
    script.watch({});
}

bool Editor::open_practice() {
    if (practicing() && path_.empty() && document_->history().state() == practice_state_) {
        script.clear();
        return true;
    }
    new_map();
    // The usual textures, whatever was chosen for the own map last.
    const Settings usual;
    std::string things = "egypt_walls_sd/roughbrick01";
    if (assets && assets->shaders.picture(*assets->vfs, "textures/" + things).empty()) things = solid_texture();
    if (!edit("Practice map", [&](MapEdit& e) { return add_practice_map(*document_, e, *catalogue, {usual.texture, usual.floor_texture, usual.ceiling_texture}, things); })) return false;
    practice_version_ = document_version;
    practice_state_ = document_->history().state();
    return true;
}

void Editor::open(const fs::path& path) { open_file(path, std::nullopt); }

void Editor::open_file(const fs::path& path, std::optional<Recovered> copy) {
    if (load_job_) load_job_->cancel();
    load_job_ = jobs.submit("Open map", [this, path, copy, format = new_format(), scripts = script.catalogue, kind = game(), &system = jobs](Job& job) {
        job.report(0.1f, "Opening " + file_name(path));
        auto loaded = load_map_file(path);
        if (!loaded) {
            system.post_to_main([this, id = &job, error = loaded.error()] {
                if (load_job_.get() == id) load_job_.reset();
                report(error);
            });
            return;
        }
        struct Ready {
            std::unique_ptr<MapDocument> document;
            Scene scene;
            FileStamp stamp;
            std::vector<Diagnostic> problems;
            OpenedScript script;
            OpenedBots bots, bots_beside;
            std::optional<Error> no_script;
            std::optional<std::string> typed;
        };
        auto ready = std::make_shared<Ready>();
        ready->stamp = loaded->stamp;
        ready->problems = std::move(loaded->parsed.diagnostics);
        // A file without brushes does not say its format.
        if (count_objects(loaded->parsed.map).brushes == 0) loaded->parsed.map.brush_format = format;
        ready->document = std::make_unique<MapDocument>(std::move(loaded->parsed.map));
        if (auto opened = open_script(script_file_of(path), *scripts, kind)) ready->script = std::move(*opened);
        else ready->no_script = opened.error();
        ready->bots = open_bots(path);
        if (copy) if (auto typed = read_file(typed_file_of(path), max_script_size)) ready->typed = std::move(*typed);
        if (copy && !copy->original.empty()) {
            // It will be saved over the file beside the map, and not over the copy.
            if (const auto stamp = stamp_file(script_file_of(copy->original), max_script_size)) ready->script.stamp = *stamp;
            ready->bots_beside = open_bots(copy->original);
        }
        job.report(0.7f, "Preparing " + file_name(path));
        set_sizes(ready->scene);
        ready->scene.sync(ready->document->content());
        system.post_to_main([this, id = &job, ready, path, copy] {
            if (load_job_.get() != id) return; // another map was opened meanwhile
            load_job_.reset();
            parse_problems_ = std::move(ready->problems);
            if (copy) {
                // The file on disk is older, so this counts as changed until it is saved.
                ready->document->history().mark_saved(UINT64_MAX);
                use_document(std::move(ready->document), std::move(ready->scene), copy->original, std::nullopt);
                script.use(std::move(ready->script));
                script.document().history().mark_saved(UINT64_MAX);
                if (ready->typed) script.text.restore(std::move(*ready->typed));
                bots.use(std::move(ready->bots));
                bots.saved(std::move(ready->bots_beside), 0);
                bots.document().history().mark_saved(UINT64_MAX);
                script.watch(copy->original);
                replaced_copies_.push_back(copy->file);
                autosave();
                report(Severity::info, "Opened the copy of " + title() + ". Save it to keep it.");
                return;
            }
            use_document(std::move(ready->document), std::move(ready->scene), path, ready->stamp);
            look_for_old_prefabs();
            script.use(std::move(ready->script));
            script.watch(path);
            bots.use(std::move(ready->bots));
            if (ready->no_script) {
                // Then nothing may be written over it either.
                report(*ready->no_script);
                script.saved({true, 0, 0}, script.document().history().state());
            }
            settings.remember_map(path_to_utf8(path));
            save_settings_soon();
            const MapStats stats = count_objects(document_->content());
            report(Severity::info, "Opened " + title() + ": " + std::to_string(stats.brushes) + " brushes, " + std::to_string(stats.patches) + " patches, " + std::to_string(stats.entities) + " entities.");
        });
    });
}

void Editor::save(fs::path path, bool replace, std::function<void()> then) {
    if (save_job_) return;
    // What was typed a moment ago belongs to it.
    if (script.text.settle([this, path, replace, then] { save(path, replace, then); })) return;
    cancel_live();
    const bool same_file = path.empty() || path == path_;
    if (path.empty()) path = path_;
    if (path.empty()) return;
    const std::optional<FileStamp> expected = same_file && !replace ? stamp_ : std::nullopt;
    // With another name the script for bots goes along, but no file there is ours.
    OpenedBots fresh;
    fresh.script = bots.opened().script;
    save_job_ = jobs.submit("Save map", [this, path, expected, then, map = document_->content(), state = document_->history().state(), version = document_version, graph = script.graph(), write_script = script.modified() || !same_file, script_state = script.document().history().state(),
                                         script_stamp = same_file ? script.stamp() : std::nullopt, scripts = script.catalogue, kind = game(), bot_data = bots.data(), bots_from = same_file ? bots.opened() : fresh, write_bots = bots.modified() || !same_file, bot_state = bots.document().history().state(), replace_bots = bots.overwrite, &system = jobs](Job& job) {
        job.report(0.1f, "Saving " + file_name(path));
        SaveMapOptions options;
        if (expected) options.file.expected = &*expected;
        const auto saved = save_map_file(path, map, options);
        std::optional<Result<FileStamp>> script_saved;
        if (saved && write_script) {
            SaveScriptOptions how;
            if (script_stamp) how.expected = &*script_stamp;
            const bool nothing = graph.nodes.empty() && graph.blocks.empty() && graph.tail.empty() && graph.variables.empty() && graph.functions.empty();
            // A map without a script must not empty one that lies there.
            if (!nothing || script_stamp) script_saved = save_script(script_file_of(path), graph, compile_graph(graph, *scripts, kind), how);
        }
        std::optional<Result<OpenedBots>> bots_saved;
        if (saved && write_bots && (!bot_data.empty() || bots_from.way.exists || bots_from.goals.exists)) bots_saved = save_bots(path, bot_data, bots_from, {.replace = replace_bots});
        system.post_to_main([this, path, then, state, version, saved, script_saved, script_state, bots_saved, bot_state] {
            save_job_.reset();
            if (!saved) {
                if (saved.error().code == ErrorCode::conflict && on_conflict) on_conflict(path, then);
                else report(saved.error());
                return;
            }
            if (version == document_version) {
                path_ = path;
                stamp_ = *saved;
                document_->history().mark_saved(state);
                if (script_saved && *script_saved) script.saved(**script_saved, script_state);
                else if (!script_saved) script.document().history().mark_saved(script_state);
                if (bots_saved && *bots_saved) bots.saved(**bots_saved, bot_state);
                else if (!bots_saved) bots.document().history().mark_saved(bot_state);
                else bots.conflict = bots_saved->error().code == ErrorCode::conflict;
                script.watch(path);
                if (!modified()) remove_autosave();
            }
            settings.remember_map(path_to_utf8(path));
            save_settings_soon();
            if (script_saved && !*script_saved) {
                Error error = script_saved->error();
                if (error.code == ErrorCode::conflict) error = {error.code, "the map is saved, but its script was changed by another program.", path_to_utf8(script_file_of(path)), "Choose in the Script window what to do with it, and save again."};
                report(error);
                return;
            }
            if (bots_saved && !*bots_saved) {
                Error error = bots_saved->error();
                if (error.code == ErrorCode::conflict) error = {error.code, "the map is saved, but its bot files were changed by another program.", error.where, "Choose in the Bots window what to do with them, and save again."};
                report(error);
                return;
            }
            if (script.text.unfinished()) {
                // Nothing else happens now, or this text would be gone.
                report(Severity::error, "Saved " + file_name(path) + ", but not the last change of the script text. " + script.text.why() + " Correct it in the Script window, and save again.");
                return;
            }
            report(Severity::info, "Saved " + file_name(path) + ".");
            if (then) then();
        });
    });
}

void Editor::saved_outside(const fs::path& path, const FileStamp& stamp, std::uint64_t state) {
    path_ = path;
    stamp_ = stamp;
    document_->history().mark_saved(state);
    script.watch(path);
    if (!modified()) remove_autosave();
    settings.remember_map(path_to_utf8(path));
    save_settings_soon();
    report(Severity::info, "Saved " + file_name(path) + ".");
}

bool Editor::edit(const char* label, const std::function<Status(MapEdit&)>& change) {
    cancel_live();
    MapEdit step(*document_, label);
    if (const auto status = change(step); !status) {
        report(status.error());
        return false;
    }
    step.commit();
    sync();
    return true;
}

bool Editor::live(const char* label, const std::function<Status(MapEdit&)>& change) {
    live_.reset(); // takes the last one back
    live_ = std::make_unique<MapEdit>(*document_, label);
    live_error_.clear();
    if (const auto status = change(*live_); !status) {
        live_error_ = status.error().message;
        live_.reset();
        live_ = std::make_unique<MapEdit>(*document_, label);
    }
    show_changes();
    return live_error_.empty();
}

bool Editor::finish_live() {
    if (!live_) return false;
    const bool changed = live_->changed();
    if (changed) live_->commit();
    live_.reset();
    if (changed) sync();
    return changed;
}

void Editor::cancel_live() {
    if (!live_) return;
    live_.reset();
    show_changes();
}

void Editor::go_to_step(std::size_t position) {
    cancel_live();
    UndoStack& history = document_->history();
    while (history.position() > position && history.undo()) {}
    while (history.position() < position && history.redo()) {}
    sync();
}

// Steps of both have a name that no other step has, see add_objective.
bool Editor::joined(bool redo) const {
    const UndoStack &map = document_->history(), &nodes = script.document().history();
    if (redo ? !map.can_redo() || !nodes.can_redo() : !map.can_undo() || !nodes.can_undo()) return false;
    const std::string& name = map.label(map.position() - (redo ? 0 : 1));
    return name.starts_with(objective_step) && name == nodes.label(nodes.position() - (redo ? 0 : 1));
}

void Editor::undo() {
    cancel_live();
    const bool both = joined(false);
    if (document_->history().undo()) sync();
    if (both) script.undo();
}

void Editor::redo() {
    cancel_live();
    const bool both = joined(true);
    if (document_->history().redo()) sync();
    if (both) script.redo();
}

void Editor::undo_script() {
    joined(false) ? undo() : script.undo();
}

void Editor::redo_script() {
    joined(true) ? redo() : script.redo();
}

void Editor::sync() {
    changed_at_ = std::chrono::steady_clock::now();
    show_changes();
    std::erase_if(faces_, [&](const FaceRef& f) {
        const auto at = document_->locate(f.brush);
        if (!at.found() || !at.is_primitive()) return true;
        const Brush* brush = document_->content().entities[at.entity].primitives[at.primitive]->brush();
        return !brush || static_cast<std::size_t>(f.side) >= brush->faces.size();
    });
    std::vector<ObjectId> kept = selection_;
    std::erase_if(kept, [&](ObjectId id) { return !document_->locate(id).found(); });
    if (kept.size() != selection_.size()) {
        selection_ = std::move(kept);
        ++selection_version;
    }
    check_soon();
}

void Editor::scene_changed(const Scene::Changes& changes) {
    ++scene_version_;
    // Loading a model reports a change of its own later, so keep these first.
    const Scene::Changes copy = changes;
    if (on_scene) on_scene(copy);
    for (const std::uint32_t i : copy.updated) {
        if (!scene_.objects()[i].model.empty()) load_model(scene_.objects()[i].model);
    }
}

// ---- Selection

void Editor::select(std::vector<ObjectId> objects) {
    selection_ = std::move(objects);
    faces_.clear();
    ++selection_version;
}

bool Editor::selected(ObjectId object) const {
    if (selected_version_ != selection_version) {
        selected_version_ = selection_version;
        selected_ = {selection_.begin(), selection_.end()};
    }
    return selected_.contains(object);
}

void Editor::toggle(ObjectId object) {
    const std::vector<ObjectId> all = with_parts(document_->content(), object);
    const bool had = selected(object);
    std::erase_if(selection_, [&](ObjectId id) { return std::find(all.begin(), all.end(), id) != all.end(); });
    if (!had) selection_.insert(selection_.end(), all.begin(), all.end());
    faces_.clear();
    ++selection_version;
}

Aabb Editor::selection_bounds() const {
    if (box_selection_ == selection_version && box_scene_ == scene_version_) return selected_box_;
    Aabb box;
    for (const ObjectId id : selection_) {
        if (const auto slot = scene_.find(id)) {
            box.add(scene_.objects()[*slot].bounds);
        } else if (const auto at = document_->locate(id); at.found() && !at.is_primitive()) {
            for (const PrimitivePtr& p : document_->content().entities[at.entity].primitives) {
                if (const auto part = scene_.find(p->id)) box.add(scene_.objects()[*part].bounds);
            }
        }
    }
    selected_box_ = box;
    box_selection_ = selection_version;
    box_scene_ = scene_version_;
    return box;
}

static void smallest_first(const Scene& scene, std::vector<Hit>& hits) {
    const auto size = [&](const Hit& hit) { return length(scene.objects()[hit.object].bounds.size()); };
    std::stable_sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) { return size(a) < size(b); });
}

std::vector<Hit> Editor::visible_hits(const Ray& ray) const {
    std::vector<Hit> hits = scene_.pick(ray);
    std::erase_if(hits, [&](const Hit& hit) {
        const SceneObject& object = scene_.objects()[hit.object];
        if (locked(object)) return true;
        if (!object.primitive) return !settings.entities;
        const Brush* brush = object.primitive->brush();
        const ShaderId shader = brush ? brush->faces[static_cast<std::size_t>(std::max(hit.side, 0))].shader : object.primitive->patch() ? object.primitive->patch()->shader : 0;
        const std::string& name = document_->content().shaders.name(shader);
        // One sees through the hidden side of a wall, so a click goes through it too.
        if (settings.look_inside && brush && is_hidden_surface(name)) {
            const auto& names = document_->content().shaders;
            return std::any_of(brush->faces.begin(), brush->faces.end(), [&](const Face& f) { return !is_hidden_surface(names.name(f.shader)); });
        }
        if (settings.tool_surfaces || !assets) return false;
        const auto* entry = assets->shaders.find("textures/" + name);
        return entry && entry->def.nodraw && !entry->def.sky && !entry->def.fog;
    });
    return hits;
}

std::optional<ObjectId> Editor::pick(const Ray& ray, bool deeper, bool smallest) {
    std::vector<Hit> hits = visible_hits(ray);
    // In a flat view everything in the map lies under the mouse, so the
    // smallest thing is the likely one.
    if (smallest) smallest_first(scene_, hits);
    std::vector<ObjectId> ids;
    const auto add = [&](ObjectId id) {
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    };
    for (const Hit& hit : hits) {
        const ObjectId id = scene_.objects()[hit.object].id;
        const ObjectId all = whole(id);
        add(all);
        // Stairs that make their own steps stay one thing. A single step that is pulled larger would only spoil them.
        if (all != id) {
            const auto stairs = find_stairs(*document_, std::span(&all, 1));
            if (!stairs.empty() && stairs[0].marked && stairs[0].as_made && stairs[0].stairs.fit) continue;
            const auto fences = find_fences(*document_, std::span(&all, 1));
            if (!fences.empty() && fences[0].as_made && fences[0].fence.fit) continue;
        }
        add(id);
    }
    const bool same_place = ids == last_picks_;
    last_picks_ = ids;
    if (ids.empty()) return std::nullopt;
    if (deeper && same_place && selection_.size() == 1) {
        const auto it = std::find(ids.begin(), ids.end(), selection_[0]);
        if (it != ids.end()) return ids[static_cast<std::size_t>(it - ids.begin() + 1) % ids.size()];
    }
    return ids.front();
}

std::string Editor::brush_name(const std::string& asset) const {
    if (asset.starts_with("textures/")) return asset.substr(9);
    std::string name = std::string(pak_folder) + asset;
    if (!assets || name.size() > max_texture_name || assets->shaders.picture(*assets->vfs, asset).empty()) return {};
    return name.substr(9);
}

// ---- Drops

void Editor::drop_asset(const AssetItem& asset, const Ray& ray, bool flat_view) {
    std::vector<Hit> hits = visible_hits(ray);
    if (flat_view) smallest_first(scene_, hits);
    if (asset.kind == AssetKind::texture || asset.kind == AssetKind::shader) {
        const std::string name = brush_name(asset.name);
        if (name.empty()) {
            report(Severity::warning, asset.name + " cannot go on a brush. It has no picture, or its name is too long for the game.");
            return;
        }
        const auto hit = std::find_if(hits.begin(), hits.end(), [&](const Hit& h) { return scene_.objects()[h.object].primitive != nullptr; });
        if (hit == hits.end()) {
            report(Severity::info, "There is no surface under the mouse. Drop the texture on a brush or a patch.");
            return;
        }
        const ObjectId id = scene_.objects()[hit->object].id;
        edit("Set texture", [&](MapEdit& step) -> Status {
            if (selected(id) || selected(whole(id))) return step.set_shader(selection_, name);
            return hit->side >= 0 ? step.set_face_shader(id, static_cast<std::size_t>(hit->side), name) : step.set_shader(std::span(&id, 1), name);
        });
        return;
    }
    Vec3 place = ray.origin + ray.direction * (hits.empty() ? 256 : std::max(hits.front().distance - (asset.kind == AssetKind::sound ? 8 : 0), 0.0));
    if (flat_view) {
        // The view says nothing about the depth, so take that of the selection.
        const Aabb box = selection_bounds();
        const Vec3 middle = box.empty() ? Vec3{} : box.center();
        for (int i = 0; i < 3; ++i) place[i] = std::abs(ray.direction[i]) > 0.5 ? middle[i] : ray.origin[i];
    }
    const double step_size = settings.grid_size;
    for (int i = 0; i < 3; ++i) place[i] = std::round(place[i] / step_size) * step_size;
    char origin[96];
    std::snprintf(origin, sizeof origin, "%.10g %.10g %.10g", place.x + 0.0, place.y + 0.0, place.z + 0.0);
    if (asset.kind == AssetKind::prefab) return place_prefab(asset.name, place);
    ObjectId made = 0;
    // SP_misc_model in g_misc.c, SP_target_speaker in g_target.c
    const bool model = asset.kind == AssetKind::model;
    const bool done = edit(model ? "Add model" : "Add sound", [&](MapEdit& step) -> Status {
        const auto entity = step.add_entity(model ? "misc_model" : "target_speaker");
        if (!entity) return entity.error();
        made = *entity;
        if (auto s = step.set_key(made, "origin", origin); !s) return s;
        if (model) {
            if (auto s = step.set_key(made, model_solid_key, "shape"); !s) return s;
        }
        return step.set_key(made, model ? "model" : "noise", asset.name);
    });
    if (done) select({made});
}

// ---- Checks

void Editor::check_soon() {
    // After a short pause, so that it does not compete with a row of edits.
    check_due_ = true;
    check_at_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
}

double Editor::seconds_to_update() const {
    double copy = live_ ? -1 : seconds_to_autosave();
    if (const double s = script.seconds_to_update(); s >= 0) copy = copy < 0 ? s : std::min(copy, s);
    if (const double s = bots.seconds_to_update(); s >= 0) copy = copy < 0 ? s : std::min(copy, s);
    if (!check_due_ || check_job_ || load_job_ || live_) return copy;
    const double check = std::max(std::chrono::duration<double>(check_at_ - std::chrono::steady_clock::now()).count(), 0.0);
    return copy < 0 ? check : std::min(copy, check);
}

void Editor::update() {
    script.update();
    bots.update();
    if (!live_ && seconds_to_autosave() == 0) autosave();
    if (!check_due_ || check_job_ || load_job_ || live_ || std::chrono::steady_clock::now() < check_at_) return;
    check_due_ = false;
    script.check_soon(); // it talks about things in the map
    bots.map_changed();
    check_job_ = jobs.submit("Check map", [this, map = document_->content(), files = assets, version = document_version, parse = parse_problems_, classes = catalogue, kind = game(), load = load_of(script.checked().compiled.script), &system = jobs](Job&) {
        struct Found {
            std::vector<Problem> problems;
            std::vector<MissingAsset> missing;
            std::unordered_set<std::string> used;
        };
        auto found = std::make_shared<Found>();
        for (const Diagnostic& d : parse) found->problems.push_back({d.severity, d.message + (d.line ? " (line " + std::to_string(d.line) + ")" : ""), "", d.object, Fix::none});
        for (const MapProblem& p : check_map(map, load, classes.get(), kind)) found->problems.push_back({p.severity, p.message, "", p.object, p.fix});
        std::vector<bool> on_surface(map.shaders.size());
        for (const Entity& entity : map.entities) {
            for (const PrimitivePtr& p : entity.primitives) {
                if (p->patch()) on_surface[p->patch()->shader] = true;
                if (!p->brush()) continue;
                for (const Face& face : p->brush()->faces) on_surface[face.shader] = true;
            }
            for (const char* key : {"model", "model2", "noise"}) {
                if (const std::string* name = entity.find(key)) found->used.insert(normalize_asset_name(*name));
            }
        }
        for (ShaderId id = 0; id < map.shaders.size(); ++id) {
            if (on_surface[id]) found->used.insert(normalize_asset_name("textures/" + map.shaders.name(id)));
        }
        if (files) {
            for (const MapProblem& p : find_unseen(map, files->shaders)) found->problems.push_back({p.severity, p.message, "", p.object, p.fix});
            for (const MapProblem& p : find_heavy_shaders(map, files->shaders)) found->problems.push_back({p.severity, p.message, "", p.object, p.fix});
        }
        if (files) found->missing = find_missing_assets(map, *files->vfs, files->shaders);
        system.post_to_main([this, found, version] {
            check_job_.reset();
            if (version != document_version) return;
            problems_ = std::move(found->problems);
            // These two surprise people only in the game, so they are told at once.
            const auto unseen = std::find_if(problems_.begin(), problems_.end(), [](const Problem& p) { return p.fix == Fix::make_visible || p.fix == Fix::free_ground; });
            if (unseen == problems_.end()) told_unseen_ = 0;
            else if (told_unseen_ != unseen->object) told_unseen_ = unseen->object, report(Severity::warning, unseen->text + " Press Fix in the Problems window.");
            missing_ = std::move(found->missing);
            used = std::make_shared<std::unordered_set<std::string>>(std::move(found->used));
        });
    });
}

std::string Editor::activity() const {
    for (const JobPtr& job : {save_job_, load_job_, mount_job_}) {
        if (job) return job->message().empty() ? job->name() : job->message();
    }
    return {};
}

} // namespace spline
