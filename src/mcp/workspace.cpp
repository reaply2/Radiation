#include "mcp/workspace.h"

#include "core/platform.h"

#include <algorithm>
#include <random>
#include <stdexcept>

#include "script/script_file.h"

namespace spline::mcp {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t max_documents = 32;
constexpr std::size_t max_finished_jobs = 100;

std::string random_id(const char* prefix) {
    static const char digits[] = "0123456789abcdef";
    std::random_device device;
    std::string id = prefix;
    for (int i = 0; i < 16; ++i) id.push_back(digits[device() % 16]);
    return id;
}

bool inside(const fs::path& path, const fs::path& folder) {
    const fs::path relative = path.lexically_relative(folder);
    return !relative.empty() && *relative.begin() != "..";
}

bool in_any(const fs::path& path, const std::vector<fs::path>& folders) {
    return std::any_of(folders.begin(), folders.end(), [&](const fs::path& f) { return inside(path, f); });
}

} // namespace

Result<std::unique_ptr<Workspace>> Workspace::open(WorkspaceConfig config) {
    if (config.roots.empty() && !config.editor) return Error{ErrorCode::invalid_argument, "no project folder was given.", "", "Start with --root <project folder>."};
    for (auto* folders : {&config.roots, &config.assets}) {
        for (fs::path& folder : *folders) {
            std::error_code ec;
            const fs::path real = fs::canonical(folder, ec);
            if (ec || !fs::is_directory(real, ec)) {
                return Error{ErrorCode::not_found, "this folder does not exist.", path_to_utf8(folder), "Create it or correct the path."};
            }
            folder = real;
        }
    }
    std::unique_ptr<Workspace> workspace(new Workspace);
    workspace->config_ = std::move(config);
    return workspace;
}

Result<fs::path> Workspace::resolve(std::string_view text) const {
    const std::string where(text);
    const auto refuse = [&](const char* why) { return Error{ErrorCode::access_denied, why, where, "Use a path inside a configured folder."}; };
    if (text.empty()) return refuse("the path is empty.");
    if (std::any_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) < 32; })) return refuse("the path contains control characters.");
#if defined(_WIN32)
    // "a.map:hidden" names a second stream of a file, and "\\server" another machine.
    if (text.find(':', 2) != std::string_view::npos || (text.size() > 1 && text[1] == ':' && text.size() < 3)) return refuse("the path contains a colon.");
    if (text.starts_with("\\\\") || text.starts_with("//")) return refuse("network paths are not allowed.");
#endif
    fs::path path = path_from_utf8(text);
    if (path.is_relative()) {
        if (config_.roots.empty()) return refuse("there is no project folder.");
        path = config_.roots[0] / path;
    }
    std::error_code ec;
    fs::path real = fs::weakly_canonical(path, ec);
    if (ec) return refuse("the path cannot be resolved.");
    return real;
}

Result<fs::path> Workspace::readable(std::string_view text) const {
    auto path = resolve(text);
    if (!path) return path;
    if (!in_any(*path, config_.roots) && !in_any(*path, config_.assets)) {
        return Error{ErrorCode::access_denied, "this path is outside the configured folders.", std::string(text), "Add its folder with --root or --assets."};
    }
    return path;
}

Result<fs::path> Workspace::writable(std::string_view text, std::string_view extension) const {
    auto path = resolve(text);
    if (!path) return path;
    if (!iequals(path_to_utf8(path->extension()), extension)) {
        return Error{ErrorCode::invalid_argument, "the file name must end in \"" + std::string(extension) + "\".", std::string(text), ""};
    }
    for (const fs::path& root : config_.roots) {
        if (!inside(*path, root) || *path == root) continue;
        // A project folder may contain a game install. That stays read-only,
        // unless the project folder was itself chosen inside the install.
        const bool in_game = std::any_of(config_.profiles.begin(), config_.profiles.end(), [&](const GameProfile& p) {
            std::error_code ec;
            const fs::path game = fs::weakly_canonical(p.base_path, ec);
            return !ec && !game.empty() && inside(*path, game) && !inside(root, game);
        });
        if (!in_game) return path;
    }
    return Error{ErrorCode::access_denied, "saving is only allowed inside the project folder, and never inside the game install.", std::string(text), "Choose a path below the project folder."};
}

std::string Workspace::display(const fs::path& path) const {
    if (path.empty()) return {};
    return path_to_utf8(!config_.roots.empty() && inside(path, config_.roots[0]) ? path.lexically_relative(config_.roots[0]) : path);
}

Result<Document*> Workspace::document(const std::string& id) {
    const auto it = documents_.find(id);
    if (it == documents_.end()) {
        return Error{ErrorCode::not_found, "there is no open document with this id.", id, "Open the map again. Documents close when the server stops."};
    }
    return it->second.get();
}

Status Workspace::borrow_editor_map(bool live) {
    EditorLink& editor = *config_.editor;
    std::unique_ptr<Document> document;
    const auto take = [&] {
        if (live) editor.before_change();
        document = live ? std::make_unique<Document>(editor.document()) : nullptr;
        borrowed_state_ = editor.document().history().state();
        borrowed_version_ = editor.version();
    };
    if (live) {
        take();
    } else {
        MapContent content;
        bool modified = false;
        std::filesystem::path path;
        std::optional<FileStamp> stamp;
        if (auto s = editor.on_main([&] {
                take();
                content = editor.document().content(); // shares all brushes
                modified = editor.document().history().modified();
                path = editor.path();
                stamp = editor.stamp();
            });
            !s) return s;
        document = std::make_unique<Document>(std::move(content));
        if (!modified) document->map.history().mark_saved();
        document->shown_modified = modified;
        document->path = path;
        if (stamp) document->stamp = *stamp;
    }
    if (live) document->path = editor.path();
    document->id = editor_document;
    documents_[editor_document] = std::move(document);
    return {};
}

Status Workspace::editor_map_saved(const Document& document, bool same_file, bool overwrite) {
    EditorLink& editor = *config_.editor;
    ScriptState script;
    BotState bots;
    if (auto s = editor.on_main([&] {
            script = editor.script();
            bots = editor.bots();
            editor.saved(document.path, document.stamp, borrowed_state_, borrowed_version_);
        });
        !s) return s;
    if (bots.modified || !same_file) {
        if (!same_file) {
            // No file there is ours. The part of the script written by hand goes along.
            OpenedBots fresh;
            fresh.script = bots.opened.script;
            bots.opened = std::move(fresh);
        }
        if (!bots.data.empty() || bots.opened.way.exists || bots.opened.goals.exists) {
            auto now = save_bots(document.path, bots.data, bots.opened, {.replace = overwrite});
            if (!now) return now.error();
            if (auto s = editor.on_main([&] { editor.bots_saved(std::move(*now), bots.state, borrowed_version_); }); !s) return s;
        }
    }
    const Graph& g = script.graph;
    const bool nothing = g.nodes.empty() && g.blocks.empty() && g.tail.empty() && g.variables.empty() && g.functions.empty();
    const bool known = same_file && script.stamp;
    if ((!script.modified && same_file) || (nothing && !known)) return {};
    const FileStamp none;
    SaveScriptOptions how;
    if (!overwrite) how.expected = known ? &*script.stamp : &none;
    const auto saved = save_script(script_file_of(document.path), g, compile_graph(g, *script.catalogue, script.with.game), how);
    if (!saved) return saved.error();
    return editor.on_main([&] { editor.script_saved(*saved, script.state, borrowed_version_); });
}

Result<std::shared_ptr<const ScriptCatalogue>> Workspace::script_catalogue() {
    if (!scripts_) {
        auto loaded = ScriptCatalogue::load(config_.program_folder / "data" / "catalogue");
        if (!loaded) return loaded.error();
        scripts_ = std::make_shared<const ScriptCatalogue>(std::move(*loaded));
    }
    return scripts_;
}

Result<Document*> Workspace::add_document(std::unique_ptr<Document> document) {
    if (documents_.size() >= max_documents) {
        return Error{ErrorCode::too_large, "32 documents are open already.", "", "Close one with close_map."};
    }
    document->id = random_id("doc_");
    return documents_.emplace(document->id, std::move(document)).first->second.get();
}

JobRecord& Workspace::start_job(std::string name, std::function<Result<json>(Job&)> function) {
    // Forget the oldest finished jobs.
    std::size_t finished = 0;
    for (const auto& record : jobs_) finished += record->job->finished();
    for (auto it = jobs_.begin(); it != jobs_.end() && finished >= max_finished_jobs;) {
        if ((*it)->job->finished()) {
            it = jobs_.erase(it);
            --finished;
        } else {
            ++it;
        }
    }
    auto record = std::make_unique<JobRecord>();
    record->id = random_id("job_");
    record->result = std::make_shared<json>();
    record->job = job_system_.submit(std::move(name), [result = record->result, function = std::move(function)](Job& job) {
        auto value = function(job);
        if (!value) throw std::runtime_error(value.error().text());
        *result = std::move(*value);
    });
    jobs_.push_back(std::move(record));
    return *jobs_.back();
}

Result<JobRecord*> Workspace::job(const std::string& id) {
    for (const auto& record : jobs_) {
        if (record->id == id) return record.get();
    }
    return Error{ErrorCode::not_found, "there is no job with this id.", id, "The server keeps the last 100 finished jobs."};
}

Result<const GameProfile*> Workspace::profile(const std::string& name) const {
    for (const GameProfile& profile : config_.profiles) {
        if (profile.name == name) return &profile;
    }
    return Error{ErrorCode::not_found, "there is no game profile with this name.", name, "Add it to the file given with --config. docs/mcp.md has an example."};
}

} // namespace spline::mcp
