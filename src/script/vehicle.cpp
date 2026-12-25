#include "script/vehicle.h"

#include "core/platform.h"
#include "script/templates.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace spline {
namespace {

constexpr std::size_t legs_per_event = 60; // an event holds 195 actions, see G_MAX_SCRIPT_STACK_ITEMS in g_local.h

std::string text_of(double v) { return std::to_string(static_cast<long long>(std::llround(v))); }
std::string stands(const std::string& base) { return base + "_stands"; }
std::string near(const std::string& base) { return base + "_near"; }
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
    if (iequals(n.name, "trigger") && n.args.size() == 2 && iequals(n.args[0], "self")) return iequals(n.args[1], "look") || iequals(n.args[1], "arrived") || ascii_lower(n.args[1]).starts_with("drive");
    return iequals(n.name, "accum") && n.args.size() == 3 && iequals(n.args[0], "$" + stands(base)) && iequals(n.args[1], "wait_while_equal");
}

std::string look_text(const std::string& base) {
    const std::string n = "$" + near(base);
    return "\n\ttrigger look\n\t{\n\t\taccum " + n + " trigger_if_equal 0 " + base + " halt\n\t\taccum " + n + " set 0\n\t}\n";
}
std::string look_event(const std::string& base) { return base + "\n{" + look_text(base) + "}\n"; }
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
    if (d.escorted && !find_trigger(graph, d.base, "look")) add_script_text(graph, look_event(d.base));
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
        if (d.escorted && i + 1 < d.legs) {
            action("trigger", {"self", "look"});
            wait();
        }
    }
    action("trigger", {"self", "arrived"});
    return {};
}

std::vector<NodeId> add_vehicle_script(Graph& graph, const VehicleKind& kind, const VehicleDrive& d) {
    const std::string locked = d.base + "_locked";
    graph.variables.push_back({stands(d.base), d.base, 0, "1 while it stands still"});
    graph.variables.push_back({near(d.base), d.base, 0, "1 when somebody was near on this part of the way"});
    graph.variables.push_back({locked, d.base, 0, "1 while it may not drive yet"});
    // Tracks and wheels only turn while it drives.
    std::string roll, stop, parts;
    for (const auto& [rest, moving] : kind.tracks) {
        roll += std::string("\t\tremapshader ") + rest + " " + moving + "\n";
        stop += std::string("\t\tremapshader ") + rest + " " + rest + "\n";
    }
    if (!kind.tracks.empty()) roll += "\t\tremapshaderflush\n", stop += "\t\tremapshaderflush\n";
    std::string before = d.base;
    for (std::size_t i = 0; i < kind.parts.size(); ++i) {
        const VehiclePart& p = kind.parts[i];
        const std::string name = d.base + "_part" + std::to_string(i + 1);
        // One after the other, because each hangs on what is there already.
        parts += name + "\n{\n\tspawn\n\t{\n\t\twait " + std::to_string(200 + 100 * i) + "\n\t\tattachtotag " + (p.on_part ? before : d.base) + " " + p.tag + "\n\t}\n";
        if (p.radius > 0) {
            parts += "\n\ttrigger roll\n\t{\n\t\tsetrotation " + turns_of(d.speed, p) + " 0 0\n\t}\n\n\ttrigger halt\n\t{\n\t\tstoprotation\n\t}\n";
            roll += "\t\ttrigger " + name + " roll\n";
            stop += "\t\ttrigger " + name + " halt\n";
        }
        parts += "}\n\n";
        before = name;
    }
    const std::string s = "$" + stands(d.base), n = "$" + near(d.base);
    std::string text = d.base + "\n{\n\tspawn\n\t{\n\t\taccum " + s + " set 1\n\t\tplaysound " + kind.idle + " looping volume 256\n\t\ttrigger self drive\n\t}\n"
        "\n\ttrigger near\n\t{\n\t\taccum $" + locked + " abort_if_equal 1\n\t\taccum " + n + " set 1\n\t\taccum " + s + " abort_if_equal 0\n\t\taccum " + s + " set 0\n\t\taccum " + n + " set 0\n\t\ttrigger self go\n\t}\n"
        "\n\ttrigger go\n\t{\n\t\tstopsound\n\t\tplaysound " + kind.move + " looping volume 256\n" + roll + "\t}\n";
    if (d.escorted) text += look_text(d.base);
    text += "\n\ttrigger halt\n\t{\n\t\taccum " + s + " set 1\n\t\tstopsound\n\t\tplaysound " + kind.idle + " looping volume 256\n" + stop + "\t}\n"
        "\n\ttrigger unlock\n\t{\n\t\taccum $" + locked + " set 0\n\t}\n"
        "\n\ttrigger drive\n\t{\n\t\twm_announce \"The " + d.name + " is on its way!\"\n\t}\n"
        // Nobody can start it again, because it does not stand still as far as the script knows.
        "\n\ttrigger arrived\n\t{\n\t\ttrigger self halt\n\t\taccum " + s + " set 0\n\t}\n}\n\n" +
        parts + d.base + "_area\n{\n\tspawn\n\t{\n\t\twait 200\n\t\tattachtotag " + d.base + " " + kind.area_tag + "\n\t}\n\n\tactivate\n\t{\n\t\ttrigger " + d.base + " near\n\t}\n}\n";
    const auto fresh = add_script_text(graph, text);
    static_cast<void>(set_vehicle_legs(graph, kind, d));
    return fresh;
}

std::optional<VehicleDrive> find_vehicle_drive(const Graph& graph, const std::string& base) {
    VehicleDrive out;
    out.base = base, out.name = base, out.escorted = false;
    if (!find_trigger(graph, base, "drive")) return std::nullopt;
    
    for (std::size_t part = 0;; ++part) {
        const NodeId event = find_trigger(graph, base, drive_event(part));
        if (!event) break;
        for (NodeId at = graph.next(event); at; at = graph.next(at)) {
            const GraphNode& n = *graph.find(at);
            if (n.kind == NodeKind::action && iequals(n.name, "trigger") && n.args.size() == 2 && iequals(n.args[0], "self") && iequals(n.args[1], "look")) out.escorted = true;
            if (!leg_of(n, base)) continue;
            if (++out.legs == 1) out.speed = std::clamp(std::atof(n.args[2].c_str()), slowest_vehicle, fastest_vehicle);
        }
    }
    return out;
}

} // namespace spline
