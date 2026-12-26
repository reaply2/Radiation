#pragma once
// Finds mistakes in a map script before the game does.
#include "map/limits.h"
#include "script/catalogue.h"

#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace spline {

// What the script can talk about, taken from the map.
struct MapNames {
    struct Named {
        std::string name, classname;
        ObjectId object = 0;
        std::string target = {}; // small letters, only for targetnames
        int flags = 0; // spawnflags of targetnames. Of scriptnames 1 when it is destroyed in stages
    };
    std::vector<Named> targetnames, scriptnames, splines, spawn_areas, objectives; // sorted by name, a name may repeat
    std::vector<Named> triggers; // names that target_script_trigger entities send, with the script name in classname
    std::vector<Named> speakers; // of the speaker file (.sps), which speaker actions work on
    bool speakers_known = false;
    std::vector<std::pair<std::string, Vec3>> places; // by targetname or script name, for the simulator

    static MapNames from(const MapContent& map);
    static bool has(const std::vector<Named>& list, std::string_view name);
    static std::span<const Named> all(const std::vector<Named>& list, std::string_view name); // as they stand in the map
    void read_speakers(std::string_view file); // the text of sound/maps/<map>.sps, or nothing when there is none
};

// Why an action does not work with the things of this name, though they exist.
struct Unfit {
    Severity severity = Severity::warning;
    std::string why, hint;
};
std::optional<Unfit> unfit(const ScriptCatalogue& catalogue, const MapNames& map, std::string_view action, std::string_view name);

struct ScriptPlace { // in a Script
    std::uint32_t block = UINT32_MAX, handler = UINT32_MAX;
    std::int32_t action = -1;
    friend bool operator==(const ScriptPlace&, const ScriptPlace&) = default;
};

// What a click can do about a problem. apply_fix in assist.h does it.
struct ScriptFix {
    enum class Kind : std::uint8_t {
        none,
        name,         // the action or event is called `to`
        value,        // the setting `from` becomes `to`
        remove_value, // the setting `from` goes
        add_event,    // `to` gets an event `from`, with a name for it after a space
        wait_before,  // a wait of one second in front of it
        to_top,       // it and the rules of the match after it go to the top of the event
        add_brackets, // around the colour of the fog
        add_wait,     // the node at `place` gets the word wait
        remove_node,
        add_number,   // a number called `to`
        share_number, // all scripts see the number `to`
    } kind = Kind::none;
    std::string from, to;
    ScriptPlace place;
    std::int32_t arg = -1; // where `from` stands, or -1 for the first one
};

struct ScriptProblem {
    Severity severity = Severity::warning;
    std::string message, hint;
    std::uint32_t line = 0; // 0 when unknown
    ScriptPlace place;
    ScriptFix fix;
};

struct ScriptCheck {
    const ScriptCatalogue* catalogue = nullptr;
    GameKind game = GameKind::etlegacy;
    const MapNames* map = nullptr; // null when there is no map to compare with
    // Is there such a file? Empty when the game files are not known.
    std::function<bool(std::string_view)> sound_exists{}, model_exists{}, shader_exists{};
    std::function<bool(std::string_view)> class_exists{};
};

// Some words of a choice are only in one of the games.
bool word_in(GameKind game, std::string_view action, std::string_view word);

std::vector<ScriptProblem> check_script(const Script& script, const ScriptCheck& with);
// The sounds, models and pictures in a script that count for the limits of the game.
ScriptLoad load_of(const Script& script);

// Can this action pause the event it stands in?
bool can_wait(const ActionInfo& info, const ScriptAction& action);
// Names that helper events of the graph compiler begin with. Nobody else should use them.
constexpr std::string_view helper_prefix = "_sp_";

} // namespace spline
