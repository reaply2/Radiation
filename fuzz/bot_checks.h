#pragma once
// What must hold for every bot file, however damaged. Shared by the fuzzer
// and the short run in the tests.
#include "bots/bot_script.h"
#include "bots/goals.h"
#include "bots/way.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace spline::fuzz {

inline void check_bot_file(std::string_view data) {
    const auto fail = [](const std::string& what) { std::fprintf(stderr, "%s\n", what.c_str()), std::abort(); };
    for (const auto& read : {read_way(data), read_way_csv(data)}) {
        if (!read) continue;
        for (const int version : {8, 9}) {
            NavMap nav = read->nav;
            use_version(nav, version);
            const auto written = write_way(nav, version);
            if (!written) continue; // for example, text that is too long
            const auto back = read_way(*written);
            std::string reason;
            if (!back) fail("cannot read what was written: " + back.error().text());
            else if (!same_ways(nav, back->nav, &reason)) fail("a waypoint file changed: " + reason);
        }
        static_cast<void>(check_ways(read->nav, WayGraph(read->nav, nullptr), {}));
    }
    if (const auto goals = read_goals(data)) {
        const std::string text = write_goals(*goals);
        const auto back = read_goals(text);
        if (!back) fail("cannot read the goals that were written: " + back.error().text());
        else if (write_goals(*back) != text) fail("a goal file changed");
    }
    const BotPlan plan;
    const std::string once = update_bot_script(data, plan);
    if (update_bot_script(once, plan) != once) fail("a bot script grows each time");
    static_cast<void>(triggers_of(data));
}

} // namespace spline::fuzz
