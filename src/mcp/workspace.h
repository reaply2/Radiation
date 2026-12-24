#pragma once
// What the tools work on: the configured folders, open documents and jobs.
#include "core/file_io.h"
#include "core/jobs.h"
#include "core/result.h"
#include "map/edit.h"
#include "mcp/link.h"
#include "mcp/schema.h"
#include "script/catalogue.h"
#include "vfs/profiles.h"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spline::mcp {

struct WorkspaceConfig {
    std::vector<std::filesystem::path> roots;  // tools may read and save here
    std::vector<std::filesystem::path> assets; // tools may read here
    std::vector<GameProfile> profiles;
    bool allow_launch = false;        // launch_game may start the game of a profile
    EditorLink* editor = nullptr;     // when attached to one
    std::filesystem::path program_folder; // where a q3map2 may lie
};

// The document id of the map that is open in the editor.
constexpr const char* editor_document = "editor";

struct Document {
    std::string id;
    std::unique_ptr<MapDocument> own; // null for the map of the editor itself
    MapDocument& map;
    std::filesystem::path path; // empty until the first save
    FileStamp stamp;            // of the file as we last read or wrote it
    std::optional<bool> shown_modified; // of a copy, which has no history of its own
    bool modified() const { return shown_modified.value_or(map.history().modified()); }

    explicit Document(MapContent content) : own(std::make_unique<MapDocument>(std::move(content))), map(*own) {}
    explicit Document(MapDocument& shared) : map(shared) {}
};

struct JobRecord {
    std::string id;
    JobPtr job;
    std::shared_ptr<json> result; // the job writes it, and it is read once the job has succeeded
};

class Workspace {
public:
    // Fails when a folder does not exist.
    static Result<std::unique_ptr<Workspace>> open(WorkspaceConfig config);

    const WorkspaceConfig& config() const { return config_; }

    // Turns a path from a client into a real one, and refuses everything
    // outside the configured folders, also through links. Relative paths start
    // at the first root.
    Result<std::filesystem::path> readable(std::string_view path) const;
    Result<std::filesystem::path> writable(std::string_view path, std::string_view extension) const;
    // Relative to a root when possible, to keep answers short.
    std::string display(const std::filesystem::path& path) const;

    Result<Document*> document(const std::string& id);
    Result<Document*> add_document(std::unique_ptr<Document> document);
    void close_document(const std::string& id) { documents_.erase(id); }
    const std::map<std::string, std::unique_ptr<Document>>& documents() const { return documents_; }

    // The function returns the job result or an error.
    JobRecord& start_job(std::string name, std::function<Result<json>(Job&)> function);
    Result<JobRecord*> job(const std::string& id);
    const std::vector<std::unique_ptr<JobRecord>>& jobs() const { return jobs_; }
    // The map of the editor, for one tool call: the real one when `live`, which
    // is only allowed on the main thread, or else a copy to read.
    Status borrow_editor_map(bool live);
    void return_editor_map() { documents_.erase(editor_document); }
    JobSystem& job_system() { return job_system_; }
    EditorLink* editor() const { return config_.editor; }
    Result<const GameProfile*> profile(const std::string& name) const;

    // Read when the first tool needs it.
    Result<std::shared_ptr<const ScriptCatalogue>> script_catalogue();

    // After the borrowed copy was written to a file.
    // The script and the bot files go to their files too. Fails when only that part failed.
    Status editor_map_saved(const Document& document, bool same_file, bool overwrite);

private:
    Workspace() = default;
    Result<std::filesystem::path> resolve(std::string_view path) const;

    WorkspaceConfig config_;
    std::map<std::string, std::unique_ptr<Document>> documents_;
    std::vector<std::unique_ptr<JobRecord>> jobs_;
    std::shared_ptr<const ScriptCatalogue> scripts_;
    std::uint64_t borrowed_state_ = 0, borrowed_version_ = 0;
    JobSystem job_system_; // last, so jobs stop before the rest goes away
};

} // namespace spline::mcp
