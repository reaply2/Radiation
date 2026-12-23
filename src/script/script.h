#pragma once
// Map scripts as text. The reader splits a file exactly as the game does
// (G_Script_ScriptParse in g_script.c and COM_ParseExt in q_shared.c), and
// keeps the original text of everything, so that a part nobody edited is
// written back byte for byte.
#include "map/document.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct ScriptAction {
    std::string name;              // as written
    std::vector<std::string> args; // for set, create and delete: key, value, key, value
    std::vector<std::string> comments; // on the lines before it, with their marks
    std::string side_comment;          // at the end of its line
    std::uint32_t line = 0;            // in the text it was read from

    bool same_meaning(const ScriptAction& other) const; // comments count, lines do not
};

struct ScriptHandler {
    std::string event;               // as written
    std::vector<std::string> params; // the game joins them with a space
    std::vector<ScriptAction> actions;
    std::vector<std::string> end_comments; // before the closing brace
    std::string lead; // spaces and comments before the event
    std::string raw;  // the original text from the event to the closing brace. Empty once edited.
    std::uint32_t line = 0;

    std::string param() const;
    bool same_meaning(const ScriptHandler& other) const;
};

struct ScriptBlock {
    std::string name;
    std::string lead; // spaces and comments before it
    std::string head; // original text from the name to the opening brace. Empty for a new block.
    std::string tail; // text before the closing brace
    std::string close = "}"; // or a longer word that begins with it, which ends the block too
    std::vector<ScriptHandler> handlers;
    std::uint32_t line = 0;
};

struct Script {
    std::vector<ScriptBlock> blocks;
    std::string tail; // after the last block. After a mistake that the game stops at, everything from there on
    std::string newline = "\n";
    bool broken = false; // the text could not be read to its end

    const ScriptBlock* find(std::string_view name) const; // the one the game would use
};

struct ParsedScript {
    Script script;
    std::vector<Diagnostic> problems;
};

constexpr std::size_t max_script_size = 4 << 20;
ParsedScript parse_script(std::string_view text);

// For each action the line in the written text, counted from 1.
struct ScriptLines {
    std::uint32_t block = 0, handler = 0;
    std::int32_t action = -1; // -1 for the handler itself, and -2 for the block
};
std::string write_script(const Script& script, std::vector<ScriptLines>* lines = nullptr);

// One setting as it must stand in the file, with quotes when it needs them.
std::string quote_script_word(std::string_view word);
std::string action_text(const ScriptAction& action); // on one line, without comments
// The settings of one action, split as the game splits them.
std::vector<std::string> split_script_words(std::string_view line);

bool same_meaning(const Script& a, const Script& b, std::string* reason = nullptr);
bool takes_keys(std::string_view action); // set, create and delete have a block of keys

} // namespace spline
