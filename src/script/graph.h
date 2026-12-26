#pragma once
// A map script as a graph of nodes. Each event is a chain of nodes from top to
// bottom. Flow nodes and named numbers are turned into plain script when it is
// written, see docs/adr/0010-script-graph.md.
#include "core/undo.h"
#include "script/check.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spline {

using NodeId = std::uint32_t; // unique in one graph, never reused, 0 for none

enum class NodeKind : std::uint8_t {
    event,   // name: the event, args: its parameter
    action,  // name: the action, args: its settings. An unknown name is kept as it is
    flow,    // name: one of flow_nodes()
    call,    // name: a function, args: its settings
    entry,   // name: a function. Its first node
    reroute, // a bend in a wire
    comment, // a note on the canvas
    frame,   // a group: a box with a name around nodes, which can be closed
};
const char* to_string(NodeKind kind);

struct GraphNode {
    NodeId id = 0;
    NodeKind kind = NodeKind::action;
    std::string name;
    std::string block;    // events: whose script. Everything else belongs to the events that lead to it
    int copy = 0;         // events: which block, when the file has several of one name. The game reads only the first
    std::string function; // the function this node is inside of, empty for the script itself
    std::vector<std::string> args;
    std::string text;     // of comments and frames
    std::vector<std::string> comments, end_comments; // script comments, with their marks
    std::string side_comment;
    std::string lead;     // events: text before it in the file
    std::shared_ptr<const ScriptHandler> origin; // events: as it was read, to write it back unchanged
    float x = 0, y = 0, w = 0, h = 0; // w and h only for comments and frames
    NodeId group = 0;     // the frame that holds this node or this frame
    std::string color;    // frames: "#4a7bd0", or empty
    bool closed = false;  // frames: only the title is shown, and not what they hold
};

struct GraphWire {
    NodeId from = 0, to = 0;
    std::uint8_t pin = 0, to_pin = 0;
    friend bool operator==(const GraphWire&, const GraphWire&) = default;
};

// Names a block, as in GraphNode::block and copy.
std::string block_key(std::string_view name, int copy);

struct GraphVariable {
    std::string name;
    std::string owner; // script name, or empty when all scripts share it
    int start = 0;     // the game begins with 0
    std::string note;
    friend bool operator==(const GraphVariable&, const GraphVariable&) = default;
};

struct GraphFunction {
    std::string name, note;
    std::vector<std::string> params; // used inside as $name
    friend bool operator==(const GraphFunction&, const GraphFunction&) = default;
};

struct GraphBlock {
    std::string name, lead, head, tail; // as in ScriptBlock
    std::string close = "}";
};

// Copying one is cheap, because the nodes are shared until they change.
struct Graph {
    using NodePtr = std::shared_ptr<const GraphNode>;
    std::vector<NodePtr> nodes; // events run in this order when several fit
    std::vector<GraphWire> wires;
    std::vector<GraphVariable> variables;
    std::vector<GraphFunction> functions;
    std::vector<GraphBlock> blocks;
    std::string tail, newline = "\n";
    bool broken = false; // the text after a mistake is in tail
    NodeId next_id = 1;

    const GraphNode* find(NodeId id) const;
    GraphNode* change(NodeId id); // makes a copy of the node first
    NodeId add(GraphNode node);
    void remove(NodeId id);       // with its wires
    // One wire leaves each pin, and a loop back to the start of an event makes no sense.
    Status connect(GraphWire wire);
    void disconnect(NodeId from, int pin);
    NodeId next(NodeId from, int pin = 0) const; // 0 for none
    const GraphVariable* variable(std::string_view name) const;
    const GraphFunction* function(std::string_view name) const;
    std::vector<NodeId> chain(NodeId start) const; // everything the node leads to, with itself
};

// ---- Flow nodes
struct FlowNode {
    std::string name, title, text, example;
    std::vector<std::string> inputs, outputs; // names of the pins
    std::vector<ScriptArg> settings;
    std::string group = "Logic";
};
const std::vector<FlowNode>& flow_nodes();
const FlowNode* flow_node(std::string_view name);

// ---- Events that the game does not send to scripts. Compiling adds entities to
// the map that do it. Each runs by itself, so they do not cut each other short.
const std::vector<FlowNode>& map_events();
const FlowNode* map_event(std::string_view name);
constexpr const char* map_event_block = "Map events"; // stands where others have a script name
// The block and the trigger that such an event becomes.
std::string holder_name(NodeId node);
constexpr const char* holder_trigger = "_sp_go";
const FlowNode* node_info(const GraphNode& node); // of flow nodes and these events, else null
int output_count(const GraphNode& node); // how many pins it has
int input_count(const GraphNode& node);
std::string output_name(const GraphNode& node, int pin);
std::string input_name(const GraphNode& node, int pin);
// The values of a "Choose by number" node, from "1 2 3".
std::vector<std::string> switch_values(const GraphNode& node);

// ---- Between script and graph
Graph import_script(const Script& script);
// One event and its actions as a chain. Gives the event. The nodes still need places.
NodeId import_handler(Graph& graph, const std::string& block, int copy, const ScriptHandler& handler);
// Places nodes in columns, one for each event. Without a list, all of them.
void arrange(Graph& graph, const std::vector<NodeId>* only = nullptr);
struct NodeSize {
    float w, h;
};
NodeSize node_size(const GraphNode& node); // on the canvas
constexpr NodeSize closed_group{270, 52};

// ---- Groups. Which nodes are in one is written in the nodes, and its box always fits around them.
bool is_color(std::string_view text); // "#4a7bd0"
void fit_groups(Graph& graph);        // GraphDocument does it after every edit
// A new group around these nodes, or 0 without any. Groups that are in it as a whole stay groups in it.
NodeId add_group(Graph& graph, const std::vector<NodeId>& nodes, const std::string& name);
void ungroup(Graph& graph, NodeId group); // what was in it stays
void set_group_open(Graph& graph, NodeId group, bool open); // what comes after it moves along
void close_gap(Graph& graph, NodeId group); // of a closed one, when its nodes were placed as if it were open
std::vector<NodeId> group_content(const Graph& graph, NodeId group); // also what is in groups in it
std::vector<NodeId> with_group_content(const Graph& graph, const std::vector<NodeId>& nodes);
std::vector<NodeId> connected_nodes(const Graph& graph, NodeId id); // by wires in both directions, with itself
// Nodes from this number on join the group of the node before them.
void group_new_nodes(Graph& graph, NodeId first_new);
// After a drag: what lies in an open group now belongs to it. What is in a group stays in its own.
void drop_in_groups(Graph& graph, const std::vector<NodeId>& moved);
void group_by_place(Graph& graph); // files of older versions only have boxes

struct GraphProblem : ScriptProblem {
    NodeId node = 0;
    NodeId fix_node = 0; // the node at fix.place
};
// Something the script needs in the map. add_map_helpers puts it there.
struct MapHelper {
    enum class Kind : std::uint8_t {
        entity, // with these keys, at the place of `at`, as a box when it has a size
        spawn,  // spawn points of the teams 1 (Axis), 2 (Allies) or 3 use `target`
        fired,  // the thing called `at` uses `target`
    } kind = Kind::entity;
    std::string classname;
    std::vector<std::pair<std::string, std::string>> keys;
    std::string at, target;
    double size = 0; // from the middle to each side
    int team = 0;
    NodeId node = 0;
};
struct CompiledGraph {
    std::vector<MapHelper> helpers;
    Script script;
    std::string text;
    std::vector<ScriptLines> lines; // by line number
    std::vector<std::vector<std::vector<NodeId>>> nodes; // block, handler, then 0 for the event and 1 + action
    std::vector<GraphProblem> problems; // that only the graph can have. check_graph has all
    std::vector<std::pair<std::string, int>> numbers;    // which buffer each named number got, in the order of variables
    std::vector<std::pair<std::string, int>> free_accum; // buffers left, by block
    int free_global = 0;

    NodeId node_at(ScriptPlace place) const;
};
CompiledGraph compile_graph(const Graph& graph, const ScriptCatalogue& catalogue, GameKind game);
std::vector<GraphProblem> check_graph(const Graph& graph, const CompiledGraph& compiled, const ScriptCheck& with);

// ---- The file beside the script, which keeps places, names and flow nodes
std::string write_graph_file(const Graph& graph, std::string_view script_text);
struct GraphFile {
    Graph graph;
    std::string script; // the text that was written with it
};
Result<GraphFile> read_graph_file(std::string_view text);

// The script was edited outside. Takes over what changed there since `base`,
// and keeps everything else. What changed on both sides is taken from the file,
// and named in `both`.
Graph merge_script(const Graph& graph, const Script& base, const Script& theirs, const CompiledGraph& ours, std::vector<std::string>* both = nullptr);

// ---- Editing with undo
class GraphDocument {
public:
    const Graph& graph() const { return graph_; }
    UndoStack& history() { return history_; }
    const UndoStack& history() const { return history_; }
    std::uint64_t version() const { return version_; } // changes with every edit, undo and redo

    // One undo step. A failure or no change leaves no trace.
    Status edit(std::string label, const std::function<Status(Graph&)>& change);
    // For something that follows the mouse: shows without a step until edit() or drop().
    void preview(Graph graph);
    void drop_preview();
    bool previewing() const { return before_ != nullptr; }
    void keep_preview(std::string label);
    void undo();
    void redo();
    void replace(Graph graph); // another script. Forgets the history

private:
    class Step;
    void show(const Graph& graph);
    Graph graph_;
    std::unique_ptr<Graph> before_; // while something previews
    UndoStack history_{std::size_t{128} << 20};
    std::uint64_t version_ = 1;
};

} // namespace spline
