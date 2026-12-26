#include "script/text_code.h"

#include "core/platform.h"
#include "script/assist.h"

#include <algorithm>
#include <set>

namespace spline {

using Level = TextPlace::Level;

namespace {

// As in script.cpp: the game compares signed characters with 32.
bool is_space(char c) { return static_cast<signed char>(c) <= ' '; }

// Which level comes after a word. The game looks only at its first letter.
Level after_word(Level level, char first, bool empty) {
    const bool open = first == '{', close = first == '}';
    switch (level) {
    case Level::script: return open || close ? Level::script : Level::open;
    case Level::open: return open ? Level::event : Level::open;
    case Level::event: return close ? Level::script : open ? Level::event : Level::event_open;
    case Level::event_open: return open ? Level::action : Level::event_open;
    case Level::action: return close ? Level::event : Level::args;
    case Level::args: return empty ? Level::action : Level::args;
    case Level::keys_open: return open ? Level::key : Level::args;
    case Level::key: return close ? Level::action : Level::value;
    case Level::value: return close ? Level::action : Level::key;
    }
    return level;
}

// Does the game take such a word as a bracket here? Elsewhere it is a name like any other.
bool is_bracket(Level level, char first) {
    switch (level) {
    case Level::script:
    case Level::event: return first == '{' || first == '}';
    case Level::open:
    case Level::event_open:
    case Level::keys_open: return first == '{';
    case Level::action:
    case Level::key:
    case Level::value: return first == '}';
    case Level::args: return false;
    }
    return false;
}

// With `whole`, the line ends here, or else only what stands before a place is read.
TextPlace scan(std::string_view line, TextPlace p, std::vector<TextPiece>* pieces, bool whole) {
    std::size_t at = 0;
    const auto put = [&](std::size_t begin, Ink ink, bool quoted, bool closed) {
        if (pieces) pieces->push_back({static_cast<std::uint32_t>(begin), static_cast<std::uint32_t>(at), ink, p.level, quoted, closed});
    };
    const auto quote = [&](std::size_t begin) { // from the first letter in it
        while (at < line.size()) {
            if (line[at] == '\\' && at + 1 < line.size() && line[at + 1] == '"') p.inner = !p.inner, at += 2;
            else if (line[at] == '"' && !p.inner) {
                ++at;
                p.quote = false;
                break;
            } else ++at;
        }
        const bool bracket = !p.quote && begin + 2 < at && line[begin] == '"' && is_bracket(p.level, line[begin + 1]);
        put(begin, bracket ? Ink::brace : Ink::plain, true, !p.quote);
        // Its first letter only matters when it began on this line.
        if (!p.quote) {
            const bool here = begin < at && line[begin] == '"';
            const char first = here && begin + 1 < at - 1 ? line[begin + 1] : 'x';
            const std::string_view word = here ? line.substr(begin + 1, at - begin - 2) : std::string_view();
            if (p.level == Level::action && takes_keys(word)) p.level = Level::keys_open;
            else if (p.level != Level::script || !iequals(word, "entity")) p.level = after_word(p.level, first, here && at - begin == 2);
        }
    };
    if (p.comment) {
        const std::size_t end = line.find("*/");
        at = end == std::string_view::npos ? line.size() : end + 2;
        p.comment = end == std::string_view::npos;
        put(0, Ink::comment, false, !p.comment);
    } else if (p.quote) {
        quote(0);
    }
    while (true) {
        while (at < line.size() && is_space(line[at])) ++at;
        if (at >= line.size()) break;
        const std::size_t begin = at;
        if (line.compare(at, 2, "//") == 0) {
            at = line.size();
            put(begin, Ink::comment, false, true);
            break;
        }
        if (line.compare(at, 2, "/*") == 0) {
            const std::size_t end = line.find("*/", at + 2);
            at = end == std::string_view::npos ? line.size() : end + 2;
            p.comment = end == std::string_view::npos;
            put(begin, Ink::comment, false, !p.comment);
            continue;
        }
        if (line[at] == '"') {
            ++at;
            p.quote = true, p.inner = false;
            quote(begin);
            continue;
        }
        while (at < line.size() && !is_space(line[at])) ++at;
        const std::string_view word = line.substr(begin, at - begin);
        put(begin, is_bracket(p.level, word[0]) ? Ink::brace : Ink::plain, false, true);
        if (p.level == Level::action && takes_keys(word)) p.level = Level::keys_open;
        else if (p.level == Level::script && iequals(word, "entity")) continue; // the game skips this word
        else p.level = after_word(p.level, word[0], false);
    }
    if (whole && !p.comment && !p.quote && p.level == Level::args) p.level = Level::action;
    return p;
}

// The word without its quotes, as the game reads it.
std::string plain_word(std::string_view word) {
    if (word.empty() || word[0] != '"') return std::string(word);
    word.remove_prefix(1);
    if (!word.empty() && word.back() == '"' && !(word.size() > 1 && word[word.size() - 2] == '\\')) word.remove_suffix(1);
    std::string out;
    for (std::size_t i = 0; i < word.size(); ++i) {
        if (word[i] == '\\' && i + 1 < word.size() && word[i + 1] == '"') ++i;
        out += word[i];
    }
    return out;
}

Ink ink_of(const ScriptArg* arg, const ScriptOption* option) {
    if (!arg) return option ? Ink::option : Ink::plain;
    switch (arg->type) {
    case ArgType::word:
    case ArgType::choice: return Ink::option;
    case ArgType::integer:
    case ArgType::number:
    case ArgType::milliseconds:
    case ArgType::boolean:
    case ArgType::bit:
    case ArgType::team:
    case ArgType::objective:
    case ArgType::accum:
    case ArgType::globalaccum: return Ink::number;
    case ArgType::text:
    case ArgType::message:
    case ArgType::rest: return Ink::text;
    case ArgType::entity:
    case ArgType::marker:
    case ArgType::scriptname:
    case ArgType::trigger:
    case ArgType::spline:
    case ArgType::spawnarea:
    case ArgType::speaker:
    case ArgType::goal:
    case ArgType::cvar:
    case ArgType::variable: return Ink::name;
    case ArgType::sound:
    case ArgType::model:
    case ArgType::shader: return Ink::file;
    case ArgType::ignored: return Ink::plain;
    }
    return Ink::plain;
}

std::string tabs(int n) { return std::string(static_cast<std::size_t>(std::max(n, 0)), '\t'); }

} // namespace

TextPlace read_text_line(std::string_view line, TextPlace from, std::vector<TextPiece>* pieces, const ScriptCatalogue* catalogue, GameKind game) {
    if (pieces) pieces->clear();
    const TextPlace to = scan(line, from, pieces, true);
    if (!pieces || !catalogue || catalogue->empty()) return to;
    const auto word = [&](const TextPiece& p) { return plain_word(line.substr(p.begin, p.end - p.begin)); };
    for (std::size_t i = 0; i < pieces->size(); ++i) {
        TextPiece& p = (*pieces)[i];
        if (p.ink != Ink::plain) continue;
        switch (p.level) {
        case Level::script: p.ink = Ink::script; break;
        case Level::event: {
            const EventInfo* info = catalogue->event(word(p));
            p.ink = !info ? Ink::unknown : info->in(game) ? Ink::event : Ink::elsewhere;
            break;
        }
        case Level::event_open: p.ink = Ink::param; break;
        case Level::action: {
            const std::string name = word(p);
            const ActionInfo* info = catalogue->action(name);
            p.ink = !info ? Ink::unknown : info->in(game) ? Ink::action : Ink::elsewhere;
            if (!info) break;
            std::vector<std::string> args;
            std::vector<std::size_t> places;
            for (std::size_t k = i + 1; k < pieces->size() && ((*pieces)[k].level == Level::args || (*pieces)[k].ink == Ink::comment); ++k) {
                if ((*pieces)[k].level == Level::args && (*pieces)[k].ink == Ink::plain) args.push_back(word((*pieces)[k])), places.push_back(k);
            }
            for (const ReadArgs::Part& part : ScriptCatalogue::read_args(*info, args).parts) (*pieces)[places[part.place]].ink = ink_of(part.arg, part.option);
            break;
        }
        case Level::key: p.ink = Ink::key; break;
        case Level::value: p.ink = Ink::value; break;
        default: break;
        }
    }
    return to;
}

// ---- The text

std::string_view TextBuffer::line(std::size_t i) const {
    const std::size_t begin = begins_[i], end = i + 1 < begins_.size() ? begins_[i + 1] - 1 : text_.size();
    return std::string_view(text_).substr(begin, end - begin);
}

std::size_t TextBuffer::line_of(std::size_t at) const { return static_cast<std::size_t>(std::upper_bound(begins_.begin(), begins_.end(), at) - begins_.begin()) - 1; }

void TextBuffer::set(std::string text) {
    text_ = std::move(text);
    begins_ = {0};
    for (std::size_t i = 0; i < text_.size(); ++i) if (text_[i] == '\n') begins_.push_back(i + 1);
    places_.assign(begins_.size(), {});
    for (std::size_t i = 0; i + 1 < begins_.size(); ++i) places_[i + 1] = scan(line(i), places_[i], nullptr, true);
    ++version_;
    forget_steps();
}

void TextBuffer::forget_steps() { steps_.clear(), position_ = 0, fresh_ = true, in_step_ = false; }

void TextBuffer::put(std::size_t at, std::size_t count, std::string_view with) {
    const std::size_t first = line_of(at), last = line_of(at + count);
    text_.replace(at, count, with);
    std::vector<std::size_t> now;
    for (std::size_t i = 0; i < with.size(); ++i) if (with[i] == '\n') now.push_back(at + i + 1);
    const std::ptrdiff_t moved = static_cast<std::ptrdiff_t>(with.size()) - static_cast<std::ptrdiff_t>(count);
    for (std::size_t i = last + 1; i < begins_.size(); ++i) begins_[i] = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(begins_[i]) + moved);
    const auto gone = static_cast<std::ptrdiff_t>(first + 1), till = static_cast<std::ptrdiff_t>(last + 1);
    begins_.erase(begins_.begin() + gone, begins_.begin() + till);
    begins_.insert(begins_.begin() + gone, now.begin(), now.end());
    places_.erase(places_.begin() + gone, places_.begin() + till);
    places_.insert(places_.begin() + gone, now.size(), {});
    // On until a line begins as it did before.
    for (std::size_t i = first; i + 1 < begins_.size(); ++i) {
        const TextPlace next = scan(line(i), places_[i], nullptr, true);
        if (i >= first + now.size() && places_[i + 1] == next) break;
        places_[i + 1] = next;
    }
    ++version_;
}

void TextBuffer::replace(std::size_t begin, std::size_t end, std::string_view with, std::size_t caret_before, std::size_t caret_after, int row) {
    begin = std::min(begin, text_.size()), end = std::clamp(end, begin, text_.size());
    if (begin == end && with.empty()) return;
    Change change{begin, text_.substr(begin, end - begin), std::string(with)};
    put(begin, end - begin, with);
    steps_.resize(position_);
    const bool same = !steps_.empty() && !fresh_ && (joined_ > 0 ? in_step_ : row != 0 && steps_.back().row == row && steps_.back().after == caret_before);
    if (same) {
        Step& step = steps_.back();
        // Letters that follow each other are one change.
        Change& last = step.changes.back();
        if (change.was.empty() && last.at + last.now.size() == change.at) last.now += change.now;
        else step.changes.push_back(std::move(change));
        step.after = caret_after;
    } else {
        steps_.push_back({{std::move(change)}, caret_before, caret_after, row});
        position_ = steps_.size();
    }
    fresh_ = false;
    in_step_ = joined_ > 0;
}

bool TextBuffer::undo(std::size_t& caret) {
    if (position_ == 0) return false;
    const Step& step = steps_[--position_];
    for (std::size_t i = step.changes.size(); i-- > 0;) put(step.changes[i].at, step.changes[i].now.size(), step.changes[i].was);
    caret = step.before;
    fresh_ = true;
    return true;
}

bool TextBuffer::redo(std::size_t& caret) {
    if (position_ >= steps_.size()) return false;
    const Step& step = steps_[position_++];
    for (const Change& c : step.changes) put(c.at, c.was.size(), c.now);
    caret = step.after;
    fresh_ = true;
    return true;
}

std::size_t TextBuffer::next(std::size_t at) const {
    if (at >= text_.size()) return text_.size();
    const auto c = static_cast<unsigned char>(text_[at]);
    const std::size_t size = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    for (std::size_t i = 1; i < size; ++i) {
        if (at + i >= text_.size() || (static_cast<unsigned char>(text_[at + i]) & 0xC0) != 0x80) return at + 1;
    }
    return at + size;
}

std::size_t TextBuffer::before(std::size_t at) const {
    if (at == 0) return 0;
    for (std::size_t back = 1; back <= 4 && back <= at; ++back) if (next(at - back) == at) return at - back;
    return at - 1;
}

namespace {
bool is_word(char c) { return static_cast<unsigned char>(c) >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
} // namespace

std::size_t TextBuffer::word_end(std::size_t at) const {
    while (at < text_.size() && is_space(text_[at]) && text_[at] != '\n') ++at;
    if (at >= text_.size() || text_[at] == '\n') return std::min(at + (at < text_.size() && (at == 0 || is_space(text_[at - 1])) ? 1 : 0), text_.size());
    const bool word = is_word(text_[at]);
    while (at < text_.size() && !is_space(text_[at]) && is_word(text_[at]) == word) ++at;
    return at;
}

std::size_t TextBuffer::word_begin(std::size_t at) const {
    if (at > 0 && text_[at - 1] == '\n') return at - 1;
    while (at > 0 && is_space(text_[at - 1]) && text_[at - 1] != '\n') --at;
    if (at == 0 || text_[at - 1] == '\n') return at;
    const bool word = is_word(text_[at - 1]);
    while (at > 0 && !is_space(text_[at - 1]) && is_word(text_[at - 1]) == word) --at;
    return at;
}

// ---- Typing

namespace {

TextPlace place_at(const TextBuffer& b, std::size_t at) {
    const std::size_t line = b.line_of(at);
    return scan(b.line(line).substr(0, at - b.begin(line)), b.place(line), nullptr, false);
}

bool blank(std::string_view text) { return std::all_of(text.begin(), text.end(), is_space); }

// The first letter after this place that is no space.
char next_letter(const TextBuffer& b, std::size_t at) {
    while (at < b.size() && is_space(b.text()[at])) ++at;
    return at < b.size() ? b.text()[at] : '\0';
}

bool balanced(const TextBuffer& b) { return b.place(b.lines() - 1).level == Level::script || scan(b.line(b.lines() - 1), b.place(b.lines() - 1), nullptr, true).level == Level::script; }

void put_text(TextBuffer& b, TextCaret& c, std::string_view text, std::size_t caret, int row = 0) { // caret counts from the start of `text`
    const std::size_t begin = c.low();
    b.replace(begin, c.high(), text, c.at, begin + caret, row);
    c.at = c.anchor = begin + caret;
}

std::string_view indent_of(std::string_view line) {
    std::size_t n = 0;
    while (n < line.size() && (line[n] == ' ' || line[n] == '\t')) ++n;
    return line.substr(0, n);
}

struct Lines { std::size_t first, last; };
Lines lines_in(const TextBuffer& b, const TextCaret& c) {
    Lines l{b.line_of(c.low()), b.line_of(c.high())};
    if (c.any() && l.last > l.first && b.begin(l.last) == c.high()) --l.last; // only its start is selected
    return l;
}

} // namespace

int depth_of(Level level) {
    switch (level) {
    case Level::script:
    case Level::open: return 0;
    case Level::event:
    case Level::event_open: return 1;
    case Level::action:
    case Level::args:
    case Level::keys_open: return 2;
    case Level::key:
    case Level::value: return 3;
    }
    return 0;
}

void type_text(TextBuffer& b, TextCaret& c, std::string_view text) {
    const TextPlace p = place_at(b, c.low());
    const std::size_t line = b.line_of(c.low());
    const std::string_view before = b.line(line).substr(0, c.low() - b.begin(line));
    if (text.size() != 1 || p.comment || (!before.empty() && before.find("//") != std::string_view::npos && !p.quote)) return put_text(b, c, text, text.size(), 1);
    const char after = c.high() < b.size() ? b.text()[c.high()] : '\n';
    if (text == "\"") {
        if (p.quote && after == '"' && !c.any()) {
            c.at = c.anchor = c.at + 1; // out of it
            return;
        }
        if (!p.quote && !c.any() && (before.empty() || is_space(before.back())) && is_space(after)) return put_text(b, c, "\"\"", 1);
        return put_text(b, c, text, 1);
    }
    if (p.quote) return put_text(b, c, text, 1, 1);
    if (text == "{" && (p.level == Level::open || p.level == Level::event_open || p.level == Level::keys_open)) {
        const int depth = depth_of(p.level);
        b.begin_step();
        if (blank(before) && !c.any()) c.anchor = b.begin(line); // to its depth
        const std::string lead = blank(before) ? tabs(depth) : "";
        put_text(b, c, lead + "{", lead.size() + 1);
        const std::size_t end = b.begin(b.line_of(c.at)) + b.line(b.line_of(c.at)).size();
        if (!balanced(b) && blank(std::string_view(b.text()).substr(c.at, end - c.at))) put_text(b, c, "\n" + tabs(depth + 1) + "\n" + tabs(depth) + "}", 1 + static_cast<std::size_t>(depth) + 1);
        b.end_step();
        return;
    }
    if (text == "}" && blank(before) && !c.any() && p.level != Level::args) {
        c.anchor = b.begin(line);
        const std::string lead = tabs(depth_of(p.level) - 1);
        put_text(b, c, lead + "}", lead.size() + 1);
        return;
    }
    if (is_space(text[0])) b.end_row(); // each word is a step
    put_text(b, c, text, 1, 1);
}

void paste_text(TextBuffer& b, TextCaret& c, std::string_view text) {
    std::string clean;
    clean.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\0' || (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')) continue;
        clean += text[i] == '\r' ? '\n' : text[i];
    }
    b.end_row();
    put_text(b, c, clean, clean.size());
    b.end_row();
}

void type_enter(TextBuffer& b, TextCaret& c) {
    const std::size_t line = b.line_of(c.low());
    const std::string_view before = b.line(line).substr(0, c.low() - b.begin(line));
    TextPlace p = scan(before, b.place(line), nullptr, true);
    b.end_row();
    if (p.comment || p.quote) {
        const std::string indent(p.comment ? indent_of(before) : "");
        put_text(b, c, "\n" + indent, indent.size() + 1);
        return b.end_row();
    }
    int depth = depth_of(p.level);
    const std::size_t high_line = b.line_of(c.high());
    const std::string_view after = b.line(high_line).substr(c.high() - b.begin(high_line));
    const bool open = p.level == Level::open || p.level == Level::event_open || p.level == Level::keys_open;
    if (open && blank(after) && !blank(before) && next_letter(b, c.high()) != '{') {
        // The name of an event or a script needs its brackets.
        const std::string text = "\n" + tabs(depth) + "{\n" + tabs(depth + 1);
        put_text(b, c, text + "\n" + tabs(depth) + "}", text.size());
        return b.end_row();
    }
    std::string indent = tabs(depth);
    // The way this script does it, when nothing opened or closed.
    if (!open && !blank(before) && depth_of(b.place(line).level) == depth && !indent_of(before).empty()) indent = indent_of(before);
    const std::size_t letter = static_cast<std::size_t>(std::find_if_not(after.begin(), after.end(), is_space) - after.begin());
    if (letter < after.size() && after[letter] == '}') {
        std::size_t last = before.size();
        while (last > 0 && is_space(before[last - 1])) --last;
        const std::string outer = tabs(depth - 1);
        if (last > 0 && before[last - 1] == '{') put_text(b, c, "\n" + indent + "\n" + outer, indent.size() + 1);
        else put_text(b, c, "\n" + outer, outer.size() + 1);
    } else {
        put_text(b, c, "\n" + indent, indent.size() + 1);
    }
    b.end_row();
}

void erase_text(TextBuffer& b, TextCaret& c, bool forward, bool word) {
    if (!c.any()) {
        if (forward) c.anchor = word ? b.word_end(c.at) : b.next(c.at);
        else {
            c.anchor = word ? b.word_begin(c.at) : b.before(c.at);
            // Both of an empty pair.
            if (!word && c.at > 0 && c.at < b.size() && b.text()[c.at - 1] == '"' && b.text()[c.at] == '"' && place_at(b, c.at).quote) {
                const std::size_t at = c.at;
                b.replace(at - 1, at + 1, "", at, at - 1);
                c.at = c.anchor = at - 1;
                return;
            }
        }
    }
    if (!c.any()) return;
    const std::size_t begin = c.low();
    b.replace(begin, c.high(), "", c.at, begin, word ? 0 : forward ? 3 : 2);
    c.at = c.anchor = begin;
}

void indent_lines(TextBuffer& b, TextCaret& c, bool less) {
    const Lines l = lines_in(b, c);
    if (!less && !c.any()) return put_text(b, c, "\t", 1);
    b.end_row();
    b.begin_step();
    for (std::size_t i = l.first; i <= l.last; ++i) {
        const std::size_t begin = b.begin(i);
        const std::string_view line = b.line(i);
        std::size_t gone = 0;
        if (less) gone = !line.empty() && line[0] == '\t' ? 1 : std::min<std::size_t>(line.substr(0, 4).find_first_not_of(' ') == std::string_view::npos ? std::min<std::size_t>(line.size(), 4) : line.substr(0, 4).find_first_not_of(' '), 4);
        else if (blank(line)) continue;
        if (less && !gone) continue;
        const auto moved = [&](std::size_t at) { return at < begin + gone ? std::min(at, begin) : less ? at - gone : at > begin || (at == begin && !c.any()) ? at + 1 : at; };
        const TextCaret now{moved(c.at), moved(c.anchor)};
        b.replace(begin, begin + gone, less ? "" : "\t", c.at, now.at);
        c = now;
    }
    b.end_step();
}

void comment_lines(TextBuffer& b, TextCaret& c) {
    const Lines l = lines_in(b, c);
    bool all = true, any = false;
    std::size_t column = std::string::npos;
    for (std::size_t i = l.first; i <= l.last; ++i) {
        const std::string_view line = b.line(i);
        if (blank(line)) continue;
        const std::size_t lead = indent_of(line).size();
        any = true, all &= line.compare(lead, 2, "//") == 0, column = std::min(column, lead);
    }
    if (!any) return;
    b.end_row();
    b.begin_step();
    for (std::size_t i = l.first; i <= l.last; ++i) {
        const std::string_view line = b.line(i);
        if (blank(line)) continue;
        const std::size_t at = b.begin(i) + (all ? indent_of(line).size() : column), gone = !all ? 0 : line.size() > at - b.begin(i) + 2 && line[at - b.begin(i) + 2] == ' ' ? 3 : 2;
        const auto moved = [&](std::size_t p) { return all ? (p <= at ? p : std::max(p, at + gone) - gone) : p >= at ? p + 3 : p; };
        const TextCaret now{moved(c.at), moved(c.anchor)};
        b.replace(at, at + gone, all ? "" : "// ", c.at, now.at);
        c = now;
    }
    b.end_step();
}

void move_lines(TextBuffer& b, TextCaret& c, bool down) {
    const Lines l = lines_in(b, c);
    if (down ? l.last + 1 >= b.lines() : l.first == 0) return;
    const std::size_t from = down ? l.first : l.first - 1, to = down ? l.last + 1 : l.last;
    std::string text;
    const auto add = [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i <= last; ++i) text += (text.empty() && i == first && first == (down ? to : l.first) ? "" : "\n") + std::string(b.line(i));
    };
    std::ptrdiff_t moved = 0;
    if (down) add(to, to), add(l.first, l.last), moved = static_cast<std::ptrdiff_t>(b.line(to).size()) + 1;
    else add(l.first, l.last), add(from, from), moved = -static_cast<std::ptrdiff_t>(b.line(from).size()) - 1;
    const auto shifted = [&](std::size_t at) { return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(at) + moved); };
    const TextCaret now{shifted(c.at), shifted(c.anchor)};
    b.end_row();
    b.replace(b.begin(from), b.begin(to) + b.line(to).size(), text, c.at, now.at);
    b.end_row();
    c.at = std::min(now.at, b.size()), c.anchor = std::min(now.anchor, b.size());
}

void copy_lines(TextBuffer& b, TextCaret& c) {
    const Lines l = lines_in(b, c);
    const std::size_t begin = b.begin(l.first), end = b.begin(l.last) + b.line(l.last).size();
    const std::string text = "\n" + b.text().substr(begin, end - begin);
    const TextCaret now{c.at + text.size(), c.anchor + text.size()};
    b.end_row();
    b.replace(end, end, text, c.at, now.at);
    b.end_row();
    c = now;
}

void delete_lines(TextBuffer& b, TextCaret& c) {
    const Lines l = lines_in(b, c);
    std::size_t begin = b.begin(l.first), end = l.last + 1 < b.lines() ? b.begin(l.last + 1) : b.size();
    if (l.last + 1 >= b.lines() && begin > 0) --begin;
    b.end_row();
    b.replace(begin, end, "", c.at, std::min(begin, b.size() - (end - begin)));
    b.end_row();
    c.at = c.anchor = std::min(begin, b.size());
}

std::size_t other_bracket(const TextBuffer& b, std::size_t at, std::size_t* here) {
    constexpr std::size_t none = std::string::npos;
    std::size_t line = b.line_of(at), piece = none;
    std::vector<TextPiece> pieces;
    const auto is_brace = [&](const TextPiece& p) { return p.ink == Ink::brace; };
    scan(b.line(line), b.place(line), &pieces, true);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const std::size_t begin = b.begin(line) + pieces[i].begin;
        if (is_brace(pieces[i]) && (begin == at || begin + 1 == at)) piece = i;
    }
    if (piece == none) return none;
    const std::size_t own = b.begin(line) + pieces[piece].begin;
    if (here) *here = own;
    if (b.text()[own] != '{' && b.text()[own] != '}') return none;
    const bool open = b.text()[own] == '{';
    int depth = 0;
    for (std::size_t steps = 0; steps < 200000; ++steps) {
        while (piece < pieces.size()) {
            const std::size_t where = b.begin(line) + pieces[piece].begin;
            if (is_brace(pieces[piece])) {
                depth += (b.text()[where] == '{') == open ? 1 : -1;
                if (depth == 0) return where;
            }
            if (!open && piece == 0) break;
            piece += open ? 1 : static_cast<std::size_t>(-1);
        }
        do {
            if (open ? line + 1 >= b.lines() : line == 0) return none;
            line += open ? 1 : static_cast<std::size_t>(-1);
            pieces.clear();
            scan(b.line(line), b.place(line), &pieces, true);
        } while (pieces.empty());
        piece = open ? 0 : pieces.size() - 1;
    }
    return none;
}

std::string tidy_script(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    TextPlace p;
    int empty = 0;
    bool first = true;
    while (true) {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        const TextPlace next = scan(line, p, nullptr, true);
        std::string now;
        if (p.quote) now = line; // a text over several lines is kept to the letter
        else {
            while (!line.empty() && is_space(line.back()) && !next.quote && !next.comment && !p.comment) line.remove_suffix(1);
            if (!p.comment) {
                while (!line.empty() && is_space(line.front())) line.remove_prefix(1);
                if (!line.empty()) now = tabs(depth_of(p.level) - (line.front() == '}' ? 1 : 0));
            }
            now += line;
        }
        const bool gap = now.empty() && !p.quote && !p.comment;
        empty = gap ? empty + 1 : 0;
        if (empty < 2 && !(gap && first)) {
            out += now;
            if (end != std::string_view::npos) out += '\n';
            first = false;
        }
        p = next;
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    while (out.size() > 1 && out.ends_with("\n\n")) out.pop_back();
    return out;
}

// ---- What is where

TextSpot text_spot(const TextBuffer& b, std::size_t at) {
    TextSpot out;
    at = std::min(at, b.size());
    std::size_t line = b.line_of(at);
    const std::size_t column = at - b.begin(line);
    std::vector<TextPiece> pieces;
    scan(b.line(line), b.place(line), &pieces, true);
    const auto word = [&](const TextPiece& p) { return plain_word(b.line(line).substr(p.begin, p.end - p.begin)); };
    std::size_t here = pieces.size();
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const TextPiece& p = pieces[i];
        if (column < p.begin || column > p.end) continue;
        if (p.ink == Ink::comment && (column > p.begin || p.level == Level::script)) out.comment = true;
        if (p.ink != Ink::comment) here = i;
    }
    // Behind a comment to the end of the line.
    for (const TextPiece& p : pieces) if (p.ink == Ink::comment && column > p.begin && (column <= p.end) && b.line(line).substr(p.begin, 2) == "//") out.comment = true;
    if (b.place(line).comment && (pieces.empty() || column < pieces[0].end)) out.comment = true;
    std::size_t up_to = 0; // pieces before the place
    while (up_to < pieces.size() && pieces[up_to].end < column) ++up_to;
    if (here < pieces.size()) {
        const TextPiece& p = pieces[here];
        up_to = here;
        out.level = p.level;
        out.begin = b.begin(line) + p.begin, out.end = b.begin(line) + p.end;
        out.word = word(p), out.quoted = p.quoted;
        std::string_view typed = b.line(line).substr(p.begin, column - p.begin);
        if (p.quoted && !typed.empty() && typed[0] == '"') typed.remove_prefix(1);
        if (p.quoted && p.closed && column == p.end && !typed.empty()) typed.remove_suffix(1);
        out.typed = typed;
    } else {
        out.begin = out.end = at;
        const TextPlace p = scan(b.line(line).substr(0, column), b.place(line), nullptr, false);
        out.level = p.level;
        out.comment |= p.comment;
    }
    // Back to the action, the event and the script.
    if (out.level == Level::args) {
        std::size_t i = up_to;
        while (i > 0 && pieces[i - 1].level == Level::args) --i;
        for (std::size_t k = i; k < up_to; ++k) if (pieces[k].ink != Ink::comment) out.args.push_back(word(pieces[k]));
        while (i > 0 && pieces[i - 1].ink == Ink::comment) --i;
        if (i > 0 && (pieces[i - 1].level == Level::action || pieces[i - 1].level == Level::keys_open)) out.action = word(pieces[i - 1]);
    } else if (out.level == Level::action && here < pieces.size()) {
        out.action = out.word;
    }
    bool event = out.level != Level::script && out.level != Level::open && out.level != Level::event;
    bool script = out.level != Level::script;
    const bool keys = out.level == Level::key || out.level == Level::value || out.level == Level::keys_open;
    std::vector<std::string> params;
    for (std::size_t i = up_to; script;) {
        while (i-- > 0) {
            const TextPiece& p = pieces[i];
            if (p.ink == Ink::comment || p.ink == Ink::brace) continue;
            if (keys && out.action.empty() && p.level == Level::action) out.action = word(p);
            if (event && p.level == Level::event_open) params.insert(params.begin(), word(p));
            if (event && p.level == Level::event) out.event = word(p), event = false;
            if (p.level == Level::script && !iequals(word(p), "entity")) {
                out.block = word(p), script = false;
                break;
            }
        }
        if (!script || line == 0) break;
        --line;
        pieces.clear();
        scan(b.line(line), b.place(line), &pieces, true);
        i = pieces.size();
    }
    for (const std::string& p : params) out.param += (out.param.empty() ? "" : " ") + p;
    return out;
}

std::vector<TextEntry> text_outline(const TextBuffer& b) {
    std::vector<TextEntry> out;
    std::vector<TextPiece> pieces;
    std::string block;
    std::size_t head = std::string::npos;
    for (std::size_t i = 0; i < b.lines(); ++i) {
        const Level level = b.place(i).level;
        const std::string_view line = b.line(i);
        if (blank(line)) continue;
        // Inside of events only calls are of interest.
        if (level == Level::action || level == Level::args) {
            const std::size_t lead = indent_of(line).size();
            if (line[lead] != '}' && line.find('}') == std::string_view::npos && !iequals(line.substr(lead, 7), "trigger") && b.place(std::min(i + 1, b.lines() - 1)).level == Level::action) continue;
        }
        pieces.clear();
        scan(line, b.place(i), &pieces, true);
        const auto word = [&](std::size_t k) { return plain_word(line.substr(pieces[k].begin, pieces[k].end - pieces[k].begin)); };
        for (std::size_t k = 0; k < pieces.size(); ++k) {
            const TextPiece& p = pieces[k];
            if (p.ink != Ink::plain) continue;
            if (p.level == Level::script) {
                if (iequals(word(k), "entity")) continue;
                block = word(k);
                out.push_back({static_cast<std::uint32_t>(i), block, "", "", ""});
            } else if (p.level == Level::event) {
                head = out.size();
                out.push_back({static_cast<std::uint32_t>(i), block, word(k), "", ""});
            } else if (p.level == Level::event_open && head < out.size()) {
                out[head].param += (out[head].param.empty() ? "" : " ") + word(k);
            } else if (p.level == Level::action && iequals(word(k), "trigger") && k + 2 < pieces.size() && pieces[k + 1].level == Level::args && pieces[k + 2].level == Level::args) {
                const std::string who = word(k + 1);
                out.push_back({static_cast<std::uint32_t>(i), block, "trigger", word(k + 2), iequals(who, "self") ? block : who});
            }
        }
    }
    return out;
}

// ---- Suggestions

int fuzzy_score(std::string_view typed, std::string_view word, std::vector<std::uint32_t>* hits) {
    if (hits) hits->clear();
    if (typed.empty()) return 0;
    if (typed.size() > word.size()) return -1;
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    const auto starts = [&](std::size_t i) { return i == 0 || !is_word(word[i - 1]) || word[i - 1] == '_'; }; // a part of a name
    const auto same = [&](std::size_t at) {
        for (std::size_t i = 0; i < typed.size(); ++i) if (lower(typed[i]) != lower(word[at + i])) return false;
        return true;
    };
    const int length = static_cast<int>(std::min<std::size_t>(word.size() - typed.size(), 80));
    // In one piece: at the start, at the start of a part, or anywhere.
    std::size_t best = std::string::npos;
    for (std::size_t i = 0; i + typed.size() <= word.size(); ++i) {
        if (!same(i)) continue;
        if (best == std::string::npos || (starts(i) && !starts(best))) best = i;
        if (starts(i)) break;
    }
    if (best != std::string::npos) {
        if (hits) for (std::size_t i = 0; i < typed.size(); ++i) hits->push_back(static_cast<std::uint32_t>(best + i));
        if (best == 0) return (length == 0 ? 1000 : 900) - length;
        return (starts(best) ? 700 : 400) - length;
    }
    // Letters in their order, such as wma for wm_announce. The first one begins a part.
    std::size_t at = 0;
    int score = 200 - length;
    std::size_t last = std::string::npos;
    std::vector<std::uint32_t> found;
    for (std::size_t i = 0; i < typed.size(); ++i) {
        std::size_t to = at;
        if (last != std::string::npos && at < word.size() && lower(word[at]) == lower(typed[i])) {
            score += 10;
        } else {
            while (to < word.size() && !(lower(word[to]) == lower(typed[i]) && starts(to))) ++to;
            if (to < word.size()) score += 15;
            else {
                if (i == 0) return -1;
                to = at;
                while (to < word.size() && lower(word[to]) != lower(typed[i])) ++to;
                if (to >= word.size()) return -1;
                score -= static_cast<int>(std::min<std::size_t>(to - at, 20)) + 5;
            }
        }
        found.push_back(static_cast<std::uint32_t>(to));
        last = to, at = to + 1;
    }
    if (hits) *hits = std::move(found);
    return std::max(score, 1);
}

namespace {

// What can stand after these settings.
struct Expected {
    std::vector<std::pair<const ScriptArg*, const ScriptForm*>> args;
    std::vector<const ScriptOption*> options;
};
Expected expected(const ActionInfo& info, const std::vector<std::string>& args) {
    Expected out;
    if (info.keys) return out;
    const std::size_t at = args.size();
    for (const ScriptForm& form : info.forms) {
        bool fits = true;
        for (std::size_t i = 0; i < form.args.size() && i < at; ++i) {
            const ScriptArg& a = form.args[i];
            if (a.type == ArgType::word) fits &= std::any_of(a.words.begin(), a.words.end(), [&](const std::string& w) { return iequals(w, args[i]); });
        }
        if (!fits) continue;
        if (at < form.args.size()) {
            const ScriptArg& arg = form.args[at];
            const bool there = arg.type != ArgType::word && std::any_of(out.args.begin(), out.args.end(), [&](const auto& o) { return o.first->type == arg.type && o.first->words == arg.words; });
            if (!there) out.args.emplace_back(&arg, &form);
            if (!arg.optional) continue;
        } else if (!form.args.empty() && (form.args.back().type == ArgType::rest || info.whole)) {
            out.args.emplace_back(&form.args.back(), &form);
            continue;
        }
        // Options, unless one of them still needs its own settings.
        std::set<const ScriptOption*> used;
        std::size_t i = form.args.size();
        const ScriptArg* open = nullptr;
        while (i < at && !open) {
            const ScriptOption* o = info.option(args[i++]);
            if (!o) continue;
            used.insert(o);
            for (const ScriptArg& a : o->args) {
                if (i >= at) {
                    open = &a;
                    break;
                }
                ++i;
            }
        }
        if (open) {
            out.args.emplace_back(open, &form);
            continue;
        }
        if (info.one_option && !used.empty()) continue;
        for (const ScriptOption& o : info.options) {
            if (!used.contains(&o) && std::find(out.options.begin(), out.options.end(), &o) == out.options.end()) out.options.push_back(&o);
        }
    }
    return out;
}

const MapNames::Named* thing_called(const TextHelp& help, const std::vector<MapNames::Named> MapNames::*list, std::string_view name) {
    if (!help.names) return nullptr;
    const auto found = MapNames::all(help.names->*list, name);
    return found.empty() ? nullptr : &found.front();
}

// The game sends some triggers by itself.
bool game_sends(const GameTrigger& t, std::string_view block) { return t.block == "*" || iequals(t.block, block); }

std::string seconds(const std::string& ms) {
    ScriptArg arg;
    arg.type = ArgType::milliseconds;
    return value_words(&arg, ms);
}

class Suggester {
public:
    Suggester(const TextBuffer& b, std::size_t at, const TextHelp& help) : b_(b), help_(help), cat_(*help.catalogue), spot_(text_spot(b, at)), end_(std::max(at, spot_.end)) {}

    std::vector<TextOffer> run(std::size_t most) {
        if (spot_.comment) return {};
        switch (spot_.level) {
        case Level::script: scripts(); break;
        case Level::event: events(); break;
        case Level::event_open: params(); break;
        case Level::action: actions(); break;
        case Level::args: args(); break;
        case Level::key: keys(); break;
        case Level::value:
        case Level::keys_open:
        case Level::open: break;
        }
        std::stable_sort(out_.begin(), out_.end(), [](const TextOffer& a, const TextOffer& b) { return a.score > b.score; });
        if (out_.size() > most) out_.resize(most);
        // The word is there already, and nothing else begins with it.
        if (!out_.empty() && iequals(out_[0].word, spot_.word) && spot_.typed.size() == spot_.word.size() && std::none_of(out_.begin() + 1, out_.end(), [&](const TextOffer& o) { return o.shown.size() > spot_.typed.size() && iequals(std::string_view(o.shown).substr(0, spot_.typed.size()), spot_.typed); })) out_.clear();
        return std::move(out_);
    }

private:
    // Only what fits the typed letters. `rank` counts when nothing is typed.
    TextOffer* add(TextOffer s, int rank = 0) {
        if (s.shown.empty()) s.shown = s.word;
        if (!spot_.typed.empty()) {
            s.score = fuzzy_score(spot_.typed, s.shown, &s.hits);
            // People also know what they want in plain words.
            if (s.score < 0 && spot_.typed.size() >= 3) {
                const int other = std::max(fuzzy_score(spot_.typed, s.title), fuzzy_score(spot_.typed, s.note));
                if (other >= 400) s.score = other / 4;
            }
            if (s.score < 0) return nullptr;
        }
        s.score += rank;
        out_.push_back(std::move(s));
        return &out_.back();
    }

    std::string brackets(int depth) const {
        std::size_t at = end_;
        while (at < b_.size() && is_space(b_.text()[at])) ++at;
        if (at < b_.size() && b_.text()[at] == '{') return "";
        // Something else on this line is the parameter already.
        const std::size_t line = b_.line_of(end_);
        if (!blank(b_.line(line).substr(end_ - b_.begin(line)))) return "";
        return "\n" + tabs(depth) + "{\n" + tabs(depth + 1) + "|\n" + tabs(depth) + "}";
    }

    void scripts() {
        std::set<std::string> have;
        if (help_.outline) for (const TextEntry& e : *help_.outline) if (e.event.empty()) have.insert(ascii_lower(e.block));
        have.erase(ascii_lower(spot_.word));
        const auto offer = [&](const std::string& name, const std::string& note, int rank) {
            if (!have.insert(ascii_lower(name)).second) return;
            TextOffer s;
            s.word = quote_script_word(name), s.shown = name, s.note = note, s.ink = Ink::script;
            s.title = name, s.text = "The script of this thing. It holds events, and each event holds what then happens.";
            s.after = brackets(0), s.more = true;
            add(std::move(s), rank);
        };
        offer("game_manager", "the match itself", 40);
        if (help_.names) for (const auto& n : help_.names->scriptnames) offer(n.name, n.classname, 20);
        if (help_.outline) for (const TextEntry& e : *help_.outline) if (!e.told.empty()) offer(e.told, "another script calls it", 30);
    }

    void events() {
        const MapNames::Named* thing = thing_called(help_, &MapNames::scriptnames, spot_.block);
        const std::string classname = thing ? thing->classname : "";
        std::set<std::string> have;
        if (help_.outline) for (const TextEntry& e : *help_.outline) if (e.told.empty() && !e.event.empty() && iequals(e.block, spot_.block)) have.insert(ascii_lower(e.event + " " + e.param));
        const auto usual = usual_events(classname, spot_.block);
        // What others call here, and nothing listens to yet.
        if (help_.outline) {
            std::set<std::string> seen;
            for (const TextEntry& e : *help_.outline) {
                if (e.told.empty() || !iequals(e.told, spot_.block) || have.contains(ascii_lower("trigger " + e.param)) || !seen.insert(ascii_lower(e.param)).second) continue;
                TextOffer s;
                s.word = "trigger " + quote_script_word(e.param), s.ink = Ink::event, s.note = "is called, and missing";
                s.title = "When it is told to (" + e.param + ")", s.text = "Line " + std::to_string(e.line + 1) + " calls this, and nothing listens to it yet.";
                s.after = brackets(1), s.more = true;
                add(std::move(s), 100);
            }
        }
        for (const auto& [name, info] : cat_.events()) {
            if (!info.in(help_.game) || info.never) continue;
            const bool fits = classname.empty() || info.only.empty() || std::find(info.only.begin(), info.only.end(), ascii_lower(classname)) != info.only.end();
            if (!info.has_param && have.contains(name + " ") && !iequals(spot_.word, name)) continue; // only the first one runs
            TextOffer s;
            s.word = name, s.ink = Ink::event, s.note = info.title;
            s.title = info.title, s.text = info.text, s.example = info.example, s.more = true;
            if (!fits) s.text += " The game does not send it to a " + classname + ".", s.note += " (not here)";
            if (info.has_param && !info.param.optional) s.after = " |";
            else s.after = brackets(1);
            const auto rank = std::find(usual.begin(), usual.end(), name);
            add(std::move(s), rank != usual.end() ? 60 - static_cast<int>(rank - usual.begin()) : fits ? 0 : -60);
        }
    }

    void params() {
        const EventInfo* info = cat_.event(spot_.event);
        if (!info || !info->has_param || !spot_.param.empty()) return;
        const std::string after = brackets(1);
        std::set<std::string> seen;
        const auto offer = [&](const std::string& word, const std::string& note, const std::string& text, int rank) {
            if (!seen.insert(ascii_lower(word)).second) return;
            TextOffer s;
            s.word = quote_script_word(word), s.shown = word, s.note = note, s.ink = Ink::param, s.after = after, s.more = !after.empty();
            s.title = info->title, s.text = text.empty() ? info->param.text : text;
            add(std::move(s), rank);
        };
        for (std::size_t i = 0; i < info->param.words.size(); ++i) offer(info->param.words[i], i < info->param.labels.size() ? info->param.labels[i] : "", "", 0);
        if (!iequals(info->name, "trigger")) return;
        if (help_.outline) for (const TextEntry& e : *help_.outline) if (!e.told.empty() && iequals(e.told, spot_.block)) offer(e.param, "called in line " + std::to_string(e.line + 1), "", 50);
        for (const GameTrigger& t : cat_.game_triggers()) if (game_sends(t, spot_.block)) offer(t.name, "from the game", t.text, 10);
    }

    void actions() {
        const std::string own = ascii_lower(spot_.word);
        for (const auto& [name, info] : cat_.actions()) {
            if (!info.in(help_.game)) continue;
            TextOffer s;
            s.word = name, s.ink = Ink::action, s.note = info.forms[0].title;
            s.title = info.forms[0].title, s.text = info.text, s.example = info.example;
            const bool same_line = spot_.end > spot_.begin && spot_.end < b_.size() && !blank(b_.line(b_.line_of(spot_.end)).substr(spot_.end - b_.begin(b_.line_of(spot_.end))));
            if (!same_line) {
                if (takes_keys(name)) s.after = "\n\t\t{\n\t\t\t|\n\t\t}", s.more = true;
                else if (std::any_of(info.forms.begin(), info.forms.end(), [](const ScriptForm& f) { return !f.args.empty(); }) || !info.options.empty()) {
                    const bool text = !info.forms[0].args.empty() && info.forms[0].args[0].type == ArgType::message;
                    s.after = text ? " \"|\"" : " |", s.more = !text;
                }
            }
            int rank = 0;
            for (std::size_t i = 0; i < help_.usual.size(); ++i) {
                if (std::string_view(help_.usual[i]).substr(0, help_.usual[i].find(' ')) == name) {
                    rank = 60 - static_cast<int>(std::min<std::size_t>(i, 40));
                    break;
                }
            }
            if (info.group == "Old and debugging") rank -= 20;
            add(std::move(s), rank);
        }
    }

    void keys() {
        for (const std::string& f : cat_.fields()) {
            TextOffer s;
            s.word = f, s.ink = Ink::key, s.after = spot_.word.empty() ? " |" : "";
            add(std::move(s), f == "classname" || f == "origin" || f == "targetname" ? 10 : 0);
        }
    }

    void value(const std::string& word, const std::string& note, const ScriptArg& arg, Ink ink, int rank = 0) {
        if (!values_.insert(ascii_lower(word)).second) return;
        TextOffer s;
        s.word = spot_.quoted ? word : quote_script_word(word), s.shown = word, s.note = note, s.ink = ink;
        s.title = arg.name, s.text = arg.text;
        if (spot_.quoted) s.before = "\"", s.after = "\"";
        add(std::move(s), rank);
    }

    void args() {
        const ActionInfo* info = cat_.action(spot_.action);
        if (!info) return;
        const Expected e = expected(*info, spot_.args);
        for (const auto& [arg, form] : e.args) offers(*info, *arg, *form);
        for (const ScriptOption* o : e.options) {
            if (!values_.insert(ascii_lower(o->word)).second) continue;
            TextOffer s;
            s.word = o->word, s.ink = Ink::option, s.note = o->text, s.title = o->word, s.text = o->text;
            if (!o->args.empty() && spot_.word.empty()) s.after = " |", s.more = true;
            add(std::move(s), -10);
        }
    }

    void offers(const ActionInfo& info, const ScriptArg& arg, const ScriptForm& form) {
        const MapNames* names = help_.names;
        const auto named = [&](const std::vector<MapNames::Named>& list, bool check) {
            for (const auto& n : list) {
                std::string note = n.classname;
                int rank = 0;
                if (check) if (const auto why = unfit(cat_, *names, info.name, n.name)) note += " (" + why->why + ")", rank = -80;
                value(n.name, note, arg, Ink::name, rank);
            }
        };
        switch (arg.type) {
        case ArgType::word:
            for (const std::string& w : arg.words) {
                const std::size_t before = out_.size();
                value(w, form.title, arg, Ink::option);
                if (out_.size() > before && spot_.word.empty() && form.args.size() > spot_.args.size() + 1) out_.back().after += " |", out_.back().more = true;
                if (out_.size() > before) out_.back().title = form.title;
            }
            break;
        case ArgType::choice:
            for (std::size_t i = 0; i < arg.words.size(); ++i) {
                if (!word_in(help_.game, info.name, arg.words[i])) continue;
                const std::string note = i < arg.labels.size() ? arg.labels[i] : "";
                value(arg.words[i], iequals(note, arg.words[i]) ? "" : note, arg, Ink::option);
            }
            break;
        case ArgType::boolean:
            value("1", "yes", arg, Ink::number), value("0", "no", arg, Ink::number);
            break;
        case ArgType::team:
            value("0", "Axis", arg, Ink::number), value("1", "Allies", arg, Ink::number);
            break;
        case ArgType::objective:
            for (int i = 1; i <= 8; ++i) value(std::to_string(i), "objective " + std::to_string(i), arg, Ink::number);
            break;
        case ArgType::milliseconds:
            for (const char* ms : {"1000", "500", "2000", "3000", "5000", "10000", "30000"}) value(ms, seconds(ms), arg, Ink::number);
            break;
        case ArgType::entity:
        case ArgType::marker:
            if (names) named(names->targetnames, true);
            break;
        case ArgType::scriptname:
            value("self", "this one", arg, Ink::name, 20);
            if (help_.outline) for (const TextEntry& o : *help_.outline) if (o.event.empty()) value(o.block, "has a script", arg, Ink::name, 10);
            if (names) named(names->scriptnames, false);
            break;
        case ArgType::trigger: {
            const std::string who = spot_.args.empty() || iequals(spot_.args[0], "self") ? spot_.block : spot_.args[0];
            if (help_.outline) for (const TextEntry& o : *help_.outline) {
                if (o.told.empty() && iequals(o.event, "trigger") && iequals(o.block, who)) value(o.param, "in line " + std::to_string(o.line + 1), arg, Ink::name, 10);
            }
            break;
        }
        case ArgType::spline: if (names) named(names->splines, false); break;
        case ArgType::spawnarea: if (names) named(names->spawn_areas, false); break;
        case ArgType::speaker: if (names) named(names->speakers, false); break;
        case ArgType::goal: if (names) named(names->objectives, false); break;
        case ArgType::accum:
        case ArgType::globalaccum: {
            const bool shared = arg.type == ArgType::globalaccum;
            const int count = shared ? ScriptLimits::globalaccum(help_.game) : ScriptLimits::accum;
            for (int i = 0; i < count; ++i) {
                std::string note = shared ? "number that all scripts share" : "number of this script";
                int rank = 0;
                for (const auto& [name, kind] : help_.numbers) if (kind == std::to_string(i) + (shared ? " shared" : "")) note = name, rank = 10;
                value(std::to_string(i), note, arg, Ink::number, rank);
            }
            break;
        }
        case ArgType::sound:
        case ArgType::model:
        case ArgType::shader:
            if (help_.files) if (const auto* list = help_.files(arg.type)) {
                for (const std::string& f : *list) {
                    // Making one for each of thousands of files would take too long.
                    if (!spot_.typed.empty() && fuzzy_score(spot_.typed, f) < 0) continue;
                    value(f, "", arg, Ink::file);
                    if (spot_.typed.empty() && out_.size() > 300) break;
                }
            }
            break;
        default:
            if (!arg.preset.empty()) value(arg.preset, "a usual value", arg, ink_of(&arg, nullptr));
            break;
        }
    }

    const TextBuffer& b_;
    const TextHelp& help_;
    const ScriptCatalogue& cat_;
    TextSpot spot_;
    std::size_t end_;
    std::vector<TextOffer> out_;
    std::set<std::string> values_;
};

std::string arg_word(const ScriptArg& a) {
    std::string out = a.name.empty() ? a.type == ArgType::word && !a.words.empty() ? a.words[0] : "text" : a.name;
    if (a.type == ArgType::word && !a.words.empty()) out = a.words[0];
    else if (a.type == ArgType::choice && a.words.size() <= 3 && !a.words.empty()) {
        out.clear();
        for (const std::string& w : a.words) out += (out.empty() ? "" : "|") + w;
    }
    return a.optional ? "[" + out + "]" : out;
}

} // namespace

std::vector<TextOffer> suggest(const TextBuffer& b, std::size_t at, const TextHelp& help, std::size_t most) {
    if (!help.catalogue || help.catalogue->empty()) return {};
    return Suggester(b, at, help).run(most);
}

std::optional<ArgHelp> arg_help(const TextBuffer& b, std::size_t at, const TextHelp& help) {
    if (!help.catalogue) return std::nullopt;
    const TextSpot spot = text_spot(b, at);
    if (spot.comment || (spot.level != Level::args && spot.level != Level::action) || spot.action.empty()) return std::nullopt;
    const ActionInfo* info = help.catalogue->action(spot.action);
    if (!info) return std::nullopt;
    std::vector<std::string> args = spot.args;
    if (spot.level == Level::args && !spot.word.empty()) args.push_back(spot.word);
    ArgHelp out;
    out.form = info->form_of(args), out.forms = info->forms.size();
    const ScriptForm& form = info->forms[out.form];
    out.title = form.title, out.text = info->text, out.example = info->example;
    out.parts.push_back(info->name);
    for (const ScriptArg& a : form.args) out.parts.push_back(arg_word(a));
    if (!info->options.empty()) {
        std::string words = "[";
        for (const ScriptOption& o : info->options) words += (words.size() > 1 ? "|" : "") + o.word;
        out.parts.push_back(words + "]");
    }
    if (spot.level != Level::args) return out;
    const std::size_t place = spot.args.size();
    if (place < form.args.size()) {
        const ScriptArg& a = form.args[place];
        out.now = place + 1, out.now_text = a.text;
        if (a.type == ArgType::milliseconds && !spot.word.empty()) out.now_text += (out.now_text.empty() ? "" : ". ") + spot.word + " is " + seconds(spot.word);
    } else if (!form.args.empty() && (form.args.back().type == ArgType::rest || info->whole)) {
        out.now = form.args.size(), out.now_text = form.args.back().text;
    } else if (!info->options.empty()) {
        out.now = out.parts.size() - 1;
        if (const ScriptOption* o = info->option(spot.word)) out.now_text = o->text;
    }
    return out;
}

std::optional<WordHelp> word_help(const TextBuffer& b, std::size_t at, const TextHelp& help) {
    if (!help.catalogue) return std::nullopt;
    const TextSpot spot = text_spot(b, at);
    if (spot.comment || spot.word.empty() || spot.word == "{" || spot.word == "}") return std::nullopt;
    WordHelp out;
    out.begin = spot.begin, out.end = spot.end;
    const auto thing = [&](const std::vector<MapNames::Named> MapNames::*list, const std::string& name) {
        const MapNames::Named* n = thing_called(help, list, name);
        return n ? "A " + n->classname + " in the map." : std::string("Nothing in the map has this name.");
    };
    switch (spot.level) {
    case Level::script: {
        out.title = spot.word;
        if (iequals(spot.word, "entity")) return std::nullopt;
        out.text = iequals(spot.word, "game_manager") ? "The script of the match itself." : thing(&MapNames::scriptnames, spot.word);
        return out;
    }
    case Level::event: {
        const EventInfo* info = help.catalogue->event(spot.word);
        if (!info) return WordHelp{"Unknown event", "The game has no event '" + spot.word + "', and stops loading the map.", "", spot.begin, spot.end, ""};
        out.title = info->title, out.text = info->text, out.example = info->example;
        if (!info->in(help.game)) out.text += " Only the other game has it.";
        return out;
    }
    case Level::event_open: {
        const EventInfo* info = help.catalogue->event(spot.event);
        if (!info || !info->has_param) return std::nullopt;
        out.title = info->title, out.text = info->param.text;
        if (iequals(spot.event, "trigger")) {
            std::size_t calls = 0;
            std::string where;
            if (help.outline) for (const TextEntry& e : *help.outline) if (!e.told.empty() && iequals(e.told, spot.block) && iequals(e.param, spot.word)) ++calls, where = std::to_string(e.line + 1);
            for (const GameTrigger& t : help.catalogue->game_triggers()) if (game_sends(t, spot.block) && iequals(t.name, spot.word)) out.text = "From the game: " + t.text;
            if (calls) out.text = calls == 1 ? "Called in line " + where + "." : "Called in " + std::to_string(calls) + " places.";
        }
        return out;
    }
    case Level::action:
    case Level::args: {
        const ActionInfo* info = help.catalogue->action(spot.action);
        if (!info) {
            if (spot.level == Level::args) return std::nullopt;
            return WordHelp{"Unknown action", "The game has no action '" + spot.word + "', and stops loading the map.", "", spot.begin, spot.end, ""};
        }
        if (spot.level == Level::action) {
            out.title = info->forms[0].title, out.text = info->text, out.example = info->example;
            if (!info->in(help.game)) out.text += " Only the other game has it.";
            return out;
        }
        const ScriptArg* arg = nullptr;
        for (const auto& [a, form] : expected(*info, spot.args).args) {
            if (a->type != ArgType::word || std::any_of(a->words.begin(), a->words.end(), [&](const std::string& w) { return iequals(w, spot.word); })) {
                arg = a;
                if (a->type == ArgType::word) {
                    out.title = form->title, out.text = info->text;
                    return out;
                }
                break;
            }
        }
        if (!arg) {
            const ScriptOption* o = info->option(spot.word);
            if (!o) return std::nullopt;
            out.title = o->word, out.text = o->text;
            return out;
        }
        out.title = arg->name, out.text = arg->text;
        const auto also = [&](const std::string& more) { out.text += (out.text.empty() ? "" : ". ") + more; };
        switch (arg->type) {
        case ArgType::milliseconds:
        case ArgType::team: also(spot.word + " is " + value_words(arg, spot.word)); break;
        case ArgType::entity:
        case ArgType::marker: also(thing(&MapNames::targetnames, spot.word)); break;
        case ArgType::scriptname: if (!iequals(spot.word, "self") && !iequals(spot.word, "game_manager")) also(thing(&MapNames::scriptnames, spot.word)); break;
        case ArgType::choice: {
            const std::string words = value_words(arg, spot.word);
            if (!iequals(words, spot.word)) also(spot.word + " is " + words);
            break;
        }
        case ArgType::message: out.message = spot.word; break;
        default: break;
        }
        return out;
    }
    default: return std::nullopt;
    }
}

TextTarget find_meaning(const TextBuffer& b, std::size_t at, const TextHelp& help) {
    TextTarget out;
    const TextSpot spot = text_spot(b, at);
    if (spot.comment || spot.word.empty() || !help.outline || !help.catalogue) return out;
    const auto script = [&](const std::string& name) {
        for (const TextEntry& e : *help.outline) if (e.event.empty() && iequals(e.block, name)) return std::optional(e.line);
        return std::optional<std::uint32_t>();
    };
    if (spot.level == Level::script) {
        out.thing = spot.word;
        return out;
    }
    if ((spot.level == Level::event_open || spot.level == Level::event) && iequals(spot.event.empty() ? spot.word : spot.event, "trigger")) {
        // From an event to what calls it.
        const std::string name = spot.level == Level::event_open ? spot.word : "";
        for (const TextEntry& e : *help.outline) if (!e.told.empty() && iequals(e.told, spot.block) && iequals(e.param, name)) {
            out.line = e.line;
            return out;
        }
        return out;
    }
    if (spot.level != Level::args) return out;
    const ActionInfo* info = help.catalogue->action(spot.action);
    if (!info) return out;
    for (const auto& [arg, form] : expected(*info, spot.args).args) {
        if (arg->type == ArgType::trigger) {
            const std::string who = spot.args.empty() || iequals(spot.args[0], "self") ? spot.block : spot.args[0];
            for (const TextEntry& e : *help.outline) if (e.told.empty() && iequals(e.event, "trigger") && iequals(e.block, who) && iequals(e.param, spot.word)) {
                out.line = e.line;
                return out;
            }
        } else if (arg->type == ArgType::scriptname) {
            out.line = script(iequals(spot.word, "self") ? spot.block : spot.word);
            if (!out.line) out.thing = spot.word;
            return out;
        } else if (ink_of(arg, nullptr) == Ink::name) {
            out.thing = spot.word;
            return out;
        }
    }
    return out;
}

} // namespace spline
