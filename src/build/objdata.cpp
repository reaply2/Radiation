#include "build/objdata.h"

#include "core/platform.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace spline {
namespace {

struct Word {
    std::string text;
    std::size_t begin = 0, end = 0; // with its quotes
    int line = 1;
    bool quoted = false;
};

// Reads words as l_script.c does. The tokenizer for maps does not know \" and
// that texts behind each other are one.
class Words {
public:
    explicit Words(std::string_view text) : text_(text) {}
    bool broken = false;
    int line = 1;

    std::optional<Word> next() {
        space();
        if (broken || at_ >= text_.size()) return std::nullopt;
        Word w;
        w.begin = at_, w.line = line;
        if (text_[at_] != '"') {
            while (at_ < text_.size() && static_cast<unsigned char>(text_[at_]) > ' ' && text_[at_] != '"') w.text += text_[at_++];
            w.end = at_;
            return w;
        }
        w.quoted = true;
        for (;;) {
            for (++at_;; ++at_) {
                if (at_ >= text_.size() || text_[at_] == '\n') return broken = true, std::nullopt;
                if (text_[at_] == '"') break;
                if (text_[at_] == '\\' && at_ + 1 < text_.size() && text_[at_ + 1] != '\n') {
                    const char c = text_[++at_];
                    w.text += c == 'n' ? '*' : c == 't' ? ' ' : c;
                } else if (text_[at_] != '\r') w.text += text_[at_];
            }
            w.end = ++at_;
            const std::size_t back = at_;
            const int back_line = line;
            space();
            if (!broken && at_ < text_.size() && text_[at_] == '"') continue;
            if (!broken) at_ = back, line = back_line;
            return w;
        }
    }

private:
    void space() {
        while (at_ < text_.size()) {
            if (text_[at_] == '\n') ++line;
            if (static_cast<unsigned char>(text_[at_]) <= ' ') ++at_;
            else if (text_.substr(at_, 2) == "//") at_ = std::min(text_.find('\n', at_), text_.size());
            else if (text_.substr(at_, 2) == "/*") {
                const std::size_t end = text_.find("*/", at_ + 2);
                if (end == std::string_view::npos) return void(broken = true);
                line += static_cast<int>(std::count(text_.begin() + static_cast<std::ptrdiff_t>(at_), text_.begin() + static_cast<std::ptrdiff_t>(end), '\n'));
                at_ = end + 2;
            } else return;
        }
    }
    std::string_view text_;
    std::size_t at_ = 0;
};

struct Entry {
    ObjectiveField field;
    Word value;
};

// The game stops reading at the first mistake, so nothing may be added behind one.
Result<std::vector<Entry>> entries_of(std::string_view file) {
    std::vector<Entry> out;
    Words words(file);
    int line = 1;
    const auto wrong = [&](const char* what) { return Error{ErrorCode::corrupt, "the texts for the limbo screen are damaged near line " + std::to_string(line) + ": " + what, "", "Correct the .objdata file beside the map in a text editor. The game reads nothing after this line."}; };
    while (const auto w = words.next()) {
        line = w->line;
        const bool overview = iequals(w->text, "wm_mapdescription"), axis = iequals(w->text, "wm_objective_axis_desc");
        if (!overview && !axis && !iequals(w->text, "wm_objective_allied_desc")) continue;
        const auto which = words.next();
        auto value = which ? words.next() : std::nullopt;
        if (!value) return wrong("a text is missing.");
        ObjectiveField f;
        if (overview) {
            if (iequals(which->text, "axis")) f.team = Readers::axis;
            else if (iequals(which->text, "allied")) f.team = Readers::allies;
            else if (iequals(which->text, "neutral")) f.team = Readers::spectators;
            else continue;
        } else {
            if (which->quoted || which->text.size() != 1 || which->text[0] < '1' || which->text[0] > '0' + max_objective_texts) return wrong("the number of an objective goes from 1 to 8, without quotes.");
            f.team = axis ? Readers::axis : Readers::allies, f.number = which->text[0] - '0';
        }
        out.push_back({f, std::move(*value)});
    }
    line = words.line;
    if (words.broken) return wrong("a quote or a comment has no end.");
    return out;
}

} // namespace

Result<ObjectiveTexts> read_objdata(std::string_view file) {
    auto entries = entries_of(file);
    if (!entries) return entries.error();
    ObjectiveTexts out;
    for (Entry& e : *entries) out.at(e.field) = std::move(e.value.text); // the last one counts
    return out;
}

Result<std::string> change_objdata(std::string_view file, ObjectiveField field, std::string_view text) {
    if (field.number < 0 || field.number > max_objective_texts || (field.team == Readers::spectators && field.number != 0)) return Error{ErrorCode::invalid_argument, "there is no such objective.", "", ""};
    const auto entries = entries_of(file);
    if (!entries) return entries.error();
    // There is no safe way to write these: a backslash begins a sign of its own.
    std::string value = "\"";
    for (const char c : text) {
        if (c == '\r') continue;
        value += c == '\n' ? '*' : c == '"' ? '\'' : c == '\\' ? '/' : static_cast<unsigned char>(c) < ' ' ? ' ' : c;
    }
    value += '"';
    std::string out(file);
    for (auto e = entries->rbegin(); e != entries->rend(); ++e) {
        if (e->field.team != field.team || e->field.number != field.number) continue;
        out.replace(e->value.begin, e->value.end - e->value.begin, value);
        return out;
    }
    if (text.empty()) return out;
    if (out.empty()) out = "// What the limbo screen says about the match. A * begins a new line.\n";
    if (out.back() != '\n') out += '\n';
    if (field.number == 0) out += std::string("wm_mapdescription ") + (field.team == Readers::axis ? "axis" : field.team == Readers::allies ? "allied" : "neutral");
    else out += std::string(field.team == Readers::axis ? "wm_objective_axis_desc " : "wm_objective_allied_desc ") + std::to_string(field.number);
    return out + " " + value + "\n";
}

} // namespace spline
