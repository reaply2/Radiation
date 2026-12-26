#pragma once
// How much the games take, and how much of it a map uses. One list for the
// Problems, the window "What the map holds" and the manual. The numbers come
// from the source of both games, see docs/manual/features/109-numbers.md.
#include "map/document.h"

#include <set>
#include <string>
#include <vector>

namespace spline {

// Names in the script that the game counts together with those of the map.
struct ScriptLoad {
    std::set<std::string> sounds, models, shaders;
};

struct MapNumber {
    std::string name, help;
    std::size_t count = 0, limit = 0; // the most that works. 0 for none
    std::size_t advice = 0;           // more than this works, and is not good. 0 for none
    std::string over;                 // what happens above the limit
    std::string todo;                 // what helps
    bool stops = false;               // the game stops above it. Otherwise nobody promises that it works
    ObjectId object = 0;              // the first one that is too much
};
std::vector<MapNumber> map_numbers(const MapContent& map, const ScriptLoad& script = {});

// Those that are too large, in words.
std::vector<Diagnostic> check_numbers(const std::vector<MapNumber>& numbers);
// Things with more settings or longer ones than the game reads.
std::vector<Diagnostic> check_keys(const MapContent& map);

// A light in the game goes away while a map is compiled, and so on.
bool stays_in_game(const Entity& entity);

// Looks at a compiled map. Input is hostile, and a damaged file gives nothing.
std::vector<Diagnostic> check_compiled(std::string_view bsp);

} // namespace spline
