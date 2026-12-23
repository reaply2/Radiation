#include "script/script.h"

#include "core/platform.h"

#include <algorithm>

namespace spline {

namespace {

// The game compares signed characters with 32, so bytes above 127 end a word
// like a space does (SkipWhitespace and COM_ParseExt in q_shared.c).
bool is_space(char c) { return static_cast<signed char>(c) <= ' '; }

struct Word {
    std::string text;
    std::size_t begin = 0, end = 0; // in the file
    std::uint32_t line = 0;
    std::vector<std::string> comments; // before it
    std::vector<bool> comment_on_line; // on the line where the search began
    bool found = false;
    bool closed = true; // false for a quote without an end
};

class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}

    // With same_line, stops at the end of the line, as COM_ParseExt does without line breaks.
    Word next(bool same_line = false) {
        Word word;
        bool line_ended = false;
        while (true) {
            while (at_ < text_.size() && is_space(text_[at_])) {
                if (text_[at_] == '\n') ++line_, line_ended = true;
                ++at_;
            }
            if (at_ >= text_.size() || (line_ended && same_line)) return word;
            const bool line_comment = text_.compare(at_, 2, "//") == 0, block_comment = text_.compare(at_, 2, "/*") == 0;
            if (!line_comment && !block_comment) break;
            const std::size_t start = at_;
            if (line_comment) {
                at_ = std::min(text_.find('\n', at_), text_.size());
            } else {
                const std::size_t end = text_.find("*/", at_ + 2);
                at_ = end == std::string_view::npos ? text_.size() : end + 2;
                line_ += static_cast<std::uint32_t>(std::count(text_.begin() + static_cast<std::ptrdiff_t>(start), text_.begin() + static_cast<std::ptrdiff_t>(at_), '\n'));
            }
            std::string comment(text_.substr(start, at_ - start));
            while (!comment.empty() && is_space(comment.back())) comment.pop_back();
            word.comments.push_back(std::move(comment));
            word.comment_on_line.push_back(!line_ended);
        }
        word.found = true;
        word.begin = at_;
        word.line = line_;
        if (text_[at_] == '"') quoted(word);
        else {
            do word.text += text_[at_++];
            while (at_ < text_.size() && !is_space(text_[at_]));
        }
        word.end = at_;
        if (word.text.size() > 1023) word.text.resize(1023); // MAX_TOKEN_CHARS
        return word;
    }
    std::size_t place() const { return at_; }
    std::uint32_t line() const { return line_; }

private:
    char take() {
        if (at_ >= text_.size()) return '\0';
        const char c = text_[at_++];
        if (c == '\n') ++line_;
        return c;
    }
    bool inner_quote(char c) const { return c == '\\' && at_ < text_.size() && text_[at_] == '"'; }

    void quoted(Word& word) {
        ++at_;
        while (true) {
            char c = take();
            if (inner_quote(c)) {
                word.text += '"';
                ++at_;
                while (true) {
                    c = take();
                    if (c == '\0') break;
                    if (inner_quote(c)) {
                        word.text += '"';
                        ++at_;
                        c = take();
                        break;
                    }
                    word.text += c;
                }
            }
            if (c == '\0') {
                word.closed = false;
                return;
            }
            if (c == '"') return;
            word.text += c;
        }
    }

    std::string_view text_;
    std::size_t at_ = 0;
    std::uint32_t line_ = 1;
};

} // namespace

bool takes_keys(std::string_view action) { return iequals(action, "set") || iequals(action, "create") || iequals(action, "delete"); }

std::string ScriptHandler::param() const {
    std::string out;
    for (const std::string& p : params) {
        if (!out.empty()) out += ' ';
        out += p;
    }
    return out;
}

bool ScriptAction::same_meaning(const ScriptAction& other) const {
    return iequals(name, other.name) && args == other.args && comments == other.comments && side_comment == other.side_comment;
}

bool ScriptHandler::same_meaning(const ScriptHandler& other) const {
    return iequals(event, other.event) && param() == other.param() && end_comments == other.end_comments &&
           std::equal(actions.begin(), actions.end(), other.actions.begin(), other.actions.end(), [](const ScriptAction& a, const ScriptAction& b) { return a.same_meaning(b); });
}

const ScriptBlock* Script::find(std::string_view name) const {
    for (const ScriptBlock& block : blocks) {
        if (iequals(block.name, name)) return &block;
    }
    return nullptr;
}

ParsedScript parse_script(std::string_view text) {
    ParsedScript out;
    Script& script = out.script;
    if (text.size() > max_script_size) {
        out.problems.push_back({Severity::error, "The script is larger than 4 MB, which is more than this editor reads.", 0, 0});
        script.tail = text;
        script.broken = true;
        return out;
    }
    if (const std::size_t nul = text.find('\0'); nul != std::string_view::npos) {
        out.problems.push_back({Severity::error, "The script holds a zero byte. The game stops reading there.", static_cast<std::uint32_t>(1 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(nul), '\n')), 0});
        script.tail = text;
        script.broken = true;
        return out;
    }
    if (text.find("\r\n") != std::string_view::npos) script.newline = "\r\n";

    Reader reader(text);
    std::size_t kept = 0; // everything before this is stored
    const auto fail = [&](std::uint32_t line, std::string message) {
        out.problems.push_back({Severity::error, std::move(message), line, 0});
        script.broken = true;
        script.tail = text.substr(kept);
    };
    while (true) {
        Word word = reader.next();
        if (!word.found) break;
        const std::size_t begin = word.begin;
        if (word.text.empty() || word.text[0] == '{' || word.text[0] == '}') {
            fail(word.line, "Found '" + word.text + "' where the script name of an entity should stand.");
            return out;
        }
        ScriptBlock block;
        block.line = word.line;
        block.lead = text.substr(kept, begin - kept);
        while (word.found && iequals(word.text, "entity")) word = reader.next(); // the game skips this word
        block.name = word.text;
        const Word open = reader.next();
        if (!word.found || !open.found || open.text.empty() || open.text[0] != '{') {
            fail(word.line, "Expected '{' after '" + block.name + "'.");
            return out;
        }
        block.head = text.substr(begin, open.end - begin);
        std::size_t inside = open.end;
        while (true) {
            word = reader.next();
            if (!word.found || word.text.empty()) {
                fail(block.line, "The block '" + block.name + "' has no closing '}'.");
                return out;
            }
            if (word.text[0] == '}') break;
            if (word.text[0] == '{') {
                fail(word.line, "Found '{' where an event should stand.");
                return out;
            }
            ScriptHandler handler;
            handler.event = word.text;
            handler.line = word.line;
            handler.lead = text.substr(inside, word.begin - inside);
            const std::size_t start = word.begin;
            std::vector<std::string> waiting; // comments for the next action
            const auto keep = [&](Word& w) { std::move(w.comments.begin(), w.comments.end(), std::back_inserter(waiting)); };
            while (true) {
                word = reader.next();
                keep(word);
                if (!word.found || word.text.empty()) {
                    fail(handler.line, "The event '" + handler.event + "' has no '{'.");
                    return out;
                }
                if (word.text[0] == '{') break;
                handler.params.push_back(word.text);
            }
            while (true) {
                word = reader.next();
                keep(word);
                if (!word.found || word.text.empty()) {
                    fail(handler.line, "The event '" + handler.event + "' has no closing '}'.");
                    return out;
                }
                if (word.text[0] == '}') break;
                ScriptAction action;
                action.name = word.text;
                action.line = word.line;
                action.comments = std::exchange(waiting, {});
                const bool keys = takes_keys(action.name);
                if (keys) {
                    word = reader.next();
                    keep(word);
                    if (!word.found || word.text.empty() || word.text[0] != '{') {
                        fail(action.line, "'" + action.name + "' needs a '{' and keys after it.");
                        return out;
                    }
                }
                while (true) {
                    word = reader.next(!keys);
                    if (!word.closed) {
                        fail(word.line, "A quote is not closed.");
                        return out;
                    }
                    if (keys) {
                        keep(word);
                        if (!word.found) {
                            fail(action.line, "The keys of '" + action.name + "' have no closing '}'.");
                            return out;
                        }
                        if (!word.text.empty() && word.text[0] == '}') break;
                    } else {
                        for (std::size_t i = 0; i < word.comments.size(); ++i) {
                            // A comment between settings moves to the end of the line.
                            if (word.comment_on_line[i]) action.side_comment += (action.side_comment.empty() ? "" : " ") + word.comments[i];
                            else waiting.push_back(word.comments[i]);
                        }
                        if (!word.found) break;
                        if (word.text.empty()) {
                            // An empty "" ends the settings, and the game reads the rest as the next action.
                            out.problems.push_back({Severity::warning, "The empty \"\" ends the settings of '" + action.name + "' here.", word.line, 0});
                            break;
                        }
                        if (word.text[0] == '}' && word.text.size() == 1) out.problems.push_back({Severity::warning, "This '}' stands on the line of '" + action.name + "', so the game reads it as a setting and not as the end. Put it on its own line.", word.line, 0});
                    }
                    action.args.push_back(std::move(word.text));
                }
                handler.actions.push_back(std::move(action));
            }
            handler.end_comments = std::move(waiting);
            handler.raw = text.substr(start, reader.place() - start);
            inside = reader.place();
            block.handlers.push_back(std::move(handler));
        }
        block.tail = text.substr(inside, word.begin - inside);
        block.close = text.substr(word.begin, word.end - word.begin);
        kept = word.end;
        script.blocks.push_back(std::move(block));
    }
    script.tail = text.substr(kept);
    return out;
}

std::string quote_script_word(std::string_view word) {
    bool quote = word.empty() || word[0] == '"' || word.starts_with("//") || word.starts_with("/*");
    for (const char c : word) quote |= is_space(c);
    if (!quote) return std::string(word);
    std::string out = "\"";
    const auto quotes = std::count(word.begin(), word.end(), '"');
    std::ptrdiff_t seen = 0;
    for (const char c : word) {
        if (c != '"') {
            out += c;
        } else if (++seen == quotes && quotes % 2 == 1) {
            out += '\''; // the game cannot hold an odd number of quotes
        } else {
            out += "\\\"";
        }
    }
    return out + '"';
}

std::string action_text(const ScriptAction& action) {
    std::string out = quote_script_word(action.name);
    const bool keys = takes_keys(action.name);
    if (keys) out += " {";
    for (const std::string& arg : action.args) out += ' ' + quote_script_word(arg);
    if (keys) out += " }";
    return out;
}

std::vector<std::string> split_script_words(std::string_view line) {
    std::vector<std::string> out;
    Reader reader(line);
    for (Word word = reader.next(true); word.found && !word.text.empty(); word = reader.next(true)) out.push_back(std::move(word.text));
    return out;
}

std::string write_script(const Script& script, std::vector<ScriptLines>* lines) {
    std::string out;
    std::uint32_t line = 1;
    const std::string& nl = script.newline;
    const auto put = [&](std::string_view text) {
        out += text;
        line += static_cast<std::uint32_t>(std::count(text.begin(), text.end(), '\n'));
    };
    const auto mark = [&](std::uint32_t block, std::uint32_t handler, std::int32_t action) {
        if (!lines) return;
        if (lines->size() <= line) lines->resize(line + 1, {UINT32_MAX, UINT32_MAX, -2});
        (*lines)[line] = {block, handler, action};
    };
    if (lines) lines->clear();
    // Words need a space between them, except after a comment or a quote.
    const auto apart = [&] { return out.empty() || is_space(out.back()) || out.ends_with("*/") || out.back() == '"'; };
    const auto on_new_line = [&] { return out.empty() || out.back() == '\n'; };
    for (std::uint32_t b = 0; b < script.blocks.size(); ++b) {
        const ScriptBlock& block = script.blocks[b];
        put(block.lead);
        if (block.head.empty()) {
            if (!on_new_line()) put(nl);
            if (block.lead.empty() && !out.empty()) put(nl);
            mark(b, UINT32_MAX, -2);
            put(quote_script_word(block.name) + nl + "{");
        } else {
            if (!apart()) put(nl);
            mark(b, UINT32_MAX, -2);
            put(block.head);
        }
        for (std::uint32_t h = 0; h < block.handlers.size(); ++h) {
            const ScriptHandler& handler = block.handlers[h];
            put(handler.lead);
            if (!handler.raw.empty()) {
                if (!apart()) put(nl);
                const std::uint32_t first = line;
                mark(b, h, -1);
                put(handler.raw);
                if (lines) {
                    for (std::uint32_t a = 0; a < handler.actions.size(); ++a) {
                        const std::uint32_t at = first + (handler.actions[a].line - handler.line);
                        if (lines->size() <= at) lines->resize(at + 1, {UINT32_MAX, UINT32_MAX, -2});
                        (*lines)[at] = {b, h, static_cast<std::int32_t>(a)};
                    }
                }
                continue;
            }
            if (handler.lead.empty()) put(h == 0 ? nl : nl + nl);
            if (on_new_line()) put("\t");
            else if (!is_space(out.back())) put(nl + "\t");
            mark(b, h, -1);
            put(quote_script_word(handler.event));
            for (const std::string& p : handler.params) put(" " + quote_script_word(p));
            put(nl + "\t{" + nl);
            for (std::uint32_t a = 0; a < handler.actions.size(); ++a) {
                const ScriptAction& action = handler.actions[a];
                for (const std::string& comment : action.comments) put("\t\t" + comment + nl);
                mark(b, h, static_cast<std::int32_t>(a));
                put("\t\t" + quote_script_word(action.name));
                if (takes_keys(action.name)) {
                    if (!action.side_comment.empty()) put(" " + action.side_comment);
                    put(nl + "\t\t{" + nl);
                    for (std::size_t i = 0; i < action.args.size(); i += 2) {
                        mark(b, h, static_cast<std::int32_t>(a));
                        put("\t\t\t" + quote_script_word(action.args[i]));
                        if (i + 1 < action.args.size()) put(" " + quote_script_word(action.args[i + 1]));
                        put(nl);
                    }
                    put("\t\t}" + nl);
                    continue;
                }
                for (const std::string& arg : action.args) put(" " + quote_script_word(arg));
                if (!action.side_comment.empty()) put(" " + action.side_comment);
                put(nl);
            }
            for (const std::string& comment : handler.end_comments) put("\t\t" + comment + nl);
            put("\t}");
        }
        put(block.tail);
        if (!apart()) put(nl);
        put(block.close);
    }
    if (!script.tail.empty() && !script.blocks.empty() && !is_space(script.tail.front()) && !apart()) put(nl);
    put(script.tail);
    if (script.tail.empty() && !out.empty() && !script.blocks.empty() && script.blocks.back().head.empty()) put(nl);
    return out;
}

bool same_meaning(const Script& a, const Script& b, std::string* reason) {
    const auto differ = [&](std::string text) {
        if (reason) *reason = std::move(text);
        return false;
    };
    if (a.blocks.size() != b.blocks.size()) return differ("the number of blocks differs");
    if (a.broken != b.broken) return differ("only one can be read to its end");
    for (std::size_t i = 0; i < a.blocks.size(); ++i) {
        const ScriptBlock &x = a.blocks[i], &y = b.blocks[i];
        if (!iequals(x.name, y.name)) return differ("block " + std::to_string(i + 1) + " is '" + x.name + "' in one and '" + y.name + "' in the other");
        if (x.handlers.size() != y.handlers.size()) return differ("the number of events in '" + x.name + "' differs");
        for (std::size_t h = 0; h < x.handlers.size(); ++h) {
            if (!x.handlers[h].same_meaning(y.handlers[h])) return differ("the event '" + x.handlers[h].event + " " + x.handlers[h].param() + "' in '" + x.name + "' differs");
        }
    }
    return true;
}

} // namespace spline
