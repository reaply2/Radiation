#include "ui/script_session.h"

#include "core/platform.h"
#include "ui/editor.h"

namespace fs = std::filesystem;

namespace spline {

bool ScriptSession::edit(const char* label, const std::function<Status(Graph&)>& change) {
    const Status status = document_.edit(label, change);
    if (!status) editor_.report(status.error());
    changed();
    return static_cast<bool>(status);
}

void ScriptSession::undo() {
    document_.undo();
    changed();
}

void ScriptSession::redo() {
    document_.redo();
    changed();
}

void ScriptSession::changed() {
    ++version;
    editor_.script_changed();
    check_soon();
}

void ScriptSession::check_soon() {
    if (due_) return; // the first of a row of edits counts, so that a long drag still shows something
    due_ = true;
    at_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(60);
}

double ScriptSession::seconds_to_update() const {
    const double other = text.seconds_to_update();
    if (!due_ || job_) return other;
    const double own = std::max(std::chrono::duration<double>(at_ - std::chrono::steady_clock::now()).count(), 0.0);
    return other < 0 ? own : std::min(own, other);
}

ScriptCheck ScriptSession::check_with(const MapNames* map) const {
    ScriptCheck with;
    with.catalogue = catalogue.get();
    with.game = editor_.game();
    with.map = map;
    if (const auto classes = editor_.catalogue; classes && !classes->empty()) with.class_exists = [classes](std::string_view name) { return classes->find(name) != nullptr; };
    if (const AssetsPtr files = editor_.assets) {
        with.sound_exists = [files](std::string_view name) {
            const std::string plain = normalize_asset_name(name);
            // ET: Legacy also finds an .ogg for a .wav (S_CodecLoad in snd_codec.c).
            return files->vfs->contains(plain) || (plain.ends_with(".wav") && files->vfs->contains(plain.substr(0, plain.size() - 4) + ".ogg"));
        };
        with.model_exists = [files](std::string_view name) {
            const std::string plain = normalize_asset_name(name), base = plain.substr(0, plain.rfind('.'));
            return files->vfs->contains(plain) || files->vfs->contains(base + ".mdc") || files->vfs->contains(base + ".md3");
        };
        with.shader_exists = [files](std::string_view name) {
            const std::string plain = normalize_asset_name(name);
            return files->shaders.find(plain) != nullptr || !files->shaders.image_file(*files->vfs, plain).empty();
        };
    }
    return with;
}

void ScriptSession::update() {
    text.update();
    if (!due_ || job_ || std::chrono::steady_clock::now() < at_) return;
    due_ = false;
    struct Work {
        ScriptCheck with;
        std::shared_ptr<const ScriptCatalogue> catalogue;
        MapContent map;
        AssetsPtr files;
        std::string speaker_file;
        std::shared_ptr<Checked> out = std::make_shared<Checked>();
        std::shared_ptr<MapNames> names = std::make_shared<MapNames>();
    };
    const auto work = std::make_shared<Work>();
    work->with = check_with(nullptr);
    work->catalogue = catalogue;
    work->map = editor_.document().content();
    work->files = editor_.assets;
    if (!editor_.path().empty()) work->speaker_file = "sound/maps/" + ascii_lower(path_to_utf8(editor_.path().stem())) + ".sps";
    work->out->graph = graph();
    work->out->version = document_.version();
    job_ = editor_.jobs.submit("Check script", [this, work, &back = editor_.jobs](Job&) {
        *work->names = MapNames::from(work->map);
        if (work->files && !work->speaker_file.empty()) {
            const auto spoken = work->files->vfs->contains(work->speaker_file) ? work->files->vfs->read(work->speaker_file) : Result<std::string>(std::string());
            if (spoken) work->names->read_speakers(*spoken);
        }
        work->with.map = work->names.get();
        Checked& out = *work->out;
        if (!work->catalogue->empty()) {
            out.compiled = compile_graph(out.graph, *work->catalogue, work->with.game);
            out.problems = check_graph(out.graph, out.compiled, work->with);
            out.ideas = script_ideas(work->map, out.graph);
            out.lines = written_lines(out.graph, out.compiled);
        }
        back.post_to_main([this, work] {
            job_.reset();
            checked_ = work->out;
            names = work->names;
            ++version;
        });
    });
}

void ScriptSession::use(OpenedScript opened) {
    text.forget();
    document_.replace(std::move(opened.graph));
    outside_.reset();
    stamp_ = opened.stamp;
    if (opened.damaged) editor_.report(Severity::warning, opened.damaged->text());
    for (const Diagnostic& p : opened.problems) editor_.report(p.severity, "Script, line " + std::to_string(p.line) + ": " + p.message);
    if (opened.outside) {
        std::string note = "The script was changed by another program. Its changes are in the graph now";
        if (!opened.both.empty()) {
            note += ". These events were different on both sides, and the file was used:";
            for (const std::string& name : opened.both) note += " " + name + ";";
            note.pop_back();
        }
        editor_.report(Severity::warning, note + ".");
        // The graph file is old, so this counts as a change.
        document_.history().mark_saved(UINT64_MAX);
    }
    ++version;
    due_ = false;
    check_soon();
}

void ScriptSession::saved(const FileStamp& stamp, std::uint64_t state) {
    stamp_ = stamp;
    outside_.reset();
    document_.history().mark_saved(state);
    ++version;
}

void ScriptSession::watch(const fs::path& map) {
    const fs::path folder = map.empty() ? fs::path() : map.parent_path();
    file_ = map.empty() ? fs::path() : script_file_of(map);
    if (folder == watched_) return;
    watched_ = folder;
    watcher_.reset();
    if (folder.empty()) return;
    // The game folders have a watcher of their own, and a drive with the whole
    // disk below it is not worth one.
    if (folder == folder.root_path()) return;
    watcher_ = std::make_unique<FolderWatcher>(std::vector<fs::path>{folder}, [this, &main = editor_.jobs] { main.post_to_main([this] { look_at_file(); }); });
}

void ScriptSession::look_at_file() {
    if (file_.empty() || editor_.saving() || editor_.loading()) return;
    editor_.jobs.submit("Look at the script", [this, file = file_, expected = stamp_, graph = graph(), cat = catalogue, game = editor_.game(), &back = editor_.jobs](Job&) {
        const auto now = stamp_file(file, max_script_size);
        if (!now || (expected && *now == *expected)) return;
        auto opened = open_script(file, *cat, game);
        if (!opened) return;
        // Merge with what is open here, and not with the file from the last save.
        if (const auto beside = read_file(graph_file_of(file), 64u << 20)) {
            if (const auto base = read_graph_file(*beside)) {
                opened->both.clear();
                opened->graph = merge_script(graph, parse_script(base->script).script, parse_script(opened->text).script, compile_graph(graph, *cat, game), &opened->both);
            }
        }
        const auto ready = std::make_shared<OpenedScript>(std::move(*opened));
        back.post_to_main([this, ready, file] {
            if (file != file_ || editor_.saving() || (stamp_ && ready->stamp == *stamp_)) return;
            outside_ = std::move(*ready);
            ++version;
            editor_.report(Severity::warning, "Another program changed the script of this map. Choose in the Script window what to do with it.");
        });
    });
}

void ScriptSession::take_merged() {
    if (!outside_) return;
    const OpenedScript theirs = std::move(*outside_);
    outside_.reset();
    stamp_ = theirs.stamp;
    edit("Take over outside changes", [&](Graph& g) {
        const NodeId next = g.next_id;
        g = theirs.graph;
        g.next_id = std::max(g.next_id, next);
        return Status{};
    });
}

void ScriptSession::take_file() {
    if (!outside_) return;
    const OpenedScript theirs = std::move(*outside_);
    outside_.reset();
    stamp_ = theirs.stamp;
    edit("Use the script file", [&](Graph& g) {
        // Other ids, so that undo never mixes them up.
        g = import_script(parse_script(theirs.text).script);
        return Status{};
    });
}

void ScriptSession::keep_mine() {
    if (!outside_) return;
    stamp_ = outside_->stamp;
    outside_.reset();
    document_.history().mark_saved(UINT64_MAX);
    ++version;
}

} // namespace spline
