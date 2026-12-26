#include "script/text_sync.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace spline {

namespace {

bool is_helper(const ScriptHandler& h) { return iequals(h.event, "trigger") && !h.params.empty() && h.params[0].starts_with(helper_prefix); }

// Only an empty "" can put two actions on one line, because the game reads what
// follows it as the next action. Here it is one action with an empty setting.
ScriptHandler joined(const ScriptHandler& handler) {
    ScriptHandler out = handler;
    out.actions.clear();
    for (const ScriptAction& a : handler.actions) {
        if (!out.actions.empty() && out.actions.back().line == a.line && a.line != 0 && !takes_keys(out.actions.back().name) && !takes_keys(a.name) && a.comments.empty()) {
            ScriptAction& to = out.actions.back();
            to.args.emplace_back();
            to.args.push_back(a.name);
            to.args.insert(to.args.end(), a.args.begin(), a.args.end());
            if (!a.side_comment.empty()) to.side_comment += (to.side_comment.empty() ? "" : " ") + a.side_comment;
        } else {
            out.actions.push_back(a);
        }
    }
    return out;
}

Script joined(Script script) {
    for (ScriptBlock& b : script.blocks) for (ScriptHandler& h : b.handlers) h = joined(h);
    return script;
}

bool has_comment(std::string_view text) { return text.find('/') != std::string_view::npos; }

// Which setting is a buffer of numbers, or npos.
std::size_t number_place(const std::string& name, const std::vector<std::string>& args, bool& shared) {
    std::size_t place = 0;
    if (iequals(name, "accum") || iequals(name, "printaccum")) shared = false;
    else if (iequals(name, "globalaccum") || iequals(name, "printglobalaccum")) shared = true;
    else if (iequals(name, "followspline") && !args.empty() && (iequals(args[0], "accum") || iequals(args[0], "globalaccum"))) shared = iequals(args[0], "globalaccum"), place = 1;
    else return std::string::npos;
    return place < args.size() ? place : std::string::npos;
}

struct Written { // the script as the graph writes it, with the nodes
    struct Act {
        const ScriptAction* action = nullptr;
        NodeId node = 0;
        bool own = false; // the node is this action, and not something that writes it
        std::uint32_t line = 0;
    };
    struct Part {
        const ScriptHandler* handler = nullptr;
        NodeId node = 0;
        bool event = false; // an event of the graph, and not a helper
        std::vector<Act> actions;
    };
    struct Block {
        std::string key;
        const ScriptBlock* block = nullptr;
        bool holder = false; // belongs to a node
        std::vector<Part> parts;
    };
    Script script; // joined
    std::vector<Block> blocks;
    std::unordered_map<NodeId, int> uses; // how often a node writes itself

    Written(const Graph& graph, const CompiledGraph& compiled) : script(joined(parse_script(compiled.text).script)) {
        std::unordered_map<NodeId, const GraphNode*> known;
        for (const Graph::NodePtr& n : graph.nodes) known[n->id] = n.get();
        std::set<std::string> named;
        std::map<std::string, int> copies;
        for (const GraphBlock& b : graph.blocks) named.insert(block_key(b.name, copies[ascii_lower(b.name)]++));
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->kind == NodeKind::event && !map_event(n->name)) named.insert(block_key(n->block, n->copy));
        }
        copies.clear();
        const auto node_on = [&](std::uint32_t line, std::int32_t& action) -> NodeId {
            if (line >= compiled.lines.size() || compiled.lines[line].block == UINT32_MAX || compiled.lines[line].handler == UINT32_MAX) return 0;
            const ScriptLines& l = compiled.lines[line];
            action = l.action;
            return compiled.node_at({l.block, l.handler, std::max(l.action, -1)});
        };
        for (const ScriptBlock& b : script.blocks) {
            Block block{block_key(b.name, copies[ascii_lower(b.name)]++), &b, false, {}};
            block.holder = b.name.starts_with(helper_prefix) && !named.contains(block.key);
            for (const ScriptHandler& h : b.handlers) {
                std::int32_t at = -1;
                Part part{&h, node_on(h.line, at), false, {}};
                const auto event = known.find(part.node);
                part.event = event != known.end() && event->second->kind == NodeKind::event && (map_event(event->second->name) ? b.name == holder_name(part.node) && !h.params.empty() && h.params[0] == holder_trigger : iequals(event->second->name, h.event));
                for (const ScriptAction& a : h.actions) {
                    Act act{&a, node_on(a.line, at), false, a.line};
                    const auto it = known.find(act.node);
                    if (it != known.end() && it->second->kind == NodeKind::action) {
                        const GraphNode& n = *it->second;
                        // Several wires lead to the node, and this only goes to its event.
                        const bool leads_there = iequals(a.name, "trigger") && a.args.size() > 1 && a.args[1].starts_with(helper_prefix) && (n.args.size() < 2 || n.args[1] != a.args[1]);
                        act.own = !leads_there;
                    }
                    if (act.own) ++uses[act.node];
                    part.actions.push_back(act);
                }
                block.parts.push_back(std::move(part));
            }
            blocks.push_back(std::move(block));
        }
    }
    bool can_change(const Act& a) const {
        const auto it = uses.find(a.node);
        return a.own && it != uses.end() && it->second == 1;
    }
};

// Which of the old ones each new one is, or npos. Equal keys first, in their
// order. The rest are pairs when they stand between the same neighbours, so
// that something with a new name is still the same thing.
std::vector<std::size_t> pair_up(const std::vector<std::string>& old, const std::vector<std::string>& now, const std::vector<bool>& fixed) {
    constexpr std::size_t none = std::string::npos;
    std::vector<std::size_t> out(now.size(), none);
    std::vector<bool> taken(old.size(), false);
    std::unordered_map<std::string, std::vector<std::size_t>> places;
    for (std::size_t i = old.size(); i-- > 0;) places[old[i]].push_back(i);
    for (std::size_t i = 0; i < now.size(); ++i) {
        const auto it = places.find(now[i]);
        if (it == places.end() || it->second.empty()) continue;
        out[i] = it->second.back(), taken[out[i]] = true;
        it->second.pop_back();
    }
    for (std::size_t i = 0; i < now.size(); ++i) {
        if (out[i] != none) continue;
        const std::size_t next = i == 0 ? 0 : out[i - 1] == none ? old.size() : out[i - 1] + 1;
        if (next < old.size() && !taken[next] && !fixed[next]) out[i] = next, taken[next] = true;
    }
    return out;
}

class TextPatch {
public:
    TextPatch(const Graph& graph, const Written& was, const CompiledGraph& compiled, const Script& theirs, const Script& theirs_joined) : out(graph), was_(was), compiled_(compiled), theirs_(theirs), joined_(theirs_joined) {}

    Graph out;
    NodeId owner = 0;
    std::uint32_t line = 0;

    bool run() {
        const NodeId first_new = out.next_id;
        std::vector<std::string> old, now;
        std::vector<bool> fixed;
        std::map<std::string, int> copies;
        for (const Written::Block& b : was_.blocks) old.push_back(b.key), fixed.push_back(b.holder);
        for (const ScriptBlock& b : joined_.blocks) now.push_back(block_key(b.name, copies[ascii_lower(b.name)]++));
        const std::vector<std::size_t> of = pair_up(old, now, fixed);
        std::vector<bool> kept(old.size(), false);
        for (const std::size_t i : of) if (i != std::string::npos) kept[i] = true;
        for (std::size_t i = 0; i < old.size(); ++i) {
            if (kept[i]) continue;
            for (const Written::Part& p : was_.blocks[i].parts) if (p.event) remove_chain(p.node);
        }
        std::vector<GraphBlock> blocks;
        copies.clear();
        for (std::size_t i = 0; i < joined_.blocks.size(); ++i) {
            const ScriptBlock& b = joined_.blocks[i];
            const int copy = copies[ascii_lower(b.name)]++;
            const Written::Block* from = of[i] == std::string::npos ? nullptr : &was_.blocks[of[i]];
            if (from && from->holder) {
                if (has_comment(b.lead) != has_comment(from->block->lead) || has_comment(b.tail) || has_comment(b.head) || !iequals(b.name, from->block->name)) return fail(from->parts.empty() ? 0 : from->parts[0].node, b.line);
            } else {
                blocks.push_back({b.name, b.lead, b.head, b.tail, b.close});
                if (from && from->block->name != b.name) rename_block(*from, b.name);
            }
            if (!handlers(b, theirs_.blocks[i], from, copy)) return false;
        }
        // Blocks that nothing is written for stay as they are.
        std::set<std::string> have;
        copies.clear();
        for (const GraphBlock& b : blocks) have.insert(block_key(b.name, copies[ascii_lower(b.name)]++));
        out.blocks = std::move(blocks);
        out.tail = theirs_.tail;
        out.broken = theirs_.broken;
        order_events();
        group_new_nodes(out, first_new);
        return true;
    }

private:
    bool fail(NodeId node, std::uint32_t at) {
        owner = node, line = at;
        return false;
    }

    void rename_block(const Written::Block& from, const std::string& name) {
        const std::string before = from.block->name;
        for (const Written::Part& p : from.parts) {
            if (GraphNode* n = p.event ? out.change(p.node) : nullptr) n->block = name;
        }
        const bool others = std::count_if(was_.blocks.begin(), was_.blocks.end(), [&](const Written::Block& b) { return iequals(b.block->name, before); }) > 1;
        if (others) return;
        for (GraphVariable& v : out.variables) if (iequals(v.owner, before)) v.owner = name;
    }

    // With everything that only this one leads to.
    void remove_chain(NodeId start) {
        const std::vector<NodeId> list = out.chain(start);
        std::unordered_set<NodeId> gone{list.begin(), list.end()};
        for (bool again = true; again;) {
            again = false;
            for (const GraphWire& w : out.wires) {
                if (w.to != start && gone.contains(w.to) && !gone.contains(w.from)) gone.erase(w.to), again = true;
            }
        }
        std::erase_if(out.nodes, [&](const Graph::NodePtr& n) { return gone.contains(n->id); });
        std::erase_if(out.wires, [&](const GraphWire& w) { return gone.contains(w.from) || gone.contains(w.to); });
    }

    std::vector<GraphWire> wires_to(NodeId id) const {
        std::vector<GraphWire> list;
        for (const GraphWire& w : out.wires) if (w.to == id) list.push_back(w);
        return list;
    }

    // Everything after this node moves along.
    void shift(NodeId from, float by) {
        if (!from) return;
        for (const NodeId id : out.chain(from)) out.change(id)->y += by;
    }

    bool handlers(const ScriptBlock& block, const ScriptBlock& raw, const Written::Block* from, int copy) {
        std::vector<std::string> old, now;
        std::vector<bool> fixed;
        const auto key = [](const ScriptHandler& h) { return ascii_lower(h.event) + ' ' + h.param(); };
        if (from) for (const Written::Part& p : from->parts) old.push_back(key(*p.handler)), fixed.push_back(!p.event || from->holder);
        for (const ScriptHandler& h : block.handlers) now.push_back(key(h));
        const std::vector<std::size_t> of = pair_up(old, now, fixed);
        std::vector<bool> kept(old.size(), false);
        for (const std::size_t i : of) if (i != std::string::npos) kept[i] = true;
        for (std::size_t i = 0; i < old.size(); ++i) {
            // Helpers that nothing starts any more go by themselves.
            if (!kept[i] && from->parts[i].event) remove_chain(from->parts[i].node);
        }
        for (std::size_t i = 0; i < block.handlers.size(); ++i) {
            const ScriptHandler &h = block.handlers[i], &as_read = raw.handlers[i];
            if (of[i] == std::string::npos) {
                if (from && from->holder) return fail(from->parts.empty() ? 0 : from->parts[0].node, h.line);
                order_.push_back(add_event(block.name, copy, h, as_read));
                continue;
            }
            const Written::Part& part = from->parts[of[i]];
            const bool gone = part.event ? !out.find(part.node) : false;
            if (gone) return fail(part.node, h.line);
            if (!change(part, h, as_read, *from)) return false;
            if (part.event) order_.push_back(part.node);
        }
        return true;
    }

    NodeId add_event(const std::string& block, int copy, const ScriptHandler& h, const ScriptHandler& as_read) {
        // Beside the other events of this script, or below everything.
        float x = 0, y = 0, bottom = 0, right = -1;
        std::unordered_set<NodeId> same;
        for (const Graph::NodePtr& n : out.nodes) {
            bottom = std::max(bottom, n->y + node_size(*n).h);
            if (n->kind != NodeKind::event || !iequals(n->block, block) || n->copy != copy || !n->function.empty()) continue;
            if (right < 0) y = n->y;
            for (const NodeId id : out.chain(n->id)) {
                const GraphNode& c = *out.find(id);
                right = std::max(right, c.x + node_size(c).w);
            }
        }
        const NodeId made = import_handler(out, block, copy, h);
        for (GraphWire& w : out.wires) if (w.from >= made) number_names(w.to, block);
        const std::vector<NodeId> list = out.chain(made);
        if (right < 0) y = out.nodes.size() > list.size() ? bottom + 90 : 0;
        else {
            x = right + 60;
            const auto in_the_way = [&] {
                return std::any_of(out.nodes.begin(), out.nodes.end(), [&](const Graph::NodePtr& n) {
                    const NodeSize s = node_size(*n);
                    return n->id < made && n->kind != NodeKind::frame && n->x < x + 270 && x < n->x + s.w && n->y < y + 110.0f * static_cast<float>(list.size()) && y < n->y + s.h;
                });
            };
            if (in_the_way()) x = 0, y = bottom + 90;
        }
        GraphNode* event = out.change(made);
        event->x = x, event->y = y;
        event->origin = std::make_shared<const ScriptHandler>(as_read);
        arrange(out, &list);
        return made;
    }

    // Somebody who writes the buffer of a named number means that number.
    void number_names(NodeId id, const std::string& block) {
        const GraphNode* n = out.find(id);
        if (!n || n->kind != NodeKind::action) return;
        bool shared = false;
        const std::size_t place = number_place(n->name, n->args, shared);
        if (place == std::string::npos) return;
        int number = 0;
        const std::string& text = n->args[place];
        if (const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number); error != std::errc() || end != text.data() + text.size()) return;
        for (const GraphVariable& v : out.variables) {
            if (shared ? !v.owner.empty() : !iequals(v.owner, block) || v.owner.empty()) continue;
            for (const auto& [name, at] : compiled_.numbers) {
                if (iequals(name, v.name) && at == number) {
                    out.change(id)->args[place] = "$" + v.name;
                    return;
                }
            }
        }
    }

    bool change(const Written::Part& part, const ScriptHandler& h, const ScriptHandler& as_read, const Written::Block& block) {
        const ScriptHandler& old = *part.handler;
        const bool head = !iequals(old.event, h.event) || old.params != h.params;
        const bool map = part.event && map_event(out.find(part.node)->name);
        if (head && (!part.event || map)) return fail(part.node, h.line);
        if (!part.event && (h.end_comments != old.end_comments || has_comment(h.lead) != has_comment(old.lead))) return fail(part.node, h.line);
        const bool same = !head && h.same_meaning(old);
        if (part.event && (!same || h.raw != old.raw || h.lead != old.lead || h.event != old.event)) {
            GraphNode* event = out.change(part.node);
            if (!map) event->name = h.event, event->args = h.params;
            event->end_comments = h.end_comments;
            event->lead = map ? "" : h.lead;
            event->origin = std::make_shared<const ScriptHandler>(as_read);
        }
        return same || actions(part, h, block.block->name);
    }

    bool actions(const Written::Part& part, const ScriptHandler& h, const std::string& block) {
        constexpr std::size_t none = std::string::npos;
        const std::vector<Written::Act>& old = part.actions;
        const std::vector<ScriptAction>& now = h.actions;
        const std::size_t n = old.size(), m = now.size();
        // Something else that went took a node of this event along.
        for (const Written::Act& a : old) if (!out.find(a.node)) return fail(0, h.line);
        std::vector<std::size_t> of(m, none); // which old one it is
        std::vector<bool> same(m, false), kept(n, false);
        std::size_t begin = 0, end_old = n, end_now = m;
        while (begin < n && begin < m && old[begin].action->same_meaning(now[begin])) of[begin] = begin, same[begin] = true, ++begin;
        while (end_old > begin && end_now > begin && old[end_old - 1].action->same_meaning(now[end_now - 1])) --end_old, --end_now, of[end_now] = end_old, same[end_now] = true;
        // The longest row that is equal on both sides. Very long ones are taken as they come.
        const std::size_t rows = end_old - begin, columns = end_now - begin;
        if (rows * columns > 0 && rows * columns <= 1u << 20) {
            std::vector<std::uint16_t> best((rows + 1) * (columns + 1), 0);
            const auto at = [&](std::size_t i, std::size_t j) -> std::uint16_t& { return best[i * (columns + 1) + j]; };
            for (std::size_t i = rows; i-- > 0;) {
                for (std::size_t j = columns; j-- > 0;) at(i, j) = old[begin + i].action->same_meaning(now[begin + j]) ? static_cast<std::uint16_t>(at(i + 1, j + 1) + 1) : std::max(at(i + 1, j), at(i, j + 1));
            }
            for (std::size_t i = 0, j = 0; i < rows && j < columns;) {
                if (old[begin + i].action->same_meaning(now[begin + j]) && at(i, j) == at(i + 1, j + 1) + 1) of[begin + j] = begin + i, same[begin + j] = true, ++i, ++j;
                else if (at(i + 1, j) >= at(i, j + 1)) ++i;
                else ++j;
            }
        }
        // Between those, the same action with other settings, or else what stands at the same place.
        for (std::size_t j = 0, low = 0; j <= m;) {
            std::size_t next = j;
            while (next < m && of[next] == none) ++next;
            const std::size_t high = next < m ? of[next] : n;
            std::size_t i = low;
            for (std::size_t k = j; k < next; ++k) {
                for (std::size_t l = i; l < high; ++l) {
                    if (iequals(old[l].action->name, now[k].name) && (was_.can_change(old[l]) || high - low == next - j)) {
                        of[k] = l, i = l + 1;
                        break;
                    }
                }
            }
            if (high - low == next - j) {
                bool any = false;
                for (std::size_t k = j; k < next; ++k) any |= of[k] != none;
                if (!any) for (std::size_t k = j; k < next; ++k) of[k] = low + (k - j);
            }
            if (next == m) break;
            low = high + 1, j = next + 1;
        }
        for (const std::size_t i : of) if (i != none) kept[i] = true;

        // What is gone. A node such as If goes when all of its lines here are.
        std::set<NodeId> dropped;
        for (std::size_t i = 0; i < n; ++i) {
            if (kept[i]) continue;
            const NodeId id = old[i].node;
            if (!dropped.contains(id) && !out.find(id)) continue; // went with the one before
            if (was_.can_change(old[i])) {
                const auto before = wires_to(id);
                const NodeId after = out.next(id);
                const float y = out.find(id)->y;
                std::uint8_t pin = 0;
                for (const GraphWire& w : out.wires) if (w.from == id) pin = w.to_pin;
                out.remove(id);
                for (GraphWire w : before) {
                    w.to = after, w.to_pin = pin;
                    if (after && after != w.from) out.wires.push_back(w);
                }
                if (after && out.find(after)->y > y) shift(after, y - out.find(after)->y);
                continue;
            }
            if (dropped.contains(id)) continue;
            for (std::size_t k = 0; k < n; ++k) if (old[k].node == id && kept[k]) return fail(id, line_near(h, of, i));
            const GraphNode* node = out.find(id);
            const auto in = wires_to(id);
            if (!node || node->kind == NodeKind::event || in.empty()) return fail(id, line_near(h, of, i));
            // Only the wire that comes from this event.
            std::vector<GraphWire> mine;
            for (const GraphWire& w : in) {
                const bool here = w.from == part.node || std::any_of(old.begin(), old.end(), [&](const Written::Act& a) { return a.node == w.from; });
                if (here || in.size() == 1) mine.push_back(w);
            }
            if (mine.size() != 1) return fail(id, line_near(h, of, i));
            std::erase(out.wires, mine[0]);
            if (in.size() == 1) remove_chain(id);
            dropped.insert(id);
        }

        std::optional<std::pair<NodeId, int>> after; // the pin where the next new one hangs
        if (part.event) after = {part.node, 0};
        for (std::size_t j = 0; j < m; ++j) {
            const ScriptAction& a = now[j];
            if (of[j] != none) {
                const Written::Act& was = old[of[j]];
                const bool can = was_.can_change(was);
                if (!out.find(was.node)) return fail(0, a.line);
                if (!same[j]) {
                    if (!can) return fail(was.node, a.line);
                    set_action(was.node, *was.action, a, block);
                }
                if (can) after = {was.node, 0};
                else after.reset();
                continue;
            }
            GraphNode node;
            node.name = a.name, node.args = a.args, node.comments = a.comments, node.side_comment = a.side_comment;
            const float height = node_size(node).h;
            if (after) {
                const GraphNode& before = *out.find(after->first);
                node.x = before.x, node.y = before.y + node_size(before).h + 22;
                node.function = before.function;
                const NodeId next = out.next(after->first, after->second);
                const float y = node.y;
                const NodeId id = out.add(std::move(node));
                bool wired = false;
                for (GraphWire& w : out.wires) {
                    if (w.from != after->first || w.pin != after->second) continue;
                    const GraphWire on{id, w.to, 0, w.to_pin};
                    w.to = id, w.to_pin = 0;
                    out.wires.push_back(on);
                    wired = true;
                    break;
                }
                if (!wired) out.wires.push_back({after->first, id, static_cast<std::uint8_t>(after->second), 0});
                if (next && out.find(next)->y < y + height + 22 && out.find(next)->y >= y - 60) shift(next, y + height + 22 - out.find(next)->y);
                number_names(id, block);
                after = {id, 0};
                continue;
            }
            // Before the next one that is a node of its own.
            std::size_t k = j + 1;
            while (k < m && of[k] == none) ++k;
            if (k >= m || !was_.can_change(old[of[k]])) return fail(j > 0 && of[j - 1] != none ? old[of[j - 1]].node : part.node, a.line);
            const NodeId next = old[of[k]].node;
            if (!out.find(next)) return fail(0, a.line);
            const auto in = wires_to(next);
            if (in.empty()) return fail(next, a.line);
            node.x = out.find(next)->x, node.y = out.find(next)->y;
            node.function = out.find(next)->function;
            const NodeId id = out.add(std::move(node));
            for (GraphWire& w : out.wires) if (w.to == next) w.to = id, w.to_pin = 0;
            out.wires.push_back({id, next, 0, 0});
            shift(next, height + 22);
            number_names(id, block);
            after = {id, 0};
        }
        return true;
    }

    std::uint32_t line_near(const ScriptHandler& h, const std::vector<std::size_t>& of, std::size_t old) const {
        std::uint32_t near_line = h.line;
        for (std::size_t j = 0; j < of.size(); ++j) if (of[j] != std::string::npos && of[j] < old) near_line = h.actions[j].line;
        return near_line;
    }

    void set_action(NodeId id, const ScriptAction& was, const ScriptAction& now, const std::string& block) {
        GraphNode* node = out.change(id);
        node->comments = now.comments, node->side_comment = now.side_comment;
        const bool renamed = !iequals(was.name, now.name);
        // A setting that was not touched keeps what stands in the node, such as the name of a number.
        if (!renamed && node->args.size() == was.args.size()) {
            const std::size_t n = was.args.size(), m = now.args.size();
            std::size_t begin = 0, end = 0;
            while (begin < n && begin < m && was.args[begin] == now.args[begin]) ++begin;
            while (end < n - begin && end < m - begin && was.args[n - 1 - end] == now.args[m - 1 - end]) ++end;
            std::vector<std::string> args(node->args.begin(), node->args.begin() + static_cast<std::ptrdiff_t>(begin));
            args.insert(args.end(), now.args.begin() + static_cast<std::ptrdiff_t>(begin), now.args.end() - static_cast<std::ptrdiff_t>(end));
            args.insert(args.end(), node->args.end() - static_cast<std::ptrdiff_t>(end), node->args.end());
            node->args = std::move(args);
        } else {
            node->args = now.args;
        }
        if (node->name != now.name && (renamed || was.name != now.name)) node->name = now.name;
        number_names(id, block);
    }

    // Events run in the order of the nodes.
    void order_events() {
        std::unordered_map<NodeId, Graph::NodePtr> events;
        std::vector<std::size_t> slots;
        const std::unordered_set<NodeId> listed{order_.begin(), order_.end()};
        for (std::size_t i = 0; i < out.nodes.size(); ++i) {
            if (listed.contains(out.nodes[i]->id)) events[out.nodes[i]->id] = out.nodes[i], slots.push_back(i);
        }
        std::size_t at = 0;
        for (const NodeId id : order_) {
            const auto it = events.find(id);
            if (it != events.end() && it->second) out.nodes[slots[at++]] = std::exchange(it->second, nullptr);
        }
    }

    const Written& was_;
    const CompiledGraph& compiled_;
    const Script& theirs_;
    const Script& joined_;
    std::vector<NodeId> order_;
};

// The events of a graph in the order of the text.
void order_like(Graph& graph, const Script& theirs) {
    const auto key = [](const std::string& block, const std::string& event, const std::string& param) { return block + "\n" + ascii_lower(event) + " " + param; };
    std::map<std::string, std::vector<std::size_t>> places;
    for (std::size_t i = graph.nodes.size(); i-- > 0;) {
        const GraphNode& n = *graph.nodes[i];
        if (n.kind != NodeKind::event || map_event(n.name)) continue;
        std::string param;
        for (const std::string& a : n.args) param += (param.empty() ? "" : " ") + a;
        places[key(block_key(n.block, n.copy), n.name, param)].push_back(i);
    }
    std::vector<Graph::NodePtr> order;
    std::vector<std::size_t> slots;
    std::map<std::string, int> copies;
    for (const ScriptBlock& b : theirs.blocks) {
        const std::string block = block_key(b.name, copies[ascii_lower(b.name)]++);
        for (const ScriptHandler& h : b.handlers) {
            const auto it = places.find(key(block, h.event, h.param()));
            if (it == places.end() || it->second.empty()) continue;
            order.push_back(graph.nodes[it->second.back()]);
            slots.push_back(it->second.back());
            it->second.pop_back();
        }
    }
    std::sort(slots.begin(), slots.end());
    for (std::size_t i = 0; i < slots.size(); ++i) graph.nodes[slots[i]] = order[i];
}

// Does the text say what the graph writes? Fills in which line is which.
bool compare(const Written& ours, const Graph& graph, const Script& theirs, const std::set<std::string>& helpers_before, TextSync& out, std::uint32_t& line) {
    struct Pair {
        std::uint32_t text, written;
        NodeId node;
        bool made;
        std::uint32_t last = 0;
    };
    std::vector<Pair> pairs;
    std::map<std::string, const ScriptBlock*> blocks;
    std::map<std::string, int> copies;
    for (const ScriptBlock& b : theirs.blocks) blocks[block_key(b.name, copies[ascii_lower(b.name)]++)] = &b;
    const auto differ = [&](std::uint32_t at) {
        line = at;
        return false;
    };
    // Helpers are called after a node, so they can have another name now. By ours.
    std::map<std::string, std::string> alias;
    const auto equal = [&](const Written::Part& p, const ScriptHandler& h, bool helper) {
        const ScriptHandler& a = *p.handler;
        if (!iequals(a.event, h.event) || (!helper && a.params != h.params) || a.end_comments != h.end_comments || p.actions.size() != h.actions.size()) return differ(h.line);
        if (has_comment(a.lead) != has_comment(h.lead)) return differ(h.line); // it would be lost
        pairs.push_back({h.line, a.line, p.node, !p.event || map_event(graph.find(p.node)->name) != nullptr});
        for (std::size_t i = 0; i < h.actions.size(); ++i) {
            const ScriptAction &x = *p.actions[i].action, &y = h.actions[i];
            if (!x.same_meaning(y)) {
                // Numbers that the nodes count with may have moved.
                if (!p.actions[i].own && iequals(x.name, "trigger") && iequals(y.name, "trigger") && x.args.size() == 2 && y.args.size() == 2 && x.args[0] == y.args[0] && x.args[1].starts_with(helper_prefix) && y.args[1].starts_with(helper_prefix) && x.comments == y.comments && x.side_comment == y.side_comment) {
                    const auto [it, fresh] = alias.try_emplace(x.args[1], y.args[1]);
                    if (!fresh && it->second != y.args[1]) return differ(y.line);
                    out.replaced = true;
                    pairs.push_back({y.line, x.line, p.actions[i].node, true});
                    continue;
                }
                bool shared = false, other = false;
                const std::size_t at = number_place(x.name, x.args, shared);
                const GraphNode* node = graph.find(p.actions[i].node);
                if (at == std::string::npos || number_place(y.name, y.args, other) != at || shared != other || !node) return differ(y.line);
                if (node->kind == NodeKind::action && (at >= node->args.size() || !node->args[at].starts_with("$"))) return differ(y.line);
                ScriptAction z = y;
                z.args[at] = x.args[at];
                if (!x.same_meaning(z)) return differ(y.line);
                out.replaced = true;
            }
            pairs.push_back({y.line, x.line, p.actions[i].node, !p.actions[i].own});
            if (takes_keys(y.name)) {
                const std::uint32_t end = i + 1 < h.actions.size() ? h.actions[i + 1].line : h.line + static_cast<std::uint32_t>(std::count(h.raw.begin(), h.raw.end(), '\n'));
                pairs.back().last = end > y.line ? end - 1 : y.line;
            }
        }
        return true;
    };
    std::set<std::string> known;
    for (const Written::Block& b : ours.blocks) {
        known.insert(b.key);
        const auto it = blocks.find(b.key);
        if (it == blocks.end()) return differ(0);
        const ScriptBlock& t = *it->second;
        pairs.push_back({t.line, b.block->line, 0, b.holder});
        std::vector<const Written::Part*> plain;
        std::map<std::string, const Written::Part*> helpers;
        for (const Written::Part& p : b.parts) {
            if (is_helper(*p.handler) && !p.event) helpers[p.handler->params[0]] = &p;
            else plain.push_back(&p);
        }
        std::size_t next = 0;
        std::map<std::string, const ScriptHandler*> left; // helpers in the text
        alias.clear();
        for (const ScriptHandler& h : t.handlers) {
            if (is_helper(h) && !(next < plain.size() && plain[next]->handler->params == h.params && plain[next]->event)) {
                if (!left.try_emplace(h.params[0], &h).second) return differ(h.line);
                continue;
            }
            if (next >= plain.size()) return differ(h.line);
            if (!equal(*plain[next++], h, false)) return false;
        }
        if (next != plain.size()) return differ(t.line);
        while (!helpers.empty()) {
            // Those that something leads to first, because that says what they are called.
            auto helper = std::find_if(helpers.begin(), helpers.end(), [&](const auto& h) { return alias.contains(h.first); });
            if (helper == helpers.end()) helper = helpers.begin();
            const auto called = alias.find(helper->first);
            const auto there = left.find(called == alias.end() ? helper->first : called->second);
            if (there == left.end()) return differ(t.line);
            if (!equal(*helper->second, *there->second, true)) return false;
            alias.try_emplace(helper->first, there->first);
            left.erase(there);
            helpers.erase(helper);
        }
        for (const auto& [name, h] : left) {
            if (!helpers_before.contains(b.key + " " + name)) return differ(h->line);
            out.replaced = true; // nothing starts it any more
        }
    }
    for (const auto& [key, b] : blocks) {
        if (known.contains(key)) continue;
        if (!helpers_before.contains(key)) return differ(b->line);
        out.replaced = true;
    }
    if (ours.script.broken != theirs.broken) return differ(0);
    out.lines.clear();
    for (const Pair& p : pairs) {
        const std::uint32_t last = std::max(p.last, p.text);
        if (out.lines.size() <= last) out.lines.resize(last + 1);
        for (std::uint32_t i = p.text; i <= last; ++i) out.lines[i] = {p.node, p.made, p.written + (i - p.text)};
    }
    return true;
}

} // namespace

std::vector<TextSync::Line> written_lines(const Graph& graph, const CompiledGraph& compiled) {
    TextSync out;
    const Written ours(graph, compiled);
    std::uint32_t line = 0;
    static_cast<void>(compare(ours, graph, ours.script, {}, out, line));
    return std::move(out.lines);
}

TextSync sync_text(const Graph& graph, std::string_view text, const ScriptCatalogue& catalogue, GameKind game, bool take_apart) {
    TextSync out;
    ParsedScript parsed = parse_script(text);
    if (parsed.script.broken) {
        out.state = TextSync::State::broken;
        out.problems = std::move(parsed.problems);
        return out;
    }
    parsed.script.newline = graph.newline;
    const Script theirs = joined(parsed.script);
    const CompiledGraph before = compile_graph(graph, catalogue, game);
    const Written was(graph, before);
    std::set<std::string> helpers;
    for (const Written::Block& b : was.blocks) {
        if (b.holder) helpers.insert(b.key);
        for (const Written::Part& p : b.parts) if (is_helper(*p.handler)) helpers.insert(b.key + " " + p.handler->params[0]);
    }
    // Every result is written out and read again before it counts.
    const auto accept = [&](Graph made, std::uint32_t& line) {
        out.replaced = false;
        CompiledGraph compiled = compile_graph(made, catalogue, game);
        const Written now(made, compiled);
        if (!compare(now, made, theirs, helpers, out, line)) return false;
        out.state = TextSync::State::done;
        out.graph = std::move(made);
        out.compiled = std::move(compiled);
        if (out.replaced) {
            out.lines = written_lines(out.graph, out.compiled), out.text = out.compiled.text;
        } else {
            out.text = text;
        }
        return true;
    };
    std::uint32_t line = 0;
    TextPatch patch(graph, was, before, parsed.script, theirs);
    if (patch.run() && accept(std::move(patch.out), line)) return out;
    out.owner = patch.owner, out.line = patch.line ? patch.line : line;

    // Whole blocks from the text, where it changed what nodes write.
    std::uint32_t ignored = 0;
    Graph plain = merge_script(graph, parse_script(before.text).script, parsed.script, before);
    order_like(plain, parsed.script);
    out.can_take_apart = accept(std::move(plain), ignored);
    if (out.can_take_apart && take_apart) return out;
    out.state = TextSync::State::owned;
    out.graph = {}, out.compiled = {}, out.text.clear(), out.lines.clear(), out.replaced = false;
    return out;
}

std::optional<std::string> join_texts(std::string_view base, std::string_view mine, std::string_view theirs) {
    const auto lines = [](std::string_view text) {
        std::vector<std::string_view> out;
        while (true) {
            const std::size_t end = text.find('\n');
            out.push_back(text.substr(0, end == std::string_view::npos ? end : end + 1));
            if (end == std::string_view::npos) return out;
            text.remove_prefix(end + 1);
        }
    };
    const auto a = lines(base), b = lines(mine), c = lines(theirs);
    struct Change { std::size_t begin, end, now; }; // lines of base, and how many stand there now
    const auto change = [&](const std::vector<std::string_view>& other) {
        std::size_t begin = 0, end = 0;
        const std::size_t most = std::min(a.size(), other.size());
        while (begin < most && a[begin] == other[begin]) ++begin;
        while (end < most - begin && a[a.size() - 1 - end] == other[other.size() - 1 - end]) ++end;
        return Change{begin, a.size() - end, other.size() - end - begin};
    };
    if (mine == base) return std::string(theirs);
    if (theirs == base || mine == theirs) return std::string(mine);
    const Change m = change(b), t = change(c);
    const bool first = m.end <= t.begin && !(m.begin == t.begin && m.end == t.end), second = t.end <= m.begin && !first;
    if (!first && !second) return std::nullopt;
    const auto& [upper, from_upper] = first ? std::pair<const Change&, const std::vector<std::string_view>&>(m, b) : std::pair<const Change&, const std::vector<std::string_view>&>(t, c);
    const auto& [lower, from_lower] = first ? std::pair<const Change&, const std::vector<std::string_view>&>(t, c) : std::pair<const Change&, const std::vector<std::string_view>&>(m, b);
    std::string out;
    const auto put = [&](const std::vector<std::string_view>& from, std::size_t begin, std::size_t count) {
        for (std::size_t i = begin; i < begin + count && i < from.size(); ++i) out += from[i];
    };
    put(a, 0, upper.begin);
    put(from_upper, upper.begin, upper.now);
    put(a, upper.end, lower.begin - upper.end);
    put(from_lower, lower.begin, lower.now);
    put(a, lower.end, a.size() - lower.end);
    return out;
}

} // namespace spline
