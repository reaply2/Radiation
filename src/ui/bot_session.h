#pragma once
// The waypoints, goals and bot script of the open map, with what a job found out about them.
#include "bots/bot_files.h"
#include "bots/bot_script.h"
#include "core/jobs.h"

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spline {

class Editor;

class BotSession {
public:
    explicit BotSession(Editor& editor) : editor_(editor) {}

    const BotData& data() const { return document_.data(); }
    BotDocument& document() { return document_; }
    const BotDocument& document() const { return document_; }
    bool modified() const { return document_.history().modified(); }
    bool wanted = false; // somebody looks at it, so also an empty one is checked

    bool edit(const char* label, const std::function<Status(BotData&)>& change); // one undo step. A failure is reported
    void undo();
    void redo();
    void changed(); // after somebody else edited the document
    std::uint64_t version = 0; // grows when anything here changed

    // ---- Selection
    std::vector<WayId> selection; // in the order of the clicks
    std::string goal;             // the chosen one
    bool selected(WayId id) const;
    void select(std::vector<WayId> ids);

    // ---- What a job made of it. It can be a moment older than the data.
    struct Checked {
        std::uint64_t version = 0;
        BotData data;
        std::shared_ptr<const NavWorld> world;
        WayGraph graph;
        std::vector<SpawnPlace> spawns;
        std::vector<WayProblem> problems;
        std::vector<PlanProblem> plan;
        std::vector<GameGoal> game;
        std::vector<Suggestion> suggestions;
        std::vector<BotReaction> reactions; // offers too
        std::vector<Announcement> said;
        std::vector<std::string> names;     // of all goals
        std::vector<std::pair<ObjectId, std::string>> changes; // walls and buildings that a preview can switch
    };
    const Checked& checked() const { return *checked_; }
    void check_soon();
    void map_changed();
    bool checking() const { return due_ || job_ != nullptr || generate_job_ != nullptr; }
    void fix(const WayProblem& problem);
    void fix(const PlanProblem& problem);

    void generate(const GenerateOptions& options);
    bool generating() const { return generate_job_ != nullptr; }
    float progress() const { return generate_job_ ? generate_job_->progress() : 0; }
    void cancel_generate();
    void write_table() const; // <map>.way.csv, beside the map
    void read_table();

    // ---- The way that bots take
    Traveller who;
    std::optional<Vec3> from, to;
    void find_route();
    const std::optional<WayGraph::Route>& route() const { return route_; }
    const std::string& route_text() const { return route_text_; }
    bool show_costs = false; // colours each point by the way to it from the spawn points
    const std::vector<float>& costs(); // by point of checked().graph

    // ---- Files
    const OpenedBots& opened() const { return opened_; }
    void use(OpenedBots opened); // another map was opened
    void saved(OpenedBots now, std::uint64_t state);
    bool conflict = false; // the last save found other files
    void reload();         // the files as they are now, as one undo step
    bool overwrite = false; // the next save replaces them

    void update();
    double seconds_to_update() const; // negative when nothing waits

private:
    Editor& editor_;
    BotDocument document_;
    OpenedBots opened_;
    std::shared_ptr<const Checked> checked_ = std::make_shared<Checked>();
    std::shared_ptr<const NavWorld> world_;
    JobPtr job_, generate_job_;
    bool due_ = false, map_old_ = true;
    std::chrono::steady_clock::time_point at_{};
    std::uint64_t opened_count_ = 0; // jobs for the map before this one are dropped
    std::optional<WayGraph::Route> route_;
    std::string route_text_;
    std::vector<float> costs_;
    std::uint64_t costs_version_ = UINT64_MAX;
};

} // namespace spline
