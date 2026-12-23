#pragma once
// What the tools work on: the configured folders, open documents and jobs.
#include "core/file_io.h"
#include "core/jobs.h"
#include "core/result.h"
#include "map/edit.h"
#include "mcp/schema.h"
#include "vfs/vfs.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace spline::mcp {

struct WorkspaceConfig {
    std::vector<std::filesystem::path> roots;  // tools may read and save here
    std::vector<std::filesystem::path> assets; // tools may read here
    std::vector<GameProfile> profiles;
};

// Reads {"profiles": [{"name", "game", "base_path", "home_path", "mod", "extra_folders"}]}.
Result<std::vector<GameProfile>> read_profiles(const std::filesystem::path& file);

struct Document {
    std::string id;
    MapDocument map;
    std::filesystem::path path; // empty until the first save
    FileStamp stamp;            // of the file as we last read or wrote it

    Document() = default;
    explicit Document(MapContent content) : map(std::move(content)) {}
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
    Result<const GameProfile*> profile(const std::string& name) const;

private:
    Workspace() = default;
    Result<std::filesystem::path> resolve(std::string_view path) const;

    WorkspaceConfig config_;
    std::map<std::string, std::unique_ptr<Document>> documents_;
    std::vector<std::unique_ptr<JobRecord>> jobs_;
    JobSystem job_system_; // last, so jobs stop before the rest goes away
};

} // namespace spline::mcp
