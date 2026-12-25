#include "script/vehicle.h"

#include "core/platform.h"
#include "script/templates.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace spline {
namespace {

constexpr std::size_t legs_per_event = 50; // an event holds 195 actions, see G_MAX_SCRIPT_STACK_ITEMS in g_local.h

std::string text_of(double v) { return std::to_string(static_cast<long long>(std::llround(v))); }
std::string stands(const std::string& base) { return base + "_stands"; }
std::string near(const std::string& base) { return base + "_near"; }
std::string locked(const std::string& base) { return base + "_locked"; } // why it may not drive: bit 0 the plan of the match, 1 damaged, 2 a roadblock, 3 its load is missing
std::string blocks(const std::string& base) { return base + "_blocks"; } // which roadblocks stand, one bit each
std::string facing(const std::string& base) { return base + "_at"; }     // the roadblock in front of it, or 0
bool looks(const VehicleDrive& d) { return d.escorted || d.damage; }
bool plain(const VehicleDrive& d) { return !d.damage && !d.crates && d.blocks.empty(); }
std::string drive_event(std::size_t part) { return part == 0 ? "drive" : "drive" + std::to_string(part + 1); }

NodeId find_trigger(const Graph& graph, const std::string& block, const std::string& name) {
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->kind == NodeKind::event && n->copy == 0 && iequals(n->block, block) && iequals(n->name, "trigger") && !n->args.empty() && iequals(n->args[0], name)) return n->id;
    }
    return 0;
}

// The number of a part of the way that this node drives, or 0.
std::size_t leg_of(const GraphNode& n, const std::string& base) {
    if (n.kind != NodeKind::action || !iequals(n.name, "followspline") || n.args.size() < 3) return 0;
    const std::string start = ascii_lower(base) + "_way", name = ascii_lower(n.args[1]);
    return name.starts_with(start) ? static_cast<std::size_t>(std::max(0, std::atoi(name.c_str() + start.size()))) : 0;
}

// Nodes that belong to the way itself and are written anew.
bool own_node(const GraphNode& n, const std::string& base) {
    if (leg_of(n, base)) return true;
    if (n.kind != NodeKind::action) return false;
    if (iequals(n.name, "trigger") && n.args.size() == 2 && iequals(n.args[0], "self")) return iequals(n.args[1], "look") || iequals(n.args[1], "arrived") || ascii_lower(n.args[1]).starts_with("drive") || ascii_lower(n.args[1]).starts_with("stop_") || ascii_lower(n.args[1]).starts_with("pass_");
    return iequals(n.name, "accum") && n.args.size() == 3 && iequals(n.args[0], "$" + stands(base)) && iequals(n.args[1], "wait_while_equal");
}

std::string look_text(const VehicleDrive& d) {
    const std::string n = "$" + near(d.base);
    std::string text = "\n\ttrigger look\n\t{\n";
    if (d.escorted) text += "\t\taccum " + n + " trigger_if_equal 0 " + d.base + " halt\n\t\taccum " + n + " set 0\n";
    if (d.damage) text += "\t\taccum $" + locked(d.base) + " abort_if_not_bitset 1\n\t\ttrigger self halt\n";
    return text + "\t}\n";
}
// Degrees per second that let a wheel roll without sliding.
std::string turns_of(double speed, const VehiclePart& wheel) { return text_of(speed / wheel.radius * 180 / std::numbers::pi); }

} // namespace

Status set_vehicle_legs(Graph& graph, const VehicleKind& kind, const VehicleDrive& d) {
    if (d.legs == 0 || d.legs > max_route_points) return Error{ErrorCode::invalid_argument, "the way of " + d.name + " has no parts.", "", ""};
    // What somebody added, by the part of the way that it comes after.
    std::map<std::size_t, std::vector<NodeId>> added;
    std::vector<NodeId> old, events;
    std::size_t leg = 0;
    for (std::size_t part = 0;; ++part) {
        const NodeId event = find_trigger(graph, d.base, drive_event(part));
        if (!event) break;
        events.push_back(event);
        for (NodeId at = graph.next(event); at; at = graph.next(at)) {
            const GraphNode& n = *graph.find(at);
            if (n.kind != NodeKind::action && n.kind != NodeKind::reroute && n.kind != NodeKind::call) return Error{ErrorCode::invalid_argument, "the event \"drive\" of " + d.base + " has a node that splits the way, so the editor cannot write it again.", "", "Move that node into an event of its own, and start it with \"Trigger\"."};
            if (const std::size_t number = leg_of(n, d.base)) leg = number;
            if (own_node(n, d.base)) old.push_back(at);
            else added[std::min(leg, d.legs)].push_back(at);
        }
    }
    for (const NodeId id : old) graph.remove(id);
    for (std::size_t i = d.legs / legs_per_event + (d.legs % legs_per_event ? 1 : 0); i < events.size(); ++i) graph.remove(events[i]);

    float left = 0, top = 0;
    NodeId last = 0;
    std::size_t row = 0;
    const auto place = [&](GraphNode& n) {
        n.x = left + static_cast<float>(row / 24) * 330, n.y = top + 80 + static_cast<float>(row % 24) * 62;
        ++row;
    };
    const auto join = [&](NodeId id) {
        static_cast<void>(graph.connect({last, id, 0, 0}));
        last = id;
    };
    const auto action = [&](const char* name, std::vector<std::string> args) {
        GraphNode n;
        n.name = name, n.args = std::move(args);
        place(n);
        join(graph.add(std::move(n)));
    };
    const auto own = [&](std::size_t after) {
        for (const NodeId id : added[after]) {
            graph.disconnect(id, 0);
            place(*graph.change(id));
            join(id);
        }
    };
    const auto wait = [&] { action("accum", {"$" + stands(d.base), "wait_while_equal", "1"}); };
    // An older way may have been without stops, or slower.
    if (looks(d) && !find_trigger(graph, d.base, "look")) add_script_text(graph, d.base + "\n{" + look_text(d) + "}\n");
    for (std::size_t i = 0; i < kind.parts.size(); ++i) {
        if (kind.parts[i].radius <= 0) continue;
        for (NodeId at = find_trigger(graph, d.base + "_part" + std::to_string(i + 1), "roll"); at; at = graph.next(at)) {
            if (const GraphNode* n = graph.find(at); n && iequals(n->name, "setrotation") && !n->args.empty()) graph.change(at)->args[0] = turns_of(d.speed, kind.parts[i]);
        }
    }
    float bottom = 0;
    for (const Graph::NodePtr& n : graph.nodes) bottom = std::max(bottom, n->y + node_size(*n).h);
    for (std::size_t i = 0; i < d.legs; ++i) {
        if (i % legs_per_event == 0) {
            const std::size_t part = i / legs_per_event;
            if (part) action("trigger", {"self", drive_event(part)});
            NodeId event = part < events.size() ? events[part] : 0;
            if (!event) {
                GraphNode n;
                n.kind = NodeKind::event, n.name = "trigger", n.block = d.base, n.args = {drive_event(part)};
                n.y = bottom + 90, bottom += 90 + 26 * 62;
                event = graph.add(std::move(n));
            }
            graph.disconnect(event, 0);
            graph.change(event)->origin.reset();
            left = graph.find(event)->x, top = graph.find(event)->y;
            last = event, row = 0;
            if (part == 0) {
                wait();
                own(0);
            }
        }
        // `length` makes it point at the place ahead, see G_ScriptAction_FollowSpline.
        action("followspline", {"0", d.base + "_way" + std::to_string(i + 1), text_of(std::clamp(d.speed, slowest_vehicle, fastest_vehicle)), "wait", "length", text_of(kind.length)});
        own(i + 1);
        const auto block = std::find_if(d.blocks.begin(), d.blocks.end(), [&](const DriveBlock& b) { return b.leg == i + 1; });
        const bool blocked = block != d.blocks.end(), look = looks(d) && i + 1 < d.legs;
        if (look) action("trigger", {"self", "look"});
        if (blocked) action("trigger", {"self", "stop_" + std::to_string(block->number)});
        if (look || blocked) wait();
        if (blocked) action("trigger", {"self", "pass_" + std::to_string(block->number)});
    }
    action("trigger", {"self", "arrived"});
    return {};
}

namespace {

// Everything but the way from point to point.
std::string script_text(const VehicleKind& kind, const VehicleDrive& d) {
    // Tracks and wheels only turn while it drives.
    std::string roll, stop, parts;
    for (const auto& [rest, moving] : kind.tracks) {
        roll += std::string("\t\tremapshader ") + rest + " " + moving + "\n";
        stop += std::string("\t\tremapshader ") + rest + " " + rest + "\n";
    }
    if (!kind.tracks.empty()) roll += "\t\tremapshaderflush\n", stop += "\t\tremapshaderflush\n";
    std::string before = d.base;
    const auto hang = [&](const std::string& name, const std::string& on, const char* tag, int after, const std::string& more) { return name + "\n{\n\tspawn\n\t{\n\t\twait " + std::to_string(after) + "\n\t\tattachtotag " + on + " " + tag + "\n" + more + "\t}\n"; };
    for (std::size_t i = 0; i < kind.parts.size(); ++i) {
        const VehiclePart& p = kind.parts[i];
        const std::string name = d.base + "_part" + std::to_string(i + 1);
        // One after the other, because each hangs on what is there already.
        parts += hang(name, p.on_part ? before : d.base, p.tag, static_cast<int>(200 + 100 * i), "");
        if (p.radius > 0) {
            parts += "\n\ttrigger roll\n\t{\n\t\tsetrotation " + turns_of(d.speed, p) + " 0 0\n\t}\n\n\ttrigger halt\n\t{\n\t\tstoprotation\n\t}\n";
            roll += "\t\ttrigger " + name + " roll\n";
            stop += "\t\ttrigger " + name + " halt\n";
        }
        parts += "}\n\n";
        before = name;
    }
    const std::string s = "$" + stands(d.base), n = "$" + near(d.base), lock = "$" + locked(d.base), wall = "$" + blocks(d.base), at = "$" + facing(d.base), gold = "$" + d.base + "_loaded";
    // Without anything of this it is the same script as in older versions of the editor.
    const bool bits = !plain(d);
    std::string text = d.base + "\n{\n\tspawn\n\t{\n\t\taccum " + s + " set 1\n\t\tplaysound " + kind.idle + " looping volume 256\n" + (d.crates ? "\t\taccum " + lock + " bitset 3\n" : "") + "\t\ttrigger self drive\n\t}\n"
        "\n\ttrigger near\n\t{\n\t\taccum " + lock + (bits ? " abort_if_not_equal 0" : " abort_if_equal 1") + "\n\t\taccum " + n + " set 1\n\t\taccum " + s + " abort_if_equal 0\n\t\taccum " + s + " set 0\n\t\taccum " + n + " set 0\n\t\ttrigger self go\n\t}\n"
        "\n\ttrigger go\n\t{\n\t\tstopsound\n\t\tplaysound " + kind.move + " looping volume 256\n" + roll + "\t}\n";
    if (looks(d)) text += look_text(d);
    text += "\n\ttrigger halt\n\t{\n\t\taccum " + s + " set 1\n\t\tstopsound\n\t\tplaysound " + kind.idle + " looping volume 256\n" + stop + "\t}\n"
        "\n\ttrigger unlock\n\t{\n\t\taccum " + lock + (bits ? " bitreset 0" : " set 0") + "\n\t}\n"
        "\n\ttrigger drive\n\t{\n\t\twm_announce \"The " + d.name + " is on its way!\"\n\t}\n"
        // Nobody can start it again, because it does not stand still as far as the script knows.
        "\n\ttrigger arrived\n\t{\n\t\ttrigger self halt\n\t\taccum " + s + " set 0\n\t}\n";
    // One that nobody has to escort drives on by itself when the way is free again.
    const std::string on = d.escorted ? "" : "\t\ttrigger self near\n";
    if (d.damage) {
        // Nothing here waits, so the way goes on in the same moment and it stops at its next point.
        // "kill" breaks what engineers then build again, and that brings it back, see script_mover_use in g_script.c.
        text += "\n\tdeath\n\t{\n\t\taccum " + lock + " bitset 1\n\t\taccum " + n + " set 0\n\t\tchangemodel " + kind.broken_model + "\n\t\tsetstate " + d.base + "_smoke default\n\t\tplaysound " + kind.broken_sound + " volume 256\n\t\tkill " + d.base + "_repair\n\t\twm_announce \"The " + d.name + " has been damaged!\"\n\t}\n"
            "\n\trebirth\n\t{\n\t\taccum " + lock + " bitreset 1\n\t\tchangemodel " + kind.model + "\n\t\tsetstate " + d.base + "_smoke invisible\n" + on + "\t}\n";
    }
    for (const DriveBlock& b : d.blocks) {
        const std::string number = std::to_string(b.number);
        text += "\n\ttrigger stop_" + number + "\n\t{\n\t\taccum " + at + " set " + number + "\n\t\taccum " + wall + " abort_if_not_bitset " + number + "\n\t\taccum " + lock + " bitset 2\n\t\ttrigger self halt\n\t\twm_announce \"A roadblock stops the " + d.name + "!\"\n\t}\n"
            "\n\ttrigger built_" + number + "\n\t{\n\t\taccum " + wall + " bitset " + number + "\n\t\taccum " + at + " abort_if_not_equal " + number + "\n\t\taccum " + lock + " bitset 2\n\t}\n"
            "\n\ttrigger gone_" + number + "\n\t{\n\t\taccum " + wall + " bitreset " + number + "\n\t\taccum " + at + " abort_if_not_equal " + number + "\n\t\taccum " + lock + " bitreset 2\n" + on + "\t}\n"
            "\n\ttrigger pass_" + number + "\n\t{\n\t\taccum " + at + " set 0\n\t\taccum " + wall + " bitreset " + number + "\n\t\taccum " + lock + " bitreset 2\n\t\ttrigger " + b.base + " passed\n\t}\n";
    }
    if (d.crates) {
        text += "\n\ttrigger load\n\t{\n\t\taccum " + gold + " inc 1\n";
        for (int i = 1; i <= d.crates; ++i) text += "\t\taccum " + gold + " trigger_if_equal " + std::to_string(i) + " " + d.base + " loaded" + std::to_string(i) + "\n";
        text += "\t}\n";
        for (int i = 1; i <= d.crates; ++i) {
            const std::string number = std::to_string(i);
            text += "\n\ttrigger loaded" + number + "\n\t{\n\t\tsetstate " + d.base + "_gold" + number + " default\n\t\tsetstate " + d.base + "_glow" + number + " invisible\n";
            if (i < d.crates) text += "\t\twm_announce \"The first " + d.crate_name + " is in the " + d.name + "!\"\n";
            else text += "\t\tsetstate " + d.base + "_crate_area invisible\n\t\taccum " + lock + " bitreset 3\n\t\twm_announce \"The " + d.name + " is loaded and can leave!\"\n";
            text += "\t}\n";
        }
    }
    text += "}\n\n" + parts + hang(d.base + "_area", d.base, kind.area_tag, 200, "") + "\n\tactivate\n\t{\n\t\ttrigger " + d.base + " near\n\t}\n}\n";
    if (d.damage) {
        text += "\n" + hang(d.base + "_repair_area", d.base, kind.area_tag, 600, "") + "}\n";
        text += "\n" + hang(d.base + "_smoke", kind.smoke_on_part ? d.base + "_part1" : d.base, kind.smoke_tag, 600, "\t\tsetstate " + d.base + "_smoke invisible\n") + "}\n";
        text += "\n" + d.base + "_repair\n{\n\tbuilt final\n\t{\n\t\talertentity " + d.base + "\n\t}\n}\n";
    }
    if (d.crates) {
        text += "\n" + hang(d.base + "_load", d.base, kind.parts[0].tag, 500, "") + "\n\tdeath\n\t{\n\t\ttrigger " + d.base + " load\n\t}\n}\n";
        for (int i = 1; i <= d.crates; ++i) {
            const char* tag = kind.cargo[static_cast<std::size_t>(i - 1)].tag;
            const std::string full = d.base + "_gold" + std::to_string(i);
            text += "\n" + hang(full, d.base, tag, 500, "\t\tfaceangles 0 90 0 50\n\t\tsetstate " + full + " invisible\n") + "}\n";
            text += "\n" + hang(d.base + "_glow" + std::to_string(i), d.base, tag, 500, "\t\tfaceangles 0 90 0 50\n") + "}\n";
        }
    }
    return text;
}

std::string block_text(const Roadblock& b, const std::string& vehicle, bool allies) {
    const std::string number = std::to_string(b.number), builders = allies ? "Axis" : "Allies", attackers = allies ? "Allies" : "Axis";
    const auto show = [&](const char* what, const char* state) { return "\t\tsetstate " + b.base + what + " " + state + "\n"; };
    return b.base + "\n{\n\tspawn\n\t{\n\t\twait 400\n" + show("_parts", "invisible") + "\t}\n"
        "\n\tbuildstart final\n\t{\n" + show("_parts", "underconstruction") + "\t}\n"
        "\n\tdecayed final\n\t{\n" + show("_parts", "invisible") + "\t}\n"
        "\n\tbuilt final\n\t{\n" + show("_materials", "invisible") + show("_parts", "default") + "\t\ttrigger " + vehicle + " built_" + number + "\n\t\twm_announce \"" + builders + " built the " + b.name + "!\"\n\t}\n"
        "\n\tdeath\n\t{\n" + show("_parts", "invisible") + show("_materials", "default") + "\t\ttrigger " + vehicle + " gone_" + number + "\n\t\twm_announce \"" + attackers + " destroyed the " + b.name + "!\"\n\t}\n"
        // The vehicle is past it, so nobody can build it again.
        "\n\ttrigger passed\n\t{\n" + show("_area", "invisible") + show("_materials", "invisible") + show("_parts", "invisible") + "\t\tremove\n\t}\n}\n";
}

struct Variable {
    std::string name;
    const char* text;
    bool used;
};
std::vector<Variable> variables_of(const VehicleDrive& d) {
    return {{stands(d.base), "1 while it stands still", true}, {near(d.base), "1 when somebody was near on this part of the way", true}, {locked(d.base), "Why it may not drive yet. 0 when it may", true},
            {blocks(d.base), "Which roadblocks stand", !d.blocks.empty()}, {facing(d.base), "The roadblock in front of it, or 0", !d.blocks.empty()}, {d.base + "_loaded", "How many crates are in it", d.crates > 0}};
}
void set_variables(Graph& graph, const VehicleDrive& d) {
    for (const Variable& v : variables_of(d)) {
        if (v.used) {
            if (!graph.variable(v.name)) graph.variables.push_back({v.name, d.base, 0, v.text});
            continue;
        }
        const std::string word = "$" + v.name;
        const bool there = std::any_of(graph.nodes.begin(), graph.nodes.end(), [&](const Graph::NodePtr& n) { return std::any_of(n->args.begin(), n->args.end(), [&](const std::string& a) { return iequals(a, word); }); });
        if (!there) std::erase_if(graph.variables, [&](const GraphVariable& g) { return iequals(g.name, v.name) && iequals(g.owner, d.base); });
    }
}

// ---- Writing events again
using Words = std::vector<std::string>;
struct EventText {
    std::string block, name;
    Words args;
    std::vector<Words> steps; // the name of each action and its settings
};
Words words_of(const GraphNode& n) {
    Words out{ascii_lower(n.name)};
    for (const std::string& a : n.args) out.push_back(ascii_lower(a));
    return out;
}
std::vector<EventText> events_of(const std::string& text) {
    Graph g;
    std::vector<EventText> out;
    for (const NodeId id : add_script_text(g, text)) {
        const GraphNode& n = *g.find(id);
        if (n.kind != NodeKind::event) continue;
        EventText e{n.block, n.name, n.args, {}};
        for (NodeId at = g.next(id); at; at = g.next(at)) {
            Words w{g.find(at)->name};
            w.insert(w.end(), g.find(at)->args.begin(), g.find(at)->args.end());
            e.steps.push_back(std::move(w));
        }
        out.push_back(std::move(e));
    }
    return out;
}
bool same(const Words& a, const Words& b) { return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const std::string& x, const std::string& y) { return iequals(x, y); }); }
bool same_event(const EventText& a, const EventText& b) { return iequals(a.block, b.block) && iequals(a.name, b.name) && same(a.args, b.args); }
NodeId find_event(const Graph& graph, const EventText& e) {
    for (const Graph::NodePtr& n : graph.nodes) if (n->kind == NodeKind::event && n->copy == 0 && iequals(n->block, e.block) && iequals(n->name, e.name) && same(n->args, e.args)) return n->id;
    return 0;
}
// For each step of a the step of b that it is, or -1. The most that fit, in order.
std::vector<int> pairs_of(const std::vector<Words>& a, const std::vector<Words>& b) {
    std::vector<std::vector<int>> most(a.size() + 1, std::vector<int>(b.size() + 1, 0));
    for (std::size_t i = a.size(); i-- > 0;) for (std::size_t k = b.size(); k-- > 0;) most[i][k] = same(a[i], b[k]) ? most[i + 1][k + 1] + 1 : std::max(most[i + 1][k], most[i][k + 1]);
    std::vector<int> out(a.size(), -1);
    for (std::size_t i = 0, k = 0; i < a.size() && k < b.size();) {
        if (same(a[i], b[k])) out[i++] = static_cast<int>(k++);
        else if (most[i + 1][k] >= most[i][k + 1]) ++i;
        else ++k;
    }
    return out;
}

Status merge_event(Graph& graph, const EventText& old, const EventText& now) {
    const NodeId event = find_event(graph, old);
    if (!event) return {}; // somebody removed it, and then it stays away
    std::vector<NodeId> ids;
    std::vector<Words> there;
    for (NodeId at = graph.next(event); at; at = graph.next(at)) {
        const GraphNode& n = *graph.find(at);
        if (output_count(n) != 1 && n.kind != NodeKind::action) return Error{ErrorCode::invalid_argument, "the event \"" + (old.args.empty() ? old.name : old.args[0]) + "\" of " + old.block + " has a node that splits the way, so the editor cannot write it again.", "", "Move that node into an event of its own, and start it with \"Trigger\"."};
        ids.push_back(at), there.push_back(words_of(n));
    }
    const std::vector<int> kept = pairs_of(old.steps, there), stays = pairs_of(old.steps, now.steps);
    std::vector<char> own(ids.size(), 0);
    for (const int k : kept) if (k >= 0) own[static_cast<std::size_t>(k)] = 1;
    // Each step that somebody added comes after the same step as before.
    std::vector<std::vector<NodeId>> after(now.steps.size() + 1);
    std::vector<char> gone(now.steps.size(), 0);
    std::size_t slot = 0, k = 0;
    const auto take = [&](std::size_t end) { for (; k < end; ++k) if (!own[k]) after[slot].push_back(ids[k]); };
    for (std::size_t i = 0; i < old.steps.size(); ++i) {
        if (kept[i] < 0) {
            if (stays[i] >= 0) gone[static_cast<std::size_t>(stays[i])] = 1;
            continue;
        }
        take(static_cast<std::size_t>(kept[i]));
        if (stays[i] >= 0) slot = static_cast<std::size_t>(stays[i]) + 1;
    }
    take(ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) if (own[i]) graph.remove(ids[i]);

    const GraphNode from = *graph.find(event);
    graph.disconnect(event, 0);
    graph.change(event)->origin.reset();
    NodeId last = event;
    float y = from.y + 80;
    std::size_t count = 0;
    const auto join = [&](NodeId id) {
        GraphNode* n = graph.change(id);
        n->x = from.x, n->y = y;
        y += node_size(*n).h + 18;
        static_cast<void>(graph.connect({last, id, 0, 0}));
        last = id, ++count;
    };
    for (std::size_t i = 0; i <= now.steps.size(); ++i) {
        for (const NodeId id : after[i]) graph.disconnect(id, 0), join(id);
        if (i == now.steps.size() || gone[i]) continue;
        GraphNode n;
        n.name = now.steps[i][0], n.args.assign(now.steps[i].begin() + 1, now.steps[i].end());
        join(graph.add(std::move(n)));
    }
    return {};
}

Status merge_script(Graph& graph, const std::string& old_text, const std::string& new_text) {
    const std::vector<EventText> old = events_of(old_text), now = events_of(new_text);
    for (const EventText& e : old) {
        const auto it = std::find_if(now.begin(), now.end(), [&](const EventText& x) { return same_event(e, x); });
        EventText to = it == now.end() ? EventText{e.block, e.name, e.args, {}} : *it;
        if (it != now.end() && std::equal(e.steps.begin(), e.steps.end(), to.steps.begin(), to.steps.end(), same)) continue;
        if (auto s = merge_event(graph, e, to); !s) return s;
        if (it == now.end()) if (const NodeId id = find_event(graph, e); id && !graph.next(id)) graph.remove(id);
    }
    std::vector<std::pair<std::string, std::string>> fresh; // the events of each block
    const auto quoted = [](const std::string& a) { return a.find_first_of(" \t") == std::string::npos && !a.empty() ? a : "\"" + a + "\""; };
    for (const EventText& e : now) {
        if (std::any_of(old.begin(), old.end(), [&](const EventText& x) { return same_event(e, x); })) continue;
        auto it = std::find_if(fresh.begin(), fresh.end(), [&](const auto& f) { return iequals(f.first, e.block); });
        if (it == fresh.end()) it = fresh.insert(it, {e.block, ""});
        std::string& text = it->second;
        text += "\t" + e.name;
        for (const std::string& a : e.args) text += " " + quoted(a);
        text += "\n\t{\n";
        for (const Words& w : e.steps) {
            text += "\t\t" + w[0];
            for (std::size_t i = 1; i < w.size(); ++i) text += " " + quoted(w[i]);
            text += "\n";
        }
        text += "\t}\n\n";
    }
    std::string all;
    for (const auto& [block, text] : fresh) all += block + "\n{\n" + text + "}\n\n";
    if (!all.empty()) add_script_text(graph, all);
    return {};
}

} // namespace

std::vector<NodeId> add_vehicle_script(Graph& graph, const VehicleKind& kind, const VehicleDrive& d) {
    set_variables(graph, d);
    const auto fresh = add_script_text(graph, script_text(kind, d));
    static_cast<void>(set_vehicle_legs(graph, kind, d));
    return fresh;
}

std::optional<VehicleDrive> find_vehicle_drive(const Graph& graph, const std::string& base) {
    VehicleDrive out;
    out.base = base, out.name = base, out.escorted = false;
    if (!find_trigger(graph, base, "drive")) return std::nullopt;
    bool looking = false;
    const auto word = [](const GraphNode& n, std::size_t i) { return i < n.args.size() ? n.args[i] : std::string(); };
    const auto name_in = [&](const std::string& said) {
        constexpr std::string_view start = "The ", end = " is on its way!";
        if (said.size() > start.size() + end.size() && said.starts_with(start) && said.ends_with(end)) out.name = said.substr(start.size(), said.size() - start.size() - end.size());
    };
    for (std::size_t part = 0;; ++part) {
        const NodeId event = find_trigger(graph, base, drive_event(part));
        if (!event) break;
        for (NodeId at = graph.next(event); at; at = graph.next(at)) {
            const GraphNode& n = *graph.find(at);
            if (n.kind != NodeKind::action) continue;
            if (iequals(n.name, "wm_announce")) name_in(word(n, 0));
            if (iequals(n.name, "trigger") && iequals(word(n, 0), "self")) {
                if (iequals(word(n, 1), "look")) looking = true;
                if (const std::string what = ascii_lower(word(n, 1)); what.starts_with("stop_")) {
                    DriveBlock b{"", std::atoi(what.c_str() + 5), out.legs};
                    for (NodeId x = find_trigger(graph, base, "pass_" + what.substr(5)); x; x = graph.next(x)) {
                        if (const GraphNode& p = *graph.find(x); iequals(p.name, "trigger") && iequals(word(p, 1), "passed")) b.base = word(p, 0);
                    }
                    if (b.number >= 1 && b.number <= max_roadblocks && !b.base.empty()) out.blocks.push_back(b);
                }
            }
            if (!leg_of(n, base)) continue;
            if (++out.legs == 1) out.speed = std::clamp(std::atof(n.args[2].c_str()), slowest_vehicle, fastest_vehicle);
        }
    }
    if (looking) for (NodeId at = find_trigger(graph, base, "look"); at; at = graph.next(at)) if (const GraphNode& n = *graph.find(at); iequals(n.name, "accum") && iequals(word(n, 1), "trigger_if_equal")) out.escorted = true;
    std::sort(out.blocks.begin(), out.blocks.end(), [](const DriveBlock& a, const DriveBlock& b) { return a.number < b.number; });
    out.damage = find_event(graph, {base, "rebirth", {}, {}}) != 0;
    out.crates = find_trigger(graph, base, "loaded2") ? 2 : find_trigger(graph, base, "loaded1") ? 1 : 0;
    for (NodeId at = find_trigger(graph, base, "loaded1"); at; at = graph.next(at)) {
        const GraphNode& n = *graph.find(at);
        const std::string said = iequals(n.name, "wm_announce") ? word(n, 0) : "", end = " is in the " + out.name + "!";
        if (said.starts_with("The first ") && said.ends_with(end) && said.size() > 10 + end.size()) out.crate_name = said.substr(10, said.size() - 10 - end.size());
    }
    return out;
}

Status change_vehicle_script(Graph& graph, const VehicleKind& old_kind, const VehicleKind& kind, const VehicleDrive& d) {
    const auto old = find_vehicle_drive(graph, d.base);
    if (!old) {
        add_vehicle_script(graph, kind, d);
        return {};
    }
    const NodeId first_new = graph.next_id;
    // The plan of a match of an older version set all of the number.
    const std::string lock = "$" + locked(d.base);
    std::vector<NodeId> plans;
    for (const Graph::NodePtr& n : graph.nodes) if (n->kind == NodeKind::action && iequals(n->name, "accum") && n->args.size() == 3 && iequals(n->args[0], lock) && iequals(n->args[1], "set") && n->args[2] == "1") plans.push_back(n->id);
    for (const NodeId id : plans) graph.change(id)->args = {lock, "bitset", "0"};
    set_variables(graph, d); // before its nodes come
    if (auto s = merge_script(graph, script_text(old_kind, *old), script_text(kind, d)); !s) return s;
    if (auto s = set_vehicle_legs(graph, kind, d); !s) return s;
    set_variables(graph, d);
    group_new_nodes(graph, first_new);
    return {};
}

std::optional<VehicleSettings> vehicle_settings(const Vehicle& v, const Graph& graph) {
    const auto d = find_vehicle_drive(graph, v.base);
    if (!d) return std::nullopt;
    return VehicleSettings{v.kind->id, v.name.empty() ? d->name : v.name, d->speed, d->escorted, v.health, v.gun};
}

namespace {

// Reads the map again and lets the script do what is there now.
Status follow_map(const VehicleWork& w, const Vehicle& before, const VehicleSettings& s, std::span<const Vec3> corners, bool new_way) {
    auto now = find_vehicle(w.document.content(), before.body);
    if (!now) for (const Entity& e : w.document.content().entities) if (const std::string* t = e.find("targetname"); t && e.find("_vehicle") && iequals(*t, before.base)) now = find_vehicle(w.document.content(), e.id);
    if (!now) return Error{ErrorCode::not_found, "the vehicle " + before.base + " is no longer there.", "", ""};
    const auto old = find_vehicle_drive(w.graph, before.base);
    VehicleDrive d;
    d.base = now->base, d.name = s.name, d.speed = s.speed, d.escorted = s.escorted, d.damage = now->health > 0, d.crates = now->crates;
    if (!now->crate_name.empty()) d.crate_name = now->crate_name;
    if (new_way || !old) {
        const std::vector<Vec3> way = corners.empty() ? now->corners : std::vector<Vec3>(corners.begin(), corners.end());
        const auto made = change_vehicle_route(*now, way, w.floor, w.document, w.edit, w.catalogue);
        if (!made) return made.error();
        d.legs = made->legs;
        for (std::size_t i = 0; i < now->blocks.size(); ++i) d.blocks.push_back({now->blocks[i].base, now->blocks[i].number, made->blocks[i].leg});
    } else {
        d.legs = old->legs;
        for (const DriveBlock& b : old->blocks) if (std::any_of(now->blocks.begin(), now->blocks.end(), [&](const Roadblock& x) { return x.number == b.number; })) d.blocks.push_back(b);
    }
    return change_vehicle_script(w.graph, *before.kind, *now->kind, d);
}

std::string clean(std::string name, const char* otherwise) {
    std::erase_if(name, [](char c) { return c == '"' || c == '\\' || static_cast<unsigned char>(c) < 32; });
    return name.empty() ? otherwise : name;
}

} // namespace

Status change_vehicle(const VehicleWork& w, const Vehicle& v, const VehicleSettings& given, std::span<const Vec3> corners) {
    VehicleSettings s = given;
    s.name = clean(s.name, "Truck");
    const VehicleKind* kind = find_vehicle_kind(s.kind);
    if (!kind) return Error{ErrorCode::invalid_argument, "There is no vehicle called \"" + s.kind + "\".", "", "Use one of: truck, churchill, jagdpanther."};
    // The health first, so that a new kind of vehicle gets its own.
    if (s.health != v.health || s.name != v.name) if (auto done = set_vehicle_health(v, s.health, s.name, w.document, w.edit, w.catalogue); !done) return done;
    bool new_way = !corners.empty();
    Vehicle now = v;
    if (kind != v.kind) {
        const auto fresh = find_vehicle(w.document.content(), v.body);
        if (!fresh) return Error{ErrorCode::not_found, "the vehicle " + v.base + " is no longer there.", "", ""};
        const auto made = change_vehicle_kind(*fresh, *kind, w.floor, w.document, w.edit, w.catalogue);
        if (!made) return made.error();
        now.body = made->objects[0];
        new_way = true;
    } else if (s.gun != v.gun) {
        const auto fresh = find_vehicle(w.document.content(), v.body);
        if (!fresh) return Error{ErrorCode::not_found, "the vehicle " + v.base + " is no longer there.", "", ""};
        if (auto done = set_vehicle_gun(*fresh, s.gun, w.edit); !done) return done;
    }
    return follow_map(w, now, s, corners, new_way);
}

Result<Roadblock> block_vehicle(const VehicleWork& w, const Vehicle& v, const RoadblockSpec& given) {
    RoadblockSpec spec = given;
    spec.name = clean(spec.name, "Roadblock"), spec.floor = w.floor;
    const auto settings = vehicle_settings(v, w.graph);
    if (!settings) return Error{ErrorCode::not_found, "the script has nothing that lets " + v.base + " drive.", "", "Use \"Change the way...\" of the vehicle first, which writes it again."};
    const auto made = add_roadblock(v, spec, w.document, w.edit, w.catalogue);
    if (!made) return made;
    if (auto s = follow_map(w, v, *settings, {}, true); !s) return s.error();
    add_script_text(w.graph, block_text(*made, v.base, v.allies));
    return made;
}

Status unblock_vehicle(const VehicleWork& w, const Vehicle& v, int number) {
    const auto it = std::find_if(v.blocks.begin(), v.blocks.end(), [&](const Roadblock& b) { return b.number == number; });
    if (it == v.blocks.end()) return Error{ErrorCode::not_found, "there is no roadblock " + std::to_string(number) + ".", "", ""};
    const auto settings = vehicle_settings(v, w.graph);
    if (auto s = remove_roadblock(*it, w.edit); !s) return s;
    if (auto s = merge_script(w.graph, block_text(*it, v.base, v.allies), ""); !s) return s;
    return settings ? follow_map(w, v, *settings, {}, true) : Status();
}

Status load_vehicle(const VehicleWork& w, const Vehicle& v, int crates, Vec3 place, const std::string& name) {
    const auto settings = vehicle_settings(v, w.graph);
    if (!settings) return Error{ErrorCode::not_found, "the script has nothing that lets " + v.base + " drive.", "", "Use \"Change the way...\" of the vehicle first, which writes it again."};
    if (auto s = set_vehicle_cargo(v, crates, place, clean(name, "Gold Crate"), w.document, w.edit, w.catalogue); !s) return s;
    return follow_map(w, v, *settings, {}, false);
}

} // namespace spline
