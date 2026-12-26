#include "script/check.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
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
            const std::string *next = entity.find("target"), *flags = entity.find("spawnflags");
            out.targetnames.push_back({ascii_lower(*target), classname, entity.id, next ? ascii_lower(*next) : "", flags ? to_int(*flags) : 0});
            if (placed) out.places.emplace_back(ascii_lower(*target), origin);
        }
        if (script && !script->empty()) {
            const std::string* stages = entity.find("desstages");
            out.scriptnames.push_back({ascii_lower(*script), classname, entity.id, "", stages && !stages->empty() ? 1 : 0});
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

std::span<const MapNames::Named> MapNames::all(const std::vector<Named>& list, std::string_view name) {
    const auto [first, last] = std::equal_range(list.begin(), list.end(), Named{ascii_lower(name), {}, 0}, by_name);
    return {first, last};
}

// BG_SS_ParseSpeaker in bg_sscript.c: a name follows the word targetname.
void MapNames::read_speakers(std::string_view file) {
    speakers.clear();
    speakers_known = true;
    bool next = false;
    for (std::size_t at = 0; at < file.size() && speakers.size() < 10000;) {
        const char c = file[at];
        if (static_cast<unsigned char>(c) <= ' ') {
            ++at;
            continue;
        }
        if (file.substr(at, 2) == "//") {
            at = std::min(file.find('\n', at), file.size());
            continue;
        }
        const bool quoted = c == '"';
        if (quoted) ++at;
        std::size_t end = at;
        while (end < file.size() && (quoted ? file[end] != '"' : static_cast<unsigned char>(file[end]) > ' ')) ++end;
        const std::string word = ascii_lower(file.substr(at, end - at));
        at = std::min(end + (quoted ? 1 : 0), file.size());
        if (next && !word.empty()) speakers.push_back({word, "", 0});
        next = !next && word == "targetname";
    }
    std::stable_sort(speakers.begin(), speakers.end(), by_name);
}

std::optional<Unfit> unfit(const ScriptCatalogue& catalogue, const MapNames& map, std::string_view action, std::string_view name) {
    const std::span<const MapNames::Named> things = MapNames::all(map.targetnames, name);
    if (things.empty()) return std::nullopt;
    const std::string quoted = "'" + std::string(name) + "'";
    const auto is = [&](std::string_view a) { return iequals(action, a); };
    const auto any = [&](std::string_view classname) { return std::any_of(things.begin(), things.end(), [&](const auto& t) { return t.classname == classname; }); };
    // These look at lists that the game made of the entities before it removed them.
    if (is("spawnrubble")) return any("func_debris") ? std::nullopt : std::optional(Unfit{Severity::warning, quoted + " is a " + things[0].classname + ", and only func_debris is thrown. Nothing happens.", "Choose a func_debris."});
    if (is("setmodelfrombrushmodel")) return any("func_brushmodel") ? std::nullopt : std::optional(Unfit{Severity::error, quoted + " is a " + things[0].classname + ". This takes the shape only of a func_brushmodel, and the game stops.", "Make a func_brushmodel of the brushes."});
    const auto here = std::find_if(things.begin(), things.end(), [&](const auto& t) { return !catalogue.is(ClassTrait::gone, t.classname); });
    const bool place = is("gotomarker") || is("setposition"); // BG_Find_PathCorner knows two more
    if (place && (any("path_corner_2") || any("info_train_spline_control"))) return std::nullopt;
    const bool strict = place || is("alertentity") || is("construct") || is("attachtotag") || is("settankammo") || is("addtankammo") || is("attatchtotrain");
    if (here == things.end()) return Unfit{strict ? Severity::error : Severity::warning, "The game removes a " + things[0].classname + " when the map starts, so it does not find " + quoted + (strict ? " and stops." : "."), place ? "Place a path_corner." : "Use another kind of entity."};
    if (is("construct") && here->classname != "func_constructible") return Unfit{Severity::error, quoted + " is a " + here->classname + ", and only a func_constructible can be built. The game stops.", "Choose a func_constructible."};
    if (is("repairmg42") && !any("misc_mg42")) return Unfit{Severity::warning, quoted + " is a " + here->classname + ", and only a misc_mg42 can be repaired. Nothing happens.", "Choose a misc_mg42."};
    if ((is("settankammo") || is("addtankammo")) && here->classname != "script_mover") {
        const bool moves = here->classname.starts_with("func_") || here->classname.starts_with("props_");
        return Unfit{moves ? Severity::warning : Severity::error, quoted + " is a " + here->classname + " and no tank. " + (moves ? "Nothing happens." : "The game stops."), "Choose the script_mover that is the tank."};
    }
    if (!is("alertentity")) return std::nullopt;
    // G_ScriptAction_AlertEntity uses all of them, and there is no player who does it.
    std::set<std::string> seen;
    std::vector<std::pair<const MapNames::Named*, int>> open;
    for (const auto& t : things) open.emplace_back(&t, 0);
    while (!open.empty()) {
        const auto [t, depth] = open.back();
        open.pop_back();
        const std::string through = depth ? quoted + " sets off '" + t->name + "', which is a " + t->classname : quoted + " is a " + t->classname;
        if (depth == 0 && catalogue.is(ClassTrait::no_use, t->classname)) return Unfit{Severity::error, through + ", which nobody can use. The game stops.", "Choose something that can be used, such as a door, an explosive or a target."};
        if (catalogue.is(ClassTrait::needs_player, t->classname) || (depth == 0 && t->classname == "func_invisible_user") || (t->classname == "target_print" && (t->flags & 4)))
            return Unfit{Severity::error, through + ". It works on the player who uses it, and a script is no player. The game crashes.", "Let a trigger or a button target it."};
        if (depth < 8 && !t->target.empty() && catalogue.is(ClassTrait::passes_on, t->classname) && seen.insert(t->target).second) {
            for (const auto& n : MapNames::all(map.targetnames, t->target)) open.emplace_back(&n, depth + 1);
        }
    }
    return std::nullopt;
}

bool word_in(GameKind game, std::string_view action, std::string_view word) {
    const bool original = game == GameKind::et260b;
    // systemMessages in g_systemmsg.c and HQMessages in bg_misc.c
    if (iequals(action, "wm_voiceannounce")) return !iequals(word, original ? "SYS_NeedFieldops" : "SYS_NeedLT");
    // popupMessageType_t in bg_public.h
    if (iequals(action, "wm_announce_icon")) return !original || to_int(std::string(word)) < 8;
    return true;
}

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
        find_start();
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
            things_ = with_.map ? MapNames::all(with_.map->scriptnames, name) : std::span<const MapNames::Named>{};
            // G_CallSpawn reads the script after the entity is made, and these are gone by then.
            if (!things_.empty() && std::all_of(things_.begin(), things_.end(), [&](const auto& t) { return t.classname == "worldspawn" || (t.classname != "func_brushmodel" && cat_.is(ClassTrait::gone, t.classname)); }))
                add(Severity::warning, "'" + block.name + "' is a " + things_[0].classname + ", and the game runs no script for that. None of this runs.", "Give the script name to a script_mover, a func_static or a trigger.");
            check_block(block);
        }
        return std::move(out_);
    }

private:
    void add(Severity severity, std::string message, std::string hint = {}, ScriptFix fix = {}) {
        if (fix.kind == ScriptFix::Kind::value || fix.kind == ScriptFix::Kind::remove_value) fix.arg = arg_;
        out_.push_back({severity, std::move(message), std::move(hint), line_, place_, std::move(fix)});
    }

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
                check_sender(handler, *info);
                // func_explosive_explode compares the bonus with 5, and no key of a func_explosive sets it.
                const auto is_five = [](const ScriptAction& a) { return iequals(a.name, "constructible_constructxpbonus") && !a.args.empty() && to_int(a.args[0]) == 5; };
                if (info->name == "exploded" && std::none_of(block.handlers.begin(), block.handlers.end(), [&](const ScriptHandler& other) { return std::any_of(other.actions.begin(), other.actions.end(), is_five); }))
                    add(Severity::warning, "The game sends 'exploded' only after 'constructible_constructxpbonus 5' of the same thing, so this never runs.", "Put 'Set the XP for building' with 5 under 'When the map starts', or use 'When it is destroyed or dies'.");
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

    // Can any of the things with this script name get the event?
    void check_sender(const ScriptHandler& handler, const EventInfo& info) {
        if (things_.empty()) return;
        const std::string what = things_.size() == 1 || std::all_of(things_.begin(), things_.end(), [&](const auto& t) { return t.classname == things_[0].classname; }) ? "a " + things_[0].classname : "these things";
        const auto fits = [&](const auto& t) { return std::find(info.only.begin(), info.only.end(), t.classname) != info.only.end(); };
        if (!info.only.empty() && std::none_of(things_.begin(), things_.end(), fits)) {
            add(Severity::warning, "The game never sends '" + info.name + "' to " + what + ", so this never runs.",
                info.name == "activate" ? "For a button or an item use 'When something is used' of the group Events." : "Only this gets it: " + join(info.only) + ".");
        } else if (info.name == "destroyed" && std::all_of(things_.begin(), things_.end(), [](const auto& t) { return t.classname == "trigger_objective_info"; })) {
            // Only G_ExplodeMissile of ET: Legacy sends it there, and without a stage.
            if (with_.game == GameKind::et260b) add(Severity::warning, "The original game does not send 'destroyed' to a trigger_objective_info, so this never runs.", "Use 'When it is destroyed or dies' of the wall itself.");
            else if (!handler.params.empty()) add(Severity::warning, "A trigger_objective_info gets this without a stage, so this never runs.", "Leave out the stage.", {Kind::remove_value, handler.params[0], {}, {}});
        } else if (info.name == "destroyed" && std::all_of(things_.begin(), things_.end(), [](const auto& t) { return t.classname == "func_constructible" && t.flags == 0; })) {
            // func_constructible_explode in g_mover.c sends it only while a stage is left, and then `death`.
            add(Severity::warning, "The game sends 'destroyed' only to a construction with the key desstages. For this one it sends 'death', so this never runs.", "Use 'When it is destroyed or dies'.", {Kind::name, handler.event, "death", {}});
        } else if (info.name == "activate" && with_.game == GameKind::et260b && !handler.params.empty() && std::none_of(things_.begin(), things_.end(), [](const auto& t) { return t.classname == "func_invisible_user"; })) {
            // multi_trigger in g_trigger.c of the original game sends no team.
            add(Severity::warning, "The original game does not say which team walks into a trigger, so this never runs.", "Leave out the team, and use the keys of the trigger to let in only one team.", {Kind::remove_value, handler.params[0], {}, {}});
        } else if (info.name == "death" || info.name == "pain") {
            // G_Damage, func_explosive_use, func_constructible_explode and the triggers for objectives.
            const auto lasts = [&](const auto& t) {
                const std::string& c = t.classname;
                if (info.name == "death" && (c.starts_with("trigger_flagonly") || c == "trigger_objective_info")) return false;
                return c.starts_with("trigger_") || c.starts_with("target_") || c.starts_with("info_") || c.starts_with("path_corner") || c.starts_with("team_wolf_") || c == "script_multiplayer";
            };
            if (std::all_of(things_.begin(), things_.end(), lasts)) add(Severity::warning, "Nothing can damage " + what + ", so this never runs.", "Put it into the script of the thing that is destroyed.");
        }
    }

    void check_actions(const ScriptBlock& block, const ScriptHandler& handler) {
        bool ended = false;
        std::int32_t moving = -1; // a move that goes on while the script does too
        bool waited = false, paused = false;
        int held = 0;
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
            arg_ = -1;
            check_args(block, action, *info);
            arg_ = -1;
            // G_SpawnGEntityFromSpawnVars reads keys, and G_SpawnStringExt in g_spawn.c allows that only while the map is loaded.
            if (info->name == "create" && (paused || !starting_.contains({place_.block, place_.handler})))
                add(Severity::error, "The game can only create something while the map starts. Here it stops with an error.", "Put this directly under 'When the map starts', before any wait. For something that appears later, place it in the map and use 'Show, hide or switch off'.");
            // With a countdown in front of it, players have no list of objectives until that is over.
            if (info->name == "wait" && !action.args.empty() && is_number(action.args[0], true)) held += to_int(action.args[0]);
            if (info->name == "wm_number_of_objectives" && iequals(handler.event, "spawn") && held >= 5000)
                add(Severity::warning, "The list of objectives comes only " + std::to_string(held / 1000) + " seconds after the start, because of the waits above it.", "Rules of the match belong directly under 'When the map starts', before any wait.", {Kind::to_top, {}, {}, {}});
            if (can_wait(*info, action)) paused = true;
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

    // Events that run while the map is still being loaded: spawn, and what it starts before it waits.
    void find_start() {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> open;
        const auto reach = [&](std::uint32_t b, std::uint32_t h) {
            if (starting_.insert({b, h}).second) open.emplace_back(b, h);
        };
        for (std::uint32_t b = 0; b < script_.blocks.size(); ++b) {
            for (std::uint32_t h = 0; h < script_.blocks[b].handlers.size(); ++h) {
                if (iequals(script_.blocks[b].handlers[h].event, "spawn")) reach(b, h);
            }
        }
        while (!open.empty()) {
            const auto [b, h] = open.back();
            open.pop_back();
            for (const ScriptAction& action : script_.blocks[b].handlers[h].actions) {
                const ActionInfo* info = cat_.action(action.name);
                if (!info) continue;
                if (can_wait(*info, action)) break;
                if (info->name != "trigger" || action.args.size() < 2) continue;
                for (std::uint32_t to = 0; to < script_.blocks.size(); ++to) {
                    if (!iequals(action.args[0], "global") && !(iequals(action.args[0], "self") ? to == b : iequals(script_.blocks[to].name, action.args[0]))) continue;
                    for (std::uint32_t t = 0; t < script_.blocks[to].handlers.size(); ++t) {
                        const ScriptHandler& other = script_.blocks[to].handlers[t];
                        if (iequals(other.event, "trigger") && (other.params.empty() || iequals(other.param(), action.args[1]))) reach(to, t);
                    }
                }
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
            // The game puts quotes around it again only when it has a space, and reads it a second time.
            if (!space && (arg.starts_with("//") || arg.starts_with("/*"))) add(Severity::error, "The game takes '" + arg + "' for a remark and loses it.", "Begin with something else.");
        }
        check_empty(action, info);
        if (length > ScriptLimits::line) add(Severity::error, "The settings of '" + action.name + "' are longer than the game can hold (1023 characters).");
        if (info.keys) {
            if (action.args.size() % 2) add(Severity::error, "The key '" + action.args.back() + "' has no value.");
            if (action.args.empty()) add(Severity::warning, "'" + action.name + "' has no keys, so it does nothing.");
            else check_keys(action, info);
            return;
        }
        const ReadArgs read = ScriptCatalogue::read_args(info, action.args);
        const ScriptForm& form = info.forms[read.form];
        if (form.fit(action.args) < 0) {
            if (info.name == "setglobalfog" && action.args.size() >= 6 && action.args[0] == "0" && std::all_of(action.args.begin(), action.args.begin() + 6, [](const std::string& a) { return is_number(a, false); })) {
                // Parse1DMatrix in q_shared.c
                add(Severity::error, "The colour of the fog must stand in brackets. The game stops when it comes here.", "Example: " + info.example, {Kind::add_brackets, {}, {}, {}});
                return;
            }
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
            arg_ = static_cast<std::int32_t>(part.place);
            if (value.empty()) continue; // told already
            if (!part.arg && !part.option) {
                add(Severity::warning, "'" + action.name + "' ignores '" + value + "'.", info.options.empty() ? "" : "It knows: " + option_words(info) + ".", {Kind::remove_value, value, {}, {}});
            } else if (part.arg) check_value(block, action, info, *part.arg, value);
        }
        arg_ = -1;
        check_traps(action, info);
        if (iequals(action.name, "globalaccum") || iequals(action.name, "accum") || iequals(action.name, "cvar")) {
            if (action.args.size() > 2 && iequals(action.args[1], "random") && to_int(action.args[2]) == 0) add(Severity::error, "A random number needs a limit that is not 0. The game stops when it comes here.");
        }
        if (iequals(action.name, "cvar") && action.args.size() > 2 && (iequals(action.args[1], "set") || iequals(action.args[1], "random") || iequals(action.args[1], "bitset") || iequals(action.args[1], "bitreset")))
            add(Severity::warning, "The game does not change a server setting with '" + action.args[1] + "'. Only 'inc' does something, and adds 1.");
        if (iequals(action.name, "playanim") && action.args.size() > 1 && to_int(action.args[1]) <= to_int(action.args[0])) add(Severity::error, "The last frame must be higher than the first. The game stops when it comes here.");
    }

    // The reader of the game ends the settings at an empty one, and takes the rest for more actions.
    void check_empty(const ScriptAction& action, const ActionInfo& info) {
        const auto empty = std::find(action.args.begin(), action.args.end(), "");
        if (empty == action.args.end()) return;
        const auto at = static_cast<std::size_t>(empty - action.args.begin());
        if (info.keys) return add(Severity::error, at % 2 ? "The key '" + action.args[at - 1] + "' has an empty value. The game stops when it comes here." : "A key has no name. The game stops when it comes here.", "Write the value, or remove the key.");
        const ReadArgs read = ScriptCatalogue::read_args(info, action.args);
        const ScriptArg* arg = at < read.parts.size() ? read.parts[at].arg : nullptr;
        if (at + 1 == action.args.size() && arg && arg->optional) return;
        if (arg && (arg->type == ArgType::message || arg->type == ArgType::rest)) return add(Severity::error, "This message is empty. The game stops when it comes here.", "Write the text.");
        add(Severity::error, "'" + action.name + "' needs a setting" + (arg && !arg->name.empty() ? ": " + arg->name : "") + ", and it is empty. The game stops here.", arg ? arg->text + (arg->text.ends_with(".") ? "" : ".") : "");
    }

    void check_keys(const ScriptAction& action, const ActionInfo& info) {
        std::string classname;
        for (std::size_t i = 0; i < action.args.size(); i += 2) {
            const std::string& key = action.args[i];
            if (iequals(key, "classname") && i + 1 < action.args.size()) classname = action.args[i + 1];
            arg_ = static_cast<std::int32_t>(i);
            // G_ScriptAction_Delete looks only at fields[] of g_spawn.c.
            if (info.name == "delete" && !key.empty() && std::none_of(cat_.fields().begin(), cat_.fields().end(), [&](const std::string& f) { return iequals(f, key); }))
                add(Severity::error, "'delete' cannot look for the key '" + key + "'. The game stops when it comes here.", "Use another key, such as targetname, classname or origin.", closest(key, cat_.fields()));
        }
        arg_ = -1;
        if (action.args.size() / 2 > 64) add(Severity::error, "'" + action.name + "' has more than 64 keys, and the game stops there."); // MAX_SPAWN_VARS
        if (info.name != "create") return;
        if (classname.empty()) add(Severity::error, "'create' has no classname, so nothing appears.", "Add the key classname, such as misc_mg42.");
        else if (cat_.is(ClassTrait::gone, classname)) add(Severity::warning, "The game removes a " + classname + " at once, so nothing appears.", "Create another class.");
        else if (with_.class_exists && !with_.class_exists(classname)) add(Severity::warning, "The games have no entity called '" + classname + "', so nothing appears.", "Correct the class name.");
    }

    // Values that are fine alone and stop the game together, or in one of the games.
    void check_traps(const ScriptAction& action, const ActionInfo& info) {
        const std::vector<std::string>& args = action.args;
        const bool original = with_.game == GameKind::et260b;
        const auto has = [&](std::string_view word) { return std::any_of(args.begin(), args.end(), [&](const std::string& a) { return iequals(a, word); }); };
        if (info.name == "wait" && args.size() > 2 && iequals(args[0], "random")) {
            // rand() % (int)( ( max - min ) * 0.02f )
            const long long least = to_int(args[1]), most = to_int(args[2]);
            arg_ = 2;
            if (most - least <= 50 && is_number(args[1], true) && is_number(args[2], true)) add(Severity::error, "The longest time must be more than 50 above the shortest. The game divides by zero here.", "Make the longest time longer.", least >= 0 && least < 1000000000 ? ScriptFix{Kind::value, args[2], std::to_string(least + 1000), {}} : ScriptFix{});
        }
        if (info.name == "faceangles" && args.size() > 4 && to_int(args[3]) == 0 && !iequals(args[3], "gototime") && (has("accel") || has("deccel"))) add(Severity::error, "Starting or stopping slowly needs a time that is not 0. The game divides by it.", "Give it a time, or switch that off.");
        if (info.name == "wm_voiceannounce" && args.size() > 1) {
            arg_ = 1;
            if (!word_in(with_.game, info.name, args[1])) add(Severity::error, "This game has no message " + args[1] + ", and stops when it comes here.", "The other game has it.", {Kind::value, args[1], original ? "SYS_NeedLT" : "SYS_NeedFieldops", {}});
        }
        if (info.name == "wm_announce_icon" && !args.empty() && !word_in(with_.game, info.name, args[0])) {
            arg_ = 0;
            add(Severity::error, "The original game has only the pictures 0 to 7, and stops when it comes here.", "Choose another picture.", {Kind::value, args[0], "5", {}});
        }
        if (info.name == "wm_set_main_objective" && original) add(Severity::info, "The original game accepts this and does nothing.");
        // va( "%s000", token ): 2.5 would become 2.5000, which is 2 milliseconds.
        if (info.name.ends_with("_respawntime") && !args.empty() && is_number(args[0], false) && !is_number(args[0], true)) {
            arg_ = 0;
            add(Severity::error, "The respawn time must be whole seconds. The game writes 000 behind '" + args[0] + "' and gets nearly no time at all.", "Write a whole number.");
        }
        if (info.name == "setchargetimefactor" && args.size() > 2 && is_number(args[2], false)) {
            const double factor = std::strtod(args[2].c_str(), nullptr);
            arg_ = 2;
            if (factor < 0 || factor > 1) add(Severity::warning, "The game takes " + std::string(factor < 0 ? "0" : "1") + " instead of " + args[2] + ". A charge time cannot get longer.", "Use 0 to 1.", {Kind::value, args[2], factor < 0 ? "0" : "1", {}});
        }
        arg_ = -1;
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
        // MAX_QPATH: the game copies names into 64 letters.
        if (value.size() > 63 && (arg.type == ArgType::entity || arg.type == ArgType::scriptname || arg.type == ArgType::trigger || arg.type == ArgType::spawnarea || arg.type == ArgType::sound || arg.type == ArgType::model || arg.type == ArgType::shader))
            add(Severity::error, "'" + value.substr(0, 20) + "...' has " + std::to_string(value.size()) + " letters. The game cuts it after 63 and finds nothing.", "Use a shorter name.");
        if ((arg.least > -1e30 || arg.most < 1e30) && is_number(value, false) && !arg.allows(std::strtod(value.c_str(), nullptr))) {
            const auto plain_number = [](double v) { return std::to_string(static_cast<long long>(v)); };
            const std::string low = arg.least > -1e30 ? (arg.above ? "more than " : "at least ") + plain_number(arg.least) : "";
            const std::string high = arg.most < 1e30 ? (arg.below ? "less than " : "at most ") + plain_number(arg.most) : "";
            return add(Severity::error, "'" + value + "' does not work for " + arg.name + " of " + action.name + ". It must be " + low + (low.empty() || high.empty() ? "" : " and ") + high + ".", "The game stops or does nonsense otherwise.", {Kind::value, value, arg.preset, {}});
        }
        const auto suits = [&] {
            const auto wrong = unfit(cat_, *map, info.name, value);
            if (wrong) add(wrong->severity, wrong->why, wrong->hint);
        };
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
            if (!map || made || (info.name == "setmodelfrombrushmodel" && value.starts_with("*"))) break;
            if (MapNames::has(map->targetnames, value)) {
                suits();
                break;
            }
            if ((info.name == "attachtotag") && MapNames::has(map->scriptnames, value)) break;
            // These stop the game, the others look for nothing and go on.
            missing("entity with the targetname", info.name == "alertentity" || info.name == "construct" || info.name == "setmodelfrombrushmodel" || info.name == "attachtotag" || info.name == "settankammo" || info.name == "addtankammo" || info.name == "attatchtotrain" ? Severity::error : Severity::warning,
                    "Correct the name, or give an entity this targetname.", map->targetnames);
            break;
        case ArgType::marker:
            if (!map || made) break;
            if (MapNames::has(map->targetnames, value)) suits();
            else missing("marker or entity", Severity::error, "Place a path_corner with this targetname.", map->targetnames);
            break;
        case ArgType::goal:
            if (map && with_.game == GameKind::etlegacy && !MapNames::has(map->objectives, value)) missing("trigger_objective_info with the target", Severity::info, "The game does nothing. Use the target key of the objective's trigger.", map->objectives);
            break;
        case ArgType::speaker:
            // BG_GetScriptSpeaker knows only the speaker file.
            if (!map || MapNames::has(map->speakers, value)) break;
            if (const auto things = MapNames::all(map->targetnames, value); std::any_of(things.begin(), things.end(), [](const auto& t) { return t.classname == "target_speaker"; }))
                add(Severity::warning, "'" + value + "' is a target_speaker, and this works only on speakers of the speaker file. Nothing happens.", "Use an entity switches it on and off.", {Kind::name, action.name, "alertentity", {}});
            else if (map->speakers_known) missing("speaker", Severity::warning, "The speaker file sound/maps/<map>.sps has no such name. For a target_speaker take Use an entity.", map->speakers);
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
    std::set<std::pair<std::uint32_t, std::uint32_t>> starting_; // block and event
    std::set<std::string> made_;
    bool made_ready_ = false, used_ = true;
    std::span<const MapNames::Named> things_; // what has the script name of this block
    std::int32_t arg_ = -1;
    ScriptPlace place_;
    std::uint32_t line_ = 0;
};

} // namespace

std::vector<ScriptProblem> check_script(const Script& script, const ScriptCheck& with) { return Checker(script, with).run(); }

ScriptLoad load_of(const Script& script) {
    ScriptLoad out;
    const auto put = [](std::set<std::string>& names, const std::vector<std::string>& args, std::size_t at) {
        if (at < args.size() && !args[at].empty() && args[at][0] != '*') names.insert(args[at]);
    };
    for (const ScriptBlock& block : script.blocks) for (const ScriptHandler& handler : block.handlers) for (const ScriptAction& a : handler.actions) {
        // G_Script_ScriptParse in g_script.c, and the actions themselves in g_script_actions.c
        if (iequals(a.name, "playsound")) put(out.sounds, a.args, 0);
        else if (iequals(a.name, "wm_addteamvoiceannounce") || iequals(a.name, "wm_teamvoiceannounce")) put(out.sounds, a.args, 1);
        else if (iequals(a.name, "changemodel")) put(out.models, a.args, 0);
        else if (iequals(a.name, "remapshader")) put(out.shaders, a.args, 0), put(out.shaders, a.args, 1);
        else if (iequals(a.name, "set") || iequals(a.name, "create")) {
            for (std::size_t i = 0; i + 1 < a.args.size(); i += 2) {
                if (iequals(a.args[i], "model2")) put(out.models, a.args, i + 1);
                if (iequals(a.args[i], "noise")) put(out.sounds, a.args, i + 1);
            }
        }
    }
    return out;
}

} // namespace spline
