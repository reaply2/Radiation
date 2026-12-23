#pragma once
// A map script on disk: <map>.script, which the game reads, and
// <map>.script.graph beside it, which only the editor reads.
#include "core/file_io.h"
#include "script/graph.h"

#include <filesystem>
#include <optional>

namespace spline {

std::filesystem::path script_file_of(const std::filesystem::path& map); // the game looks for maps/<map>.script
std::filesystem::path graph_file_of(const std::filesystem::path& script);

struct OpenedScript {
    Graph graph;        // with the flow nodes, and what was changed outside merged in
    std::string text;   // the script file. Empty when there is none
    FileStamp stamp;    // of the script file
    bool outside = false; // the script was changed without its graph
    std::vector<std::string> both; // events that differ on both sides. The file won
    std::vector<Diagnostic> problems; // from reading it
    std::optional<Error> damaged;  // the graph file could not be used
};
// It is no failure when neither file is there.
Result<OpenedScript> open_script(const std::filesystem::path& script, const ScriptCatalogue& catalogue, GameKind game);
// The same without files.
OpenedScript join_script(std::string text, std::string_view graph_file, const ScriptCatalogue& catalogue, GameKind game);

struct SaveScriptOptions {
    const FileStamp* expected = nullptr; // fails with ErrorCode::conflict when the script file is another
    int backups = 5;
};
// Writes the script when its text changed, and then the graph.
Result<FileStamp> save_script(const std::filesystem::path& script, const Graph& graph, const CompiledGraph& compiled, const SaveScriptOptions& options = {});

} // namespace spline
