#include "bench/script_graph.h"

namespace spline::bench {

Graph test_graph(std::size_t nodes) {
    Graph g;
    const auto make = [&](NodeKind kind, const char* name, std::vector<std::string> args, std::string block = {}, std::string function = {}) {
        GraphNode n;
        n.kind = kind, n.name = name, n.args = std::move(args), n.block = std::move(block), n.function = std::move(function);
        return g.add(std::move(n));
    };
    const auto join = [&](NodeId from, NodeId to, int pin = 0) { static_cast<void>(g.connect({from, to, static_cast<std::uint8_t>(pin), 0})); };

    g.functions.push_back({"tell", "", {"who", "what"}});
    const NodeId entry = make(NodeKind::entry, "tell", {}, {}, "tell");
    join(entry, make(NodeKind::action, "trigger", {"$who", "$what"}, {}, "tell"));
    g.variables.push_back({"rounds", "", 0, ""});

    // Each script name gets one event of 20 nodes.
    for (int i = 0; g.nodes.size() + 20 <= nodes; ++i) {
        const std::string block = "thing_" + std::to_string(i), other = "thing_" + std::to_string(i / 2), number = "count_" + std::to_string(i);
        g.variables.push_back({number, block, 0, ""});
        const NodeId event = make(NodeKind::event, "trigger", {"go"}, block);
        const NodeId order = make(NodeKind::flow, "sequence", {"2"});
        const NodeId branch = make(NodeKind::flow, "branch", {"$" + number, "<", "3"});
        join(event, order), join(order, branch);
        NodeId last = branch;
        for (int k = 0; k < 7; ++k) {
            const NodeId next = k % 3 == 0 ? make(NodeKind::action, "wait", {std::to_string(100 + k * 50)}) : k % 3 == 1 ? make(NodeKind::action, "wm_announce", {"Message " + std::to_string(i * 10 + k)}) : make(NodeKind::action, "setstate", {other, "default"});
            join(last, next);
            last = next;
        }
        last = branch;
        for (int k = 0; k < 4; ++k) {
            const NodeId next = make(NodeKind::action, "playsound", {"sound/movers/doors/door" + std::to_string(k) + "_open.wav", "volume", "128"});
            join(last, next, last == branch ? 1 : 0);
            last = next;
        }
        const NodeId pick = make(NodeKind::flow, "random", {"2"});
        join(order, pick, 1);
        const NodeId call = make(NodeKind::call, "tell", {other, "go"}), again = make(NodeKind::action, "alertentity", {other});
        join(pick, call), join(pick, again, 1);
        const NodeId wait = make(NodeKind::action, "wait", {"500"}), end = make(NodeKind::action, "wm_objective_status", {"1", "0", "1"}), note = make(NodeKind::comment, "", {});
        join(call, wait), join(wait, end);
        g.change(note)->text = "Part " + std::to_string(i);
    }
    while (g.nodes.size() < nodes) make(NodeKind::action, "wait", {"50"});
    arrange(g);
    return g;
}

} // namespace spline::bench
