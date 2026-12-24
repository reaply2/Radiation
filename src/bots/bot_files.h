#pragma once
// Everything about bots that belongs to one map, with undo, and its files:
//   <map>.way        waypoints       } Omni-bot reads these from its nav folder
//   <map>_goals.gm   goals           }
//   <map>.gm         script          }
//   <map>.bots       what only the editor needs: which points it made, and the plan behind the script
#include "bots/goals.h"
#include "bots/way.h"
#include "core/file_io.h"
#include "core/undo.h"
#include "map/document.h"

#include <filesystem>
#include <functional>
#include <optional>

namespace spline {

// Switches goals on or off. The name may end with .* for all that begin so.
struct GoalSwitch {
    std::string goals;
    int teams = 6; // 2 Axis, 4 Allies
    bool on = true;
    friend bool operator==(const GoalSwitch&, const GoalSwitch&) = default;
};
// What bots do when the game announces something.
struct BotReaction {
    std::string text;       // the announcement, letter by letter
    std::uint32_t node = 0; // the node of the script graph that sends it, or 0
    std::vector<GoalSwitch> switches;
    friend bool operator==(const BotReaction&, const BotReaction&) = default;
};
struct BotRoute {
    std::string goal;                // may end with .*
    std::vector<std::string> points; // names of ROUTE goals, from the start on
    double weight = 1;
    friend bool operator==(const BotRoute&, const BotRoute&) = default;
};
struct BotPlan {
    std::vector<GoalSwitch> start;
    std::vector<BotReaction> reactions;
    std::vector<BotRoute> routes;
    bool empty() const { return start.empty() && reactions.empty() && routes.empty(); }
    friend bool operator==(const BotPlan&, const BotPlan&) = default;
};

struct BotData {
    NavMap nav;
    GoalFile goals;
    BotPlan plan;
    bool empty() const { return nav.empty() && goals.empty() && plan.empty(); }
    friend bool operator==(const BotData&, const BotData&) = default;
};

class BotDocument {
public:
    const BotData& data() const { return data_; }
    UndoStack& history() { return history_; }
    const UndoStack& history() const { return history_; }
    std::uint64_t version() const { return version_; }

    Status edit(std::string label, const std::function<Status(BotData&)>& change); // one undo step, or none when nothing changed
    // Something that follows the mouse. Each preview begins with the data as it was before.
    Status preview(const std::function<Status(BotData&)>& change);
    void drop_preview();
    bool previewing() const { return before_ != nullptr; }
    void keep_preview(std::string label);
    void undo();
    void redo();
    void replace(BotData data); // of another map. Forgets the history

private:
    class Step;
    void show(const BotData& data);
    BotData data_;
    std::unique_ptr<BotData> before_;
    UndoStack history_{std::size_t{256} << 20};
    std::uint64_t version_ = 1;
};

// ---- Changing waypoints. All of them forget that a touched point was generated.
WayId add_point(NavMap& nav, Vec3 position);
const Waypoint* find_point(const NavMap& nav, WayId id);
void change_points(NavMap& nav, const std::vector<WayId>& ids, const std::function<void(Waypoint&)>& change);
void remove_points(NavMap& nav, const std::vector<WayId>& ids);
enum class LinkMode { both, one_way, none };
void set_link(NavMap& nav, WayId from, WayId to, LinkMode mode); // one_way takes away the way back
WayId split_link(NavMap& nav, WayId a, WayId b);                 // a new point in the middle
WayId merge_points(NavMap& nav, const std::vector<WayId>& ids);  // the first one stays, in the middle of all
// A copy on the other side of a plane through center, with its own links. For maps that are alike on both sides.
std::vector<WayId> mirror_points(NavMap& nav, const std::vector<WayId>& ids, int axis, double center);

// ---- Files
struct BotPaths {
    std::filesystem::path way, goals, script, plan;
};
BotPaths bot_files_of(const std::filesystem::path& map);

struct OpenedBots {
    BotData data;
    std::string script; // <map>.gm as it is on disk
    FileStamp way, goals, gm;
    std::vector<std::string> notes;
    // These files are there but could not be read. They stay as they are.
    std::optional<Error> way_error, goals_error;
};
OpenedBots open_bots(const std::filesystem::path& map); // no failure when nothing is there

struct SaveBotsOptions {
    int way_version = 8;
    bool replace = false; // also when the files changed on disk
    int backups = 5;
};
// Writes what changed, and gives the new stamps. `from` is what open_bots or the last save gave.
Result<OpenedBots> save_bots(const std::filesystem::path& map, const BotData& data, const OpenedBots& from, const SaveBotsOptions& options = {});

std::string write_plan_file(const BotData& data);
Status read_plan_file(std::string_view text, BotData& data); // marks the generated points and fills the plan

} // namespace spline
