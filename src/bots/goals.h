#pragma once
// The goals of the bots: <map>_goals.gm, a table in the language GameMonkey.
// What nobody edited keeps its text.
#include "core/math.h"
#include "core/result.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct GmField;
struct GmValue {
    enum class Kind { text, number, vector, table, other };
    Kind kind = Kind::other;
    std::string text; // of a string without its quotes, else as it is written
    Vec3 vector;
    std::vector<GmField> table;
    bool operator==(const GmValue&) const;

    static GmValue string(std::string s);
    static GmValue number(double n);
    static GmValue vec(Vec3 v);
    static GmValue list(const std::vector<Vec3>& items); // [0] = Vec3(...), ...
};
struct GmField {
    std::string key; // as written: Position, or [0]
    GmValue value;
    friend bool operator==(const GmField&, const GmField&) = default;
};

struct BotGoal {
    std::string name;             // such as DEFEND_Wall_1
    std::vector<GmField> fields;
    std::string raw;              // the text in the file, empty once edited
    std::string lead;             // comments before it
    bool goal = true;             // false for other entries of the table, such as Version = 1. They only have raw

    const GmValue* find(std::string_view key) const;
    void set(std::string_view key, GmValue value); // forgets raw
    void remove(std::string_view key);
    std::string type() const;     // GoalType, or what the name begins with, in capitals
    std::optional<Vec3> position() const;
    std::vector<Vec3> aims() const; // directions
    double number(std::string_view key, double otherwise) const;
    int teams() const { return static_cast<int>(number("TeamAvailability", 6)); } // 2 Axis, 4 Allies
    // The game adds this goal itself, and the file only changes it.
    bool from_game() const { return number("CreateOnLoad", 1) == 0; }
    friend bool operator==(const BotGoal&, const BotGoal&) = default;
};
using BotGoalPtr = std::shared_ptr<const BotGoal>;

struct GoalFile {
    std::string head, tail; // around the table
    std::vector<BotGoalPtr> goals;
    bool empty() const { return goals.empty() && head.empty(); }
    const BotGoal* find(std::string_view name) const;
    std::string free_name(const std::string& wish) const; // DEFEND_Wall, DEFEND_Wall_2, ...
    friend bool operator==(const GoalFile&, const GoalFile&) = default;
};

constexpr std::size_t max_goals_size = std::size_t{16} << 20;
// Fails when the table contains more than plain values, because it would be damaged by writing it.
Result<GoalFile> read_goals(std::string_view text);
std::string write_goals(const GoalFile& goals);

struct GoalType {
    const char* type;   // as in GoalType
    const char* title;
    const char* text;
    bool aims = false;  // needs a direction to look at
    bool by_game = false; // comes from things in the map, not from a click
};
const std::vector<GoalType>& goal_types();
const GoalType* find_goal_type(std::string_view type);
// A new goal with what its type needs.
BotGoal make_goal(std::string_view type, std::string_view name, Vec3 position, std::optional<Vec3> look, int teams);

// _GetEntityName in g_etbot_interface.cpp: how a name from the map looks in the name of a goal.
std::string goal_word(std::string_view name);

} // namespace spline
