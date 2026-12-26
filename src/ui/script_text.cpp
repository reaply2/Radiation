#include "ui/script_text.h"

#include "core/platform.h"
#include "ui/editor.h"

#include <algorithm>

namespace spline {

namespace {

// Lines end with \n here, whatever the file has.
std::string for_view(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) if (text[i] != '\r' || i + 1 >= text.size() || text[i + 1] != '\n') out += text[i];
    return out;
}

std::string for_file(const std::string& text, const std::string& newline) {
    if (newline == "\n") return text;
    std::string out;
    out.reserve(text.size() + text.size() / 20);
    for (const char c : text) c == '\n' ? out += newline : out += c;
    return out;
}

// The place in other text of the same script, by what stands around it.
std::size_t moved_place(std::string_view was, std::string_view now, std::size_t at) {
    std::size_t begin = 0, end = 0;
    const std::size_t most = std::min(was.size(), now.size());
    while (begin < most && was[begin] == now[begin]) ++begin;
    while (end < most - begin && was[was.size() - 1 - end] == now[now.size() - 1 - end]) ++end;
    if (at <= begin) return at;
    if (at >= was.size() - end) return now.size() - (was.size() - at);
    return std::min(at, now.size() - end);
}

} // namespace

bool ScriptText::edit(const std::function<void(TextBuffer&, TextCaret&)>& change) {
    const std::uint64_t before = buffer.version();
    const std::size_t count = buffer.lines(), from = buffer.line_of(caret.low());
    change(buffer, caret);
    if (buffer.version() == before) return false;
    // What is known about the lines below moves along until they are read again.
    const std::size_t at = std::min({from, buffer.line_of(caret.low()), buffer.lines() - 1}) + 2;
    if (at <= lines_.size()) {
        const auto place = lines_.begin() + static_cast<std::ptrdiff_t>(at);
        if (buffer.lines() > count) lines_.insert(place, buffer.lines() - count, TextSync::Line{});
        else lines_.erase(place, place + static_cast<std::ptrdiff_t>(std::min(count - buffer.lines(), lines_.size() - at)));
    }
    undone_.clear();
    while (!records_.empty() && records_.back().to >= buffer.position()) records_.pop_back();
    script_.editor().script_changed(); // a copy for after a crash is due some time after the last change
    if (state_ == State::clash) return true;
    state_ = State::waiting;
    look_soon(250);
    return true;
}

void ScriptText::remember() {
    const std::uint64_t hash = hash64(buffer.text());
    std::erase_if(known_, [&](const Known& k) { return k.hash == hash && k.size == buffer.size(); });
    if (known_.size() >= 200) known_.erase(known_.begin());
    known_.push_back({hash, buffer.size(), script_.graph(), lines_});
}

void ScriptText::look_soon(int ms) {
    due_ = true;
    at_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
}

bool ScriptText::can_undo() const { return buffer.position() > 0 || script_.document().history().can_undo(); }
bool ScriptText::can_redo() const { return buffer.position() < buffer.steps() || script_.document().history().can_redo(); }

std::string ScriptText::text_before(std::size_t position) const {
    TextBuffer copy = buffer;
    std::size_t at = 0;
    while (copy.position() > position && copy.undo(at)) {}
    return copy.text();
}

void ScriptText::undo() {
    if (buffer.position() == 0) return script_.editor().undo_script();
    buffer.undo(caret.at);
    caret.anchor = caret.at;
    const std::size_t now = buffer.position();
    if (!records_.empty() && now < records_.back().to) {
        const Record r = records_.back();
        if (script_.document().history().state() == r.state) {
            // The nodes go back as they were, with everything that text does not say.
            records_.pop_back();
            undone_.push_back(r);
            script_.undo();
            base_ = now == r.from ? buffer.text() : text_before(r.from);
            base_position_ = r.from;
            base_version_ = script_.document().version();
        }
    }
    if (state_ == State::clash && buffer.text() != base_) return;
    problems_.clear();
    state_ = State::waiting;
    look_soon(0);
}

void ScriptText::redo() {
    if (buffer.position() >= buffer.steps()) return script_.editor().redo_script();
    buffer.redo(caret.at);
    caret.anchor = caret.at;
    if (!undone_.empty() && undone_.back().to == buffer.position() && base_position_ == undone_.back().from && script_.document().history().can_redo()) {
        const Record r = undone_.back();
        undone_.pop_back();
        script_.redo();
        if (script_.document().history().state() == r.state) {
            records_.push_back(r);
            base_ = buffer.text(), base_position_ = r.to;
            base_version_ = script_.document().version();
        } else {
            script_.undo();
            base_version_ = script_.document().version();
        }
    }
    if (state_ == State::clash && buffer.text() != base_) return;
    problems_.clear();
    state_ = State::waiting;
    look_soon(0);
}

void ScriptText::forget() {
    ++opened_;
    buffer.set("");
    caret = {};
    base_.clear(), base_version_ = 0, base_position_ = 0;
    records_.clear(), undone_.clear(), lines_.clear(), problems_.clear(), known_.clear();
    state_ = State::in_step;
    due_ = false;
    job_.reset();
    after_.clear();
    restored_.reset();
    wanted_ = false;
}

std::string ScriptText::why() const {
    if (state_ == State::broken && !problems_.empty()) return "Line " + std::to_string(problems_.back().line) + ": " + problems_.back().message;
    if (state_ == State::owned) return "Line " + std::to_string(line_) + " is written by a node, and the text says something else.";
    if (state_ == State::clash) return "The nodes changed at the same place.";
    return {};
}

void ScriptText::take_apart() {
    if (state_ != State::owned || !can_take_apart_) return;
    apart_ = true;
    state_ = State::waiting;
    look_soon(0);
}

void ScriptText::use_nodes() {
    const std::string text = for_view(script_.checked().version == script_.document().version() ? script_.checked().compiled.text : compile_graph(script_.graph(), *script_.catalogue, script_.editor().game()).text);
    const std::size_t at = moved_place(buffer.text(), text, caret.at);
    buffer.end_row();
    buffer.replace(0, buffer.size(), text, caret.at, at);
    buffer.end_row();
    caret = {at, at};
    base_ = text, base_version_ = script_.document().version(), base_position_ = buffer.position();
    problems_.clear();
    state_ = State::waiting; // to know the lines
    look_soon(0);
}

void ScriptText::use_text() {
    if (state_ != State::clash) return;
    // What the nodes say now is what it changes.
    base_version_ = script_.document().version();
    apart_ = true;
    state_ = State::waiting;
    look_soon(0);
}

TextSync::Line ScriptText::line_info(std::size_t line) const { return lines_known() && line + 1 < lines_.size() ? lines_[line + 1] : TextSync::Line{}; }

std::vector<std::uint32_t> ScriptText::lines_of(NodeId node) const {
    std::vector<std::uint32_t> out;
    if (!lines_known() || !node) return out;
    for (std::size_t i = 1; i < lines_.size(); ++i) if (lines_[i].node == node) out.push_back(static_cast<std::uint32_t>(i - 1));
    return out;
}

std::optional<std::uint32_t> ScriptText::line_written(std::uint32_t compiled_line) const {
    if (!lines_known() || compiled_line == 0) return std::nullopt;
    for (std::size_t i = 1; i < lines_.size(); ++i) if (lines_[i].written == compiled_line) return static_cast<std::uint32_t>(i);
    return std::nullopt;
}

double ScriptText::seconds_to_update() const {
    if (!due_ || job_) return -1;
    return std::max(std::chrono::duration<double>(at_ - std::chrono::steady_clock::now()).count(), 0.0);
}

bool ScriptText::settle(std::function<void()> then) {
    if (state_ != State::waiting) return false;
    after_.push_back(std::move(then));
    look_soon(0);
    return true;
}

void ScriptText::finished() {
    if (state_ == State::waiting) return;
    // One of them may write in this list again.
    for (const auto& then : std::exchange(after_, {})) then();
}

void ScriptText::show(std::string text) {
    caret.at = moved_place(buffer.text(), text, caret.at);
    caret.anchor = caret.at;
    buffer.set(std::move(text));
    records_.clear(), undone_.clear();
    base_position_ = 0;
}

void ScriptText::update() {
    GraphDocument& document = script_.document();
    const ScriptSession::Checked& checked = script_.checked();
    // Something else changed the graph: a node, undo, an idea, another program.
    if (!wanted_ && state_ == State::in_step && !due_) return;
    if (base_version_ != document.version() && !document.previewing() && checked.version == document.version() && !job_) {
        std::string text = for_view(checked.compiled.text);
        const bool own = buffer.text() != base_;
        base_version_ = document.version();
        known_.clear();
        if (!own) {
            if (text != buffer.text()) show(text);
            base_ = std::move(text);
            lines_ = checked.lines, lines_for_ = buffer.version();
            remember();
            state_ = State::in_step;
            problems_.clear();
            finished();
        } else if (text == base_) {
            if (state_ != State::broken && state_ != State::clash) look_soon(0);
        } else if (auto both = join_texts(base_, buffer.text(), text)) {
            show(std::move(*both));
            base_ = std::move(text);
            state_ = State::waiting;
            look_soon(0);
        } else {
            base_ = std::move(text);
            state_ = State::clash;
            due_ = false;
            finished();
        }
    }
    if (restored_ && base_version_ == document.version()) {
        const std::string text = std::move(*restored_);
        restored_.reset();
        if (text != buffer.text()) edit([&](TextBuffer& b, TextCaret& c) { b.replace(0, b.size(), text, c.at, 0), c = {}; });
    }
    if (!due_ || job_ || document.previewing() || std::chrono::steady_clock::now() < at_) return;
    if (base_version_ != document.version()) return; // the check of the graph comes first
    due_ = false;
    struct Work {
        Graph graph;
        std::string text;
        std::shared_ptr<const ScriptCatalogue> catalogue;
        GameKind game{};
        bool apart = false;
        TextSync out;
    };
    const auto work = std::make_shared<Work>();
    work->graph = document.graph();
    work->text = for_file(buffer.text(), work->graph.newline);
    work->catalogue = script_.catalogue;
    work->game = script_.editor().game();
    work->apart = std::exchange(apart_, false);
    job_ = script_.editor().jobs.submit("Read the script", [this, work, opened = opened_, of = document.version(), typed = buffer.version(), &back = script_.editor().jobs](Job&) {
        work->out = sync_text(work->graph, work->text, *work->catalogue, work->game, work->apart);
        back.post_to_main([this, work, opened, of, typed] {
            if (opened != opened_) return;
            job_.reset();
            if (script_.document().version() != of) return look_soon(0); // later, with the new graph
            if (buffer.version() != typed) {
                if (!due_) look_soon(100);
                return;
            }
            take(std::move(work->out));
        });
    });
}

void ScriptText::take(TextSync result) {
    problems_ = std::move(result.problems);
    owner_ = result.owner, line_ = result.line, can_take_apart_ = result.can_take_apart;
    if (result.state == TextSync::State::broken) state_ = State::broken;
    else if (result.state == TextSync::State::owned) state_ = State::owned;
    else {
        GraphDocument& document = script_.document();
        const std::uint64_t before = document.version();
        const std::size_t from = base_position_;
        if (result.replaced) {
            // Lines elsewhere changed with it. That belongs to the same step.
            const std::string text = for_view(result.text);
            if (text != buffer.text()) {
                const std::size_t at = moved_place(buffer.text(), text, caret.at);
                std::size_t begin = 0, end = 0;
                const std::string& was = buffer.text();
                const std::size_t most = std::min(was.size(), text.size());
                while (begin < most && was[begin] == text[begin]) ++begin;
                while (end < most - begin && was[was.size() - 1 - end] == text[text.size() - 1 - end]) ++end;
                buffer.end_row();
                buffer.replace(begin, was.size() - end, std::string_view(text).substr(begin, text.size() - end - begin), caret.at, at);
                buffer.end_row();
                caret = {at, at};
            }
        }
        const std::uint64_t hash = hash64(buffer.text());
        for (const Known& k : known_) if (k.hash == hash && k.size == buffer.size()) result.graph = k.graph, result.lines = k.lines;
        lines_ = std::move(result.lines), lines_for_ = buffer.version();
        state_ = State::in_step;
        script_.edit("Write script", [&](Graph& g) {
            const NodeId next = g.next_id;
            g = std::move(result.graph);
            g.next_id = std::max(g.next_id, next);
            return Status{};
        });
        base_ = buffer.text(), base_position_ = buffer.position();
        base_version_ = document.version();
        if (document.version() != before) records_.push_back({from, base_position_, document.history().state()});
        remember();
        buffer.end_row(); // what is typed after this is another step
    }
    ++script_.version;
    finished();
}

} // namespace spline
