#include "script/script_file.h"

#include "core/platform.h"

#include <algorithm>

namespace fs = std::filesystem;

namespace spline {

namespace {
constexpr std::uint64_t max_graph_size = 64u << 20;
}

fs::path script_file_of(const fs::path& map) {
    fs::path out = map;
    return out.replace_extension(".script");
}

fs::path graph_file_of(const fs::path& script) {
    fs::path out = script;
    out += ".graph";
    return out;
}

OpenedScript join_script(std::string text, std::string_view graph_file, const ScriptCatalogue& catalogue, GameKind game) {
    OpenedScript out;
    ParsedScript parsed = parse_script(text);
    out.problems = std::move(parsed.problems);
    out.text = std::move(text);
    if (!graph_file.empty()) {
        auto read = read_graph_file(graph_file);
        if (!read) {
            out.damaged = read.error();
        } else if (read->script == out.text) {
            out.graph = std::move(read->graph);
            return out;
        } else {
            out.outside = true;
            const CompiledGraph ours = compile_graph(read->graph, catalogue, game);
            out.graph = merge_script(read->graph, parse_script(read->script).script, parsed.script, ours, &out.both);
            return out;
        }
    }
    out.graph = import_script(parsed.script);
    return out;
}

Result<OpenedScript> open_script(const fs::path& script, const ScriptCatalogue& catalogue, GameKind game) {
    std::error_code ec;
    std::string text, graph;
    FileStamp stamp;
    if (fs::is_regular_file(script, ec)) {
        auto read = read_file(script, max_script_size);
        if (!read) return read.error();
        text = std::move(*read);
        stamp = stamp_of(text);
    }
    std::optional<Error> unreadable;
    if (const fs::path beside = graph_file_of(script); fs::is_regular_file(beside, ec)) {
        auto read = read_file(beside, max_graph_size);
        if (read) graph = std::move(*read);
        else unreadable = read.error();
    }
    OpenedScript out = join_script(std::move(text), graph, catalogue, game);
    out.stamp = stamp;
    if (unreadable) out.damaged = unreadable;
    if (out.damaged && out.damaged->where.empty()) out.damaged->where = path_to_utf8(graph_file_of(script));
    return out;
}

Result<FileStamp> save_script(const fs::path& script, const Graph& graph, const CompiledGraph& compiled, const SaveScriptOptions& options) {
    const std::string where = path_to_utf8(script);
    if (compiled.text.size() > max_script_size) return Error{ErrorCode::too_large, "the script would be larger than 4 MB.", where, "Use fewer calls and repeats inside each other."};
    // Reads it back first, as for maps.
    const ParsedScript back = parse_script(compiled.text);
    const auto handlers = [](const Script& s) {
        std::size_t n = 0;
        for (const ScriptBlock& b : s.blocks) n += b.handlers.size();
        return n;
    };
    if (back.script.broken != graph.broken || back.script.blocks.size() != compiled.script.blocks.size() || handlers(back.script) != handlers(compiled.script)) {
        return Error{ErrorCode::internal, "the script would not be read back the same, so nothing was written.", where, "Look for names that contain a brace, { or }."};
    }
    const auto on_disk = stamp_file(script, max_script_size);
    const FileStamp stamp = stamp_of(compiled.text);
    const bool same = on_disk && on_disk->exists && *on_disk == stamp;
    if (!same && (!compiled.text.empty() || (on_disk && on_disk->exists))) {
        SaveOptions save;
        save.backups = options.backups;
        save.expected = options.expected;
        if (const Status status = save_file(script, compiled.text, save); !status) return status.error();
    }
    std::error_code ec;
    const fs::path beside = graph_file_of(script);
    if (graph.nodes.empty() && graph.variables.empty() && graph.functions.empty() && !fs::exists(beside, ec)) return same || !compiled.text.empty() ? stamp : FileStamp{};
    const std::string text = write_graph_file(graph, compiled.text);
    if (const auto old = stamp_file(beside, max_graph_size); !old || !(*old == stamp_of(text))) {
        if (const Status status = save_file(beside, text, {.backups = std::min(options.backups, 1)}); !status) return status.error();
    }
    return stamp;
}

} // namespace spline
