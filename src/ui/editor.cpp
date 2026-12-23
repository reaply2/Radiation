#include "ui/editor.h"

#include "core/log.h"
#include "core/platform.h"
#include "core/profile.h"
#include "map/check.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <set>

namespace fs = std::filesystem;

namespace spline {
namespace {

std::string file_name(const fs::path& path) { return path_to_utf8(path.filename()); }

std::string model_file(const Vfs& vfs, const std::string& name) {
    const std::string base = name.substr(0, name.rfind('.'));
    // R_RegisterModel in tr_model.c tries .mdc before .md3 whatever the name says.
    for (const char* extension : {".mdc", ".md3"}) {
        if (vfs.contains(base + extension)) return base + extension;
    }
    return vfs.contains(name) ? name : std::string();
}

AssetList list_assets(const Assets& assets) {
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
        } else if (name.starts_with("textures/") && (extension == ".tga" || extension == ".jpg" || extension == ".jpeg" || extension == ".png")) {
            std::string base = name.substr(0, dot);
            if (!textures.insert(base).second) continue;
            std::string file = assets.shaders.image_file(*assets.vfs, base);
            if (!file.empty() && !assets.shaders.find(base)) list.push_back({std::move(base), std::move(file), AssetKind::texture});
        }
    }
    for (const auto& [name, entry] : assets.shaders.entries()) {
        const std::string& file = assets.shaders.files()[entry.file];
        // Only shaders under textures/ can go on a brush, so those are textures too.
        if (name.starts_with("textures/")) list.push_back({name, file, AssetKind::texture});
        list.push_back({name, file, AssetKind::shader});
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

Editor::Editor(JobSystem& job_system, fs::path folder, Settings loaded) : jobs(job_system), data_folder(std::move(folder)), settings(std::move(loaded)) {
    const SettingsFiles files = write_settings(settings);
    last_settings_ = files.settings + files.profiles;
    scene_.sync(document_->content());
}

Editor::~Editor() {
    for (const JobPtr& job : {mount_job_, load_job_, check_job_}) {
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
    jobs.submit("Save settings", [this, folder = data_folder, files = std::move(files), &system = jobs](Job&) {
        // Two saves can overlap, and the newer one must win.
        static std::mutex mutex;
        const std::lock_guard lock(mutex);
        if (const auto saved = save_settings(folder, files); !saved) system.post_to_main([this, error = saved.error()] { report(error); });
    });
}

// ---- Game files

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
    mount_job_ = jobs.submit("Read game files", [this, profile = *profile, &system = jobs](Job& job) {
        job.report(0, "Reading the game files");
        auto fresh = std::make_shared<Assets>();
        fresh->kind = profile.kind;
        auto vfs = Vfs::mount(profile, &job);
        std::shared_ptr<const AssetList> list;
        std::optional<Error> error;
        if (vfs) {
            fresh->vfs = *vfs;
            job.report(0.8f, "Reading the shader scripts");
            fresh->shaders = ShaderIndex::build(*fresh->vfs, profile.kind, &job);
            list = std::make_shared<AssetList>(list_assets(*fresh));
        } else {
            error = vfs.error();
        }
        system.post_to_main([this, fresh, list, error] {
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
            if (first) report(Severity::info, std::to_string(assets->vfs->file_count()) + " game files and " + std::to_string(assets->shaders.size()) + " shaders are ready.");
            // Models may have changed too.
            requested_models_.clear();
            for (const SceneObject& object : scene_.objects()) {
                if (!object.model.empty()) load_model(object.model);
            }
            if (on_assets) on_assets();
            check_soon();
            // Watch every folder that can hold files.
            std::vector<fs::path> folders;
            for (const AssetSource& source : assets->vfs->sources()) {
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
        system.post_to_main([this, name, shared = std::make_shared<const Model>(std::move(*model))] { scene_changed(scene_.set_model(name, shared)); });
    });
}

// ---- The open map

std::string Editor::title() const { return path_.empty() ? "untitled" : file_name(path_); }

void Editor::use_document(std::unique_ptr<MapDocument> document, Scene scene, fs::path path, std::optional<FileStamp> stamp) {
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

void Editor::new_map() {
    parse_problems_.clear();
    Scene scene;
    auto document = std::make_unique<MapDocument>();
    scene.sync(document->content());
    use_document(std::move(document), std::move(scene), {}, std::nullopt);
}

void Editor::open(const fs::path& path) {
    if (load_job_) load_job_->cancel();
    load_job_ = jobs.submit("Open map", [this, path, &system = jobs](Job& job) {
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
        };
        auto ready = std::make_shared<Ready>();
        ready->stamp = loaded->stamp;
        ready->problems = std::move(loaded->parsed.diagnostics);
        ready->document = std::make_unique<MapDocument>(std::move(loaded->parsed.map));
        job.report(0.7f, "Preparing " + file_name(path));
        ready->scene.sync(ready->document->content());
        system.post_to_main([this, id = &job, ready, path] {
            if (load_job_.get() != id) return; // another map was opened meanwhile
            load_job_.reset();
            parse_problems_ = std::move(ready->problems);
            use_document(std::move(ready->document), std::move(ready->scene), path, ready->stamp);
            settings.remember_map(path_to_utf8(path));
            save_settings_soon();
            const MapStats stats = count_objects(document_->content());
            report(Severity::info, "Opened " + title() + ": " + std::to_string(stats.brushes) + " brushes, " + std::to_string(stats.patches) + " patches, " + std::to_string(stats.entities) + " entities.");
        });
    });
}

void Editor::save(fs::path path, bool replace, std::function<void()> then) {
    if (save_job_) return;
    const bool same_file = path.empty() || path == path_;
    if (path.empty()) path = path_;
    if (path.empty()) return;
    const std::optional<FileStamp> expected = same_file && !replace ? stamp_ : std::nullopt;
    save_job_ = jobs.submit("Save map", [this, path, expected, then, map = document_->content(), state = document_->history().state(), version = document_version, &system = jobs](Job& job) {
        job.report(0.1f, "Saving " + file_name(path));
        SaveMapOptions options;
        if (expected) options.file.expected = &*expected;
        const auto saved = save_map_file(path, map, options);
        system.post_to_main([this, path, then, state, version, saved] {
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
            }
            settings.remember_map(path_to_utf8(path));
            save_settings_soon();
            report(Severity::info, "Saved " + file_name(path) + ".");
            if (then) then();
        });
    });
}

bool Editor::edit(const char* label, const std::function<Status(MapEdit&)>& change) {
    MapEdit step(*document_, label);
    if (const auto status = change(step); !status) {
        report(status.error());
        return false;
    }
    step.commit();
    sync();
    return true;
}

void Editor::undo() {
    if (document_->history().undo()) sync();
}

void Editor::redo() {
    if (document_->history().redo()) sync();
}

void Editor::sync() {
    scene_changed(scene_.sync(document_->content()));
    std::vector<ObjectId> kept = selection_;
    std::erase_if(kept, [&](ObjectId id) { return !document_->locate(id).found(); });
    if (kept.size() != selection_.size()) select(std::move(kept));
    else ++selection_version; // the outline follows moved objects
    check_soon();
}

void Editor::scene_changed(const Scene::Changes& changes) {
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
    ++selection_version;
}

bool Editor::selected(ObjectId object) const { return std::find(selection_.begin(), selection_.end(), object) != selection_.end(); }

void Editor::toggle(ObjectId object) {
    if (const auto it = std::find(selection_.begin(), selection_.end(), object); it != selection_.end()) selection_.erase(it);
    else selection_.push_back(object);
    ++selection_version;
}

Aabb Editor::selection_bounds() const {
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
    return box;
}

static void smallest_first(const Scene& scene, std::vector<Hit>& hits) {
    const auto size = [&](const Hit& hit) { return length(scene.objects()[hit.object].bounds.size()); };
    std::stable_sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) { return size(a) < size(b); });
}

std::optional<Hit> Editor::pick(const Ray& ray, bool hidden_tools, bool hidden_entities, bool deeper, bool smallest) {
    std::vector<Hit> hits = scene_.pick(ray);
    std::erase_if(hits, [&](const Hit& hit) {
        const SceneObject& object = scene_.objects()[hit.object];
        if (!object.primitive) return hidden_entities;
        if (!hidden_tools || !assets) return false;
        const Brush* brush = object.primitive->brush();
        const ShaderId shader = brush ? brush->faces[static_cast<std::size_t>(std::max(hit.side, 0))].shader : object.primitive->patch() ? object.primitive->patch()->shader : 0;
        const auto* entry = assets->shaders.find("textures/" + document_->content().shaders.name(shader));
        return entry && entry->def.nodraw && !entry->def.sky && !entry->def.fog;
    });
    // In a flat view everything in the map lies under the mouse, so the
    // smallest thing is the likely one.
    if (smallest) smallest_first(scene_, hits);
    std::vector<ObjectId> ids;
    for (const Hit& hit : hits) ids.push_back(scene_.objects()[hit.object].id);
    const bool same_place = ids == last_picks_;
    last_picks_ = ids;
    if (hits.empty()) return std::nullopt;
    if (deeper && same_place && selection_.size() == 1) {
        const auto it = std::find(ids.begin(), ids.end(), selection_[0]);
        if (it != ids.end()) return hits[static_cast<std::size_t>(it - ids.begin() + 1) % hits.size()];
    }
    return hits.front();
}

// ---- Drops

void Editor::drop_asset(const AssetItem& asset, const Ray& ray, bool flat_view) {
    std::vector<Hit> hits = scene_.pick(ray);
    if (flat_view) smallest_first(scene_, hits);
    if (asset.kind == AssetKind::texture || asset.kind == AssetKind::shader) {
        if (!asset.name.starts_with("textures/")) {
            report(Severity::warning, asset.name + " cannot go on a brush. Only names under textures/ can.");
            return;
        }
        const auto hit = std::find_if(hits.begin(), hits.end(), [&](const Hit& h) { return scene_.objects()[h.object].primitive != nullptr; });
        if (hit == hits.end()) {
            report(Severity::info, "There is no surface under the mouse. Drop the texture on a brush or a patch.");
            return;
        }
        const ObjectId id = scene_.objects()[hit->object].id;
        const std::string name = asset.name.substr(9);
        edit("Set texture", [&](MapEdit& step) -> Status {
            if (selected(id)) return step.set_shader(selection_, name);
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
    ObjectId made = 0;
    // SP_misc_model in g_misc.c, SP_target_speaker in g_target.c
    const bool model = asset.kind == AssetKind::model;
    const bool done = edit(model ? "Add model" : "Add sound", [&](MapEdit& step) -> Status {
        const auto entity = step.add_entity(model ? "misc_model" : "target_speaker");
        if (!entity) return entity.error();
        made = *entity;
        if (auto s = step.set_key(made, "origin", origin); !s) return s;
        return step.set_key(made, model ? "model" : "noise", asset.name);
    });
    if (done) select({made});
}

// ---- Checks

void Editor::check_soon() { check_due_ = true; }

void Editor::update() {
    if (!check_due_ || check_job_ || load_job_) return;
    check_due_ = false;
    check_job_ = jobs.submit("Check map", [this, map = document_->content(), files = assets, version = document_version, parse = parse_problems_, &system = jobs](Job&) {
        struct Found {
            std::vector<Problem> problems;
            std::vector<MissingAsset> missing;
            std::unordered_set<std::string> used;
        };
        auto found = std::make_shared<Found>();
        for (const Diagnostic& d : parse) found->problems.push_back({d.severity, d.message + (d.line ? " (line " + std::to_string(d.line) + ")" : ""), "", d.object});
        for (const Diagnostic& d : check_map(map)) found->problems.push_back({d.severity, d.message, "", d.object});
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
        if (files) found->missing = find_missing_assets(map, *files->vfs, files->shaders);
        system.post_to_main([this, found, version] {
            check_job_.reset();
            if (version != document_version) return;
            problems_ = std::move(found->problems);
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
