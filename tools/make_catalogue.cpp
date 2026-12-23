// Makes data/catalogue/entities.json from the QUAKED comments in the source
// code of both games. Only classes that the game can really spawn get in: those
// in the spawn table of g_spawn.c and in the item list of bg_misc.c.
//
//   spline_catalogue <enemy-territory/src/game> <etlegacy/src/game> <entities.json>
#include "core/crash.h"
#include "core/file_io.h"
#include "core/platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <map>
#include <regex>
#include <set>
#include <sstream>

using json = nlohmann::ordered_json;
using namespace spline;
namespace fs = std::filesystem;

namespace {

struct Definition {
    std::string text, model;
    std::vector<double> color, box; // box is empty for brush entities
    bool brush = false;
    std::vector<std::string> flags;
    std::vector<std::pair<std::string, std::string>> keys;
    bool described = false;
};

std::string without_comments(const std::string& in) {
    std::string out;
    for (std::size_t i = 0; i < in.size();) {
        if (in.compare(i, 2, "/*") == 0) i = std::min(in.find("*/", i + 2), in.size() - 2) + 2;
        else if (in.compare(i, 2, "//") == 0) i = std::min(in.find('\n', i), in.size());
        else out.push_back(in[i++]);
    }
    return out;
}

std::string trim(std::string s, const char* what = " \t\r\n") {
    s.erase(0, s.find_first_not_of(what));
    s.erase(s.find_last_not_of(what) + 1);
    return s;
}

std::string squeeze(const std::string& s) { return trim(std::regex_replace(s, std::regex("[ \\t]+"), " ")); }

void read_definition(const std::string& comment, std::map<std::string, Definition>& out, const std::set<std::string>& known) {
    const std::size_t start = comment.find("QUAKED ");
    std::istringstream lines(comment.substr(start + 7));
    std::string line;
    std::getline(lines, line);
    line = trim(line);
    std::smatch m;
    // name (color) then "?" or a box, then the flags
    if (!std::regex_search(line, m, std::regex(R"(^(\w+)\s*\(([^)]*)\)\s*(.*)$)"))) return;
    const std::string name = m[1];
    if (!known.contains(name) && name != "worldspawn") return;
    Definition d;
    d.described = true;
    const auto numbers = [](const std::string& text, std::vector<double>& to) {
        std::istringstream in(text);
        for (double v = 0; in >> v;) to.push_back(v);
    };
    numbers(m[2], d.color);
    std::string rest = m[3];
    bool question = false;
    if (rest.starts_with("?")) {
        question = true;
        rest = trim(rest.substr(1));
    }
    std::smatch box;
    if (std::regex_search(rest, box, std::regex(R"(^\(([^)]*)\)\s*\(([^)]*)\)\s*(.*)$)"))) {
        numbers(box[1], d.box);
        numbers(box[2], d.box);
        rest = box[3];
        question = false;
    }
    d.brush = question;
    if (d.box.size() != 6) d.box.clear();
    std::istringstream flags(rest);
    for (std::string flag; flags >> flag && d.flags.size() < 16;) {
        // A question mark after a box is no flag: STARTACTIVE of the spawn points is 2 in g_team.c.
        if (flag != "?") d.flags.push_back(flag == "x" || flag == "-" ? "" : flag);
    }
    while (!d.flags.empty() && d.flags.back().empty()) d.flags.pop_back();

    std::string* target = &d.text;
    bool list = false;
    while (std::getline(lines, line)) {
        line = trim(line);
        if (line.starts_with("*")) line = trim(line.substr(1));
        if (line.starts_with("@")) break;
        if (std::regex_search(line, m, std::regex(R"re(^model\s*=\s*"([^"]+)")re", std::regex::icase))) {
            d.model = m[1];
            std::replace(d.model.begin(), d.model.end(), '\\', '/');
            continue;
        }
        if (line.starts_with("---") || line.empty()) {
            list = false;
            if (line.empty() && target == &d.text && !d.text.empty()) d.text += "\n";
            else if (!line.empty()) target = &d.text;
            continue;
        }
        if (!list && std::regex_search(line, m, std::regex(R"re(^"(\w+)"\s*(?:[-=:]+(?:\s+|$))?(.*)$)re"))) {
            const std::string key = m[1];
            const auto old = std::find_if(d.keys.begin(), d.keys.end(), [&](const auto& k) { return k.first == key; });
            if (old != d.keys.end()) {
                target = &old->second;
            } else {
                d.keys.push_back({key, squeeze(m[2])});
                target = &d.keys.back().second;
            }
        } else {
            *target += (target->empty() || target->ends_with("\n") ? "" : target == &d.text ? "\n" : " ") + squeeze(line);
        }
        list = (line.ends_with(":") && ascii_lower(line).find("key") == std::string::npos) || (list && line.starts_with("\""));
    }
    d.text = trim(d.text);
    if (const auto it = out.find(name); it == out.end() || !it->second.described) out[name] = d;
}

std::map<std::string, Definition> read_game(const fs::path& folder) {
    std::map<std::string, Definition> out;
    std::set<std::string> known;
    const auto table = read_file(folder / "g_spawn.c", 16 << 20), items = read_file(folder / "bg_misc.c", 16 << 20);
    if (!table || !items) return out;
    const std::string clean = without_comments(*table), clean_items = without_comments(*items);
    const std::regex row(R"re(\{\s*"(\w+)"\s*,\s*SP_\w+\s*\})re"), item(R"re("((?:item|weapon|ammo|team|holdable|key)_\w+)")re");
    for (std::sregex_iterator it(clean.begin(), clean.end(), row), end; it != end; ++it) known.insert((*it)[1]);
    const std::size_t list = clean_items.find("bg_itemlist[]");
    if (list != std::string::npos) {
        const std::string part = clean_items.substr(list, clean_items.find("bg_numItems", list) - list);
        for (std::sregex_iterator it(part.begin(), part.end(), item), end; it != end; ++it) known.insert((*it)[1]);
    }
    for (const std::string& name : known) out[name];
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(folder)) {
        if (entry.path().extension() == ".c") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        const auto text = read_file(file, 16 << 20);
        if (!text) continue;
        for (std::size_t at = text->find("/*"); at != std::string::npos; at = text->find("/*", at + 2)) {
            const std::size_t end = std::min(text->find("*/", at + 2), text->size());
            const std::string comment = text->substr(at, end - at);
            if (comment.find("QUAKED ") != std::string::npos) read_definition(comment, out, known);
            at = end - 2;
            if (end == text->size()) break;
        }
    }
    return out;
}

json write(const Definition& d) {
    json out = json::object();
    if (!d.text.empty()) out["text"] = d.text;
    if (!d.color.empty()) out["color"] = d.color;
    if (d.brush) out["brush"] = true;
    if (!d.box.empty()) out["box"] = d.box;
    if (!d.model.empty()) out["model"] = d.model;
    if (!d.flags.empty()) out["flags"] = d.flags;
    json keys = json::array();
    for (const auto& [name, text] : d.keys) keys.push_back(json::array({name, text}));
    if (!keys.empty()) out["keys"] = keys;
    return out;
}

} // namespace

int main(int argc, char** argv) {
    report_crashes_to_stderr();
    if (argc != 4) {
        std::fprintf(stderr, "usage: spline_catalogue <enemy-territory/src/game> <etlegacy/src/game> <entities.json>\n");
        return 2;
    }
    auto original = read_game(path_from_utf8(argv[1])), legacy = read_game(path_from_utf8(argv[2]));
    if (original.empty() || legacy.empty()) {
        std::fprintf(stderr, "g_spawn.c and bg_misc.c were not found in both folders.\n");
        return 1;
    }
    std::set<std::string> names;
    for (const auto* game : {&original, &legacy}) {
        for (const auto& [name, d] : *game) names.insert(name);
    }
    json entities = json::object();
    std::size_t differ = 0, bare = 0;
    for (const std::string& name : names) {
        const bool in_original = original.contains(name), in_legacy = legacy.contains(name);
        const Definition none;
        const Definition &a = in_original ? original[name] : none, &b = in_legacy ? legacy[name] : none;
        const Definition& best = b.described ? b : a;
        json entry = write(best);
        entry["profiles"] = in_original && in_legacy ? json{"et260b", "etlegacy"} : in_original ? json{"et260b"} : json{"etlegacy"};
        // The same flag bits must mean the same in both, or the difference is kept.
        if (a.described && b.described && a.flags != b.flags) entry["flags_et260b"] = a.flags, ++differ;
        bare += !best.described;
        entities[name] = entry;
    }
    const json file{{"about", "Made by tools/make_catalogue.cpp from the QUAKED comments in the source of both games (GPL-3.0-or-later). Do not edit by hand."}, {"entities", entities}};
    const auto saved = save_file(path_from_utf8(argv[3]), file.dump(1, ' ', false, json::error_handler_t::replace) + "\n", {.backups = 0});
    if (!saved) {
        std::fprintf(stderr, "%s\n", saved.error().text().c_str());
        return 1;
    }
    std::printf("%zu classes, %zu without a description, %zu with other flags in 2.60b\n", names.size(), bare, differ);
    return 0;
}
