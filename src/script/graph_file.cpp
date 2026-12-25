// The file beside a script, <map>.script.graph. The game never reads it.
#include "script/graph.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>

using json = nlohmann::json;

namespace spline {

namespace {

constexpr std::pair<const char*, NodeKind> kinds[] = {{"event", NodeKind::event}, {"action", NodeKind::action}, {"flow", NodeKind::flow}, {"call", NodeKind::call},
    {"entry", NodeKind::entry}, {"reroute", NodeKind::reroute}, {"comment", NodeKind::comment}, {"frame", NodeKind::frame}};

float place(const json& node, const char* key) {
    const double v = node.value(key, 0.0);
    return std::isfinite(v) ? static_cast<float>(std::clamp(v, -1e6, 1e6)) : 0.0f;
}

// Old scripts are often in Latin-1, which JSON cannot hold. Then every byte
// above 127 is written as the character with that number, and turned back when
// it is read, so nothing is lost.
bool is_utf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const int more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : -1;
        if (more < 0 || i + static_cast<std::size_t>(more) >= s.size() + (more == 0 ? 1u : 0u)) return false;
        for (int k = 1; k <= more; ++k) {
            if ((static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]) & 0xc0) != 0x80) return false;
        }
        if (more == 2 && ((c == 0xe0 && static_cast<unsigned char>(s[i + 1]) < 0xa0) || (c == 0xed && static_cast<unsigned char>(s[i + 1]) >= 0xa0))) return false;
        if (more == 3 && ((c == 0xf0 && static_cast<unsigned char>(s[i + 1]) < 0x90) || (c == 0xf4 && static_cast<unsigned char>(s[i + 1]) >= 0x90))) return false;
        i += static_cast<std::size_t>(more) + 1;
    }
    return true;
}

template <class F>
void each_text(json& value, const F& f) {
    if (value.is_string()) f(value.get_ref<std::string&>());
    else if (value.is_structured()) {
        for (json& inner : value) each_text(inner, f);
    }
}

void to_utf8(std::string& s) {
    std::string out;
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x80) out += c;
        else out += static_cast<char>(0xc0 | u >> 6), out += static_cast<char>(0x80 | (u & 0x3f));
    }
    s = std::move(out);
}

void from_utf8(std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto u = static_cast<unsigned char>(s[i]);
        if ((u & 0xfc) == 0xc0 && i + 1 < s.size()) out += static_cast<char>((u & 3) << 6 | (static_cast<unsigned char>(s[++i]) & 0x3f));
        else out += s[i];
    }
    s = std::move(out);
}

} // namespace

std::string write_graph_file(const Graph& graph, std::string_view script_text) {
    json nodes = json::array(), wires = json::array(), variables = json::array(), functions = json::array(), blocks = json::array();
    for (const Graph::NodePtr& p : graph.nodes) {
        const GraphNode& n = *p;
        json node = {{"id", n.id}, {"kind", to_string(n.kind)}, {"x", std::round(n.x)}, {"y", std::round(n.y)}};
        const auto text = [&](const char* key, const std::string& value) {
            if (!value.empty()) node[key] = value;
        };
        text("name", n.name);
        text("block", n.block);
        if (n.copy > 0) node["copy"] = n.copy;
        text("function", n.function);
        text("text", n.text);
        text("side_comment", n.side_comment);
        text("lead", n.lead);
        if (!n.args.empty()) node["args"] = n.args;
        if (!n.comments.empty()) node["comments"] = n.comments;
        if (!n.end_comments.empty()) node["end_comments"] = n.end_comments;
        if (n.origin) node["raw"] = n.origin->raw;
        if (n.w > 0) node["w"] = std::round(n.w), node["h"] = std::round(n.h);
        if (n.group) node["group"] = n.group;
        text("color", n.color);
        if (n.closed) node["closed"] = true;
        nodes.push_back(std::move(node));
    }
    for (const GraphWire& w : graph.wires) wires.push_back(json::array({w.from, w.pin, w.to, w.to_pin}));
    for (const GraphVariable& v : graph.variables) variables.push_back({{"name", v.name}, {"owner", v.owner}, {"start", v.start}, {"note", v.note}});
    for (const GraphFunction& f : graph.functions) functions.push_back({{"name", f.name}, {"note", f.note}, {"params", f.params}});
    for (const GraphBlock& b : graph.blocks) blocks.push_back({{"name", b.name}, {"lead", b.lead}, {"head", b.head}, {"tail", b.tail}, {"close", b.close}});
    json file = {{"about", "Places and names for the script graph of SplineEditor. The game does not need this file."}, {"version", 1}, {"nodes", nodes}, {"wires", wires},
        {"variables", variables}, {"functions", functions}, {"blocks", blocks}, {"tail", graph.tail}, {"newline", graph.newline}, {"broken", graph.broken}, {"groups", true}, {"script", script_text}};
    bool plain = true;
    each_text(file, [&](std::string& s) { plain &= is_utf8(s); });
    if (!plain) {
        each_text(file, to_utf8);
        file["latin1"] = true;
    }
    return file.dump() + "\n";
}

Result<GraphFile> read_graph_file(std::string_view text) {
    const Error damaged{ErrorCode::corrupt, "the file with the graph is damaged.", {}, "The script itself is still there. Its graph is made again from it."};
    json in = json::parse(text, nullptr, false);
    if (!in.is_object()) return damaged;
    if (in.contains("latin1")) each_text(in, from_utf8);
    GraphFile out;
    Graph& graph = out.graph;
    try {
        if (in.at("version").get<int>() != 1) return Error{ErrorCode::unsupported, "the file with the graph comes from a newer version.", {}, "Update SplineEditor."};
        std::map<NodeId, const GraphNode*> known;
        for (const json& n : in.at("nodes")) {
            GraphNode node;
            node.id = n.at("id").get<NodeId>();
            if (node.id == 0 || node.id > 0x7fffffff || known.contains(node.id)) return damaged;
            const std::string kind = n.at("kind");
            const auto it = std::find_if(std::begin(kinds), std::end(kinds), [&](const auto& k) { return kind == k.first; });
            if (it == std::end(kinds)) return damaged;
            node.kind = it->second;
            node.name = n.value("name", "");
            node.block = n.value("block", "");
            node.copy = std::clamp(n.value("copy", 0), 0, 10000);
            node.function = n.value("function", "");
            node.text = n.value("text", "");
            node.side_comment = n.value("side_comment", "");
            node.lead = n.value("lead", "");
            node.args = n.value("args", std::vector<std::string>());
            node.comments = n.value("comments", std::vector<std::string>());
            node.end_comments = n.value("end_comments", std::vector<std::string>());
            node.x = place(n, "x"), node.y = place(n, "y"), node.w = place(n, "w"), node.h = place(n, "h");
            node.group = n.value("group", NodeId{0});
            node.color = n.value("color", "");
            if (!is_color(node.color)) node.color.clear();
            node.closed = node.kind == NodeKind::frame && n.value("closed", false);
            if (n.contains("raw")) {
                ParsedScript parsed = parse_script("x {\n" + n["raw"].get<std::string>() + "\n}");
                if (parsed.script.blocks.size() == 1 && parsed.script.blocks[0].handlers.size() == 1 && !parsed.script.broken) node.origin = std::make_shared<const ScriptHandler>(std::move(parsed.script.blocks[0].handlers[0]));
            }
            const NodeId id = graph.add(std::move(node));
            known[id] = graph.nodes.back().get();
        }
        if (!in.value("groups", false)) group_by_place(graph);
        fit_groups(graph); // also leaves out groups that do not exist
        known.clear();
        for (const Graph::NodePtr& n : graph.nodes) known[n->id] = n.get();
        for (const json& w : in.at("wires")) {
            const GraphWire wire{w.at(0).get<NodeId>(), w.at(2).get<NodeId>(), w.at(1).get<std::uint8_t>(), w.at(3).get<std::uint8_t>()};
            const auto from = known.find(wire.from), to = known.find(wire.to);
            if (from == known.end() || to == known.end() || from == to || wire.pin >= output_count(*from->second) || wire.to_pin >= input_count(*to->second) || from->second->function != to->second->function) continue;
            graph.wires.push_back(wire);
        }
        for (const json& v : in.at("variables")) graph.variables.push_back({v.at("name"), v.value("owner", ""), v.value("start", 0), v.value("note", "")});
        for (const json& f : in.at("functions")) graph.functions.push_back({f.at("name"), f.value("note", ""), f.value("params", std::vector<std::string>())});
        for (const json& b : in.at("blocks")) graph.blocks.push_back({b.at("name"), b.value("lead", ""), b.value("head", ""), b.value("tail", ""), b.value("close", "}")});
        graph.tail = in.value("tail", "");
        graph.newline = in.value("newline", "\n") == "\r\n" ? "\r\n" : "\n";
        graph.broken = in.value("broken", false);
        out.script = in.at("script").get<std::string>();
    } catch (const json::exception&) {
        return damaged;
    }
    return out;
}

} // namespace spline
