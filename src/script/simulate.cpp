#include "script/simulate.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <optional>

namespace spline {

namespace {

constexpr int max_nested = 64; // events inside events. The game has no limit, and overflows its stack
constexpr int frame = 50; // sv_fps 20

int number(const std::vector<std::string>& args, std::size_t i) { return i < args.size() ? static_cast<int>(std::clamp(std::strtoll(args[i].c_str(), nullptr, 10), -2147483648LL, 2147483647LL)) : 0; }
double real(const std::vector<std::string>& args, std::size_t i) { return i < args.size() ? std::strtod(args[i].c_str(), nullptr) : 0; }
bool has(const std::vector<std::string>& args, std::string_view word) {
    return std::any_of(args.begin(), args.end(), [&](const std::string& a) { return iequals(a, word); });
}
// Like the C of the game on every machine it runs on.
int wrap(long long v) { return static_cast<int>(static_cast<std::uint32_t>(v)); }

struct Status { // g_script_status_t
    std::int32_t handler = -1;
    std::size_t action = 0;
    int change_time = 0;
    std::uint32_t id = 0;
    bool going = false;      // SCFL_GOING_TO_MARKER
    bool first_call = false; // SCFL_FIRST_CALL
};

struct Entity {
    Status status;
    int move_end = 0; // when the movement arrives
    int turn_end = 0;
    std::optional<Vec3> place;
};

class Simulator {
public:
    Simulator(const Script& script, const SimOptions& options) : script_(script), options_(options), entities_(script.blocks.size()), random_(options.seed ? options.seed : 1) {
        out_.numbers.accum.resize(script.blocks.size());
        out_.numbers.cvars = options.cvars;
        out_.changes.emplace_back(0, out_.numbers);
        if (options.with.map) {
            for (std::size_t b = 0; b < script.blocks.size(); ++b) entities_[b].place = find_place(script.blocks[b].name);
        }
    }

    SimResult run() {
        std::vector<SimEvent> events = options_.events;
        std::stable_sort(events.begin(), events.end(), [](const SimEvent& a, const SimEvent& b) { return a.time < b.time; });
        if (options_.fire_spawn) {
            for (std::uint32_t b = 0; b < entities_.size() && !over(); ++b) send(b, "spawn", "");
        }
        std::size_t next = 0;
        for (time_ = 0; !over(); time_ += frame) {
            for (; next < events.size() && events[next].time <= time_ && !over(); ++next) {
                const SimEvent& e = events[next];
                bool found = false;
                for (std::uint32_t b = 0; b < entities_.size(); ++b) {
                    if (e.block != "*" && !iequals(script_.blocks[b].name, e.block)) continue;
                    if (first_block(b)) found = true, send(b, e.event, e.param);
                }
                if (!found) step(SimStep::Kind::unheard, 0, {}, "Nothing is called '" + e.block + "'.");
            }
            for (std::uint32_t b = 0; b < entities_.size() && !over(); ++b) run_script(b);
            if (over() || time_ >= options_.end) break;
            if (next >= events.size() && idle()) break;
        }
        out_.time = std::min(time_, options_.end);
        for (std::uint32_t b = 0; b < entities_.size(); ++b) {
            if (entities_[b].status.handler >= 0) out_.waiting.emplace_back(b, place(b));
        }
        return std::move(out_);
    }

private:
    bool over() const { return out_.at_break || out_.stopped || out_.cut; }
    bool idle() const {
        return std::all_of(entities_.begin(), entities_.end(), [](const Entity& e) { return e.status.handler < 0; });
    }
    bool first_block(std::uint32_t b) const { return script_.find(script_.blocks[b].name) == &script_.blocks[b]; }
    ScriptPlace place(std::uint32_t b) const { return {b, static_cast<std::uint32_t>(entities_[b].status.handler), static_cast<std::int32_t>(entities_[b].status.action)}; }

    std::optional<Vec3> find_place(const std::string& name) const {
        if (!options_.with.map) return std::nullopt;
        const std::string lower = ascii_lower(name);
        for (const auto& [other, where] : options_.with.map->places) {
            if (other == lower) return where;
        }
        return std::nullopt;
    }

    void step(SimStep::Kind kind, std::uint32_t entity, ScriptPlace at, std::string text) {
        if (out_.steps.size() >= options_.max_steps) {
            out_.cut = true;
            return;
        }
        out_.steps.push_back({kind, time_, entity, at, std::move(text)});
        out_.cut |= out_.steps.size() >= options_.max_steps;
    }
    void fail(std::uint32_t entity, std::string text) {
        step(SimStep::Kind::error, entity, place(entity), std::move(text));
        out_.stopped = true;
    }
    void changed() { out_.changes.emplace_back(out_.steps.size(), out_.numbers); }

    int next_random(int below) {
        random_ = random_ * 1103515245u + 12345u;
        return below == 0 ? 0 : static_cast<int>((random_ >> 16) & 0x7fff) % std::abs(below);
    }

    std::string name_of(std::uint32_t block, std::int32_t handler) const {
        const ScriptHandler& h = script_.blocks[block].handlers[static_cast<std::size_t>(handler)];
        return h.event + (h.params.empty() ? "" : " " + h.param());
    }

    // G_Script_GetEventIndex
    std::int32_t find_handler(std::uint32_t block, std::string_view event, const std::string& param) const {
        const EventInfo* info = options_.with.catalogue->event(event);
        const auto& handlers = script_.blocks[block].handlers;
        for (std::size_t h = 0; h < handlers.size(); ++h) {
            if (!iequals(handlers[h].event, event)) continue;
            if (handlers[h].params.empty() || !info || !info->has_param || info->param.type == ArgType::ignored) return static_cast<std::int32_t>(h);
            if (iequals(event, "pain")) {
                // G_Script_EventMatch_IntInRange: the event carries the new and the old health.
                const std::vector<std::string> now = split_script_words(param);
                const int limit = number(handlers[h].params, 0);
                if (limit > number(now, 0) && limit <= number(now, 1)) return static_cast<std::int32_t>(h);
            } else if (iequals(handlers[h].param(), param)) return static_cast<std::int32_t>(h);
        }
        return -1;
    }

    // G_Script_ScriptEvent and G_Script_ScriptChange
    void send(std::uint32_t b, std::string_view event, const std::string& param) {
        const std::int32_t handler = find_handler(b, event, param);
        if (handler < 0) {
            if (!iequals(event, "spawn")) step(SimStep::Kind::unheard, b, {b, UINT32_MAX, -1}, std::string(event) + (param.empty() ? "" : " " + param));
            return;
        }
        if (++depth_ > max_nested) {
            fail(b, "'" + name_of(b, handler) + "' is started from inside itself more than 64 times without a wait. The game would crash here.");
            --depth_;
            return;
        }
        Status& status = entities_[b].status;
        const Status backup = status;
        status.handler = handler;
        status.action = 0;
        status.change_time = time_;
        status.id = backup.id + 1;
        status.first_call = true;
        step(SimStep::Kind::event, b, {b, static_cast<std::uint32_t>(handler), -1}, name_of(b, handler));
        const bool done = run_script(b);
        stop_ = false; // an abort_if ends only its own event
        if (!over()) {
            if (done && status.id == backup.id + 1) {
                status = backup; // with the old flags, so nothing waits for a move that this event began
                status.first_call = false;
                if (status.handler >= 0) step(SimStep::Kind::resumed, b, place(b), name_of(b, status.handler));
            } else if (backup.handler >= 0 && loses_something(b, backup)) {
                step(SimStep::Kind::discarded, b, {b, static_cast<std::uint32_t>(backup.handler), static_cast<std::int32_t>(backup.action)}, "The rest of '" + name_of(b, backup.handler) + "' is lost, because '" + name_of(b, handler) + "' came and waits.");
            }
        }
        --depth_;
    }

    // An event whose last step was to start the new one has nothing left to lose.
    bool loses_something(std::uint32_t b, const Status& old) const {
        const auto& actions = script_.blocks[b].handlers[static_cast<std::size_t>(old.handler)].actions;
        return old.action + 1 < actions.size() || (old.action < actions.size() && !iequals(actions[old.action].name, "trigger") && !iequals(actions[old.action].name, "accum") && !iequals(actions[old.action].name, "globalaccum"));
    }

    // G_Script_ScriptRun. True when the event came to its end.
    bool run_script(std::uint32_t b) {
        Entity& entity = entities_[b];
        Status& status = entity.status;
        if (status.going && entity.move_end <= time_) status.going = false;
        if (status.handler < 0) return true;
        const auto& actions = script_.blocks[b].handlers[static_cast<std::size_t>(status.handler)].actions;
        while (status.action < actions.size()) {
            const std::uint32_t id = status.id;
            const bool first = status.first_call;
            if (first) {
                const ScriptPlace here = place(b);
                if (std::find(options_.breakpoints.begin(), options_.breakpoints.end(), here) != options_.breakpoints.end() && breaks_++ >= options_.skip_breaks) {
                    out_.at_break = true;
                    return false;
                }
                step(SimStep::Kind::action, b, here, action_text(actions[status.action]));
            }
            if (over()) return false;
            stop_ = false;
            const bool done = run_action(b, actions[status.action], status.change_time == time_);
            if (over()) return false;
            if (status.id != id) return false; // a new event of this entity began and still waits
            if (!done) {
                status.first_call = false;
                if (first) step(SimStep::Kind::waiting, b, place(b), "");
                return false;
            }
            if (stop_) {
                step(SimStep::Kind::stopped, b, place(b), "");
                status.action = actions.size();
                break;
            }
            ++status.action;
            status.change_time = time_;
            status.first_call = true;
        }
        step(SimStep::Kind::finished, b, {b, static_cast<std::uint32_t>(status.handler), -1}, name_of(b, status.handler));
        status.handler = -1;
        return true;
    }

    // `trigger` and trigger_if_equal. True when the script of `b` may go on.
    bool tell(std::uint32_t b, const std::string& who, const std::string& what, bool direct) {
        const std::uint32_t id = entities_[b].status.id;
        if (direct && iequals(who, "activator")) return true;
        if (direct && iequals(who, "self")) {
            send(b, "trigger", what);
            return entities_[b].status.id == id;
        }
        const bool all = direct && iequals(who, "global");
        bool found = false;
        for (std::uint32_t other = 0; other < entities_.size() && !over(); ++other) {
            if ((!all && !iequals(script_.blocks[other].name, who)) || !first_block(other)) continue;
            found = true;
            send(other, "trigger", what);
        }
        if (!found && !(direct && iequals(who, "player"))) step(SimStep::Kind::note, b, place(b), "Nothing with a script is called '" + who + "'.");
        return entities_[b].status.id == id;
    }

    bool compare(std::uint32_t b, const std::vector<std::string>& args, int& value, bool writable) {
        const std::string what = args.size() > 1 ? ascii_lower(args[1]) : "";
        const int other = number(args, 2);
        const unsigned bit = static_cast<unsigned>(other) & 31u;
        const int before = value;
        if (args.size() < 3) {
            fail(b, "A setting is missing. The game stops here.");
            return true;
        }
        if (what == "inc") value = wrap(static_cast<long long>(value) + (writable ? other : 1));
        else if (what == "set") value = writable ? other : value;
        else if (what == "random") {
            if (other == 0) fail(b, "A random number needs a limit that is not 0. The game stops here.");
            else if (writable) value = next_random(other);
        } else if (what == "bitset") value = writable ? value | static_cast<int>(1u << bit) : value;
        else if (what == "bitreset") value = writable ? value & static_cast<int>(~(1u << bit)) : value;
        else if (what == "abort_if_less_than") stop_ = value < other;
        else if (what == "abort_if_greater_than") stop_ = value > other;
        else if (what == "abort_if_not_equal" || what == "abort_if_not_equals") stop_ = value != other;
        else if (what == "abort_if_equal" || (!writable && what == "abort_if_equals")) stop_ = value == other;
        else if (what == "abort_if_bitset") stop_ = (static_cast<unsigned>(value) >> bit & 1u) != 0;
        else if (what == "abort_if_not_bitset") stop_ = (static_cast<unsigned>(value) >> bit & 1u) == 0;
        else if (what == "wait_while_equal") return value != other;
        else if (what == "trigger_if_equal") {
            if (value != other) return true;
            if (args.size() < 5) {
                fail(b, "trigger_if_equal needs a name and an identifier. The game stops here.");
                return true;
            }
            return tell(b, args[3], args[4], false);
        } else if (what == "set_to_dynamitecount" && writable) step(SimStep::Kind::note, b, place(b), "A simulation does not know the dynamite, so this counts 0."), value = 0;
        else fail(b, "The game does not know '" + what + "' and stops here.");
        if (value != before) changed();
        return true;
    }

    // How long a movement takes. Without a map every one takes a second.
    int duration(std::uint32_t b, const std::string& target, double speed, bool curve) {
        const auto to = find_place(target);
        const auto from = entities_[b].place;
        entities_[b].place = to ? to : from;
        if (!to || !from || curve || speed <= 0) {
            step(SimStep::Kind::note, b, place(b), "The length of this way is not known, so it takes one second here.");
            return 1000;
        }
        return static_cast<int>(1000 * length(*to - *from) / speed);
    }

    // The return value of the game's function: false means it is called again in the next frame.
    bool run_action(std::uint32_t b, const ScriptAction& action, bool first) {
        Entity& entity = entities_[b];
        Status& status = entity.status;
        const std::string name = ascii_lower(action.name);
        const auto& args = action.args;
        if (name == "wait") {
            if (!args.empty() && iequals(args[0], "random")) { // G_ScriptAction_Wait
                const int least = number(args, 1), most = number(args, 2);
                if (status.change_time + least > time_) return false;
                if (status.change_time + most < time_) return true;
                const int steps = static_cast<int>(static_cast<float>(wrap(static_cast<long long>(most) - least)) * 0.02f);
                if (steps == 0) {
                    fail(b, "The longest time must be more than 50 above the shortest. The game divides by zero here.");
                    return true;
                }
                return next_random(steps) == 0;
            }
            return static_cast<long long>(status.change_time) + number(args, 0) < time_;
        }
        if (name == "create" && time_ > 0) { // G_SpawnStringExt in g_spawn.c
            fail(b, "The game can only create something while the map starts. It stops here.");
            return true;
        }
        if (name == "trigger") {
            if (args.size() < 2) {
                fail(b, "trigger must have a name and an identifier. The game stops here.");
                return true;
            }
            return tell(b, args[0], args[1], true);
        }
        if (name == "accum" || name == "globalaccum") {
            const int limit = name == "accum" ? ScriptLimits::accum : ScriptLimits::globalaccum(options_.with.game);
            const int buffer = number(args, 0);
            if (args.empty() || buffer < 0 || buffer >= limit) {
                fail(b, "There is no number '" + (args.empty() ? std::string() : args[0]) + "'. The game stops here.");
                return true;
            }
            return compare(b, args, name == "accum" ? out_.numbers.accum[b][static_cast<std::size_t>(buffer)] : out_.numbers.global[static_cast<std::size_t>(buffer)], true);
        }
        if (name == "cvar") return args.empty() ? (fail(b, "cvar without a name. The game stops here."), true) : compare(b, args, out_.numbers.cvars[ascii_lower(args[0])], false);
        if (name == "abortifwarmup") {
            stop_ = options_.warmup;
            return true;
        }
        if (name == "abortifnotsingleplayer") {
            stop_ = true;
            return true;
        }
        if (name == "resetscript") return !first;
        if (name == "halt") {
            if (first) status.going = false, entity.move_end = time_;
            return !first;
        }
        if (name == "abortmove") {
            status.going = false;
            entity.move_end = time_;
            return true;
        }
        if (name == "gotomarker" || name == "followspline" || name == "followpath") {
            if (status.going) return false;
            if (!first) return entity.move_end <= time_;
            if (!status.first_call) return false; // it began in this frame already
            const bool curve = name != "gotomarker";
            const std::size_t at = curve ? (!args.empty() && (iequals(args[0], "accum") || iequals(args[0], "globalaccum")) ? 2 : 1) : 0;
            const std::string target = at < args.size() ? args[at] : "";
            int time = duration(b, target, real(args, at + 1), curve);
            const bool wait = has(args, "wait");
            if (!wait) time = (time + frame - 1) / frame * frame;
            entity.move_end = time_ + time;
            if (wait) return false;
            status.going = true;
            return true;
        }
        if (name == "faceangles") {
            if (first) entity.turn_end = time_ + (args.size() > 3 && iequals(args[3], "gototime") ? std::max(0, entity.move_end - time_) : number(args, 3));
            return !first && entity.turn_end <= time_;
        }
        if (name == "playanim") {
            const int frames = number(args, 1) - number(args, 0);
            if (frames <= 0) {
                fail(b, "The last frame must be higher than the first. The game stops here.");
                return true;
            }
            const auto looping = std::find_if(args.begin(), args.end(), [](const std::string& a) { return iequals(a, "looping"); });
            if (looping == args.end()) return status.change_time + frames * 1000 / 20 <= time_;
            if (looping + 1 == args.end() || iequals(*(looping + 1), "forever")) return true;
            if (iequals(*(looping + 1), "untilreachmarker")) return entity.move_end <= time_;
            return status.change_time + std::atoi((looping + 1)->c_str()) <= time_;
        }
        if (name == "wm_announce" || name == "wm_announce_icon") {
            step(SimStep::Kind::note, b, place(b), "Everyone reads: " + (args.empty() ? std::string() : args.back()));
            return true;
        }
        if (name == "wm_endround") {
            step(SimStep::Kind::note, b, place(b), "The round ends.");
            return true;
        }
        return true;
    }

    const Script& script_;
    const SimOptions& options_;
    std::vector<Entity> entities_;
    SimResult out_;
    int time_ = 0, depth_ = 0;
    std::uint32_t random_;
    std::size_t breaks_ = 0;
    bool stop_ = false;
};

} // namespace

const char* to_string(SimStep::Kind kind) {
    switch (kind) {
    case SimStep::Kind::event: return "event";
    case SimStep::Kind::unheard: return "unheard";
    case SimStep::Kind::action: return "action";
    case SimStep::Kind::waiting: return "waiting";
    case SimStep::Kind::finished: return "finished";
    case SimStep::Kind::resumed: return "resumed";
    case SimStep::Kind::discarded: return "discarded";
    case SimStep::Kind::stopped: return "stopped";
    case SimStep::Kind::note: return "note";
    case SimStep::Kind::error: return "error";
    }
    return "";
}

const SimNumbers& SimResult::at(std::size_t step) const {
    auto it = std::upper_bound(changes.begin(), changes.end(), step, [](std::size_t s, const auto& c) { return s < c.first; });
    return (it == changes.begin() ? it : it - 1)->second;
}

SimResult simulate_script(const Script& script, const SimOptions& options) { return Simulator(script, options).run(); }

} // namespace spline
