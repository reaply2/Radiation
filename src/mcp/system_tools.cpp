// Tools about the server itself: information, jobs, self-test, benchmarks.
#include "bench/runner.h"
#include "core/build_info.h"
#include "core/platform.h"
#include "map/asset_check.h"
#include "mcp/self_test.h"
#include "mcp/server.h"

#include <algorithm>

namespace spline::mcp {
namespace {

using namespace schema;

json job_started(const JobRecord& record) { return {{"job_id", record.id}, {"name", record.job->name()}}; }

json describe_job(const JobRecord& record) {
    return {{"job_id", record.id}, {"name", record.job->name()}, {"state", to_string(record.job->state())}, {"progress", record.job->progress()}, {"message", record.job->message()}};
}
json job_fields() {
    return {{"job_id", text("")}, {"name", text("")}, {"state", choice("", {"queued", "running", "succeeded", "failed", "cancelled"})}, {"progress", number("From 0 to 1")}, {"message", text("What it is doing, or why it failed")}};
}
json started_schema() { return object({{"job_id", text("Give this to get_job or cancel_job")}, {"name", text("")}}, {"job_id"}); }

Result<json> get_capabilities(Workspace& ws, const json&) {
    const BuildInfo& build = build_info();
    json tools = json::array(), planned = json::array(), assets = json::array(), roots = json::array();
    for (const Tool& tool : all_tools()) tools.push_back(tool.name);
    for (const PlannedTool& tool : planned_tools()) planned.push_back({{"name", tool.name}, {"milestone", tool.milestone}});
    for (const auto& root : ws.config().roots) roots.push_back(path_to_utf8(root));
    for (const auto& folder : ws.config().assets) assets.push_back(path_to_utf8(folder));
    return json{{"version", build.version}, {"commit", build.commit}, {"build_type", build.type}, {"compiler", build.compiler}, {"platform", build.platform},
                {"sanitizer", build.sanitizer}, {"mode", ws.editor() ? "attached" : "headless"}, {"tools", tools}, {"planned_tools", planned}, {"project_folders", roots}, {"asset_folders", assets},
                {"file_types", json::array({".map"})}};
}

Result<json> get_status(Workspace& ws, const json&) {
    json documents = json::array(), jobs = json::array();
    for (const auto& [id, doc] : ws.documents()) {
        const UndoStack& history = doc->map.history();
        documents.push_back({{"document_id", id}, {"path", path_to_utf8(doc->path)}, {"modified", history.modified()}, {"undo_steps", history.position()}, {"undo_bytes", history.memory_bytes()}});
    }
    for (const auto& record : ws.jobs()) jobs.push_back(describe_job(*record));
    json out{{"documents", documents}, {"jobs", jobs}, {"memory_bytes", process_memory_bytes()}};
    if (EditorLink* editor = ws.editor()) {
        json state;
        if (auto s = editor->on_main([&] {
                const UndoStack& history = editor->document().history();
                state = editor->state();
                state.update({{"document_id", editor_document}, {"path", path_to_utf8(editor->path())}, {"modified", history.modified()}, {"undo_steps", history.position()}, {"may_launch_game", editor->may_launch()}});
            });
            !s) return s.error();
        out["editor"] = state;
    }
    return out;
}

Result<json> list_profiles(Workspace& ws, const json&) {
    json profiles = json::array();
    for (const GameProfile& p : ws.config().profiles) {
        const Status status = check_game_folder(p);
        json item{{"name", p.name}, {"game", to_string(p.kind)}, {"base_path", path_to_utf8(p.base_path)}, {"home_path", path_to_utf8(p.home_path)}, {"mod", p.mod}, {"ready", static_cast<bool>(status)}};
        if (!status) item["problem"] = status.error().text();
        profiles.push_back(std::move(item));
    }
    return json{{"profiles", profiles}};
}

Result<json> validate_assets(Workspace& ws, const json& args) {
    const auto doc = ws.document(args["document_id"]);
    if (!doc) return doc.error();
    const auto profile = ws.profile(args["profile"]);
    if (!profile) return profile.error();
    if (auto s = check_game_folder(**profile); !s) return s.error();
    // The copy shares all brushes, and later edits do not touch it.
    return job_started(ws.start_job("Check assets", [map = (*doc)->map.content(), profile = **profile](Job& job) -> Result<json> {
        job.report(0.1f, "Reading the game files");
        const auto vfs = Vfs::mount(profile, &job);
        if (!vfs) return vfs.error();
        job.report(0.6f, "Reading shader scripts");
        const ShaderIndex shaders = ShaderIndex::build(**vfs, profile.kind, &job);
        json missing = json::array(), problems = json::array();
        for (const MissingAsset& asset : find_missing_assets(map, **vfs, shaders)) {
            missing.push_back({{"name", asset.name}, {"kind", asset.model ? "model" : "texture"}, {"uses", asset.uses}, {"object_id", asset.object}});
        }
        for (const auto* list : {&(*vfs)->problems(), &shaders.problems()}) {
            for (const Error& e : *list) problems.push_back(e.text());
        }
        return json{{"missing", missing}, {"problems", problems}, {"files", (*vfs)->file_count()}, {"shaders", shaders.size()}, {"sources", (*vfs)->sources().size()}};
    }));
}

Result<json> get_job(Workspace& ws, const json& args) {
    const auto record = ws.job(args["job_id"]);
    if (!record) return record.error();
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(args.value("wait_ms", 0));
    while (!(*record)->job->finished() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    json out = describe_job(**record);
    if ((*record)->job->state() == JobState::succeeded) out["result"] = *(*record)->result;
    return out;
}

Result<json> cancel_job(Workspace& ws, const json& args) {
    const auto record = ws.job(args["job_id"]);
    if (!record) return record.error();
    (*record)->job->cancel();
    return describe_job(**record);
}

std::vector<std::string> names_of(const json& args) { return args.value("names", std::vector<std::string>{}); }

Result<json> run_self_test(Workspace& ws, const json& args) {
    for (const std::string& name : names_of(args)) {
        if (std::none_of(self_tests().begin(), self_tests().end(), [&](const SelfTest& t) { return t.name == name; })) {
            return Error{ErrorCode::not_found, "there is no self-test named \"" + name + "\".", "", "Run without names to see all of them."};
        }
    }
    return job_started(ws.start_job("Self-test", [names = names_of(args)](Job& job) -> Result<json> { return run_self_tests(names, &job); }));
}

Result<json> list_benchmarks(Workspace&, const json&) {
    json list = json::array();
    for (const auto& s : bench::scenarios()) {
        json item{{"name", s.name}, {"description", s.description}, {"samples", s.samples}};
        if (s.budget_ms > 0) item["target_ms"] = s.budget_ms;
        list.push_back(std::move(item));
    }
    return json{{"benchmarks", list}};
}

Result<json> run_benchmark(Workspace& ws, const json& args) {
    bench::RunOptions options;
    options.names = names_of(args);
    options.samples = args.value("samples", 0);
    for (const std::string& name : options.names) {
        if (std::none_of(bench::scenarios().begin(), bench::scenarios().end(), [&](const auto& s) { return s.name == name; })) {
            return Error{ErrorCode::not_found, "there is no benchmark named \"" + name + "\".", "", "Call list_benchmarks to see the names."};
        }
    }
    std::filesystem::path file;
    if (args.contains("save_as")) {
        const auto path = ws.writable(args["save_as"].get<std::string>(), ".json");
        if (!path) return path.error();
        file = *path;
    }
    return job_started(ws.start_job("Benchmark", [options, file](Job& job) mutable -> Result<json> {
        options.progress = [&job](std::size_t i, std::size_t count, const std::string& name) {
            job.report(static_cast<float>(i) / static_cast<float>(count), name);
            return !job.cancel_requested();
        };
        auto result = bench::run(options);
        if (result && !file.empty()) {
            const FileStamp none; // never replaces a file
            if (auto s = save_file(file, result->dump(2) + "\n", {.backups = 0, .expected = &none}); !s) return s.error();
        }
        return result;
    }));
}

// A finished benchmark job, or a file.
Result<json> bench_result(Workspace& ws, const std::string& source) {
    if (source.starts_with("job_")) {
        const auto record = ws.job(source);
        if (!record) return record.error();
        if ((*record)->job->state() != JobState::succeeded) return Error{ErrorCode::invalid_argument, "this job has no result.", source, "Wait until get_job says that it succeeded."};
        return *(*record)->result;
    }
    const auto path = ws.readable(source);
    if (!path) return path.error();
    const auto contents = read_file(*path, 16 << 20);
    if (!contents) return contents.error();
    json parsed = json::parse(*contents, nullptr, false);
    if (parsed.is_discarded()) return Error{ErrorCode::corrupt, "this file is not valid JSON.", source, ""};
    return parsed;
}

Result<json> compare_benchmarks(Workspace& ws, const json& args) {
    const auto before = bench_result(ws, args["before"]);
    if (!before) return before.error();
    const auto after = bench_result(ws, args["after"]);
    if (!after) return after.error();
    return bench::compare(*before, *after, args.value("force", false));
}

} // namespace

const std::vector<PlannedTool>& planned_tools() {
    static const std::vector<PlannedTool> list{
        {"list_script_nodes", 5}, {"import_script", 5}, {"compile_graph", 5}, {"validate_script", 5}, {"simulate_event", 5},
        {"load_waypoints", 6}, {"generate_waypoints", 6}, {"validate_waypoints", 6}, {"find_route", 6}};
    return list;
}

std::vector<Tool> system_tools() {
    const json count = integer("", 0, INT64_MAX);
    const json job_id = text("The id that the starting tool returned");
    const json texts = list("", text(""));
    const json bench_source = text("The job_id of a finished run_benchmark, or the path of a saved result");
    std::vector<Tool> tools;
    tools.push_back({"get_capabilities", "What this server can do", "Version, build, folders, and the tools that exist or are planned.", object({}),
                     object({{"version", text("")}, {"commit", text("")}, {"build_type", text("")}, {"compiler", text("")}, {"platform", text("")}, {"sanitizer", text("")},
                             {"mode", choice("headless has no window", {"headless", "attached"})}, {"tools", texts},
                             {"planned_tools", list("", object({{"name", text("")}, {"milestone", count}}))}, {"project_folders", texts}, {"asset_folders", texts}, {"file_types", texts}},
                            {"version", "mode", "tools"}),
                     true, false, get_capabilities});
    tools.push_back({"get_status", "What is open", "Open documents, jobs and memory use.", object({}),
                     object({{"documents", list("", object({{"document_id", text("")}, {"path", text("")}, {"modified", flag("")}, {"undo_steps", count}, {"undo_bytes", count}}))},
                             {"jobs", list("", object(job_fields()))}, {"memory_bytes", count}, {"editor", any_object("The map in the editor's window, its selection and camera, when attached")}},
                            {"documents", "jobs"}),
                     true, false, get_status});
    tools.push_back({"list_profiles", "Game profiles", "The configured game installs, and whether each one is usable.", object({}),
                     object({{"profiles", list("", object({{"name", text("")}, {"game", text("")}, {"base_path", text("")}, {"home_path", text("")}, {"mod", text("")}, {"ready", flag("")}, {"problem", text("")}}))}}, {"profiles"}),
                     true, false, list_profiles});
    tools.push_back({"validate_assets", "Find missing textures and models",
                     "Starts a job that looks for everything the map names in the game files of a profile. The result has \"missing\", with name, kind, uses and the first object_id.",
                     object({{"document_id", text("")}, {"profile", text("A name from list_profiles")}}, {"document_id", "profile"}), started_schema(), true, false, validate_assets});
    json job_output = job_fields();
    job_output["result"] = any_object("The result of the job, once it succeeded");
    tools.push_back({"get_job", "Look at a job", "State, progress and, when it succeeded, the result of a job.",
                     object({{"job_id", job_id}, {"wait_ms", integer("Wait up to this long for the job to finish. Other requests wait too", 0, 5000)}}, {"job_id"}),
                     object(job_output, {"job_id", "state"}), true, false, get_job});
    tools.push_back({"cancel_job", "Cancel a job", "Asks a job to stop. It ends at its next safe point.", object({{"job_id", job_id}}, {"job_id"}), object(job_fields(), {"job_id", "state"}), false, false, cancel_job});
    tools.push_back({"run_self_test", "Test the editor", "Starts a job that uses every tool at least once, in a temporary folder, and reports pass, fail or skipped with a reason.",
                     object({{"names", list("Only these tests", text(""))}}), started_schema(), true, false, run_self_test});
    tools.push_back({"list_benchmarks", "Benchmarks", "What can be measured, with targets for release builds.", object({}),
                     object({{"benchmarks", list("", object({{"name", text("")}, {"description", text("")}, {"samples", count}, {"target_ms", number("For the 99th percentile")}}))}}, {"benchmarks"}),
                     true, false, list_benchmarks});
    tools.push_back({"run_benchmark", "Run benchmarks", "Starts a job that measures. The result has median, 95th and 99th percentile, sample count, hardware, driver, build type and commit.",
                     object({{"names", list("Only these. All when left out", text(""))}, {"samples", integer("Instead of the usual number", 1, 100000)}, {"save_as", text("Also save the result as a new .json file")}}),
                     started_schema(), false, false, run_benchmark});
    tools.push_back({"compare_benchmarks", "Compare two benchmark runs", "Compares medians and lists everything over 10% slower. Refuses results from different machines or builds unless forced.",
                     object({{"before", bench_source}, {"after", bench_source}, {"force", flag("Compare anyway")}}, {"before", "after"}),
                     object({{"before_commit", text("")}, {"after_commit", text("")}, {"differences", texts},
                             {"rows", list("", object({{"name", text("")}, {"before_ms", number("")}, {"after_ms", number("")}, {"change", number("0.1 is 10% slower")}, {"slower", flag("")}}))},
                             {"slower", texts}, {"only_in_one", texts}},
                            {"rows", "slower"}),
                     true, false, compare_benchmarks});
    return tools;
}

} // namespace spline::mcp
