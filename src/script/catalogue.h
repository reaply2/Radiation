#pragma once
// What the game knows about script events and actions, with plain names, help
// and examples. The data is data/catalogue/script.json. tools/make_catalogue.cpp
// takes the names and words from the game source into script_source.json, and a
// test compares the two.
#include "core/result.h"
#include "script/script.h"
#include "vfs/vfs.h"

#include <filesystem>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

enum class ArgType {
    word,       // a fixed word
    integer, number, milliseconds, boolean, bit,
    text, message, rest, // rest: everything to the end of the line
    choice, ignored,
    team,       // 0 Axis, 1 Allies
    objective,  // 1 to 8
    entity,     // a targetname
    marker,     // a path_corner or a targetname
    scriptname, trigger, spline, spawnarea, speaker,
    sound, model, shader,
    goal,       // the target key of a trigger_objective_info
    accum, globalaccum, cvar,
    variable,   // only in flow nodes: $name, or a number written as "accum 3", "globalaccum 0" or "cvar name"
};
const char* to_string(ArgType type);

struct ScriptArg {
    std::string name, text;
    ArgType type = ArgType::text;
    std::vector<std::string> words; // the choices, or the spellings of a fixed word
    std::vector<std::string> labels; // what people see for each choice. Empty when the words are clear
    std::string preset;             // for a new node
    bool optional = false;
    // What works. Outside it the game stops or does nonsense.
    double least = -1e30, most = 1e30;
    bool above = false, below = false; // the ends themselves do not work
    bool allows(double value) const { return (above ? value > least : value >= least) && (below ? value < most : value <= most); }
};

struct ScriptOption { // a word that may follow the settings
    std::string word, text;
    std::vector<ScriptArg> args;
};

struct ScriptForm { // one way to use an action. Each is a node of its own in the list
    std::string title;
    std::vector<ScriptArg> args;
    bool stops = false; // may end the event here
    std::string waits;  // "", "always", "option", "frame", "anim", "setautospawn"

    // -1 when the fixed words are not there, or else how many of them are.
    int fit(std::span<const std::string> given) const;
};

struct ActionInfo {
    std::string name, group, text, example;
    std::vector<ScriptForm> forms; // at least one
    std::vector<ScriptOption> options;
    bool original = false, legacy = false;
    bool keys = false;       // followed by a block of keys
    bool whole = false;      // the game takes the whole line as one name
    bool moves = false;
    bool ordered = false;    // the options must stand in this order
    bool one_option = false; // only the first word counts

    bool in(GameKind game) const { return game == GameKind::et260b ? original : legacy; }
    std::size_t form_of(std::span<const std::string> args) const; // the best one, also for damaged settings
    const ScriptOption* option(std::string_view word) const;
};

struct EventInfo {
    std::string name, title, text, example;
    bool has_param = false;
    ScriptArg param;
    bool never = false; // no code in the game sends it
    std::vector<std::string> only; // the classes it is sent to, in small letters. Empty when that is not known
    bool original = false, legacy = false;
    bool in(GameKind game) const { return game == GameKind::et260b ? original : legacy; }
};

struct GameTrigger { // sent by the game itself
    std::string block, name, text; // block * stands for the entity it happens to
};

// The settings of an action, matched to what the catalogue says.
struct ReadArgs {
    std::size_t form = 0;
    struct Part {
        const ScriptArg* arg = nullptr; // null for a word the action does not know
        const ScriptOption* option = nullptr; // when it belongs to one
        std::size_t place = 0;          // in the settings. An option's own word has arg null and option set
    };
    std::vector<Part> parts;
    const ScriptArg* missing = nullptr; // the first needed setting that is not there
};

// What the game does with the entities of a class.
enum class ClassTrait {
    gone,         // removed when the map starts, so no script finds it
    no_use,       // alertentity stops the game
    needs_player, // the game crashes when a script and not a player uses it
    passes_on,    // uses its targets, for nobody
};

class ScriptCatalogue {
public:
    static Result<ScriptCatalogue> load(const std::filesystem::path& folder); // data/catalogue
    static Result<ScriptCatalogue> parse(std::string_view catalogue, std::string_view source);

    const ActionInfo* action(std::string_view name) const; // capitals do not matter, as in the game
    const EventInfo* event(std::string_view name) const;
    const std::map<std::string, ActionInfo>& actions() const { return actions_; }
    const std::map<std::string, EventInfo>& events() const { return events_; }
    const std::vector<std::string>& groups() const { return groups_; }
    const std::vector<GameTrigger>& game_triggers() const { return triggers_; }
    bool empty() const { return actions_.empty(); }
    bool is(ClassTrait trait, std::string_view classname) const;
    const std::vector<std::string>& fields() const { return fields_; } // the keys that delete knows

    static ReadArgs read_args(const ActionInfo& info, std::span<const std::string> args);

private:
    std::map<std::string, ActionInfo> actions_;
    std::map<std::string, EventInfo> events_;
    std::vector<std::string> groups_;
    std::vector<GameTrigger> triggers_;
    std::set<std::string> traits_[4];
    std::vector<std::string> fields_;
};

// Limits of the script reader and of the numbers, by game.
struct ScriptLimits {
    static constexpr std::size_t actions = 195;     // G_MAX_SCRIPT_STACK_ITEMS - 1, the reader stops when it reaches 196
    static constexpr std::size_t handlers = 196;    // G_MAX_SCRIPT_STACK_ITEMS
    static constexpr std::size_t line = 1023;       // MAX_INFO_STRING - 1
    static constexpr int accum = 10;                // G_MAX_SCRIPT_ACCUM_BUFFERS
    static constexpr int globalaccum(GameKind game) { return game == GameKind::et260b ? 8 : 10; } // MAX_SCRIPT_ACCUM_BUFFERS
};

} // namespace spline
