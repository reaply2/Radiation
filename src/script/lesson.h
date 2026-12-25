#pragma once
// Guided lessons for scripts. A lesson is a small script in steps. It looks at
// the graph that somebody makes, and says what to do next. The lessons are in
// data/catalogue/lessons.json, and they use the things of the practice map.
#include "map/building.h"
#include "script/graph.h"
#include "script/simulate.h"

#include <filesystem>

namespace spline {

struct LessonStep {
    enum class Kind { number, node, wire } kind = Kind::node;
    GraphVariable number;
    GraphNode node;
    int after = -1; // the step before this one, or -1 for events. For wires where they begin
    int pin = 0;    // of the step before
    int to = -1, to_pin = 0; // for wires
    std::string why;
};

struct Lesson {
    std::string id, title, chapter;
    std::string goal; // what the script will do
    std::string see;  // what happens in the end
    std::string tip;  // mistakes that are easy to make
    std::string node; // the node that it teaches, see lesson_key. May be empty
    std::string function; // is there from the beginning, and shows the message it is given
    std::vector<LessonStep> steps;
    std::vector<SimEvent> tries; // what happens in the test at the end
    std::vector<std::string> expect; // in the steps of that test, in this order
};

class Lessons {
public:
    static Result<Lessons> load(const std::filesystem::path& folder, const ScriptCatalogue& catalogue); // data/catalogue
    static Result<Lessons> parse(std::string_view text, const ScriptCatalogue& catalogue);
    const std::vector<Lesson>& all() const { return all_; }
    const std::vector<std::string>& chapters() const { return chapters_; }
    const Lesson* find(std::string_view id) const;
    const Lesson* about(const GraphNode& node, const ScriptCatalogue& catalogue) const; // null when there is none
    std::size_t place(const Lesson& lesson) const { return static_cast<std::size_t>(&lesson - all_.data()); }

private:
    std::vector<Lesson> all_;
    std::vector<std::string> chapters_;
};

// Names the node and the way it is used, such as "accum inc" or "followspline".
std::string lesson_key(const GraphNode& node, const ScriptCatalogue& catalogue);

struct LessonState {
    enum class Do { number, event, whose, node, other, setting, connect, tryout } what = Do::tryout; // what to do next
    std::size_t step = 0;   // the number of steps when all are done
    NodeId node = 0;        // the one to look at, or the one before a new one
    int pin = 0;            // where the new one goes
    int arg = -1;           // the setting, as it stands in the node
    std::string setting;    // its name on the screen
    bool option = false;    // something to tick
    std::string value;      // that it should have
    NodeId target = 0;      // to connect with
    std::string text;       // all of this in words
    std::vector<NodeId> made; // which node belongs to each step, 0 for none yet
    friend bool operator==(const LessonState&, const LessonState&) = default;
};
LessonState look_at(const Lesson& lesson, const Graph& graph, const ScriptCatalogue& catalogue);
// Does what `state` asks for. Gives the node to look at.
Result<NodeId> do_step(const Lesson& lesson, const LessonState& state, Graph& graph);
Graph lesson_start(const Lesson& lesson);
Result<Graph> lesson_end(const Lesson& lesson, const ScriptCatalogue& catalogue); // with all steps done

// What happens in the test at the end.
std::vector<SimEvent> lesson_events(const Lesson& lesson, const LessonState& state);
// Puts a whole graph below another one, with its numbers and functions. Gives its first event.
NodeId add_graph(Graph& to, const Graph& part);
// One step of a test run in plain words, with four spaces in front of what an
// event does. Empty when nobody needs to know.
std::string step_words(const SimStep& step, const Graph& graph, const CompiledGraph& compiled, const ScriptCatalogue& catalogue);
// Did it show what it should?
bool lesson_worked(const Lesson& lesson, const SimResult& result);

// The things that the lessons use, in a room: a gate, a mat, a truck and more.
// The things in the room get a texture of their own, so that they stand out.
Status add_practice_map(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const Surfaces& surfaces, const std::string& things);
struct PracticeThing {
    const char *name, *text;
};
std::vector<PracticeThing> practice_things();

} // namespace spline
