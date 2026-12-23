#pragma once
// Runs script logic without the game: events, waits, numbers and who cuts whom
// short. It follows G_Script_ScriptChange and G_Script_ScriptRun in g_script.c.
// It is a simulation of the script only. Physics, players and everything the
// actions do in the map are left out, and are listed as steps.
#include "script/check.h"

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace spline {

struct SimEvent { // something that happens from outside
    int time = 0; // milliseconds after the start of the map
    std::string block, event, param;
};

struct SimStep {
    enum class Kind {
        event,     // an event began
        unheard,   // an event came that nothing listens for
        action,    // an action ran, or began to wait
        waiting,   // it did not finish in this frame
        finished,  // the event came to its end
        resumed,   // the event before it goes on
        discarded, // the event before it is lost for good
        stopped,   // an abort_if, or something like it, ended the event
        note,      // what the player would see, or something a simulation cannot know
        error,     // the game would stop here
    };
    Kind kind = Kind::note;
    int time = 0;
    std::uint32_t entity = 0; // block index
    ScriptPlace place;
    std::string text;
};
const char* to_string(SimStep::Kind kind);

struct SimNumbers {
    std::vector<std::array<int, 10>> accum; // by block
    std::array<int, 10> global{};
    std::map<std::string, int> cvars;
};

struct SimOptions {
    ScriptCheck with; // the catalogue must be there. The map gives distances
    int end = 60000;  // stop at this time
    std::uint32_t seed = 1; // the same number gives the same run
    bool warmup = false;
    std::vector<SimEvent> events;     // sorted by time or not
    std::vector<ScriptPlace> breakpoints;
    std::size_t skip_breaks = 0;      // go past this many stops
    std::size_t max_steps = 20000;
    bool fire_spawn = true;           // begin as the map does
    std::map<std::string, int> cvars; // settings of the server, 0 when missing
};

struct SimResult {
    std::vector<SimStep> steps;
    std::vector<std::pair<std::size_t, SimNumbers>> changes; // the numbers from this step on
    SimNumbers numbers;               // at the end
    int time = 0;
    bool at_break = false, stopped = false; // stopped by a mistake that would stop the game
    bool cut = false;                 // more steps than allowed
    std::vector<std::pair<std::uint32_t, ScriptPlace>> waiting; // what still runs at the end, by block
    const SimNumbers& at(std::size_t step) const;
};

SimResult simulate_script(const Script& script, const SimOptions& options);

} // namespace spline
