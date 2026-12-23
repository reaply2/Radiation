#include "mcp/workspace.h"

#include "core/platform.h"

#include <algorithm>
#include <random>
#include <stdexcept>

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

Result<std::vector<GameProfile>> read_profiles(const fs::path& file) {
    const auto contents = read_file(file, 1 << 20);
    if (!contents) return contents.error();
    const std::string where = path_to_utf8(file);
    const json config = json::parse(*contents, nullptr, false, true);
    if (config.is_discarded()) return Error{ErrorCode::corrupt, "the configuration is not valid JSON.", where, "Compare it with the example in docs/mcp.md."};
    using namespace schema;
    const json shape = object({{"profiles", list("", object({{"name", text("")},
                                                              {"game", choice("", {"et260b", "etlegacy"})},
                                                              {"base_path", text("")},
                                                              {"home_path", text("")},
                                                              {"mod", text("")},
                                                              {"extra_folders", list("", text(""))}},
                                                             {"name", "game", "base_path"}))}},
                              {"profiles"});
    if (const std::string problem = validate(shape, config); !problem.empty()) {
        return Error{ErrorCode::invalid_argument, "in the configuration, " + problem, where, "Compare it with the example in docs/mcp.md."};
    }
    std::vector<GameProfile> profiles;
    for (const json& entry : config["profiles"]) {
        GameProfile profile;
        profile.name = entry["name"];
        profile.kind = *game_kind_from_string(entry["game"].get<std::string>());
        profile.base_path = path_from_utf8(entry["base_path"].get<std::string>());
        profile.home_path = path_from_utf8(entry.value("home_path", ""));
        profile.mod = entry.value("mod", "");
        for (const json& folder : entry.value("extra_folders", json::array())) {
            profile.extra_folders.push_back(path_from_utf8(folder.get<std::string>()));
        }
        profiles.push_back(std::move(profile));
    }
    return profiles;
}

Result<std::unique_ptr<Workspace>> Workspace::open(WorkspaceConfig config) {
    if (config.roots.empty()) return Error{ErrorCode::invalid_argument, "no project folder was given.", "", "Start with --root <project folder>."};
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
    if (path.is_relative()) path = config_.roots[0] / path;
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
    return path_to_utf8(inside(path, config_.roots[0]) ? path.lexically_relative(config_.roots[0]) : path);
}

Result<Document*> Workspace::document(const std::string& id) {
    const auto it = documents_.find(id);
    if (it == documents_.end()) {
        return Error{ErrorCode::not_found, "there is no open document with this id.", id, "Open the map again. Documents close when the server stops."};
    }
    return it->second.get();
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
