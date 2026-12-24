#pragma once
// Finds mistakes in a map script before the game does.
#include "script/catalogue.h"

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace spline {

// What the script can talk about, taken from the map.
struct MapNames {
    struct Named {
        std::string name, classname;
        ObjectId object = 0;
    };
    std::vector<Named> targetnames, scriptnames, splines, spawn_areas, objectives; // sorted by name, a name may repeat
    std::vector<Named> triggers; // names that target_script_trigger entities send, with the script name in classname
    std::vector<std::pair<std::string, Vec3>> places; // by targetname or script name, for the simulator

    static MapNames from(const MapContent& map);
    static bool has(const std::vector<Named>& list, std::string_view name);
};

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
        add_wait,     // the node at `place` gets the word wait
        remove_node,
        add_number,   // a number called `to`
        share_number, // all scripts see the number `to`
    } kind = Kind::none;
    std::string from, to;
    ScriptPlace place;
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
};

std::vector<ScriptProblem> check_script(const Script& script, const ScriptCheck& with);

// Can this action pause the event it stands in?
bool can_wait(const ActionInfo& info, const ScriptAction& action);
// Names that helper events of the graph compiler begin with. Nobody else should use them.
constexpr std::string_view helper_prefix = "_sp_";

} // namespace spline
