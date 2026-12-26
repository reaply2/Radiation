#pragma once
// The script of the open map while somebody writes it as text. After each
// short pause it goes into the graph, as one step that can be undone, and what
// changes in the graph shows here. Text that cannot be read yet waits.
#include "core/jobs.h"
#include "script/text_code.h"
#include "script/text_sync.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace spline {

class ScriptSession;

// Text that is not in the nodes yet, beside a copy of the map for after a crash.
inline std::filesystem::path typed_file_of(std::filesystem::path map) { return map.replace_extension(".typed"); }

class ScriptText {
public:
    enum class State {
        in_step, // the nodes say the same
        waiting, // it will go into the nodes in a moment
        broken,  // it cannot be read to its end, see problems()
        owned,   // it changes lines that a node writes by itself
        clash,   // the nodes changed at the same place meanwhile
    };

    explicit ScriptText(ScriptSession& script) : script_(script) {}

    TextBuffer buffer; // change it only through edit() below
    TextCaret caret;
    // Anything that writes in the buffer. Tells whether it changed.
    bool edit(const std::function<void(TextBuffer&, TextCaret&)>& change);
    bool can_undo() const, can_redo() const;
    void undo();
    void redo();

    State state() const { return state_; }
    bool unfinished() const { return state_ == State::broken || state_ == State::owned || state_ == State::clash; }
    std::string why() const; // it is not in the nodes, as a sentence
    const std::vector<Diagnostic>& problems() const { return problems_; }
    NodeId owner() const { return owner_; }
    std::uint32_t line() const { return line_; } // from 1 on, 0 when unknown
    bool can_take_apart() const { return can_take_apart_; }
    void take_apart(); // the lines become plain nodes
    void use_nodes();  // the text as the nodes say it. Undo brings the other back
    void use_text();   // when they clash

    // What stands on a line, from 0 on. Zero nodes while that is not known.
    TextSync::Line line_info(std::size_t line) const;
    TextSync::Line line_shown(std::size_t line) const { return line + 1 < lines_.size() ? lines_[line + 1] : TextSync::Line{}; } // the same, moved along while somebody types
    std::vector<std::uint32_t> lines_of(NodeId node) const; // from 0 on
    std::optional<std::uint32_t> line_written(std::uint32_t compiled_line) const; // both from 1 on
    bool lines_known() const { return !lines_.empty() && lines_for_ == buffer.version(); }

    // True when text still has to go into the nodes: `then` runs after that.
    bool settle(std::function<void()> then);
    void update(); // once per frame
    double seconds_to_update() const; // negative when nothing waits
    void forget(); // another script was opened
    void show_now() { wanted_ = true, update(); } // somebody looks at it, so the text follows the nodes from now on
    void restore(std::string text) { restored_ = std::move(text), wanted_ = true; } // unfinished text of a copy
    std::uint64_t base_version() const { return base_version_; } // of the document that the text fits to

private:
    struct Record { // a step of the document that came from this text
        std::size_t from, to;   // positions in the buffer's steps
        std::uint64_t state;    // of the history after it
    };
    // The nodes that went with a text before. Coming back to it, by undo or by
    // hand, brings the same nodes with their places, and not new ones.
    struct Known {
        std::uint64_t hash;
        std::size_t size;
        Graph graph; // shares its nodes with the document
        std::vector<TextSync::Line> lines;
    };
    void remember();
    void look_soon(int ms);
    void take(TextSync result);
    void finished();
    void show(std::string text); // from the nodes
    std::string text_before(std::size_t position) const;

    ScriptSession& script_;
    State state_ = State::in_step;
    std::string base_; // the text when both were in step
    std::uint64_t base_version_ = 0;
    std::size_t base_position_ = 0;
    std::vector<Record> records_, undone_;
    std::vector<Known> known_;
    std::vector<TextSync::Line> lines_;
    std::uint64_t lines_for_ = 0;
    std::vector<Diagnostic> problems_;
    NodeId owner_ = 0;
    std::uint32_t line_ = 0;
    bool can_take_apart_ = false, apart_ = false;
    JobPtr job_;
    bool due_ = false;
    std::chrono::steady_clock::time_point at_{};
    std::vector<std::function<void()>> after_;
    std::optional<std::string> restored_;
    bool wanted_ = false; // nothing is done for a text that nobody opened
    std::uint64_t opened_ = 0; // grows with every script that is opened
};

} // namespace spline
