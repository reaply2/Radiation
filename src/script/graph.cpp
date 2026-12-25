#include "script/graph.h"

#include "core/platform.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>
#include <unordered_set>

namespace spline {

const char* to_string(NodeKind kind) {
    switch (kind) {
    case NodeKind::event: return "event";
    case NodeKind::action: return "action";
    case NodeKind::flow: return "flow";
    case NodeKind::call: return "call";
    case NodeKind::entry: return "entry";
    case NodeKind::reroute: return "reroute";
    case NodeKind::comment: return "comment";
    case NodeKind::frame: return "frame";
    }
    return "";
}

const GraphNode* Graph::find(NodeId id) const {
    for (const NodePtr& node : nodes) {
        if (node->id == id) return node.get();
    }
    return nullptr;
}

GraphNode* Graph::change(NodeId id) {
    for (NodePtr& node : nodes) {
        if (node->id != id) continue;
        auto copy = std::make_shared<GraphNode>(*node);
        GraphNode* out = copy.get();
        node = std::move(copy);
        return out;
    }
    return nullptr;
}

NodeId Graph::add(GraphNode node) {
    if (node.id == 0) node.id = next_id;
    next_id = std::max(next_id, node.id + 1);
    const NodeId id = node.id;
    nodes.push_back(std::make_shared<const GraphNode>(std::move(node)));
    return id;
}

void Graph::remove(NodeId id) {
    std::erase_if(nodes, [&](const NodePtr& n) { return n->id == id; });
    std::erase_if(wires, [&](const GraphWire& w) { return w.from == id || w.to == id; });
}

NodeId Graph::next(NodeId from, int pin) const {
    for (const GraphWire& w : wires) {
        if (w.from == from && w.pin == pin) return w.to;
    }
    return 0;
}

void Graph::disconnect(NodeId from, int pin) {
    std::erase_if(wires, [&](const GraphWire& w) { return w.from == from && w.pin == pin; });
}

Status Graph::connect(GraphWire wire) {
    const GraphNode *from = find(wire.from), *to = find(wire.to);
    const auto refuse = [](const char* why, const char* hint) { return Error{ErrorCode::invalid_argument, why, {}, hint}; };
    if (!from || !to) return refuse("one of the nodes does not exist.", "List the nodes and use their ids.");
    if (wire.pin >= output_count(*from)) return refuse("this node has no such output.", "Choose one of its outputs.");
    if (wire.to_pin >= input_count(*to)) return refuse("nothing can lead to this node.", "Events and starts of functions begin a chain.");
    if (from->function != to->function) return refuse("the nodes are in different functions.", "Use a call node to run a function.");
    if (from == to) return refuse("a node cannot lead to itself.", "Use a Loop node.");
    disconnect(wire.from, wire.pin);
    wires.push_back(wire);
    return {};
}

const GraphVariable* Graph::variable(std::string_view name) const {
    for (const GraphVariable& v : variables) {
        if (iequals(v.name, name)) return &v;
    }
    return nullptr;
}

const GraphFunction* Graph::function(std::string_view name) const {
    for (const GraphFunction& f : functions) {
        if (iequals(f.name, name)) return &f;
    }
    return nullptr;
}

std::vector<NodeId> Graph::chain(NodeId start) const {
    std::unordered_multimap<NodeId, NodeId> from;
    for (const GraphWire& w : wires) from.emplace(w.from, w.to);
    std::vector<NodeId> out{start};
    std::unordered_set<NodeId> seen{start};
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto [begin, end] = from.equal_range(out[i]);
        for (auto it = begin; it != end; ++it) {
            if (seen.insert(it->second).second) out.push_back(it->second);
        }
    }
    return out;
}

// ---- Flow nodes

const std::vector<FlowNode>& flow_nodes() {
    static const std::vector<FlowNode> nodes = [] {
        const auto arg = [](const char* name, ArgType type, const char* text, const char* preset, std::vector<std::string> words = {}) {
            ScriptArg a;
            a.name = name, a.type = type, a.text = text, a.preset = preset, a.words = std::move(words);
            return a;
        };
        const std::vector<std::string> compare{"==", "!=", "<", ">", "<=", ">=", "bit on", "bit off"};
        return std::vector<FlowNode>{
            {"branch", "If", "Compares a number and goes on in one of two ways.", "If gates_open is 2, end the round, or else show a message.", {""}, {"Yes", "No"},
             {arg("what", ArgType::variable, "A number, or for example: cvar g_gametype", ""), arg("is", ArgType::choice, "How to compare", "==", {"==", "!=", "<", ">", "<=", ">=", "bit on", "bit off"}), arg("value", ArgType::integer, "What to compare with", "1")}},
            {"sequence", "One after the other", "Runs each output to its end, then the next one. A 'Stop if' inside ends all of it.", "Open the gate, then ring the alarm.", {""}, {"First", "Then"},
             {arg("outputs", ArgType::integer, "How many, 2 to 8", "2")}},
            {"random", "One at random", "Goes on in one of its outputs, each as likely as the others.", "Play one of three sounds.", {""}, {"1", "2"},
             {arg("outputs", ArgType::integer, "How many, 2 to 8", "2")}},
            {"counter", "Count to", "Adds one each time it is reached, and tells when there are enough.", "After three hits, break the wall.", {""}, {"Reached", "Not yet"},
             {arg("count", ArgType::integer, "How many times", "3"), arg("start again", ArgType::choice, "Begin at 0 again when it is reached", "yes", {"yes", "no"})}},
            {"once", "Only once", "Goes on the first time, and never again in this round.", "Announce the first blood once.", {""}, {"First time"}, {}},
            {"gate", "Gate", "Lets things through while it is open.", "Ring the alarm only while the power is on.", {"Go through", "Open", "Close"}, {"Out"},
             {arg("at the start", ArgType::choice, "How it is when the map starts", "open", {"open", "closed"})}},
            {"loop", "Repeat", "Runs its first output again and again, with a pause in between.", "Blink a light every second.", {""}, {"Each time", "Done"},
             {arg("times", ArgType::text, "A number, or forever", "5"), arg("pause", ArgType::milliseconds, "Time between two rounds, at least 0.05 seconds. Without a pause the game would stop.", "1000")}},
            {"check", "If several", "Compares two or more numbers at once, and goes on in one of two ways.", "If both generators are off and the gate is closed, sound the alarm.", {""}, {"Yes", "No"},
             {arg("when", ArgType::choice, "All of these must be true, or any one of them is enough", "all", {"all", "any"}),
              arg("what", ArgType::variable, "A number, or for example: cvar g_gametype", ""), arg("is", ArgType::choice, "How to compare", "==", compare), arg("value", ArgType::integer, "What to compare with", "1"),
              arg("what", ArgType::variable, "A number, or for example: cvar g_gametype", ""), arg("is", ArgType::choice, "How to compare", "==", compare), arg("value", ArgType::integer, "What to compare with", "1")}},
            {"switch", "Choose by number", "Goes on in the output that has the value of the number, or in Other.", "Stage 1 shows the first order, stage 2 the second one.", {""}, {"1", "2", "3", "Other"},
             {arg("what", ArgType::variable, "A number, or for example: cvar g_gametype", ""), arg("values", ArgType::text, "The values that have an output, with spaces between them. At most 7", "1 2 3")}},
            {"until", "Wait until", "Looks at a number again and again, and goes on once it fits.", "Wait until both switches are on, then open the gate.", {""}, {"Then"},
             {arg("what", ArgType::variable, "A number, or for example: cvar g_gametype", ""), arg("is", ArgType::choice, "How to compare", "==", compare), arg("value", ArgType::integer, "What to compare with", "1"),
              arg("look every", ArgType::milliseconds, "Time between two looks, at least 0.05 seconds", "500")}},
            {"all", "When all have happened", "Goes on once each of its inputs was reached, in any order. The inputs may come from events of different things.", "When the radar and the fuel dump are both gone, the Allies win.", {"First", "Second"}, {"All done"},
             {arg("inputs", ArgType::integer, "How many, 2 to 6", "2"), arg("start again", ArgType::choice, "Begin again when all have happened", "no", {"yes", "no"})}},
            {"chance", "By chance", "Goes on in Yes as often as you say, and else in No.", "One time in four a plane flies over.", {""}, {"Yes", "No"},
             {arg("percent", ArgType::integer, "0 is never, 100 is always", "50")}},
            {"in_turns", "In turns", "Goes on in the first output the first time, in the second one the next time, and so on around.", "A switch opens the gate, and closes it the next time.", {""}, {"1", "2"},
             {arg("outputs", ArgType::integer, "How many, 2 to 8", "2")}},
            {"parallel", "At the same time", "Starts all its outputs at once. Each goes on by itself, also when another one waits.", "Ring the alarm for a minute while the gate closes.", {""}, {"1", "2"},
             {arg("outputs", ArgType::integer, "How many, 2 to 8", "2")}},
            {"later", "Now and later", "Goes on at once in Now, and after some seconds in Later. Later comes even when something else happens in between.", "Close the gate again ten seconds after it opened.", {""}, {"Now", "Later"},
             {arg("seconds", ArgType::number, "How much later", "5")}},
            {"cooldown", "Not too often", "Goes on, and then blocks for some seconds.", "Show the warning at most once in half a minute.", {""}, {"Go on", "Too soon"},
             {arg("seconds", ArgType::number, "How long nothing gets through", "30")}},
            {"countdown", "Count down", "Tells everybody how many seconds are left, and goes on at the end.", "Tell that the train leaves in 30, 20, 10, 5, 4, 3, 2, 1 seconds.", {""}, {"At the end"},
             {arg("seconds", ArgType::integer, "How long, 1 to 3600", "30"), arg("text", ArgType::message, "The message. # becomes the seconds that are left", "# seconds left")}},
            {"compare", "If a number against another", "Compares two numbers of the script, from 0 to 4095, and goes on in one of two ways.", "If the Allies have more points than the Axis, they win.", {""}, {"Yes", "No"},
             {arg("number", ArgType::variable, "The first number", ""), arg("is", ArgType::choice, "How to compare", ">", {"==", "!=", "<", ">", "<=", ">="}), arg("than", ArgType::variable, "The second number", "")}, "Numbers"},
            {"calc", "Calculate", "Sets a number to another one, or adds or takes away another one. The other one can be 0 to 4095.", "Add the points of this round to the points of the match.", {""}, {""},
             {arg("number", ArgType::variable, "The number that changes", ""), arg("how", ArgType::choice, "= sets it, + adds, - takes away", "+", {"=", "+", "-"}), arg("by", ArgType::variable, "Another number, or a value such as 5", "1")}, "Numbers"},
            {"big_message", "Show a message in the middle", "Shows text in the middle of the screen, to everybody or to one team.", "Tell the Allies to hurry.", {""}, {""},
             {arg("text", ArgType::message, "The text", ""), arg("who", ArgType::choice, "Who sees it", "everybody", {"everybody", "axis", "allies"})}, "Messages"},
            {"sound_all", "Sound for everybody", "A sound that is as loud everywhere.", "Sirens when the base is attacked.", {""}, {""},
             {arg("sound", ArgType::sound, "A sound of the game or of your map", ""), arg("who", ArgType::choice, "Who hears it", "everybody", {"everybody", "axis", "allies"})}, "Sound"},
            {"sound_at", "Sound at a place", "A sound that comes from a thing in the map.", "A creak at the old door.", {""}, {""},
             {arg("sound", ArgType::sound, "A sound of the game or of your map", ""), arg("place", ArgType::entity, "It comes from this thing", ""), arg("distance", ArgType::integer, "How far one can hear it", "1250")}, "Sound"},
            {"explosion", "Explosion", "An explosion with fire, smoke and pieces at a thing in the map. It can hurt players.", "The fuel tank goes up.", {""}, {""},
             {arg("place", ArgType::entity, "It happens at this thing", ""), arg("damage", ArgType::integer, "Damage in the middle, and also how far it reaches. 0 hurts nobody", "0"), arg("pieces", ArgType::choice, "What flies around", "rock", {"wood", "glass", "metal", "brick", "rock"})}, "Effects"},
            {"smoke", "Smoke on or off", "Starts smoke that rises from a thing in the map, and stops it the next time.", "The wreck smokes.", {""}, {""},
             {arg("place", ArgType::entity, "It rises from this thing", ""), arg("size", ArgType::integer, "How wide it gets", "96")}, "Effects"},
            {"shake", "Shake the view", "The view of all players shakes, as when bombs fall nearby.", "The wall comes down.", {""}, {""},
             {arg("seconds", ArgType::integer, "How long", "2"), arg("strength", ArgType::integer, "1 to 10", "5")}, "Effects"},
            {"hurt", "Danger zone on or off", "Players around a thing in the map lose health, until this is reached again.", "Gas fills the bunker.", {""}, {""},
             {arg("place", ArgType::entity, "Around this thing", ""), arg("size", ArgType::integer, "From the middle to each side", "128"), arg("damage", ArgType::integer, "Health lost each second", "10")}, "Effects"},
            {"win", "A team wins", "Ends the round, and this team has won.", "The documents are gone, so the Allies win.", {""}, {""},
             {arg("team", ArgType::choice, "The winner", "allies", {"axis", "allies"})}, "Match"},
        };
    }();
    return nodes;
}

const std::vector<FlowNode>& map_events() {
    static const std::vector<FlowNode> events = [] {
        const auto arg = [](const char* name, ArgType type, const char* text, const char* preset, std::vector<std::string> words = {}) {
            ScriptArg a;
            a.name = name, a.type = type, a.text = text, a.preset = preset, a.words = std::move(words);
            return a;
        };
        const auto team = [&] { return arg("who", ArgType::choice, "Whose players", "everybody", {"everybody", "axis", "allies"}); };
        const auto message = [&] { return arg("tell them", ArgType::message, "Text in the middle of the screen that only this player sees. It may stay empty", ""); };
        return std::vector<FlowNode>{
            {"player_spawned", "When a player spawns", "Runs each time a player comes into the map at a spawn point, also after dying. When somebody else spawns during a wait, it starts again from the top.", "Tell the player what to do.", {}, {""}, {team(), message()}, "Events"},
            {"player_near", "When a player comes near", "Runs when a player is close to a thing in the map.", "The alarm rings when somebody comes to the gate.", {}, {""},
             {arg("place", ArgType::entity, "Near this thing", ""), arg("distance", ArgType::integer, "From its middle to each side", "128"), team(),
              arg("class", ArgType::choice, "Only players of this class", "any", {"any", "soldier", "medic", "engineer", "fieldops", "covertops"}), arg("pause", ArgType::number, "Seconds until it can run again. -1 is never", "2"), message()}, "Events"},
            {"thing_used", "When something is used", "Runs when a button is pressed, a trigger is touched, an item is taken or an explosive wall breaks.", "Count how many ammo packs were taken.", {}, {""},
             {arg("thing", ArgType::entity, "The button, trigger, item or wall", "")}, "Events"},
            {"every", "Again and again", "Runs every so many seconds, for the whole round.", "A plane flies over every two minutes.", {}, {""}, {arg("seconds", ArgType::number, "Time between two times", "30")}, "Events"},
            {"after", "After some time", "Runs once, so many seconds after the start of the round.", "Reinforcements arrive after five minutes.", {}, {""}, {arg("seconds", ArgType::number, "Seconds after the start", "60")}, "Events"},
            {"number_becomes", "When a number changes to", "Runs each time the comparison becomes true. All scripts must share the number.", "When three radars are gone, the Allies win.", {}, {""},
             {arg("what", ArgType::variable, "A shared number", ""), arg("is", ArgType::choice, "How to compare", ">=", {"==", "!=", "<", ">", "<=", ">="}), arg("value", ArgType::integer, "What to compare with", "3")}, "Events"},
        };
    }();
    return events;
}

const FlowNode* map_event(std::string_view name) {
    for (const FlowNode& e : map_events()) {
        if (iequals(e.name, name)) return &e;
    }
    return nullptr;
}

const FlowNode* node_info(const GraphNode& node) { return node.kind == NodeKind::flow ? flow_node(node.name) : node.kind == NodeKind::event ? map_event(node.name) : nullptr; }
std::string holder_name(NodeId node) { return std::string(helper_prefix) + std::to_string(node); }

const FlowNode* flow_node(std::string_view name) {
    for (const FlowNode& f : flow_nodes()) {
        if (f.name == name) return &f;
    }
    return nullptr;
}

int output_count(const GraphNode& node) {
    if (node.kind == NodeKind::comment || node.kind == NodeKind::frame) return 0;
    if (node.kind != NodeKind::flow) return 1;
    if (node.name == "sequence" || node.name == "random" || node.name == "in_turns" || node.name == "parallel") return std::clamp(node.args.empty() ? 2 : std::atoi(node.args[0].c_str()), 2, 8);
    if (node.name == "switch") return static_cast<int>(switch_values(node).size()) + 1;
    const FlowNode* f = flow_node(node.name);
    return f ? static_cast<int>(f->outputs.size()) : 1;
}

int input_count(const GraphNode& node) {
    if (node.kind == NodeKind::comment || node.kind == NodeKind::frame || node.kind == NodeKind::event || node.kind == NodeKind::entry) return 0;
    if (node.kind != NodeKind::flow) return 1;
    if (node.name == "all") return std::clamp(node.args.empty() ? 2 : std::atoi(node.args[0].c_str()), 2, 6);
    const FlowNode* f = flow_node(node.name);
    return f ? static_cast<int>(f->inputs.size()) : 1;
}

std::string output_name(const GraphNode& node, int pin) {
    if (node.kind != NodeKind::flow) return {};
    if (node.name == "random" || node.name == "in_turns" || node.name == "parallel") return std::to_string(pin + 1);
    if (node.name == "sequence") return pin == 0 ? "First" : "Then";
    if (node.name == "switch") {
        const std::vector<std::string> values = switch_values(node);
        return pin < static_cast<int>(values.size()) ? values[static_cast<std::size_t>(pin)] : "Other";
    }
    const FlowNode* f = flow_node(node.name);
    return f && pin < static_cast<int>(f->outputs.size()) ? f->outputs[static_cast<std::size_t>(pin)] : std::string();
}

std::string input_name(const GraphNode& node, int pin) {
    if (node.kind != NodeKind::flow || pin < 0) return {};
    static const std::vector<std::string> order{"First", "Second", "Third", "Fourth", "Fifth", "Sixth"};
    if (node.name == "all") return pin < static_cast<int>(order.size()) ? order[static_cast<std::size_t>(pin)] : std::string();
    const FlowNode* f = flow_node(node.name);
    return f && pin < static_cast<int>(f->inputs.size()) ? f->inputs[static_cast<std::size_t>(pin)] : std::string();
}

std::vector<std::string> switch_values(const GraphNode& node) {
    std::vector<std::string> out;
    std::string word;
    const std::string text = node.args.size() > 1 ? node.args[1] + " " : std::string();
    for (const char c : text) {
        if (c != ' ' && c != ',' && c != '\t') word += c;
        else if (!word.empty() && out.size() < 7) out.push_back(std::exchange(word, {}));
    }
    return out;
}

// ---- Import and layout

namespace {

// The node chain of one handler. Gives the event node.
NodeId import_handler(Graph& graph, const std::string& block, int copy, const ScriptHandler& handler) {
    GraphNode event;
    event.kind = NodeKind::event;
    event.name = handler.event;
    event.block = block;
    event.copy = copy;
    event.args = handler.params;
    event.end_comments = handler.end_comments;
    event.lead = handler.lead;
    event.origin = std::make_shared<const ScriptHandler>(handler);
    const NodeId first = graph.add(std::move(event));
    NodeId last = first;
    for (const ScriptAction& action : handler.actions) {
        GraphNode node;
        node.name = action.name;
        node.args = action.args;
        node.comments = action.comments;
        node.side_comment = action.side_comment;
        const NodeId id = graph.add(std::move(node));
        graph.wires.push_back({last, id, 0, 0});
        last = id;
    }
    return first;
}

} // namespace

std::string block_key(std::string_view name, int copy) {
    std::string key = ascii_lower(name);
    if (copy > 0) key += '\x02' + std::to_string(copy);
    return key;
}

Graph import_script(const Script& script) {
    Graph graph;
    graph.tail = script.tail;
    graph.newline = script.newline;
    graph.broken = script.broken;
    std::unordered_map<std::string, int> copies;
    for (const ScriptBlock& block : script.blocks) {
        const int copy = copies[ascii_lower(block.name)]++;
        graph.blocks.push_back({block.name, block.lead, block.head, block.tail, block.close});
        for (const ScriptHandler& handler : block.handlers) import_handler(graph, block.name, copy, handler);
    }
    arrange(graph);
    return graph;
}

NodeSize node_size(const GraphNode& node) {
    if (node.kind == NodeKind::frame && node.closed) return closed_group;
    if (node.kind == NodeKind::comment || node.kind == NodeKind::frame) return {std::max(node.w, 80.0f), std::max(node.h, 40.0f)};
    if (node.kind == NodeKind::reroute) return {16, 16};
    const bool keys = node.kind == NodeKind::action && takes_keys(node.name);
    const std::size_t rows = std::min<std::size_t>(keys ? (node.args.size() + 1) / 2 : node.args.empty() ? 0 : 1, 6);
    const float pins = output_count(node) > 1 ? 18.0f : 0.0f;
    return {std::max({270.0f, 64.0f * static_cast<float>(output_count(node)), 78.0f * static_cast<float>(input_count(node))}), 30.0f + 18.0f * static_cast<float>(rows) + (node.comments.empty() && node.side_comment.empty() ? 0.0f : 18.0f) + (node.kind == NodeKind::event ? 18.0f : 0.0f) + pins};
}

void arrange(Graph& graph, const std::vector<NodeId>* only) {
    constexpr float gap_x = 60, gap_y = 22, row = 90;
    std::unordered_map<NodeId, std::size_t> index;
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) index[graph.nodes[i]->id] = i;
    std::unordered_multimap<NodeId, GraphWire> out;
    for (const GraphWire& w : graph.wires) out.emplace(w.from, w);
    std::unordered_set<NodeId> done, chosen;
    if (only) chosen = {only->begin(), only->end()};
    const auto wanted = [&](const GraphNode& n) { return n.kind != NodeKind::comment && n.kind != NodeKind::frame && (!only || chosen.contains(n.id)); };

    struct Placed {
        float right, bottom;
    };
    std::vector<NodeId> fresh; // placed by the last call
    const auto group_of = [&](NodeId id) {
        const auto at = index.find(id);
        return at == index.end() ? NodeId{0} : graph.nodes[at->second]->group;
    };
    const bool folded = std::any_of(graph.nodes.begin(), graph.nodes.end(), [](const Graph::NodePtr& n) { return n->kind == NodeKind::frame && n->closed; });
    const auto place = [&](NodeId start, float left, float top) {
        // Depth first with an own stack, because a chain may have thousands of nodes.
        struct Item {
            NodeId id;
            float x, y;
        };
        float right = left, bottom = top;
        std::vector<Item> stack{{start, left, top}};
        fresh.clear();
        while (!stack.empty()) {
            const Item item = stack.back();
            stack.pop_back();
            const auto at = index.find(item.id);
            if (at == index.end() || !wanted(*graph.nodes[at->second]) || !done.insert(item.id).second) continue;
            const float x = std::max(item.x, item.x > left ? right + gap_x - 60 : left);
            fresh.push_back(item.id);
            const NodeSize size = node_size(*graph.nodes[at->second]);
            if (graph.nodes[at->second]->x != x || graph.nodes[at->second]->y != item.y) {
                auto copy = std::make_shared<GraphNode>(*graph.nodes[at->second]);
                copy->x = x, copy->y = item.y;
                graph.nodes[at->second] = std::move(copy);
            }
            right = std::max(right, x + size.w + (item.x > left ? 30 : 0));
            bottom = std::max(bottom, item.y + size.h);
            std::vector<GraphWire> next;
            const auto [begin, end] = out.equal_range(item.id);
            for (auto it = begin; it != end; ++it) next.push_back(it->second);
            std::sort(next.begin(), next.end(), [](const GraphWire& a, const GraphWire& b) { return a.pin > b.pin; });
            for (const GraphWire& w : next) stack.push_back({w.to, x + (w.pin == 0 ? 0 : 1), item.y + size.h + gap_y + (group_of(w.to) == group_of(item.id) ? 0 : group_of(w.to) ? 56.0f : 24.0f)}); // room for the title and the edge of a group
        }
        if (folded) {
            // Closed groups take less room than what they hold.
            const std::unordered_set<NodeId> mine(fresh.begin(), fresh.end());
            fit_groups(graph);
            std::vector<std::pair<std::size_t, NodeId>> closed; // the small ones first, because they may be in others
            for (const Graph::NodePtr& n : graph.nodes) {
                if (n->kind != NodeKind::frame || !n->closed) continue;
                const std::vector<NodeId> in = group_content(graph, n->id);
                if (!in.empty() && std::all_of(in.begin(), in.end(), [&](NodeId id) { return mine.contains(id) || !index.contains(id) || !wanted(*graph.nodes[index[id]]); })) closed.emplace_back(in.size(), n->id);
            }
            std::sort(closed.begin(), closed.end());
            std::unordered_set<NodeId> hidden;
            for (const auto& [count, id] : closed) {
                close_gap(graph, id);
                for (const NodeId in : group_content(graph, id)) hidden.insert(in);
            }
            if (!closed.empty()) {
                right = left, bottom = top;
                const auto count = [&](NodeId id) {
                    const GraphNode& n = *graph.nodes[index[id]];
                    if (!hidden.contains(id)) right = std::max(right, n.x + node_size(n).w), bottom = std::max(bottom, n.y + node_size(n).h);
                };
                for (const NodeId id : fresh) count(id);
                for (const auto& [n, id] : closed) count(id);
            }
        }
        return Placed{right, bottom};
    };

    float origin_x = 0, origin_y = 0;
    if (only && !only->empty()) {
        origin_x = origin_y = 1e9f;
        for (const Graph::NodePtr& n : graph.nodes) {
            if (chosen.contains(n->id)) origin_x = std::min(origin_x, n->x), origin_y = std::min(origin_y, n->y);
        }
    }
    float y = origin_y;
    std::vector<std::string> rows;
    std::unordered_map<std::string, std::vector<NodeId>> starts;
    std::unordered_set<NodeId> reached;
    for (const GraphWire& w : graph.wires) {
        if (!only || chosen.contains(w.from)) reached.insert(w.to);
    }
    std::unordered_map<std::string, int> copies;
    for (const GraphBlock& block : graph.blocks) {
        if (std::string key = block_key(block.name, copies[ascii_lower(block.name)]++); starts.try_emplace(key).second) rows.push_back(std::move(key));
    }
    for (const Graph::NodePtr& n : graph.nodes) {
        if (!wanted(*n) || (n->kind != NodeKind::event && reached.contains(n->id))) continue;
        std::string key = n->kind == NodeKind::event ? block_key(n->block, n->copy) : "\x01" + n->function;
        if (starts.try_emplace(key).second) rows.push_back(key);
        starts[key].push_back(n->id);
    }
    for (const std::string& key : rows) {
        float x = origin_x, bottom = y;
        for (const NodeId id : starts[key]) {
            const Placed placed = place(id, x, y);
            x = placed.right + gap_x;
            bottom = std::max(bottom, placed.bottom);
        }
        if (bottom > y) y = bottom + row;
    }
    // Rings that no event leads to.
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        if (wanted(*graph.nodes[i]) && !done.contains(graph.nodes[i]->id)) y = place(graph.nodes[i]->id, origin_x, y).bottom + row;
    }
}

// ---- Merge

Graph merge_script(const Graph& graph, const Script& base, const Script& theirs, const CompiledGraph& ours, std::vector<std::string>* both) {
    Graph out = graph;
    using Key = std::tuple<std::string, std::string, int>; // block, event with parameter, which one of the same name
    const auto handlers = [](const Script& script) {
        std::map<Key, const ScriptHandler*> found;
        std::map<std::pair<std::string, std::string>, int> count;
        std::map<std::string, int> copies;
        for (const ScriptBlock& block : script.blocks) {
            const std::string b = block_key(block.name, copies[ascii_lower(block.name)]++);
            for (const ScriptHandler& h : block.handlers) {
                const std::string e = ascii_lower(h.event + " " + h.param());
                found[{b, e, count[{b, e}]++}] = &h;
            }
        }
        return found;
    };
    const auto old = handlers(base), now = handlers(theirs), mine = handlers(ours.script);
    std::map<Key, NodeId> event_nodes;
    {
        std::map<std::pair<std::string, std::string>, int> count;
        std::map<std::string, int> copies;
        for (std::size_t b = 0; b < ours.script.blocks.size(); ++b) {
            const std::string lower = ascii_lower(ours.script.blocks[b].name), name = block_key(lower, copies[lower]++);
            for (std::size_t h = 0; h < ours.script.blocks[b].handlers.size(); ++h) {
                const ScriptHandler& handler = ours.script.blocks[b].handlers[h];
                const std::string e = ascii_lower(handler.event + " " + handler.param());
                event_nodes[{name, e, count[{name, e}]++}] = ours.nodes[b][h][0];
            }
        }
    }
    const auto same = [](const ScriptHandler* a, const ScriptHandler* b) { return a && b ? a->same_meaning(*b) : a == b; };
    const auto get = [](const std::map<Key, const ScriptHandler*>& in, const Key& key) {
        const auto it = in.find(key);
        return it == in.end() ? nullptr : it->second;
    };
    const auto is_helper = [](const Key& key) { return std::get<1>(key).starts_with("trigger " + std::string(helper_prefix)); };
    // Whole blocks that belong to nodes. They are written again from the nodes.
    const auto is_holder = [&](const Key& key) { return std::get<0>(key).starts_with(helper_prefix) && event_nodes.contains(key); };
    // A changed helper belongs to a flow node, which text cannot change. The whole block is taken then.
    std::set<std::string> whole;
    std::set<Key> keys;
    for (const auto* list : {&old, &now}) {
        for (const auto& [key, h] : *list) keys.insert(key);
    }
    for (const Key& key : keys) {
        if (is_holder(key)) {
            if (both && !same(get(old, key), get(now, key))) both->push_back(std::get<0>(key) + ", which belongs to a node, so the node was used");
            continue;
        }
        if (is_helper(key) && !same(get(old, key), get(now, key))) whole.insert(std::get<0>(key));
    }
    std::map<std::string, std::pair<std::string, int>> names; // by key
    {
        std::map<std::string, int> copies;
        for (const ScriptBlock& b : theirs.blocks) {
            const int copy = copies[ascii_lower(b.name)]++;
            names[block_key(b.name, copy)] = {b.name, copy};
        }
    }
    const auto remove_chain = [&](NodeId event) {
        // Only what nothing else leads to.
        std::vector<NodeId> list = out.chain(event);
        std::unordered_set<NodeId> gone{list.begin(), list.end()};
        for (bool again = true; again;) {
            again = false;
            for (const GraphWire& w : out.wires) {
                if (w.to != event && gone.contains(w.to) && !gone.contains(w.from)) gone.erase(w.to), again = true;
            }
        }
        std::erase_if(out.nodes, [&](const Graph::NodePtr& n) { return gone.contains(n->id); });
        std::erase_if(out.wires, [&](const GraphWire& w) { return gone.contains(w.from) || gone.contains(w.to); });
    };
    float bottom = 0;
    for (const Graph::NodePtr& n : out.nodes) bottom = std::max(bottom, n->y + node_size(*n).h);
    float right = 0;
    for (const Key& key : keys) {
        const std::string& block = std::get<0>(key);
        const ScriptHandler *was = get(old, key), *is = get(now, key), *my = get(mine, key);
        if (!whole.contains(block) && (same(was, is) || same(my, is))) continue;
        if (is_holder(key) || (is_helper(key) && !is)) continue;
        if (both && !same(was, my)) both->push_back(names.contains(block) ? names[block].first + ": " + std::get<1>(key) : block + ": " + std::get<1>(key));
        const auto node = event_nodes.find(key);
        float x = right, y = bottom + 90;
        const bool had = node != event_nodes.end() && out.find(node->second);
        if (had) {
            x = out.find(node->second)->x, y = out.find(node->second)->y;
            remove_chain(node->second);
        }
        if (!is) continue;
        const NodeId made = import_handler(out, names[block].first, names[block].second, *is);
        GraphNode* event = out.change(made);
        event->x = x, event->y = y;
        const std::vector<NodeId> list = out.chain(made);
        arrange(out, &list);
        if (!had) right += 330;
    }
    std::map<std::string, int> seen;
    std::set<std::string> holders;
    for (const auto& [key, node] : event_nodes) {
        if (is_holder(key)) holders.insert(std::get<0>(key));
    }
    for (const ScriptBlock& block : theirs.blocks) {
        if (holders.contains(ascii_lower(block.name))) continue;
        int left = seen[ascii_lower(block.name)]++;
        const auto it = std::find_if(out.blocks.begin(), out.blocks.end(), [&](const GraphBlock& b) { return iequals(b.name, block.name) && left-- == 0; });
        if (it == out.blocks.end()) out.blocks.push_back({block.name, block.lead, block.head, block.tail, block.close});
        else *it = {block.name, block.lead, block.head, block.tail, block.close};
    }
    std::erase_if(out.blocks, [&](const GraphBlock& b) {
        return base.find(b.name) && !theirs.find(b.name) && std::none_of(out.nodes.begin(), out.nodes.end(), [&](const Graph::NodePtr& n) { return n->kind == NodeKind::event && iequals(n->block, b.name); });
    });
    out.tail = theirs.tail;
    out.broken = theirs.broken;
    return out;
}

// ---- Editing

class GraphDocument::Step final : public Command {
public:
    Step(GraphDocument& document, std::string label, Graph before, Graph after) : Command(std::move(label)), document_(document), before_(std::move(before)), after_(std::move(after)) {
        std::unordered_set<const GraphNode*> old;
        for (const Graph::NodePtr& n : before_.nodes) old.insert(n.get());
        for (const Graph::NodePtr& n : after_.nodes) {
            if (!old.contains(n.get())) bytes_ += 600;
        }
        bytes_ += (before_.nodes.size() + after_.nodes.size()) * sizeof(Graph::NodePtr) + (before_.wires.size() + after_.wires.size()) * sizeof(GraphWire) + 1000;
    }
    void undo() override { document_.show(before_); }
    void redo() override { document_.show(after_); }
    std::size_t memory_bytes() const override { return bytes_; }

private:
    GraphDocument& document_;
    Graph before_, after_;
    std::size_t bytes_ = 0;
};

namespace {

bool same_graph(const Graph& a, const Graph& b) {
    return a.nodes == b.nodes && a.wires == b.wires && a.variables == b.variables && a.functions == b.functions && a.tail == b.tail &&
           std::equal(a.blocks.begin(), a.blocks.end(), b.blocks.begin(), b.blocks.end(), [](const GraphBlock& x, const GraphBlock& y) { return x.name == y.name && x.lead == y.lead && x.head == y.head && x.tail == y.tail && x.close == y.close; });
}

} // namespace

void GraphDocument::show(const Graph& graph) {
    // A number that was used once is never given again, also after undo.
    const NodeId next = std::max(graph_.next_id, graph.next_id);
    graph_ = graph;
    graph_.next_id = next;
    ++version_;
}

Status GraphDocument::edit(std::string label, const std::function<Status(Graph&)>& change) {
    drop_preview();
    Graph after = graph_;
    if (const Status status = change(after); !status) return status;
    fit_groups(after);
    if (same_graph(graph_, after)) return {};
    Graph before = graph_;
    show(after);
    history_.push(std::make_unique<Step>(*this, std::move(label), std::move(before), std::move(after)));
    return {};
}

void GraphDocument::preview(Graph graph) {
    if (!before_) before_ = std::make_unique<Graph>(graph_);
    fit_groups(graph);
    show(graph);
}

void GraphDocument::drop_preview() {
    if (!before_) return;
    const std::unique_ptr<Graph> before = std::move(before_);
    show(*before);
}

void GraphDocument::keep_preview(std::string label) {
    if (!before_) return;
    Graph before = std::move(*before_);
    before_.reset();
    if (!same_graph(before, graph_)) history_.push(std::make_unique<Step>(*this, std::move(label), std::move(before), graph_));
}

void GraphDocument::undo() {
    drop_preview();
    history_.undo();
}

void GraphDocument::redo() {
    drop_preview();
    history_.redo();
}

void GraphDocument::replace(Graph graph) {
    before_.reset();
    graph_ = std::move(graph);
    history_ = UndoStack{std::size_t{128} << 20};
    ++version_;
}

} // namespace spline
