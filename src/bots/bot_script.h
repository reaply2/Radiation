#pragma once
// <map>.gm: what Omni-bot runs for a map. The editor owns one marked block in
// it and one line in OnMapLoad. Everything else belongs to the user.
#include "bots/bot_files.h"
#include "bots/routes.h"
#include "script/script.h"

namespace spline {

// The text with the block brought up to date. A new script when there is none.
std::string update_bot_script(std::string_view old, const BotPlan& plan);

struct Announcement {
    std::string text;
    std::uint32_t node = 0;    // filled by the caller, which knows the graph
    std::uint32_t block = 0, handler = 0, action = 0;
};
// What the script can announce (G_ScriptAction_Announce, _TeamAnnounce and _Announce_Icon in g_script_actions.c).
std::vector<Announcement> announcements_of(const Script& script);
// The texts that a bot script waits for with OnTrigger, also in the part written by hand.
std::vector<std::string> triggers_of(std::string_view bot_script);

enum class PlanFix { none, new_text, remove };
struct PlanProblem {
    Severity severity = Severity::warning;
    std::string message, hint;
    std::size_t reaction = SIZE_MAX;
    std::string text; // the new text for PlanFix::new_text
    PlanFix fix = PlanFix::none;
};
// `names` are the goals that exist: from the file and from the game.
std::vector<PlanProblem> check_plan(const BotPlan& plan, std::string_view bot_script, const std::vector<Announcement>& said, const std::vector<std::string>& names);

// ---- What the map offers

// Goals that the game makes itself (GetGoals in g_etbot_interface.cpp).
struct GameGoal {
    std::string name, type;
    int teams = 6;
    Vec3 position;
    ObjectId entity = 0; // what the user would click
    std::string script;  // its script name, to find what is announced about it
};
std::vector<GameGoal> game_goals(const MapContent& map);

struct Suggestion {
    BotGoal goal;
    std::string why;
};
// Places to defend, attack, snipe, mine and bring things to. Those that the file has already are left out.
std::vector<Suggestion> suggest_goals(const MapContent& map, const std::vector<GameGoal>& game, const GoalFile& have, const WayGraph& ways, const NavWorld& world, Job* job = nullptr);
// What bots should do when the script announces that something is done with.
std::vector<BotReaction> suggest_reactions(const std::vector<GameGoal>& game, const GoalFile& goals, const Script& script, const std::vector<Announcement>& said, const BotPlan& have);
// Goals instead of the old flags, which go.
std::size_t convert_old_flags(BotData& data);

} // namespace spline
