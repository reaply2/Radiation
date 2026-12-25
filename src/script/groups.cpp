// Groups of nodes: a coloured box with a name that can be folded. The game never sees them.
#include "script/graph.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace spline {

namespace {

constexpr float side = 20, title = 46, below = 20; // room around the nodes in it
constexpr int deepest = 64;

using Known = std::unordered_map<NodeId, const GraphNode*>;

Known known_nodes(const Graph& graph) {
    Known out;
    out.reserve(graph.nodes.size());
    for (const Graph::NodePtr& n : graph.nodes) out.emplace(n->id, n.get());
    return out;
}

// The group itself, or one that holds it.
bool inside(const Known& known, NodeId id, NodeId group) {
    for (int i = 0; id && i < deepest; ++i) {
        if (id == group) return true;
        const auto at = known.find(id);
        id = at == known.end() ? 0 : at->second->group;
    }
    return false;
}

// Everything that the nodes lead to, without themselves.
std::vector<NodeId> after(const Graph& graph, const std::vector<NodeId>& nodes) {
    std::unordered_multimap<NodeId, NodeId> next;
    for (const GraphWire& w : graph.wires) next.emplace(w.from, w.to);
    std::unordered_set<NodeId> seen(nodes.begin(), nodes.end());
    std::vector<NodeId> out, open = nodes;
    while (!open.empty()) {
        const auto [begin, end] = next.equal_range(open.back());
        open.pop_back();
        for (auto it = begin; it != end; ++it) if (seen.insert(it->second).second) out.push_back(it->second), open.push_back(it->second);
    }
    return out;
}

void move_down(Graph& graph, const std::vector<NodeId>& nodes, float from, float by) {
    if (by == 0) return;
    const std::unordered_set<NodeId> chosen(nodes.begin(), nodes.end());
    for (Graph::NodePtr& n : graph.nodes) {
        if (n->kind == NodeKind::frame || n->y < from || !chosen.contains(n->id)) continue;
        auto copy = std::make_shared<GraphNode>(*n);
        copy->y += by;
        n = std::move(copy);
    }
}

} // namespace

bool is_color(std::string_view text) {
    return text.size() == 7 && text[0] == '#' && std::all_of(text.begin() + 1, text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); });
}

std::vector<NodeId> group_content(const Graph& graph, NodeId group) {
    const Known known = known_nodes(graph);
    std::vector<NodeId> out;
    for (const Graph::NodePtr& n : graph.nodes) if (n->group && n->id != group && inside(known, n->group, group)) out.push_back(n->id);
    return out;
}

std::vector<NodeId> with_group_content(const Graph& graph, const std::vector<NodeId>& nodes) {
    std::vector<NodeId> out = nodes;
    std::unordered_set<NodeId> seen(nodes.begin(), nodes.end());
    for (const NodeId id : nodes) {
        const GraphNode* n = graph.find(id);
        if (n && n->kind == NodeKind::frame) for (const NodeId in : group_content(graph, id)) if (seen.insert(in).second) out.push_back(in);
    }
    return out;
}

std::vector<NodeId> connected_nodes(const Graph& graph, NodeId id) {
    std::unordered_multimap<NodeId, NodeId> next;
    for (const GraphWire& w : graph.wires) next.emplace(w.from, w.to), next.emplace(w.to, w.from);
    std::vector<NodeId> out{id};
    std::unordered_set<NodeId> seen{id};
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto [begin, end] = next.equal_range(out[i]);
        for (auto it = begin; it != end; ++it) if (seen.insert(it->second).second) out.push_back(it->second);
    }
    return out;
}

void fit_groups(Graph& graph) {
    if (std::none_of(graph.nodes.begin(), graph.nodes.end(), [](const Graph::NodePtr& n) { return n->group || n->kind == NodeKind::frame; })) return;
    std::unordered_map<NodeId, std::size_t> index;
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) index.emplace(graph.nodes[i]->id, i);
    const auto change = [&](std::size_t i) {
        auto copy = std::make_shared<GraphNode>(*graph.nodes[i]);
        GraphNode* node = copy.get();
        graph.nodes[i] = std::move(copy);
        return node;
    };
    // Only a frame of the same function can hold something, and none can hold itself.
    std::vector<std::pair<int, std::size_t>> frames; // how deep, and where
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        if (const NodeId group = graph.nodes[i]->group) {
            const auto at = index.find(group);
            if (at == index.end() || graph.nodes[at->second]->kind != NodeKind::frame || graph.nodes[at->second]->function != graph.nodes[i]->function) change(i)->group = 0;
        }
    }
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        if (graph.nodes[i]->kind != NodeKind::frame) continue;
        int depth = 0;
        for (NodeId up = graph.nodes[i]->group; up; up = graph.nodes[index[up]]->group) {
            if (++depth > deepest || up == graph.nodes[i]->id) {
                change(i)->group = 0;
                depth = 0;
                break;
            }
        }
        frames.emplace_back(depth, i);
    }
    struct Box {
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        void add(const GraphNode& n) {
            const NodeSize s = node_size(n);
            x0 = std::min(x0, n.x), y0 = std::min(y0, n.y), x1 = std::max(x1, n.x + s.w), y1 = std::max(y1, n.y + s.h);
        }
    };
    std::unordered_map<NodeId, Box> boxes;
    for (const Graph::NodePtr& n : graph.nodes) if (n->group && n->kind != NodeKind::frame) boxes[n->group].add(*n);
    std::stable_sort(frames.begin(), frames.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [depth, i] : frames) {
        if (const auto at = boxes.find(graph.nodes[i]->id); at != boxes.end()) {
            const Box& b = at->second;
            const float x = b.x0 - side, y = b.y0 - title, w = b.x1 - b.x0 + side * 2, h = b.y1 - b.y0 + title + below;
            const GraphNode& n = *graph.nodes[i];
            if (n.x != x || n.y != y || n.w != w || n.h != h) {
                GraphNode* c = change(i);
                c->x = x, c->y = y, c->w = w, c->h = h;
            }
        }
        if (const NodeId up = graph.nodes[i]->group) boxes[up].add(*graph.nodes[i]);
    }
}

NodeId add_group(Graph& graph, const std::vector<NodeId>& nodes, const std::string& name) {
    const Known known = known_nodes(graph);
    std::unordered_set<NodeId> chosen;
    for (const NodeId id : nodes) if (known.contains(id)) chosen.insert(id);
    if (chosen.empty()) return 0;
    // A group that is in it with everything stays a group, inside of the new one.
    std::unordered_map<NodeId, std::pair<std::size_t, std::size_t>> held; // all, and those that were chosen
    std::size_t plain = 0;
    for (const auto& [id, n] : known) {
        if (n->kind == NodeKind::frame) continue;
        const bool has = chosen.contains(id);
        plain += has;
        NodeId up = n->group;
        for (int i = 0; up && i < deepest; ++i) {
            const auto at = known.find(up);
            if (at == known.end()) break;
            auto& count = held[up];
            ++count.first, count.second += has;
            up = at->second->group;
        }
    }
    for (const auto& [id, count] : held) if (count.first == count.second && count.first < plain) chosen.insert(id);
    std::vector<NodeId> top;
    for (const Graph::NodePtr& n : graph.nodes) {
        if (!chosen.contains(n->id)) continue;
        bool covered = false;
        NodeId up = n->group;
        for (int i = 0; up && !covered && i < deepest; ++i) {
            covered = chosen.contains(up);
            const auto at = known.find(up);
            up = at == known.end() ? 0 : at->second->group;
        }
        if (!covered) top.push_back(n->id);
    }
    const GraphNode& first = *known.at(top[0]);
    GraphNode frame;
    frame.kind = NodeKind::frame, frame.name = "frame", frame.text = name, frame.function = first.function, frame.group = first.group;
    for (const NodeId id : top) if (known.at(id)->group != frame.group) frame.group = 0;
    // Each new one has another colour.
    constexpr const char* colors[] = {"#4a7bd0", "#3f9d6a", "#c9822f", "#9a5fc4", "#c25555", "#2f9c9c", "#b8a23a", "#8a94a6"};
    const auto count = std::count_if(graph.nodes.begin(), graph.nodes.end(), [](const Graph::NodePtr& n) { return n->kind == NodeKind::frame; });
    frame.color = colors[static_cast<std::size_t>(count) % std::size(colors)];
    const NodeId made = graph.add(std::move(frame));
    for (const NodeId id : top) graph.change(id)->group = made;
    fit_groups(graph);
    // Its title and its edge need room between the nodes before and after it.
    const std::vector<NodeId> in = group_content(graph, made), behind = after(graph, in);
    const std::unordered_set<NodeId> within(in.begin(), in.end());
    const GraphNode box = *graph.find(made);
    float down = 0, more = 0;
    for (const GraphWire& w : graph.wires) {
        if (within.contains(w.from) == within.contains(w.to)) continue;
        const GraphNode *from = graph.find(w.from), *to = graph.find(w.to);
        if (!from || !to) continue;
        const bool enters = within.contains(w.to);
        const GraphNode& other = enters ? *from : *to;
        if (other.x > box.x + box.w || other.x + node_size(other).w < box.x) continue;
        const float need = enters ? from->y + node_size(*from).h + 14 - box.y : box.y + box.h + 14 - to->y;
        // Only what is close. What stands somewhere else on purpose stays there.
        if (need > 0 && need < title + 40) (enters ? down : more) = std::max(enters ? down : more, need);
    }
    move_down(graph, behind, box.y + box.h - below - 1, more + down);
    move_down(graph, in, -1e9f, down);
    fit_groups(graph);
    return made;
}

void set_group_open(Graph& graph, NodeId group, bool open) {
    const GraphNode* n = graph.find(group);
    if (!n || n->kind != NodeKind::frame || n->closed == !open) return;
    const std::vector<NodeId> in = group_content(graph, group);
    const NodeSize full{n->w, n->h};
    const float edge = n->y + (open ? closed_group.h : full.h) - 1, by = std::max(full.h - closed_group.h, 0.0f);
    graph.change(group)->closed = !open;
    // What comes after it moves up to it, and makes room again.
    if (!in.empty()) move_down(graph, after(graph, in), edge, open ? by : -by);
    fit_groups(graph);
}

void close_gap(Graph& graph, NodeId group) {
    const GraphNode* n = graph.find(group);
    if (!n || !n->closed) return;
    const float edge = n->y + n->h - 1, by = std::max(n->h - closed_group.h, 0.0f);
    move_down(graph, after(graph, group_content(graph, group)), edge, -by);
    fit_groups(graph);
}

void ungroup(Graph& graph, NodeId group) {
    set_group_open(graph, group, true);
    const GraphNode* n = graph.find(group);
    if (!n || n->kind != NodeKind::frame) return;
    const NodeId up = n->group;
    std::vector<NodeId> in;
    for (const Graph::NodePtr& m : graph.nodes) if (m->group == group) in.push_back(m->id);
    for (const NodeId id : in) graph.change(id)->group = up;
    graph.remove(group);
    fit_groups(graph);
}

void group_new_nodes(Graph& graph, NodeId first_new) {
    std::vector<NodeId> open;
    std::unordered_multimap<NodeId, NodeId> next;
    for (const GraphWire& w : graph.wires) next.emplace(w.from, w.to);
    for (const Graph::NodePtr& n : graph.nodes) if (n->group && n->kind != NodeKind::frame) open.push_back(n->id);
    while (!open.empty()) {
        const NodeId from = open.back();
        open.pop_back();
        const auto [begin, end] = next.equal_range(from);
        for (auto it = begin; it != end; ++it) {
            const GraphNode* to = graph.find(it->second);
            if (!to || to->id < first_new || to->group) continue;
            const NodeId group = graph.find(from)->group;
            graph.change(it->second)->group = group;
            open.push_back(it->second);
        }
    }
}

void drop_in_groups(Graph& graph, const std::vector<NodeId>& moved) {
    const std::unordered_set<NodeId> dragged(moved.begin(), moved.end());
    std::unordered_set<NodeId> full; // groups that hold something
    for (const Graph::NodePtr& n : graph.nodes) full.insert(n->group);
    std::vector<std::pair<NodeId, NodeId>> found;
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->group) continue;
        const NodeSize s = node_size(*n);
        const GraphNode* best = nullptr;
        for (const Graph::NodePtr& f : graph.nodes) {
            if (f->kind != NodeKind::frame || f->closed || f == n || f->function != n->function) continue;
            const NodeSize size = node_size(*f);
            if (dragged.contains(f->id)) {
                // An empty one that was put over nodes.
                if (full.contains(f->id) || dragged.contains(n->id) || n->kind == NodeKind::frame || n->x < f->x || n->y < f->y || n->x + s.w > f->x + size.w || n->y + s.h > f->y + size.h) continue;
            } else {
                const float x = n->x + s.w / 2, y = n->y + 13; // the middle of its title
                if (!dragged.contains(n->id) || x < f->x || y < f->y || x > f->x + size.w || y > f->y + size.h) continue;
            }
            if (!best || size.w * size.h < node_size(*best).w * node_size(*best).h) best = f.get();
        }
        if (best) found.emplace_back(n->id, best->id);
    }
    for (const auto& [id, group] : found) graph.change(id)->group = group;
    fit_groups(graph);
}

void group_by_place(Graph& graph) {
    std::vector<const GraphNode*> frames;
    for (const Graph::NodePtr& n : graph.nodes) if (n->kind == NodeKind::frame) frames.push_back(n.get());
    if (frames.empty()) return;
    std::vector<std::pair<NodeId, NodeId>> found;
    for (const Graph::NodePtr& n : graph.nodes) {
        const NodeSize s = node_size(*n);
        const GraphNode* best = nullptr;
        for (const GraphNode* f : frames) {
            const NodeSize size = node_size(*f);
            if (f == n.get() || f->function != n->function || n->x < f->x || n->y < f->y || n->x + s.w > f->x + size.w || n->y + s.h > f->y + size.h) continue;
            if (n->kind == NodeKind::frame && (s.w * s.h > size.w * size.h || (s.w * s.h == size.w * size.h && n->id < f->id))) continue;
            if (!best || size.w * size.h < node_size(*best).w * node_size(*best).h) best = f;
        }
        if (best) found.emplace_back(n->id, best->id);
    }
    for (const auto& [id, group] : found) graph.change(id)->group = group;
}

} // namespace spline
