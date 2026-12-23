// Takes the names of all script events and actions, and the words each action
// looks for, from the source code of both games.
//
//   spline_script_source <enemy-territory/src/game> <etlegacy/src/game> <script_source.json> [--check]
//
// With --check it writes nothing, and fails when the file no longer agrees with
// the source. A test compares the file with data/catalogue/script.json.
#include "core/crash.h"
#include "core/file_io.h"
#include "core/platform.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <regex>
#include <set>

using namespace spline;
using json = nlohmann::ordered_json;

namespace {

std::string without_comments(const std::string& in) {
    std::string out;
    bool quote = false;
    for (std::size_t i = 0; i < in.size();) {
        if (!quote && in.compare(i, 2, "/*") == 0) i = std::min(in.find("*/", i + 2), in.size() - 2) + 2;
        else if (!quote && in.compare(i, 2, "//") == 0) i = std::min(in.find('\n', i), in.size());
        else {
            if (in[i] == '"' && (i == 0 || (in[i - 1] != '\\' && in[i - 1] != '\''))) quote = !quote;
            if (in[i] == '\n') quote = false;
            out.push_back(in[i++]);
        }
    }
    return out;
}

// The text from the first "{" after `from` to its "}".
std::string body(const std::string& text, std::size_t from) {
    const std::size_t open = text.find('{', from);
    if (open == std::string::npos) return {};
    int depth = 0;
    bool quote = false;
    for (std::size_t i = open; i < text.size(); ++i) {
        if (text[i] == '"' && text[i - 1] != '\\') quote = !quote;
        if (quote) continue;
        if (text[i] == '{') ++depth;
        if (text[i] == '}' && --depth == 0) return text.substr(open, i - open);
    }
    return {};
}

json read_game(const std::filesystem::path& folder) {
    json out = {{"events", json::object()}, {"actions", json::object()}};
    const auto table = read_file(folder / "g_script.c", 16 << 20), code = read_file(folder / "g_script_actions.c", 16 << 20);
    if (!table || !code) return out;
    const std::string names = without_comments(*table), functions = without_comments(*code);
    const auto list = [&](const std::string& start) { return body(names, std::min(names.find(start), names.size())); };
    const std::string events = list("gScriptEvents[] ="), actions = list("gScriptActions[] =");
    const std::regex row(R"re(\{\s*"(\w+)"\s*,\s*(\w+))re"), word(R"re(Q_stricmp\s*\(\s*\w+\s*,\s*"([^"]+)"\s*\))re");
    std::map<std::string, std::string> sorted_events, sorted_actions;
    for (std::sregex_iterator it(events.begin(), events.end(), row), end; it != end; ++it) sorted_events[ascii_lower((*it)[1].str())] = (*it)[2];
    for (std::sregex_iterator it(actions.begin(), actions.end(), row), end; it != end; ++it) sorted_actions[ascii_lower((*it)[1].str())] = (*it)[2];
    for (const auto& [name, matcher] : sorted_events) out["events"][name] = matcher;
    for (const auto& [name, function] : sorted_actions) {
        std::set<std::string> words;
        const std::size_t at = functions.find("qboolean " + function + "(");
        const std::string code_of = at == std::string::npos ? std::string() : body(functions, at);
        for (std::sregex_iterator it(code_of.begin(), code_of.end(), word), end; it != end; ++it) words.insert(ascii_lower((*it)[1].str()));
        out["actions"][name] = {{"function", function}, {"words", words}};
        if (code_of.empty()) std::fprintf(stderr, "The code of %s was not found.\n", function.c_str());
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    report_crashes_to_stderr();
    if (argc != 4 && !(argc == 5 && std::string_view(argv[4]) == "--check")) {
        std::fprintf(stderr, "usage: spline_script_source <enemy-territory/src/game> <etlegacy/src/game> <script_source.json> [--check]\n");
        return 2;
    }
    json file = {{"about", "Made by tools/read_script_source.cpp from g_script.c and g_script_actions.c of both games (GPL-3.0-or-later). Do not edit by hand."}};
    file["et260b"] = read_game(path_from_utf8(argv[1]));
    file["etlegacy"] = read_game(path_from_utf8(argv[2]));
    for (const char* game : {"et260b", "etlegacy"}) {
        std::printf("%s: %zu events, %zu actions\n", game, file[game]["events"].size(), file[game]["actions"].size());
        if (file[game]["events"].empty() || file[game]["actions"].empty()) return 1;
    }
    const std::string text = file.dump(1) + "\n";
    const std::filesystem::path path = path_from_utf8(argv[3]);
    if (argc == 5) {
        const auto old = read_file(path, 16 << 20);
        if (old && *old == text) return 0;
        std::fprintf(stderr, "%s does not agree with the source of the games. Make it again, then fix script.json.\n", argv[3]);
        return 1;
    }
    const auto saved = save_file(path, text, {.backups = 0});
    if (!saved) std::fprintf(stderr, "%s\n", saved.error().text().c_str());
    return saved ? 0 : 1;
}
