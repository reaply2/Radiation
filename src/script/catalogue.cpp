#include "script/catalogue.h"

#include "core/file_io.h"
#include "core/platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <utility>

using json = nlohmann::json;

namespace spline {

namespace {

constexpr std::pair<const char*, ArgType> types[] = {
    {"word", ArgType::word}, {"int", ArgType::integer}, {"number", ArgType::number}, {"ms", ArgType::milliseconds}, {"bool", ArgType::boolean}, {"bit", ArgType::bit},
    {"text", ArgType::text}, {"message", ArgType::message}, {"rest", ArgType::rest}, {"one", ArgType::choice}, {"ignored", ArgType::ignored}, {"team", ArgType::team},
    {"objective", ArgType::objective}, {"entity", ArgType::entity}, {"marker", ArgType::marker}, {"scriptname", ArgType::scriptname}, {"trigger", ArgType::trigger},
    {"spline", ArgType::spline}, {"spawnarea", ArgType::spawnarea}, {"speaker", ArgType::speaker}, {"sound", ArgType::sound}, {"model", ArgType::model},
    {"shader", ArgType::shader}, {"goal", ArgType::goal}, {"accum", ArgType::accum}, {"globalaccum", ArgType::globalaccum}, {"cvar", ArgType::cvar}, {"variable", ArgType::variable},
};

struct Bad {
    std::string what;
};

ScriptArg read_arg(const json& in) {
    ScriptArg out;
    out.name = in.at(0).get<std::string>();
    if (out.name.ends_with("?")) out.name.pop_back(), out.optional = true;
    std::string type = in.at(1).get<std::string>();
    if (type == "word") {
        for (std::size_t i = 2; i < in.size(); ++i) out.words.push_back(in[i].get<std::string>());
        out.type = ArgType::word;
        out.preset = out.words.at(0);
        return out;
    }
    if (const std::size_t colon = type.find(':'); colon != std::string::npos) {
        bool labeled = false;
        for (std::size_t at = colon + 1; at <= type.size();) {
            const std::size_t end = std::min(type.find('|', at), type.size());
            std::string word = type.substr(at, end - at), shown = word;
            if (const std::size_t equal = word.find('='); equal != std::string::npos) shown = word.substr(equal + 1), word.resize(equal), labeled = true;
            out.words.push_back(std::move(word));
            out.labels.push_back(std::move(shown));
            at = end + 1;
        }
        if (!labeled) out.labels.clear();
        type.resize(colon);
    }
    const auto it = std::find_if(std::begin(types), std::end(types), [&](const auto& t) { return type == t.first; });
    if (it == std::end(types)) throw Bad{"unknown type '" + type + "'"};
    out.type = it->second;
    out.text = in.at(2).get<std::string>();
    if (in.size() > 3) out.preset = in[3].get<std::string>();
    if (in.size() > 4) {
        std::string range = in[4].get<std::string>();
        out.above = range.starts_with(">");
        if (out.above) range.erase(0, 1);
        const std::size_t dots = range.find("..");
        if (dots == std::string::npos) throw Bad{"bad range '" + range + "'"};
        std::string high = range.substr(dots + 2);
        out.below = high.starts_with("<");
        if (out.below) high.erase(0, 1);
        const std::string low = range.substr(0, dots);
        for (const auto& [text, value] : {std::pair(&low, &out.least), std::pair(static_cast<const std::string*>(&high), &out.most)}) {
            if (!text->empty() && std::from_chars(text->data(), text->data() + text->size(), *value).ec != std::errc()) throw Bad{"bad range"};
        }
    }
    return out;
}

std::vector<ScriptArg> read_list(const json& in) {
    std::vector<ScriptArg> out;
    for (const json& arg : in) out.push_back(read_arg(arg));
    return out;
}

} // namespace

const char* to_string(ArgType type) {
    for (const auto& [name, t] : types) {
        if (t == type) return name;
    }
    return "";
}

int ScriptForm::fit(std::span<const std::string> given) const {
    int words = 0;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i].type != ArgType::word) continue;
        if (i >= given.size() || std::none_of(args[i].words.begin(), args[i].words.end(), [&](const std::string& w) { return iequals(w, given[i]); })) return -1;
        ++words;
    }
    return words;
}

std::size_t ActionInfo::form_of(std::span<const std::string> args) const {
    std::size_t best = 0;
    int score = -1;
    for (std::size_t i = 0; i < forms.size(); ++i) {
        if (const int fit = forms[i].fit(args); fit > score) best = i, score = fit;
    }
    return best;
}

const ScriptOption* ActionInfo::option(std::string_view word) const {
    for (const ScriptOption& o : options) {
        if (iequals(o.word, word)) return &o;
    }
    return nullptr;
}

const ActionInfo* ScriptCatalogue::action(std::string_view name) const {
    const auto it = actions_.find(ascii_lower(name));
    return it == actions_.end() ? nullptr : &it->second;
}

const EventInfo* ScriptCatalogue::event(std::string_view name) const {
    const auto it = events_.find(ascii_lower(name));
    return it == events_.end() ? nullptr : &it->second;
}

bool ScriptCatalogue::is(ClassTrait trait, std::string_view classname) const { return traits_[static_cast<std::size_t>(trait)].contains(ascii_lower(classname)); }

ReadArgs ScriptCatalogue::read_args(const ActionInfo& info, std::span<const std::string> args) {
    ReadArgs out;
    out.form = info.form_of(args);
    const ScriptForm& form = info.forms[out.form];
    if (info.keys) return out;
    std::size_t at = 0;
    for (const ScriptArg& arg : form.args) {
        if (at >= args.size()) {
            if (!arg.optional && !out.missing) out.missing = &arg;
            break;
        }
        if (arg.type == ArgType::rest || (info.whole && &arg == &form.args.back())) {
            for (; at < args.size(); ++at) out.parts.push_back({&arg, nullptr, at});
            break;
        }
        out.parts.push_back({&arg, nullptr, at++});
    }
    while (at < args.size()) {
        const ScriptOption* option = info.option(args[at]);
        out.parts.push_back({nullptr, option, at++});
        if (!option) continue;
        for (const ScriptArg& arg : option->args) {
            if (at >= args.size()) {
                if (!out.missing) out.missing = &arg;
                break;
            }
            out.parts.push_back({&arg, option, at++});
        }
    }
    return out;
}

Result<ScriptCatalogue> ScriptCatalogue::parse(std::string_view catalogue, std::string_view source) {
    const auto damaged = [](std::string why) { return Error{ErrorCode::corrupt, "the list of script events and actions is damaged: " + why + ".", "data/catalogue/script.json", "Install SplineEditor again."}; };
    const json in = json::parse(catalogue, nullptr, false), games = json::parse(source, nullptr, false);
    if (!in.is_object() || !games.is_object()) return damaged("it is not JSON");
    ScriptCatalogue out;
    std::string at;
    try {
        for (const json& group : in.at("groups")) out.groups_.push_back(group.get<std::string>());
        for (const json& t : in.at("game_triggers")) out.triggers_.push_back({t.at(0), t.at(1), t.at(2)});
        at = "classes";
        for (const auto& [trait, name] : {std::pair(ClassTrait::gone, "gone"), std::pair(ClassTrait::no_use, "no_use"), std::pair(ClassTrait::needs_player, "needs_player"), std::pair(ClassTrait::passes_on, "passes_on")}) {
            for (const json& c : in.at("classes").at(name)) out.traits_[static_cast<std::size_t>(trait)].insert(c.get<std::string>());
        }
        out.fields_ = in.at("fields").get<std::vector<std::string>>();
        for (const auto& [name, e] : in.at("events").items()) {
            at = name;
            EventInfo event;
            event.name = name;
            event.title = e.at("title");
            event.text = e.at("text");
            event.example = e.at("example");
            event.never = e.value("never", false);
            if (e.contains("only")) event.only = e["only"].get<std::vector<std::string>>();
            if (e.contains("param")) event.has_param = true, event.param = read_arg(e["param"]);
            event.original = games.at("et260b").at("events").contains(name);
            event.legacy = games.at("etlegacy").at("events").contains(name);
            out.events_[name] = std::move(event);
        }
        for (const auto& [name, a] : in.at("actions").items()) {
            at = name;
            ActionInfo action;
            action.name = name;
            action.group = a.at("group");
            action.text = a.at("text");
            action.example = a.at("example");
            action.keys = a.value("keys", false);
            action.whole = a.value("whole", false);
            action.moves = a.value("moves", false);
            action.ordered = a.value("ordered", false);
            action.one_option = a.value("one_option", false);
            action.original = games.at("et260b").at("actions").contains(name);
            action.legacy = games.at("etlegacy").at("actions").contains(name);
            const std::vector<ScriptArg> first = a.contains("args") ? read_list(a["args"]) : std::vector<ScriptArg>();
            const auto add = [&](const json& form, std::string title) {
                ScriptForm f;
                f.title = std::move(title);
                f.args = first;
                if (form.contains("args") && &form != &a) {
                    for (ScriptArg& arg : read_list(form["args"])) f.args.push_back(std::move(arg));
                }
                f.stops = form.value("stops", false);
                f.waits = form.value("waits", a.value("waits", ""));
                action.forms.push_back(std::move(f));
            };
            if (a.contains("title")) add(a, a["title"]);
            if (a.contains("counter")) {
                for (const json& form : in.at("counter_forms")) {
                    std::string title = form.at("title");
                    title.replace(title.find("{}"), 2, a["counter"].get<std::string>());
                    add(form, title);
                }
            }
            if (a.contains("forms")) {
                for (const json& form : a["forms"]) add(form, form.at("title"));
            }
            if (action.forms.empty()) throw Bad{"it has no title"};
            if (a.contains("options")) {
                for (const json& o : a["options"]) action.options.push_back({o.at(0), o.at(1), read_list(o.at(2))});
            }
            if (std::find(out.groups_.begin(), out.groups_.end(), action.group) == out.groups_.end()) throw Bad{"unknown group"};
            out.actions_[name] = std::move(action);
        }
    } catch (const json::exception& e) {
        return damaged(at + ": " + e.what());
    } catch (const Bad& bad) {
        return damaged(at + ": " + bad.what);
    }
    return out;
}

Result<ScriptCatalogue> ScriptCatalogue::load(const std::filesystem::path& folder) {
    const auto text = read_file(folder / "script.json", 4 << 20);
    if (!text) return text.error();
    const auto source = read_file(folder / "script_source.json", 4 << 20);
    if (!source) return source.error();
    return parse(*text, *source);
}

} // namespace spline
