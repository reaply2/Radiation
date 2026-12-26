#pragma once
// What a script editor needs to know about text that may be unfinished: what
// each word is, what can stand at the caret, and what a word means. It reads
// words the way the game does, and goes on where the game would give up.
#include "script/check.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

// ---- Reading line by line
struct TextPlace { // where in the script a line begins
    enum class Level : std::uint8_t {
        script,     // the name of an entity
        open,       // its {
        event,      // an event or }
        event_open, // the parameter of the event, or {
        action,     // an action or }
        args,       // the settings of it
        keys_open,  // the { of set, create and delete
        key, value, // inside of that
    } level = Level::script;
    bool comment = false, quote = false, inner = false; // inside /* */, "" and \" \"
    friend bool operator==(const TextPlace&, const TextPlace&) = default;
};

enum class Ink : std::uint8_t {
    plain, comment, brace, script, event, param, action,
    unknown,   // the game has no such event or action, and stops there
    elsewhere, // only the other game has it
    option, number, name, file, text, key, value,
};

struct TextPiece { // a word or a comment, without the space around it
    std::uint32_t begin = 0, end = 0; // in the line
    Ink ink = Ink::plain;
    TextPlace::Level level = TextPlace::Level::script;
    bool quoted = false, closed = true;
};

// Gives the place of the next line. The pieces are only plain ones without a catalogue.
TextPlace read_text_line(std::string_view line, TextPlace from, std::vector<TextPiece>* pieces = nullptr, const ScriptCatalogue* catalogue = nullptr, GameKind game = GameKind::etlegacy);

// ---- The text with its lines and its own undo
class TextBuffer {
public:
    TextBuffer() { set(""); }
    const std::string& text() const { return text_; }
    std::uint64_t version() const { return version_; }
    std::size_t size() const { return text_.size(); }

    std::size_t lines() const { return begins_.size(); } // at least one
    std::string_view line(std::size_t i) const;          // without its end
    std::size_t begin(std::size_t i) const { return begins_[i]; }
    std::size_t line_of(std::size_t at) const;
    TextPlace place(std::size_t i) const { return places_[i]; } // where the line begins

    void set(std::string text); // forgets the undo steps
    // One change. Those with the same nonzero `row` that follow each other are one step.
    void replace(std::size_t begin, std::size_t end, std::string_view with, std::size_t caret_before, std::size_t caret_after, int row = 0);
    // Several changes in one step.
    void begin_step() { ++joined_; }
    void end_step() { --joined_, fresh_ = true; }
    void end_row() { fresh_ = true; } // the next change is a step of its own

    std::size_t position() const { return position_; } // how many steps were done
    std::size_t steps() const { return steps_.size(); }
    bool undo(std::size_t& caret);
    bool redo(std::size_t& caret);
    void forget_steps();

    // Characters are UTF-8, and any other byte stands for itself.
    std::size_t next(std::size_t at) const;
    std::size_t before(std::size_t at) const;
    std::size_t word_end(std::size_t at) const;   // to the right, over spaces first
    std::size_t word_begin(std::size_t at) const; // to the left

private:
    struct Change { std::size_t at; std::string was, now; };
    struct Step { std::vector<Change> changes; std::size_t before, after; int row; };
    void put(std::size_t at, std::size_t count, std::string_view with);

    std::string text_;
    std::vector<std::size_t> begins_;
    std::vector<TextPlace> places_;
    std::vector<Step> steps_;
    std::size_t position_ = 0;
    int joined_ = 0;
    bool fresh_ = true, in_step_ = false;
    std::uint64_t version_ = 0;
};

// ---- Typing
struct TextCaret {
    std::size_t at = 0, anchor = 0; // equal when nothing is selected
    std::size_t low() const { return at < anchor ? at : anchor; }
    std::size_t high() const { return at < anchor ? anchor : at; }
    bool any() const { return at != anchor; }
};
void type_text(TextBuffer& b, TextCaret& c, std::string_view text); // one key: closes quotes and brackets, and places }
void paste_text(TextBuffer& b, TextCaret& c, std::string_view text);
void type_enter(TextBuffer& b, TextCaret& c); // goes on at the right depth
void erase_text(TextBuffer& b, TextCaret& c, bool forward, bool word);
void indent_lines(TextBuffer& b, TextCaret& c, bool less);
void comment_lines(TextBuffer& b, TextCaret& c); // or back, when all of them are comments
void move_lines(TextBuffer& b, TextCaret& c, bool down);
void copy_lines(TextBuffer& b, TextCaret& c);
void delete_lines(TextBuffer& b, TextCaret& c);
// The other bracket of the one at or before the caret, or npos.
std::size_t other_bracket(const TextBuffer& b, std::size_t at, std::size_t* here = nullptr);
int depth_of(TextPlace::Level level); // how many tabs a line there begins with

// Puts every line at its depth, and takes away spaces at the ends and rows of empty lines.
std::string tidy_script(std::string_view text);

// ---- What is where
struct TextSpot {
    TextPlace::Level level = TextPlace::Level::script;
    bool comment = false;
    std::string block, event, param, action; // around it, empty when there is none
    std::vector<std::string> args;           // of this action, before the word
    std::string word;                        // the whole one at the place, without quotes
    std::string typed;                       // its part before the place
    std::size_t begin = 0, end = 0;          // of the word, with quotes
    bool quoted = false;
};
TextSpot text_spot(const TextBuffer& b, std::size_t at);

struct TextEntry { // a script, an event, or an action that tells a script to run one
    std::uint32_t line = 0; // from 0 on
    std::string block, event, param; // no event for the script itself
    std::string told; // of such an action: the script that runs `param`
};
std::vector<TextEntry> text_outline(const TextBuffer& b);

// ---- Help
struct TextHelp { // what is known around the text
    const ScriptCatalogue* catalogue = nullptr;
    GameKind game = GameKind::etlegacy;
    const MapNames* names = nullptr;
    const std::vector<TextEntry>* outline = nullptr;
    std::vector<std::string> usual; // actions that often come next, best first
    std::vector<std::pair<std::string, std::string>> numbers; // buffer, with its name and a space and "shared" when it is
    std::function<const std::vector<std::string>*(ArgType)> files; // sounds, models and shaders
};

struct TextOffer {
    std::string word;   // what is written
    std::string shown, note; // in the list: the word, and what it is
    std::string title, text, example; // beside the list
    std::string before, after; // written around the word. | is where the caret goes
    Ink ink = Ink::plain;
    int score = 0;
    bool more = false; // something else can be chosen right after it
    std::vector<std::uint32_t> hits; // the letters of `shown` that were typed
};
// Best first. Empty when nothing fits, and when only what is there already does.
std::vector<TextOffer> suggest(const TextBuffer& b, std::size_t at, const TextHelp& help, std::size_t most = 200);
// How well typed letters fit a word: negative when they do not.
int fuzzy_score(std::string_view typed, std::string_view word, std::vector<std::uint32_t>* hits = nullptr);

struct ArgHelp { // the settings of the action at the caret
    std::string title, text, example;
    std::vector<std::string> parts; // the name of the action, and then each setting
    std::size_t now = 0;            // the one at the caret, 0 for none
    std::string now_text;
    std::size_t form = 0, forms = 1;
};
std::optional<ArgHelp> arg_help(const TextBuffer& b, std::size_t at, const TextHelp& help);

struct WordHelp { // for the mouse
    std::string title, text, example;
    std::size_t begin = 0, end = 0;
    std::string message; // a text for players, to show with its colours
};
std::optional<WordHelp> word_help(const TextBuffer& b, std::size_t at, const TextHelp& help);

struct TextTarget {
    std::optional<std::uint32_t> line; // in the text
    std::string thing;                 // or something in the map with this name
};
TextTarget find_meaning(const TextBuffer& b, std::size_t at, const TextHelp& help);

} // namespace spline
