#include "script/check.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <map>
#include <tuple>

namespace spline {

namespace {

bool by_name(const MapNames::Named& a, const MapNames::Named& b) { return a.name < b.name; }

// atoi and atof of the game stop at the first strange character and never complain.
bool is_number(std::string_view s, bool whole) {
    if (!s.empty() && (s[0] == '-' || s[0] == '+')) s.remove_prefix(1);
    if (s.empty()) return false;
    double value = 0;
    int integer = 0;
    const auto [end, error] = whole ? std::from_chars(s.data(), s.data() + s.size(), integer) : std::from_chars(s.data(), s.data() + s.size(), value);
    return error == std::errc() && end == s.data() + s.size();
}

int to_int(const std::string& s) {
    int value = 0;
    const char* begin = s.c_str();
    if (*begin == '+') ++begin;
    std::from_chars(begin, s.c_str() + s.size(), value);
    return value;
}

} // namespace

MapNames MapNames::from(const MapContent& map) {
    MapNames out;
    for (const Entity& entity : map.entities) {
        const std::string classname = ascii_lower(entity.classname());
        const std::string *target = entity.find("targetname"), *script = entity.find("scriptname"), *place = entity.find("origin");
        Vec3 origin;
        const bool placed = place && std::sscanf(place->c_str(), "%lf %lf %lf", &origin.x, &origin.y, &origin.z) == 3;
        if (target && !target->empty()) {
            if (classname == "info_train_spline_main") out.splines.push_back({ascii_lower(*target), classname, entity.id});
            out.targetnames.push_back({ascii_lower(*target), classname, entity.id});
            if (placed) out.places.emplace_back(ascii_lower(*target), origin);
        }
        if (script && !script->empty()) {
            out.scriptnames.push_back({ascii_lower(*script), classname, entity.id});
            if (placed) out.places.emplace_back(ascii_lower(*script), origin);
        }
        if (classname == "team_wolf_objective") {
            if (const std::string* name = entity.find("description")) out.spawn_areas.push_back({ascii_lower(*name), classname, entity.id});
        }
        if (classname == "trigger_objective_info") {
            if (const std::string* name = entity.find("target")) out.objectives.push_back({ascii_lower(*name), classname, entity.id});
        }
        if (classname == "target_script_trigger") {
            // Use_Target_Scripttrigger in g_target.c: sends `target` to the first entity named in ainame, or to itself.
            const std::string* name = entity.find("target");
            const std::string* who = entity.find("ainame") ? entity.find("ainame") : script;
            if (name && who) out.triggers.push_back({ascii_lower(*name), ascii_lower(*who), entity.id});
        }
    }
    for (auto* list : {&out.targetnames, &out.scriptnames, &out.splines, &out.spawn_areas, &out.objectives, &out.triggers}) std::stable_sort(list->begin(), list->end(), by_name);
    return out;
}

bool MapNames::has(const std::vector<Named>& list, std::string_view name) { return std::binary_search(list.begin(), list.end(), Named{ascii_lower(name), {}, 0}, by_name); }

bool can_wait(const ActionInfo& info, const ScriptAction& action) {
    const std::string& waits = info.forms[info.form_of(action.args)].waits;
    const auto has = [&](std::string_view word) { return std::any_of(action.args.begin(), action.args.end(), [&](const std::string& a) { return iequals(a, word); }); };
    if (waits == "option") return has("wait");
    if (waits == "anim") return !has("forever");
    return waits == "always" || waits == "frame";
}

namespace {

// How many letters are different, or `most` + 1.
int distance(std::string_view a, std::string_view b, int most) {
    if (std::max(a.size(), b.size()) > 64 || (a.size() > b.size() ? a.size() - b.size() : b.size() - a.size()) > static_cast<std::size_t>(most)) return most + 1;
    std::vector<int> above(b.size() + 1), row(b.size() + 1), before;
    for (std::size_t i = 0; i <= b.size(); ++i) row[i] = static_cast<int>(i);
    for (std::size_t i = 1; i <= a.size(); ++i) {
        before = std::move(above);
        above = std::move(row);
        row.assign(b.size() + 1, static_cast<int>(i));
        for (std::size_t k = 1; k <= b.size(); ++k) {
            row[k] = std::min({above[k] + 1, row[k - 1] + 1, above[k - 1] + (a[i - 1] == b[k - 1] ? 0 : 1)});
            // Two letters that changed places are one mistake.
            if (i > 1 && k > 1 && a[i - 1] == b[k - 2] && a[i - 2] == b[k - 1]) row[k] = std::min(row[k], before[k - 2] + 1);
        }
    }
    return row[b.size()];
}

class Checker {
public:
    Checker(const Script& script, const ScriptCheck& with) : script_(script), with_(with), cat_(*with.catalogue) {}

    std::vector<ScriptProblem> run() {
        for (const ScriptBlock& block : script_.blocks) {
            for (const ScriptHandler& h : block.handlers) {
                if (iequals(h.event, "trigger")) heard_[ascii_lower(block.name)].insert(ascii_lower(h.param()));
            }
        }
        find_rounds();
        std::set<std::string> blocks;
        for (std::uint32_t b = 0; b < script_.blocks.size(); ++b) {
            place_ = {b, UINT32_MAX, -1};
            line_ = script_.blocks[b].line;
            const ScriptBlock& block = script_.blocks[b];
            const std::string name = ascii_lower(block.name);
            if (!blocks.insert(name).second) add(Severity::warning, "There is another block '" + block.name + "' above. The game reads only the first one.", "Move these events into the first block.");
            used_ = !with_.map || MapNames::has(with_.map->scriptnames, name) || name == "player";
            if (!used_) {
                add(Severity::warning, "Nothing in the map has the script name '" + block.name + "', so none of this runs.", name == "game_manager" ? "Add a script_multiplayer entity with this script name." : "Give an entity the key scriptname with this value.");
            }
            check_block(block);
        }
        return std::move(out_);
    }

private:
    void add(Severity severity, std::string message, std::string hint = {}, ScriptFix fix = {}) { out_.push_back({severity, std::move(message), std::move(hint), line_, place_, std::move(fix)}); }

    using Kind = ScriptFix::Kind;
    // The name that was most likely meant, or no fix.
    template <class Names> static ScriptFix closest(const std::string& wrong, const Names& names, Kind kind = Kind::value) {
        const std::string word = ascii_lower(wrong);
        const int most = word.size() < 4 ? 1 : word.size() < 8 ? 2 : 3;
        int best = most + 1;
        ScriptFix fix;
        for (const std::string& name : names) {
            const int d = distance(word, ascii_lower(name), most);
            if (d < best) best = d, fix = {kind, wrong, name, {}};
        }
        return fix;
    }
    static std::vector<std::string> plain(const std::vector<MapNames::Named>& list) {
        std::vector<std::string> out;
        for (const MapNames::Named& n : list) out.push_back(n.name);
        return out;
    }
    template <class Map> static std::vector<std::string> keys_of(const Map& map) {
        std::vector<std::string> out;
        for (const auto& [name, value] : map) out.push_back(name);
        return out;
    }

    void check_block(const ScriptBlock& block) {
        if (block.handlers.size() > ScriptLimits::handlers) add(Severity::error, "'" + block.name + "' has " + std::to_string(block.handlers.size()) + " events. The game allows 196.");
        std::map<std::string, std::vector<std::pair<std::string, std::uint32_t>>> seen; // event -> parameters
        for (std::uint32_t h = 0; h < block.handlers.size(); ++h) {
            const ScriptHandler& handler = block.handlers[h];
            place_ = {place_.block, h, -1};
            line_ = handler.line;
            const EventInfo* info = cat_.event(handler.event);
            const std::string param = ascii_lower(handler.param());
            if (!info) {
                add(Severity::error, "The game has no event '" + handler.event + "', and stops loading the map.", "Remove it, or correct its name.", closest(handler.event, keys_of(cat_.events()), Kind::name));
            } else {
                if (!info->in(with_.game)) add(Severity::error, "This game has no event '" + handler.event + "'. Only the other one does.", "Remove it, or choose the other game.");
                if (info->never) add(Severity::warning, "The game never sends '" + handler.event + "', so this never runs.", handler.event == "playerstart" ? "Use 'When a player spawns' of the group Events, which works in both games." : "", iequals(handler.event, "playerstart") ? ScriptFix{Kind::name, handler.event, "player_spawned", {}} : ScriptFix{});
                if (iequals(handler.event, "trigger") && param.empty()) add(Severity::warning, "This runs for every trigger name, because it has none of its own.", "Give it the name it should listen for.");
                if (iequals(handler.event, "pain") && !param.empty() && !is_number(handler.params[0], true)) add(Severity::error, "'" + handler.params[0] + "' is not a health value.");
                if (info->has_param && info->param.type == ArgType::choice && !param.empty() &&
                    std::find(info->param.words.begin(), info->param.words.end(), param) == info->param.words.end())
                    add(Severity::warning, "'" + handler.event + "' is never sent with '" + handler.param() + "', so this never runs.", "It can have: " + join(info->param.words) + ".", closest(handler.param(), info->param.words));
                // G_Script_GetEventIndex takes the first one that fits.
                const bool matches = info->has_param && info->param.type != ArgType::ignored && !iequals(handler.event, "pain");
                for (const auto& [other, line] : seen[info->name]) {
                    if (!matches ? !iequals(handler.event, "pain") || other == param : other.empty() || other == param) {
                        add(Severity::warning, "This never runs, because the same event in line " + std::to_string(line) + " comes first.", "Put both into one event.");
                        break;
                    }
                }
                seen[info->name].emplace_back(param, handler.line);
            }
            if (handler.actions.size() > ScriptLimits::actions)
                add(Severity::error, "This event has " + std::to_string(handler.actions.size()) + " actions. The game stops at 196, so 195 is the most.", "Move some into another event and run it with trigger.");
            check_actions(block, handler);
            place_.action = -1;
        }
        check_cut_short(block);
    }

    void check_actions(const ScriptBlock& block, const ScriptHandler& handler) {
        bool ended = false;
        std::int32_t moving = -1; // a move that goes on while the script does too
        bool waited = false;
        for (std::size_t a = 0; a < handler.actions.size(); ++a) {
            const ScriptAction& action = handler.actions[a];
            place_.action = static_cast<std::int32_t>(a);
            line_ = action.line ? action.line : handler.line;
            const ActionInfo* info = cat_.action(action.name);
            if (!info) {
                add(Severity::error, "The game has no action '" + action.name + "', and stops loading the map.", "Remove it, or correct its name. A mod may know it.", closest(action.name, keys_of(cat_.actions()), Kind::name));
                continue;
            }
            if (ended) {
                add(Severity::warning, "This never runs, because the event always ends before it.");
                ended = false;
            }
            if (!info->in(with_.game)) add(Severity::error, "This game has no action '" + action.name + "'. Only the other one does.", "Remove it, or choose the other game.");
            check_args(block, action, *info);
            if (info->name == "abortifnotsingleplayer") ended = a + 1 < handler.actions.size();
            if (rounds_.contains({place_.block, place_.handler, place_.action})) add(Severity::error, "This event runs itself again at once, without a wait. The game stops with a crash.", "Put a wait before it.", {Kind::wait_before, {}, {}, {}});
            // G_ScriptAction_GotoMarker: a move that begins while another one still goes on is
            // taken for that one, so the game skips it.
            const bool stays = info->moves && !can_wait(*info, action);
            if (info->moves && moving >= 0 && !waited) add(Severity::warning, "The game skips this move, because the one before has no 'wait' and is still going on.", "Add 'wait' to the move before.", {Kind::add_wait, {}, {}, {place_.block, place_.handler, moving}});
            if (info->moves) moving = stays ? place_.action : -1, waited = false;
            else if (can_wait(*info, action)) waited = true;
            else if (info->name == "abortmove" || info->name == "halt") moving = -1;
        }
    }

    // Events that start each other in a ring, with no wait and no way out.
    void find_rounds() {
        struct Edge {
            std::size_t to;
            ScriptPlace from;
        };
        std::vector<std::size_t> first(script_.blocks.size());
        std::size_t count = 0;
        for (std::size_t b = 0; b < script_.blocks.size(); ++b) first[b] = count, count += script_.blocks[b].handlers.size();
        std::vector<std::vector<Edge>> edges(count);
        std::map<std::pair<std::string, std::string>, std::size_t> listeners; // the first trigger event that fits
        for (std::size_t b = 0; b < script_.blocks.size(); ++b) {
            const ScriptBlock& block = script_.blocks[b];
            for (std::size_t h = 0; h < block.handlers.size(); ++h) {
                if (iequals(block.handlers[h].event, "trigger")) listeners.try_emplace({ascii_lower(block.name), ascii_lower(block.handlers[h].param())}, first[b] + h);
            }
        }
        for (std::uint32_t b = 0; b < script_.blocks.size(); ++b) {
            for (std::uint32_t h = 0; h < script_.blocks[b].handlers.size(); ++h) {
                const auto& actions = script_.blocks[b].handlers[h].actions;
                for (std::size_t a = 0; a < actions.size(); ++a) {
                    const ActionInfo* info = cat_.action(actions[a].name);
                    if (!info) continue;
                    if (can_wait(*info, actions[a]) || info->forms[info->form_of(actions[a].args)].stops) break;
                    if (info->name != "trigger" || actions[a].args.size() < 2) continue;
                    const std::string who = iequals(actions[a].args[0], "self") ? ascii_lower(script_.blocks[b].name) : ascii_lower(actions[a].args[0]);
                    if (const auto it = listeners.find({who, ascii_lower(actions[a].args[1])}); it != listeners.end()) edges[first[b] + h].push_back({it->second, {b, h, static_cast<std::int32_t>(a)}});
                }
            }
        }
        std::vector<char> state(count, 0); // 1: on the way, 2: done
        for (std::size_t start = 0; start < count; ++start) {
            if (state[start]) continue;
            std::vector<std::pair<std::size_t, std::size_t>> way{{start, 0}};
            state[start] = 1;
            while (!way.empty()) {
                auto& [at, next] = way.back();
                if (next == edges[at].size()) {
                    state[at] = 2;
                    way.pop_back();
                    continue;
                }
                const Edge& edge = edges[at][next++];
                if (state[edge.to] == 1) rounds_.insert({edge.from.block, edge.from.handler, edge.from.action});
                else if (state[edge.to] == 0) state[edge.to] = 1, way.emplace_back(edge.to, 0);
            }
        }
    }

    static std::string join(const std::vector<std::string>& words) {
        std::string out;
        for (const std::string& w : words) out += (out.empty() ? "" : ", ") + w;
        return out;
    }

    void check_args(const ScriptBlock& block, const ScriptAction& action, const ActionInfo& info) {
        std::size_t length = action.args.size();
        for (const std::string& arg : action.args) {
            length += arg.size();
            const bool space = arg.find(' ') != std::string::npos;
            if (space && arg.find('"') != std::string::npos) add(Severity::warning, "The game loses the quotes inside this text and cuts it off there.", "Use ' instead of \" inside the text.");
            if (!space && arg.find_first_of("\t\n") != std::string::npos) add(Severity::warning, "The game splits this text at a tab or a new line.", "Use spaces.");
        }
        if (length > ScriptLimits::line) add(Severity::error, "The settings of '" + action.name + "' are longer than the game can hold (1023 characters).");
        if (info.keys) {
            if (action.args.size() % 2) add(Severity::error, "The key '" + action.args.back() + "' has no value.");
            if (action.args.empty()) add(Severity::warning, "'" + action.name + "' has no keys, so it does nothing.");
            return;
        }
        const ReadArgs read = ScriptCatalogue::read_args(info, action.args);
        const ScriptForm& form = info.forms[read.form];
        if (form.fit(action.args) < 0) {
            std::string words;
            std::size_t at = 0;
            for (const ScriptForm& f : info.forms) {
                for (std::size_t i = 0; i < f.args.size(); ++i) {
                    if (f.args[i].type == ArgType::word) words += (words.empty() ? "" : ", ") + f.args[i].words[0], at = i;
                }
            }
            if (at < action.args.size()) add(Severity::error, "'" + action.name + "' does not know '" + action.args[at] + "'. The game stops when it comes here.", "It can be: " + words + ".", closest(action.args[at], split_list(words)));
            else add(Severity::error, "'" + action.name + "' needs more settings. The game stops when it comes here.", "Example: " + info.example);
            return;
        }
        if (read.missing) {
            add(Severity::error, "'" + action.name + "' needs a setting: " + (read.missing->name.empty() ? std::string("a value") : read.missing->name) + ".", read.missing->text.empty() ? "Example: " + info.example : read.missing->text + ".");
        }
        for (const ReadArgs::Part& part : read.parts) {
            const std::string& value = action.args[part.place];
            if (!part.arg && !part.option) {
                add(Severity::warning, "'" + action.name + "' ignores '" + value + "'.", info.options.empty() ? "" : "It knows: " + option_words(info) + ".", {Kind::remove_value, value, {}, {}});
            } else if (part.arg) check_value(block, action, info, *part.arg, value);
        }
        if ((iequals(action.name, "wm_announce") || iequals(action.name, "wm_announce_icon")) && !action.args.empty() && action.args.back().empty()) add(Severity::warning, "This message is empty, so nobody sees anything.", "Write the text.");
        if (iequals(action.name, "wm_set_main_objective") && !action.args.empty()) {
            if (with_.game == GameKind::et260b && (to_int(action.args[0]) < 1 || to_int(action.args[0]) > 8)) add(Severity::error, "The original game needs the number of an objective here, from 1 to 8.");
        }
        if (iequals(action.name, "globalaccum") || iequals(action.name, "accum") || iequals(action.name, "cvar")) {
            if (action.args.size() > 2 && iequals(action.args[1], "random") && to_int(action.args[2]) == 0) add(Severity::error, "A random number needs a limit that is not 0. The game stops when it comes here.");
        }
        if (iequals(action.name, "cvar") && action.args.size() > 2 && (iequals(action.args[1], "set") || iequals(action.args[1], "random") || iequals(action.args[1], "bitset") || iequals(action.args[1], "bitreset")))
            add(Severity::warning, "The game does not change a server setting with '" + action.args[1] + "'. Only 'inc' does something, and adds 1.");
        if (iequals(action.name, "playanim") && action.args.size() > 1 && to_int(action.args[1]) <= to_int(action.args[0])) add(Severity::error, "The last frame must be higher than the first. The game stops when it comes here.");
    }

    static std::vector<std::string> split_list(const std::string& words) {
        std::vector<std::string> out;
        for (std::size_t at = 0; at < words.size();) {
            const std::size_t end = std::min(words.find(", ", at), words.size());
            out.push_back(words.substr(at, end - at));
            at = end + 2;
        }
        return out;
    }

    static std::string option_words(const ActionInfo& info) {
        std::string out;
        for (const ScriptOption& o : info.options) out += (out.empty() ? "" : ", ") + o.word;
        return out;
    }

    void check_value(const ScriptBlock& block, const ScriptAction& action, const ActionInfo& info, const ScriptArg& arg, const std::string& value) {
        const auto range = [&](int low, int high) {
            const int number = to_int(value);
            if (!is_number(value, true)) add(Severity::error, "'" + value + "' is not a whole number (" + arg.name + " of " + action.name + ").");
            else if (number < low || number > high) add(Severity::error, "'" + value + "' is outside " + std::to_string(low) + " to " + std::to_string(high) + " (" + arg.name + " of " + action.name + ").");
        };
        const MapNames* map = with_.map;
        const auto missing = [&](const char* what, Severity severity, const char* hint, const std::vector<MapNames::Named>& names) { add(severity, "The map has no " + std::string(what) + " '" + value + "'.", hint, closest(value, plain(names))); };
        // Entities may also come from set and create, or have been given a name by a mod.
        const bool made = made_names().contains(ascii_lower(value));
        switch (arg.type) {
        case ArgType::integer:
        case ArgType::milliseconds:
            if (info.name == "faceangles" && iequals(value, "gototime")) break;
            if (!is_number(value, true)) {
                if (is_number(value, false)) add(Severity::warning, "The game cuts '" + value + "' down to a whole number.");
                else add(Severity::error, "'" + value + "' is not a number (" + arg.name + " of " + action.name + ").");
            } else if (arg.type == ArgType::milliseconds && info.name == "wait" && to_int(value) < 0) add(Severity::warning, "A wait below 0 does not wait.");
            break;
        case ArgType::number:
            if (!is_number(value, false)) add(Severity::error, "'" + value + "' is not a number (" + arg.name + " of " + action.name + ").");
            break;
        case ArgType::boolean:
        case ArgType::team: range(0, 1); break;
        case ArgType::bit: range(0, 31); break;
        case ArgType::objective: range(1, 8); break;
        case ArgType::accum: range(0, ScriptLimits::accum - 1); break;
        case ArgType::globalaccum: range(0, ScriptLimits::globalaccum(with_.game) - 1); break;
        case ArgType::choice: {
            const bool yes_no = arg.words[0] == "yes"; // on, 1 and the like work too
            if (!yes_no && std::none_of(arg.words.begin(), arg.words.end(), [&](const std::string& w) { return iequals(w, value); })) add(Severity::error, "'" + value + "' is not possible for " + arg.name + " of " + action.name + ".", "It can be: " + join(arg.words) + ".", closest(value, arg.words));
            break;
        }
        case ArgType::scriptname:
            check_listener(block, action, value);
            break;
        case ArgType::entity:
            if (!map || made || MapNames::has(map->targetnames, value)) break;
            if ((info.name == "attachtotag") && MapNames::has(map->scriptnames, value)) break;
            // These stop the game, the others look for nothing and go on.
            missing("entity with the targetname", info.name == "alertentity" || info.name == "construct" || info.name == "setmodelfrombrushmodel" || info.name == "attachtotag" || info.name == "settankammo" || info.name == "addtankammo" || info.name == "attatchtotrain" ? Severity::error : Severity::warning,
                    "Correct the name, or give an entity this targetname.", map->targetnames);
            break;
        case ArgType::marker:
            if (map && !made && !MapNames::has(map->targetnames, value)) missing("marker or entity", Severity::error, "Place a path_corner with this targetname.", map->targetnames);
            break;
        case ArgType::spline:
            if (map && !MapNames::has(map->splines, value)) missing("spline", Severity::error, "Place an info_train_spline_main with this targetname.", map->splines);
            break;
        case ArgType::spawnarea:
            if (map && !MapNames::has(map->spawn_areas, value)) missing("spawn area", Severity::error, "Use the description of a team_WOLF_objective.", map->spawn_areas);
            break;
        case ArgType::sound:
            // A name without an ending may be a sound script.
            if (with_.sound_exists && value.find('.') != std::string::npos && !with_.sound_exists(value)) add(Severity::warning, "The sound '" + value + "' was not found.", "Players hear nothing. Choose another sound.");
            break;
        case ArgType::model:
            if (with_.model_exists && !with_.model_exists(value)) add(Severity::warning, "The model '" + value + "' was not found.", "Choose another model.");
            break;
        case ArgType::shader:
            if (with_.shader_exists && !with_.shader_exists(value)) add(Severity::warning, "The texture '" + value + "' was not found.", "Choose another texture.");
            break;
        default: break;
        }
    }

    void check_listener(const ScriptBlock& block, const ScriptAction& action, const std::string& who) {
        const auto at = std::find(action.args.begin(), action.args.end(), who);
        if (at + 1 >= action.args.end()) return;
        const std::string what = ascii_lower(*(at + 1));
        const bool direct = iequals(action.name, "trigger");
        std::string name = ascii_lower(who);
        if (direct && (name == "global" || name == "player" || name == "activator")) {
            if (name == "activator") add(Severity::warning, "'trigger activator' does nothing in the game.");
            return;
        }
        if (direct && name == "self") name = ascii_lower(block.name);
        if (!direct && (name == "self" || name == "global" || name == "player")) {
            add(Severity::warning, "'" + who + "' does not work here, only the script name of an entity.", "Write the script name.");
            return;
        }
        const ScriptBlock* target = script_.find(name);
        if (!target) {
            if (with_.map && !MapNames::has(with_.map->scriptnames, name)) add(Severity::warning, "Nothing has the script name '" + who + "', so nobody hears this.", "Correct the name, or give an entity this scriptname.", closest(who, plain(with_.map->scriptnames)));
            else add(Severity::warning, "'" + who + "' has no script of its own, so nobody hears this.", "Add the event 'trigger " + *(at + 1) + "' for it.", {Kind::add_event, "trigger " + *(at + 1), who, {}});
        } else if (const auto& names = heard_[name]; !names.contains(what) && !names.contains("")) {
            ScriptFix fix = closest(*(at + 1), names);
            if (fix.kind == Kind::none) fix = {Kind::add_event, "trigger " + *(at + 1), direct && iequals(who, "self") ? block.name : who, {}};
            add(Severity::warning, "'" + who + "' has no event 'trigger " + *(at + 1) + "', so nothing happens.", "Add that event, or correct the name.", std::move(fix));
        }
    }

    // Names that the script itself gives to entities.
    const std::set<std::string>& made_names() {
        if (!made_ready_) {
            made_ready_ = true;
            for (const ScriptBlock& block : script_.blocks) {
                for (const ScriptHandler& handler : block.handlers) {
                    for (const ScriptAction& action : handler.actions) {
                        if (!takes_keys(action.name)) continue;
                        for (std::size_t i = 0; i + 1 < action.args.size(); i += 2) {
                            if (iequals(action.args[i], "targetname")) made_.insert(ascii_lower(action.args[i + 1]));
                        }
                    }
                }
            }
        }
        return made_;
    }

    // An event that waits is lost when another one of the same entity comes and waits too.
    void check_cut_short(const ScriptBlock& block) {
        struct Waiting {
            std::uint32_t handler;
            std::int32_t action;
        };
        std::vector<Waiting> waiting;
        for (std::uint32_t h = 0; h < block.handlers.size(); ++h) {
            const auto& actions = block.handlers[h].actions;
            for (std::size_t a = 0; a < actions.size(); ++a) {
                const ActionInfo* info = cat_.action(actions[a].name);
                if (info && can_wait(*info, actions[a])) {
                    waiting.push_back({h, static_cast<std::int32_t>(a)});
                    break;
                }
            }
        }
        const auto name_of = [&](std::uint32_t h) { return block.handlers[h].event + (block.handlers[h].params.empty() ? "" : " " + block.handlers[h].param()); };
        const auto helper = [&](std::uint32_t h) { return block.handlers[h].param().starts_with(helper_prefix); };
        for (const Waiting& one : waiting) {
            // Nothing is lost when the first wait is the last thing it does.
            if (static_cast<std::size_t>(one.action) + 1 >= block.handlers[one.handler].actions.size()) continue;
            std::string others;
            int count = 0;
            for (const Waiting& two : waiting) {
                if (two.handler == one.handler || helper(two.handler)) continue;
                if (iequals(block.handlers[two.handler].event, "spawn")) continue; // comes only once, first
                if (++count <= 3) others += (others.empty() ? "" : ", ") + name_of(two.handler);
            }
            if (count == 0) continue;
            const ScriptHandler& handler = block.handlers[one.handler];
            place_ = {place_.block, one.handler, one.action};
            line_ = handler.actions[static_cast<std::size_t>(one.action)].line;
            add(Severity::info, "While '" + name_of(one.handler) + "' waits here, the rest of it is lost if this happens: " + others + (count > 3 ? " and " + std::to_string(count - 3) + " more" : "") + ".", "Move one of them to another script name if both can happen at the same time.");
        }
    }

    const Script& script_;
    const ScriptCheck& with_;
    const ScriptCatalogue& cat_;
    std::vector<ScriptProblem> out_;
    std::map<std::string, std::set<std::string>> heard_;
    std::set<std::tuple<std::uint32_t, std::uint32_t, std::int32_t>> rounds_;
    std::set<std::string> made_;
    bool made_ready_ = false, used_ = true;
    ScriptPlace place_;
    std::uint32_t line_ = 0;
};

} // namespace

std::vector<ScriptProblem> check_script(const Script& script, const ScriptCheck& with) { return Checker(script, with).run(); }

} // namespace spline
