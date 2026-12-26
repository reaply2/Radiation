#pragma once
// The script of the open map: its graph, what it compiles to, and its file.
#include "core/jobs.h"
#include "script/ideas.h"
#include "script/script_file.h"
#include "script/simulate.h"
#include "ui/script_text.h"
#include "vfs/watch.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>

namespace spline {

class Editor;

class ScriptSession {
public:
    explicit ScriptSession(Editor& editor) : editor_(editor) {}

    std::shared_ptr<const ScriptCatalogue> catalogue = std::make_shared<ScriptCatalogue>();

    const Graph& graph() const { return document_.graph(); }
    GraphDocument& document() { return document_; }
    const GraphDocument& document() const { return document_; }
    bool modified() const { return document_.history().modified() || text.state() != ScriptText::State::in_step; }
    ScriptText text{*this}; // the same script while somebody writes it
    bool empty() const { return graph().nodes.empty() && graph().blocks.empty() && graph().tail.empty(); }

    // One undo step. A failure is reported.
    bool edit(const char* label, const std::function<Status(Graph&)>& change);
    void undo();
    void redo();
    void changed(); // after somebody else edited the document

    // What the graph becomes, made in a job. It can be a moment older than the graph.
    struct Checked {
        std::uint64_t version = 0;
        Graph graph;
        CompiledGraph compiled;
        std::vector<GraphProblem> problems;
        std::vector<ScriptIdea> ideas; // what the map could use
        std::vector<TextSync::Line> lines; // of compiled.text
    };
    const Checked& checked() const { return *checked_; }
    std::shared_ptr<const Checked> checked_ptr() const { return checked_; }
    std::shared_ptr<const MapNames> names = std::make_shared<MapNames>(); // what the map offers
    ScriptCheck check_with(const MapNames* map) const; // with the files of the game
    void check_soon();
    bool checking() const { return due_ || job_ != nullptr; }

    // ---- With the map
    void use(OpenedScript opened); // another map was opened. Tells about problems
    void clear() { use({}); }
    const std::optional<FileStamp>& stamp() const { return stamp_; }
    void saved(const FileStamp& stamp, std::uint64_t state);
    void watch(const std::filesystem::path& map); // for edits by other programs

    // The file is different from what we read or wrote.
    const std::optional<OpenedScript>& outside() const { return outside_; }
    void take_merged();   // keeps flow nodes and our edits, and takes over theirs
    void take_file();     // the file alone
    void keep_mine();     // the next save replaces the file. A backup stays

    Editor& editor() { return editor_; }
    void update();
    double seconds_to_update() const; // negative when nothing waits
    std::uint64_t version = 0;        // grows when anything here changed

private:
    void look_at_file();

    Editor& editor_;
    GraphDocument document_;
    std::shared_ptr<const Checked> checked_ = std::make_shared<Checked>();
    JobPtr job_;
    bool due_ = false;
    std::chrono::steady_clock::time_point at_{};
    std::filesystem::path file_;
    std::optional<FileStamp> stamp_;
    std::optional<OpenedScript> outside_;
    std::unique_ptr<FolderWatcher> watcher_;
    std::filesystem::path watched_;
};

} // namespace spline
