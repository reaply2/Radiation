#pragma once
// Keeps a script that somebody writes as text and its graph in step. Only the
// nodes that the text is about change: all others keep their place, their
// group and their settings. See docs/adr/0010-script-graph.md.
#include "script/graph.h"

#include <string>
#include <vector>

namespace spline {

struct TextSync {
    enum class State : std::uint8_t {
        done,   // graph says what the text says
        broken, // the text cannot be read to its end, see problems
        owned,  // it changes lines that a node writes by itself, such as those of If
    } state = State::done;

    Graph graph;            // when done
    CompiledGraph compiled; // of graph
    std::string text;       // when done: what to show
    bool replaced = false;  // text is not what was written, because lines elsewhere changed with it
    std::vector<Diagnostic> problems; // when broken

    NodeId owner = 0;        // when owned: the node, or 0 when that is not clear
    std::uint32_t line = 0;  // in the text that was given
    bool can_take_apart = false; // plain nodes can say it

    // By line number of `text`, from 1 on. Empty unless done.
    struct Line {
        NodeId node = 0;
        bool made = false;       // the node writes this line by itself
        std::uint32_t written = 0; // the same line in compiled.text
    };
    std::vector<Line> lines;
};

// `text` was made from what `graph` compiles to. With `take_apart`, the lines
// of nodes such as If become plain nodes where the text changed them.
TextSync sync_text(const Graph& graph, std::string_view text, const ScriptCatalogue& catalogue, GameKind game, bool take_apart = false);

// The same lines for compiled.text itself.
std::vector<TextSync::Line> written_lines(const Graph& graph, const CompiledGraph& compiled);

// Two people changed `base`. Both changes, when they are not about the same lines.
std::optional<std::string> join_texts(std::string_view base, std::string_view mine, std::string_view theirs);

} // namespace spline
