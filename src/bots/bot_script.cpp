#include "bots/bot_script.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <regex>

namespace spline {

namespace {

constexpr std::string_view begin_mark = "// >>> Radiation: written by the Bots panel. Changes between these two lines are lost.";
constexpr std::string_view end_mark = "// <<< Radiation";
constexpr std::string_view call = "SplineBots.OnMapLoad(); // Radiation";

std::string gm_text(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out + '"';
}

const char* team_of(int teams) { return teams == 2 ? "TEAM.AXIS" : "TEAM.ALLIES"; }

void write_switches(std::string& out, const std::vector<GoalSwitch>& list) {
    for (const GoalSwitch& s : list) {
        for (const int team : {2, 4}) {
            if (s.teams & team) out += "\t\tSetAvailableMapGoals( " + std::string(team_of(team)) + ", " + (s.on ? "true" : "false") + ", " + gm_text(s.goals) + " );\n";
        }
    }
}

std::string block_of(const BotPlan& plan) {
    std::string out(begin_mark);
    out += "\nglobal SplineBots =\n{\n";
    for (std::size_t i = 0; i < plan.reactions.size(); ++i) {
        const BotReaction& r = plan.reactions[i];
        out += "\t// " + gm_text(r.text) + "\n\tReaction" + std::to_string(i + 1) + " = function( trigger )\n\t{\n";
        write_switches(out, r.switches);
        out += "\t\tUtil.MapDebugPrint( " + gm_text(r.text) + " );\n\t},\n\n";
    }
    out += "\tOnMapLoad = function()\n\t{\n";
    for (std::size_t i = 0; i < plan.reactions.size(); ++i) out += "\t\tOnTrigger( " + gm_text(plan.reactions[i].text) + ", SplineBots.Reaction" + std::to_string(i + 1) + " );\n";
    write_switches(out, plan.start);
    bool any = false;
    for (std::size_t i = 0; i < plan.routes.size(); ++i) {
        const BotRoute& r = plan.routes[i];
        if (r.points.empty() || r.goal.empty()) continue;
        any = true;
        // One call for each route, because a table can hold a name only once.
        const auto key = [](const std::string& s) {
            const bool word = !s.empty() && !std::isdigit(static_cast<unsigned char>(s[0])) && std::all_of(s.begin(), s.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
            return word ? s : "[" + gm_text(s) + "]";
        };
        char weight[32];
        std::snprintf(weight, sizeof weight, "%g", std::clamp(r.weight, 0.01, 1000.0));
        out += "\t\tUtil.Routes( { " + key(r.goal) + " = { ";
        for (std::size_t p = 0; p < r.points.size(); ++p) out += key(r.points[p]) + " = { " + (p == 0 ? "Weight = " + std::string(weight) + ", " : "");
        for (std::size_t p = 0; p < r.points.size(); ++p) out += "}, ";
        out += "}, } );\n";
    }
    static_cast<void>(any);
    out += "\t},\n};\n";
    return out + std::string(end_mark);
}

std::size_t line_end(std::string_view text, std::size_t at) {
    const std::size_t end = text.find('\n', at);
    return end == std::string_view::npos ? text.size() : end;
}

// Where code is, and not a comment or a string.
std::vector<bool> code_mask(std::string_view text) {
    std::vector<bool> out(text.size(), true);
    const auto skip = [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < std::min(to, text.size()); ++i) out[i] = false;
        return std::min(to, text.size());
    };
    for (std::size_t i = 0; i < text.size();) {
        if (text.substr(i, 2) == "//") i = skip(i, line_end(text, i));
        else if (text.substr(i, 2) == "/*") {
            const std::size_t end = text.find("*/", i + 2);
            i = skip(i, end == std::string_view::npos ? text.size() : end + 2);
        } else if (text[i] == '"' || text[i] == '`' || text[i] == '\'') {
            std::size_t end = i + 1;
            while (end < text.size() && text[end] != text[i]) end += text[end] == '\\' && text[i] == '"' ? 2 : 1;
            i = skip(i, end + 1);
        } else ++i;
    }
    return out;
}

} // namespace

std::string update_bot_script(std::string_view old, const BotPlan& plan) {
    const bool crlf = old.find("\r\n") != std::string_view::npos;
    std::string text(old);
    // The marks from when the editor was called SplineEditor.
    if (text.find("// >>> SplineEditor: written by the Bots panel.") != std::string::npos) {
        for (const std::string mark : {"// >>> ", "// <<< ", "SplineBots.OnMapLoad(); // "}) {
            const std::string was = mark + "SplineEditor";
            for (std::size_t at = 0; (at = text.find(was, at)) != std::string::npos;) text.replace(at, was.size(), mark + "Radiation");
        }
    }
    std::string block = block_of(plan);
    std::string line = "\n";
    if (crlf) {
        line = "\r\n";
        std::string wide;
        for (const char c : block) wide += c == '\n' ? line : std::string(1, c);
        block = std::move(wide);
    }
    const std::size_t begin = text.find(begin_mark);
    const std::size_t end = begin == std::string::npos ? begin : text.find(end_mark, begin);
    if (end != std::string::npos) {
        text.replace(begin, end + end_mark.size() - begin, block);
    } else if (plan.empty() && !text.empty()) {
        return text; // nothing to add to a script that somebody wrote
    } else {
        text = block + line + line + text;
    }
    if (text.find(call) != std::string::npos) return text;
    // Our line goes first in OnMapLoad.
    const std::vector<bool> code = code_mask(text);
    static const std::regex function(R"(OnMapLoad\s*=\s*function\s*\(\s*\)\s*\{)");
    const std::size_t from = text.find(end_mark);
    for (auto it = std::sregex_iterator(text.begin() + static_cast<std::ptrdiff_t>(from), text.end(), function); it != std::sregex_iterator(); ++it) {
        const std::size_t at = from + static_cast<std::size_t>(it->position()) + static_cast<std::size_t>(it->length());
        const std::size_t start = from + static_cast<std::size_t>(it->position());
        // global OnMapLoad, not the one of some table
        const std::size_t before = text.find_last_not_of(" \t\r\n", start == 0 ? 0 : start - 1);
        if (!code[start] || before == std::string::npos || before < 5 || text.compare(before - 5, 6, "global") != 0) continue;
        text.insert(at, line + "\t" + std::string(call));
        return text;
    }
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    const bool had_map = std::regex_search(text, std::regex(R"(global\s+Map\s*=)"));
    if (!had_map) text += line + line + "global Map =" + line + "{" + line + "};";
    text += line + line + "global OnMapLoad = function()" + line + "{" + line + "\t" + std::string(call) + line + "};" + line;
    if (old.empty()) text += line + "global OnBotJoin = function( bot )" + line + "{" + line + "};" + line;
    return text;
}

std::vector<Announcement> announcements_of(const Script& script) {
    std::vector<Announcement> out;
    for (std::uint32_t b = 0; b < script.blocks.size(); ++b) {
        for (std::uint32_t h = 0; h < script.blocks[b].handlers.size(); ++h) {
            const auto& actions = script.blocks[b].handlers[h].actions;
            for (std::uint32_t a = 0; a < actions.size(); ++a) {
                std::string name = actions[a].name;
                for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const std::size_t arg = name == "wm_announce" ? 0 : name == "wm_teamannounce" || name == "wm_announce_icon" ? 1 : SIZE_MAX;
                if (arg < actions[a].args.size() && !actions[a].args[arg].empty()) out.push_back({actions[a].args[arg], 0, b, h, a});
            }
        }
    }
    return out;
}

std::vector<std::string> triggers_of(std::string_view text) {
    std::vector<std::string> out;
    const std::vector<bool> code = code_mask(text);
    for (std::size_t at = text.find("OnTrigger"); at != std::string_view::npos; at = text.find("OnTrigger", at)) {
        const std::size_t name = at;
        at += 9;
        if (!code[name]) continue;
        while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
        if (at >= text.size() || text[at] != '(') continue;
        ++at;
        while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
        if (at >= text.size() || text[at] != '"') continue;
        std::string s;
        for (++at; at < text.size() && text[at] != '"' && text[at] != '\n'; ++at) {
            if (text[at] == '\\' && at + 1 < text.size()) ++at;
            s += text[at];
        }
        if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(std::move(s));
    }
    return out;
}

namespace {
bool matches(const std::string& pattern, const std::string& name) {
    if (pattern.ends_with(".*")) return name.compare(0, pattern.size() - 2, pattern, 0, pattern.size() - 2) == 0;
    return pattern == name;
}
} // namespace

std::vector<PlanProblem> check_plan(const BotPlan& plan, std::string_view bot_script, const std::vector<Announcement>& said, const std::vector<std::string>& names) {
    std::vector<PlanProblem> out;
    const auto announced = [&](const std::string& text) { return std::any_of(said.begin(), said.end(), [&](const Announcement& a) { return a.text == text; }); };
    const auto goals = [&](const std::string& pattern, std::size_t reaction) {
        if (pattern.empty() || std::none_of(names.begin(), names.end(), [&](const std::string& n) { return matches(pattern, n); })) {
            out.push_back({Severity::warning, pattern.empty() ? "A goal for the bots has no name." : "There is no goal " + pattern + " for the bots.", "Choose another one. Names of goals come from the map and from the goal list.", reaction, {}, PlanFix::none});
        }
    };
    for (std::size_t i = 0; i < plan.reactions.size(); ++i) {
        const BotReaction& r = plan.reactions[i];
        if (!announced(r.text)) {
            const auto now = std::find_if(said.begin(), said.end(), [&](const Announcement& a) { return r.node != 0 && a.node == r.node; });
            if (now != said.end()) {
                out.push_back({Severity::error, "The announcement \"" + r.text + "\" has another text now, so bots do not notice it any more.", "The new text is \"" + now->text + "\". One click takes it over.", i, now->text, PlanFix::new_text});
            } else {
                out.push_back({Severity::warning, "Bots wait for \"" + r.text + "\", but the script never announces it.", "Choose another announcement, or remove the reaction.", i, {}, PlanFix::remove});
            }
        }
        for (const GoalSwitch& s : r.switches) goals(s.goals, i);
    }
    for (const GoalSwitch& s : plan.start) goals(s.goals, SIZE_MAX);
    for (const BotRoute& r : plan.routes) {
        goals(r.goal, SIZE_MAX);
        for (const std::string& p : r.points) goals(p, SIZE_MAX);
    }
    // The part that somebody wrote. The game itself sends some texts too, so only a note.
    static const std::regex by_game(R"(.*(_start|_stop|_Moving| dropped\.| Destroyed\.| Exploded\.| activated)$|^(Planted|Defused) at .*|^(Allies|Axis) (have (stolen|returned)|captured) .*|^(axis|allies)_.*|^Flag returned .*|^Round End\.$|^MISSION_.*)");
    for (const std::string& t : triggers_of(bot_script)) {
        const bool ours = std::any_of(plan.reactions.begin(), plan.reactions.end(), [&](const BotReaction& r) { return r.text == t; });
        if (ours || announced(t) || std::regex_match(t, by_game)) continue;
        out.push_back({Severity::info, "The bot script waits for \"" + t + "\", but the map script never announces it.", "Check the text in the .gm file, letter by letter.", SIZE_MAX, {}, PlanFix::none});
    }
    return out;
}

} // namespace spline
