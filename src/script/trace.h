#pragma once
// Follows the script of a running game. With g_scriptDebug 1 the game prints
// each event and action (G_Script_ScriptEvent and G_Script_ScriptRun in
// g_script.c), and this finds them in the script again.
#include "script/check.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct TraceStep {
    int time = 0;     // of the level, in milliseconds
    std::string name; // whose script it is
    std::string text; // the event or the action
    bool event = false, handled = true;
    std::optional<ScriptPlace> place; // empty when it is not in the script
};

class ScriptTrace {
public:
    explicit ScriptTrace(Script script) : script_(std::move(script)) {}
    // A piece of the log. It may end in the middle of a line. Hostile input.
    std::vector<TraceStep> add(std::string_view text);

private:
    std::optional<TraceStep> read(std::string_view line);
    Script script_;
    std::string rest_;
    std::map<std::string, ScriptPlace> at_; // where each script was last
};

} // namespace spline
