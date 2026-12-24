#pragma once
// The Bots window: making waypoints, goals, what bots do on announcements,
// routes, and what is wrong.
#include "ui/bot_tools.h"
#include "ui/editor.h"

namespace spline {

class BotPanel {
public:
    BotPanel(Editor& editor, BotTools& tools) : editor_(editor), tools_(tools) {}

    void draw(); // inside of its window
    bool focused() const { return focused_; }
    void hidden() { focused_ = false; }
    void show_tab(int tab) { want_tab_ = tab; }
    bool command(std::string_view id, bool only_ask); // of the Edit menu

    std::function<void()> on_open_tool;      // the waypoint tool
    std::function<void(Vec3)> on_look;       // move the camera there
    std::function<std::pair<Vec3, Vec3>()> camera; // where it is, and which way it looks

private:
    void draw_waypoints();
    void draw_goals();
    void draw_reactions();
    void draw_routes();
    void draw_problems();
    bool switches(std::vector<GoalSwitch>& list, const char* id);
    bool goal_name(const char* id, std::string& name, std::string_view type = {}); // a field with a list of those that exist
    bool teams(const char* id, int& value);
    void edit_plan(const char* label, const std::function<void(BotPlan&)>& change);

    Editor& editor_;
    BotTools& tools_;
    bool focused_ = false;
    int want_tab_ = -1;
    bool only_selection_ = false;
    double spacing_ = 224;
    int new_type_ = 0;
    std::string new_name_ = "Place", filter_;
    std::uint64_t field_version_ = UINT64_MAX;
    std::string field_goal_;
};

} // namespace spline
