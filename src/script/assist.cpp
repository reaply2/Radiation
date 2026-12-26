#include "script/assist.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

namespace spline {

namespace {

using Words = std::vector<std::string>;

struct Token {
    enum class Kind { word, number, time, quoted, file } kind = Kind::word;
    std::string text;  // as typed
    std::string lower;
    double value = 0;  // numbers, and times in milliseconds
};

bool read_number(std::string_view text, double& out) {
    if (text.starts_with('+')) text.remove_prefix(1);
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc() && end == text.data() + text.size() && std::isfinite(out) && std::abs(out) < 1e9;
}

std::string whole(double v) { return std::to_string(static_cast<long long>(std::llround(v))); }

double unit_of(std::string_view word) {
    for (const std::string_view u : {"s", "sec", "secs", "second", "seconds"}) if (word == u) return 1000;
    for (const std::string_view u : {"ms", "millisecond", "milliseconds"}) if (word == u) return 1;
    for (const std::string_view u : {"min", "mins", "minute", "minutes"}) if (word == u) return 60000;
    return 0;
}

std::vector<Token> tokens_of(std::string_view text) {
    std::vector<Token> out;
    std::size_t i = 0;
    while (i < text.size() && out.size() < 64) {
        if (static_cast<unsigned char>(text[i]) <= ' ') {
            ++i;
            continue;
        }
        Token t;
        if (text[i] == '"' || (text[i] == '\'' && text.find('\'', i + 1) != std::string_view::npos)) {
            const char quote = text[i];
            const std::size_t end = std::min(text.find(quote, i + 1), text.size());
            t.kind = Token::Kind::quoted;
            t.text = text.substr(i + 1, end - i - 1);
            i = end + 1;
        } else {
            std::size_t end = i;
            // Signs stand alone, so that "hits>=3" is three words.
            const std::string_view signs = "=<>!";
            if (signs.find(text[i]) != std::string_view::npos) {
                while (end < text.size() && signs.find(text[end]) != std::string_view::npos) ++end;
            } else {
                while (end < text.size() && static_cast<unsigned char>(text[end]) > ' ' && signs.find(text[end]) == std::string_view::npos) ++end;
            }
            t.text = text.substr(i, end - i);
            i = end;
            while (t.text.size() > 1 && (t.text.back() == ',' || t.text.back() == ';' || t.text.back() == ':')) t.text.pop_back();
            const std::string lower = ascii_lower(t.text);
            const std::size_t digits = lower.find_last_of("0123456789.");
            double value = 0;
            if (read_number(lower, value)) t.kind = Token::Kind::number, t.value = value;
            else if (digits != std::string::npos && digits + 1 < lower.size() && unit_of(std::string_view(lower).substr(digits + 1)) > 0 && read_number(std::string_view(lower).substr(0, digits + 1), value)) {
                t.kind = Token::Kind::time, t.value = value * unit_of(std::string_view(lower).substr(digits + 1));
            } else if (lower.find('/') != std::string::npos || lower.ends_with(".wav") || lower.ends_with(".ogg")) t.kind = Token::Kind::file;
        }
        t.lower = ascii_lower(t.text);
        // "2 seconds"
        if (t.kind == Token::Kind::word && !out.empty() && out.back().kind == Token::Kind::number && unit_of(t.lower) > 0) {
            out.back().kind = Token::Kind::time;
            out.back().value *= unit_of(t.lower);
            continue;
        }
        out.push_back(std::move(t));
    }
    return out;
}

// Splits at "then" and at commas and full stops, outside of quotes.
std::vector<std::string> steps_of(std::string_view text) {
    std::vector<std::string> out(1);
    char quote = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quote) {
            if (c == quote) quote = 0;
        } else if (c == '"') quote = c;
        else {
            if (c == ',' || c == ';' || (c == '.' && (i + 1 == text.size() || text[i + 1] == ' '))) {
                out.emplace_back();
                continue;
            }
            const std::string next = ascii_lower(text.substr(i, 6));
            if (next.starts_with(" then ")) {
                // "and then" is one break
                if (out.back().size() >= 4 && ascii_lower(out.back()).ends_with(" and")) out.back().resize(out.back().size() - 4);
                out.emplace_back();
                i += 5;
                continue;
            }
        }
        out.back() += c;
    }
    std::erase_if(out, [](std::string& s) {
        while (!s.empty() && s.front() == ' ') s.erase(0, 1);
        while (!s.empty() && s.back() == ' ') s.pop_back();
        if (ascii_lower(s).starts_with("then ")) s.erase(0, 5);
        return s.empty();
    });
    if (out.size() > 12) out.resize(12);
    return out;
}

const NodeOffer* offer_of(const std::vector<NodeOffer>& offers, NodeKind kind, std::string_view name, std::string_view word = {}) {
    for (const NodeOffer& o : offers) {
        if (o.kind != kind || !iequals(o.name, name)) continue;
        if (word.empty() || std::any_of(o.settings.begin(), o.settings.end(), [&](const ScriptArg& a) { return a.type == ArgType::word && !a.words.empty() && a.words[0] == word; })) return &o;
    }
    return nullptr;
}

NodeOffer with_args(const NodeOffer& offer, Words args) {
    NodeOffer out = offer;
    out.args = std::move(args);
    return out;
}

// "is", "more than", ">=" from here on. Moves past it.
std::string comparison(const std::vector<Token>& t, std::size_t& at) {
    static const std::vector<std::pair<const char*, const char*>> ways{
        {"is not", "!="}, {"is more than", ">"}, {"is greater than", ">"}, {"is over", ">"}, {"is less than", "<"}, {"is under", "<"}, {"is below", "<"}, {"is at least", ">="}, {"is at most", "<="}, {"is", "=="},
        {"more than", ">"}, {"greater than", ">"}, {"over", ">"}, {"less than", "<"}, {"under", "<"}, {"below", "<"}, {"at least", ">="}, {"at most", "<="}, {"equals", "=="}, {"reaches", ">="},
        {"==", "=="}, {"=", "=="}, {"!=", "!="}, {">=", ">="}, {"=>", ">="}, {"<=", "<="}, {"=<", "<="}, {">", ">"}, {"<", "<"}};
    for (const auto& [words, sign] : ways) {
        const Words list = split_script_words(words);
        if (at + list.size() > t.size()) continue;
        bool fits = true;
        for (std::size_t i = 0; i < list.size(); ++i) fits = fits && t[at + i].kind != Token::Kind::quoted && t[at + i].lower == list[i];
        if (!fits) continue;
        at += list.size();
        return sign;
    }
    return {};
}

class Reader {
public:
    Reader(const std::vector<NodeOffer>& offers, const AssistPlace& place) : offers_(offers), place_(place) {}

    bool sure = false; // more than a search was understood

    std::optional<NodeOffer> step(const std::string& text) {
        const std::vector<Token> t = tokens_of(text);
        if (t.empty()) return std::nullopt;
        if (auto o = special(t)) {
            sure = true;
            return o;
        }
        return general(text, t);
    }

private:
    // The name of a number at this place, in one word or several.
    std::string number_at(const std::vector<Token>& t, std::size_t& at) const {
        if (!place_.graph) return {};
        std::string joined;
        std::string best;
        std::size_t end = at;
        for (std::size_t n = 0; n < 4 && at + n < t.size() && t[at + n].kind == Token::Kind::word; ++n) {
            joined += (n ? "_" : "") + t[at + n].lower;
            const std::string_view name = joined.starts_with('$') ? std::string_view(joined).substr(1) : std::string_view(joined);
            if (const GraphVariable* v = place_.graph->variable(name)) best = "$" + v->name, end = at + n + 1;
        }
        at = end;
        return best;
    }

    // "hits is 3 and power > 0"
    std::optional<std::pair<Words, bool>> conditions(const std::vector<Token>& t, std::size_t& at) const {
        Words out;
        bool any = false;
        while (true) {
            const std::string number = number_at(t, at);
            if (number.empty()) return std::nullopt;
            const std::string is = comparison(t, at);
            if (is.empty() || at >= t.size() || t[at].kind != Token::Kind::number) return std::nullopt;
            out.insert(out.end(), {number, is, whole(t[at++].value)});
            if (at >= t.size() || out.size() >= 24 || (t[at].lower != "and" && t[at].lower != "or")) break;
            any |= t[at++].lower == "or";
        }
        return std::pair{std::move(out), any};
    }

    std::optional<NodeOffer> flow(const char* name, Words args) const {
        const NodeOffer* o = offer_of(offers_, NodeKind::flow, name);
        return o ? std::optional(with_args(*o, std::move(args))) : std::nullopt;
    }

    std::optional<NodeOffer> change(const std::string& number, const char* word, const std::string& value) const {
        const GraphVariable* v = place_.graph->variable(number.substr(1));
        const NodeOffer* o = offer_of(offers_, NodeKind::action, v && v->owner.empty() ? "globalaccum" : "accum", word);
        return o ? std::optional(with_args(*o, {number, word, value})) : std::nullopt;
    }

    std::optional<NodeOffer> special(const std::vector<Token>& t) const {
        const auto is = [&](std::size_t i, std::string_view word) { return i < t.size() && t[i].kind == Token::Kind::word && t[i].lower == word; };
        const auto number = [&](std::size_t i) { return i < t.size() && t[i].kind == Token::Kind::number; };
        std::size_t at = 1;
        if (is(0, "if")) {
            if (auto c = conditions(t, at); c && at == t.size()) {
                if (c->first.size() == 3) return flow("branch", c->first);
                c->first.insert(c->first.begin(), c->second ? "any" : "all");
                return flow("check", c->first);
            }
        }
        at = 2;
        if (is(0, "wait") && (is(1, "until") || is(1, "for"))) {
            if (auto c = conditions(t, at); c && c->first.size() == 3 && at == t.size()) {
                c->first.push_back("500");
                return flow("until", c->first);
            }
        }
        if (is(0, "repeat") || is(0, "loop")) {
            std::string times, pause = "1000";
            for (std::size_t i = 1; i < t.size(); ++i) {
                if (number(i) && times.empty()) times = whole(t[i].value);
                else if (is(i, "forever")) times = "forever";
                else if (t[i].kind == Token::Kind::time) pause = whole(std::max(t[i].value, 50.0));
                else if (!is(i, "times") && !is(i, "every") && !is(i, "with")) return std::nullopt;
            }
            if (times.empty() && t.size() > 1) times = "forever";
            if (!times.empty()) return flow("loop", {times, pause});
        }
        // "25% chance", "by chance 25"
        for (std::size_t i = 0; i < t.size(); ++i) {
            double percent = 0;
            const bool sign = t[i].lower.size() > 1 && t[i].lower.ends_with('%') && read_number(std::string_view(t[i].lower).substr(0, t[i].lower.size() - 1), percent);
            const bool chance = std::any_of(t.begin(), t.end(), [](const Token& x) { return x.lower == "chance"; });
            if (!sign && chance && number(i)) percent = t[i].value;
            else if (!sign) continue;
            if (chance && percent >= 0 && percent <= 100) return flow("chance", {whole(percent)});
        }
        // "hits = 3", "set hits to 3", "add 2 to hits", "hits + 1"
        if (is(0, "set")) {
            at = 1;
            const std::string name = number_at(t, at);
            if (is(at, "to") || is(at, "=")) ++at;
            if (!name.empty() && number(at) && at + 1 == t.size()) return change(name, "set", whole(t[at].value));
        }
        if ((is(0, "add") || is(0, "subtract")) && number(1) && (is(2, "to") || is(2, "from"))) {
            at = 3;
            const std::string name = number_at(t, at);
            if (!name.empty() && at == t.size()) return change(name, "inc", whole(is(0, "add") ? t[1].value : -t[1].value));
        }
        at = 0;
        if (const std::string name = number_at(t, at); !name.empty()) {
            if (is(at, "=") && number(at + 1) && at + 2 == t.size()) return change(name, "set", whole(t[at + 1].value));
            double by = 0;
            if (is(at, "++") && at + 1 == t.size()) return change(name, "inc", "1");
            if (is(at, "--") && at + 1 == t.size()) return change(name, "inc", "-1");
            if ((is(at, "+") || is(at, "-")) && number(at + 1) && at + 2 == t.size()) return change(name, "inc", whole(is(at, "+") ? t[at + 1].value : -t[at + 1].value));
            if (at + 1 == t.size() && t[at].text.size() > 1 && (t[at].text[0] == '+' || t[at].text[0] == '-') && read_number(t[at].text, by)) return change(name, "inc", whole(by));
        }
        return std::nullopt;
    }

    struct Value {
        std::size_t from, count; // tokens
        std::string text;
        const Token* token = nullptr; // for numbers, times, texts and files
        std::set<ArgType> types;      // for names
    };

    std::vector<Value> names_in(const std::vector<Token>& t) const {
        std::map<std::string, std::pair<std::string, std::set<ArgType>>> known;
        const auto know = [&](const std::string& name, ArgType type) {
            auto& [text, types] = known[ascii_lower(name)];
            if (text.empty()) text = name;
            types.insert(type);
        };
        if (place_.names) {
            for (const auto& n : place_.names->targetnames) {
                know(n.name, ArgType::entity), know(n.name, ArgType::marker);
            }
            for (const auto& n : place_.names->speakers) know(n.name, ArgType::speaker);
            for (const auto& n : place_.names->objectives) know(n.name, ArgType::goal);
            for (const auto& n : place_.names->scriptnames) know(n.name, ArgType::scriptname);
            for (const auto& n : place_.names->splines) know(n.name, ArgType::spline);
            for (const auto& n : place_.names->spawn_areas) know(n.name, ArgType::spawnarea);
        }
        if (place_.graph) {
            for (const Graph::NodePtr& n : place_.graph->nodes) {
                if (n->kind != NodeKind::event) continue;
                know(n->block, ArgType::scriptname);
                if (iequals(n->name, "trigger") && !n->args.empty()) know(n->args[0], ArgType::trigger);
            }
            for (const GraphVariable& v : place_.graph->variables) know(v.name, v.owner.empty() ? ArgType::globalaccum : ArgType::accum);
        }
        std::vector<Value> out;
        for (std::size_t i = 0; i < t.size();) {
            std::optional<Value> best;
            for (std::size_t n = 1; n <= 4 && i + n <= t.size(); ++n) {
                if (t[i + n - 1].kind == Token::Kind::quoted || t[i + n - 1].kind == Token::Kind::time) break;
                for (const char* join : {"_", "", " "}) {
                    std::string name;
                    for (std::size_t k = 0; k < n; ++k) name += (k ? join : "") + t[i + k].lower;
                    if (const auto it = known.find(name); it != known.end() && !name.empty()) {
                        const bool number = it->second.second.contains(ArgType::accum) || it->second.second.contains(ArgType::globalaccum);
                        best = Value{i, n, (number ? "$" : "") + it->second.first, nullptr, it->second.second};
                    }
                }
            }
            i += best ? best->count : 1;
            if (best) out.push_back(std::move(*best));
        }
        return out;
    }

    static bool takes(const ScriptArg& arg, const Value& v, std::string& text) {
        text = v.text;
        if (!v.token) return v.types.contains(arg.type);
        const Token& t = *v.token;
        switch (arg.type) {
        case ArgType::milliseconds:
            if (t.kind == Token::Kind::time) text = whole(t.value);
            // Nobody waits 5 milliseconds.
            else if (t.kind == Token::Kind::number) text = whole(t.value < 50 ? t.value * 1000 : t.value);
            else return false;
            return t.value >= 0;
        case ArgType::integer:
        case ArgType::bit:
        case ArgType::objective:
        case ArgType::accum:
        case ArgType::globalaccum:
            text = whole(t.value);
            return t.kind == Token::Kind::number && t.value == std::floor(t.value);
        case ArgType::number: return t.kind == Token::Kind::number;
        case ArgType::sound:
        case ArgType::model:
        case ArgType::shader: return t.kind == Token::Kind::file || t.kind == Token::Kind::quoted;
        case ArgType::message:
        case ArgType::rest:
        case ArgType::text: return t.kind == Token::Kind::quoted;
        default: return false;
        }
    }

    std::optional<NodeOffer> general(const std::string& text, const std::vector<Token>& t) {
        std::vector<Value> names = names_in(t);
        std::vector<Value> values;
        for (std::size_t i = 0; i < t.size(); ++i) {
            const auto name = std::find_if(names.begin(), names.end(), [&](const Value& v) { return i >= v.from && i < v.from + v.count; });
            if (name != names.end()) {
                if (i == name->from) values.push_back(*name);
            } else if (t[i].kind != Token::Kind::word) values.push_back({i, 1, t[i].text, &t[i], {}});
        }
        // The first word says what to do, also when something in the map is called so.
        std::string query, without; // without the names of teams
        const bool waits = t.size() > 2 && t.back().lower == "wait" && t[t.size() - 2].lower == "and"; // belongs to the move
        for (std::size_t i = 0; i < t.size() - (waits ? 2 : 0); ++i) {
            const bool taken = std::any_of(values.begin(), values.end(), [&](const Value& v) { return i >= v.from && i < v.from + v.count; });
            if (taken && (i != 0 || values[0].token)) continue;
            query += (query.empty() ? "" : " ") + t[i].text;
            if (t[i].lower != "axis" && t[i].lower != "allies" && t[i].lower != "allied") without += (without.empty() ? "" : " ") + t[i].text;
        }
        const std::string verb = t[0].lower;
        static const std::set<std::string> talk{"announce", "say", "tell", "print", "message", "show"};
        const bool speaks = talk.contains(verb) && t.size() > 1;
        std::vector<const NodeOffer*> found = search_nodes(offers_, without.empty() ? query : without);
        if (without != query) {
            for (const NodeOffer* o : search_nodes(offers_, query)) {
                if (found.size() < 6 && std::find(found.begin(), found.end(), o) == found.end()) found.push_back(o);
            }
        }
        if (found.empty()) return std::nullopt;
        if (found.size() > 8) found.resize(8);
        // "tell the gate open" runs a script, "announce the gate is open" shows a text.
        if ((verb == "announce" || verb == "say") && speaks) {
            if (const NodeOffer* o = offer_of(offers_, NodeKind::action, "wm_announce")) found.insert(found.begin(), o);
        } else if ((verb == "tell" || verb == "trigger" || verb == "call" || verb == "run") && !values.empty() && values[0].types.contains(ArgType::scriptname)) {
            if (const NodeOffer* o = offer_of(offers_, NodeKind::action, "trigger")) found.insert(found.begin(), o);
        }
        std::optional<NodeOffer> best;
        double score = -1e9;
        std::size_t filled_best = 0;
        for (std::size_t rank = 0; rank < found.size(); ++rank) {
            NodeOffer o = *found[rank];
            std::vector<bool> set(o.settings.size()), used(values.size());
            std::size_t filled = 0;
            o.args.resize(std::max(o.args.size(), o.kind == NodeKind::flow ? o.settings.size() : 0));
            const auto fill = [&](std::size_t place, const std::string& value) {
                while (o.args.size() <= place) o.args.push_back(o.settings[o.args.size()].preset);
                o.args[place] = value;
                set[place] = true;
                ++filled;
            };
            for (std::size_t v = 0; v < values.size(); ++v) {
                for (std::size_t s = 0; s < o.settings.size(); ++s) {
                    std::string value;
                    if (set[s] || !takes(o.settings[s], values[v], value)) continue;
                    fill(s, value);
                    used[v] = true;
                    break;
                }
            }
            const bool named = filled > 0;
            // Words for teams and fixed choices.
            for (std::size_t i = 1; i < t.size(); ++i) {
                if (t[i].kind != Token::Kind::word) continue;
                for (std::size_t s = 0; s < o.settings.size(); ++s) {
                    if (set[s]) continue;
                    const ScriptArg& a = o.settings[s];
                    if ((a.type == ArgType::team || (a.type == ArgType::choice && a.text.starts_with("0 is Axis"))) && (t[i].lower == "axis" || t[i].lower == "allies" || t[i].lower == "allied")) fill(s, t[i].lower == "axis" ? "0" : "1");
                    else if (a.type == ArgType::choice && std::find(a.words.begin(), a.words.end(), t[i].lower) != a.words.end()) fill(s, t[i].lower);
                    else continue;
                    break;
                }
            }
            for (std::size_t s = 0; s < o.settings.size(); ++s) {
                if (set[s]) continue;
                const ScriptArg& a = o.settings[s];
                if (speaks && filled == 0 && (a.type == ArgType::message || a.type == ArgType::rest)) {
                    const std::size_t at = text.find(t[0].text) + t[0].text.size();
                    std::string rest = text.substr(std::min(text.find_first_not_of(' ', at), text.size()));
                    // "show a message Hello" means Hello, and without a text there is one to see that it works.
                    for (const std::string_view noun : {"a message", "the message", "message", "a text", "the text", "text"}) {
                        if (!ascii_lower(rest).starts_with(noun) || (rest.size() > noun.size() && rest[noun.size()] != ' ' && rest[noun.size()] != ':')) continue;
                        const std::size_t from = rest.find_first_not_of(" :", noun.size());
                        rest = from == std::string::npos ? "Your message" : rest.substr(from);
                        break;
                    }
                    fill(s, rest);
                    std::fill(used.begin(), used.end(), true);
                } else if (a.type == ArgType::trigger && named && s > 0) {
                    // A new name for what the other one should do: "tell the gate close".
                    for (std::size_t i = t.size(); i-- > 1;) {
                        const bool taken = std::any_of(values.begin(), values.end(), [&](const Value& v) { return i >= v.from && i < v.from + v.count; });
                        if (taken || t[i].kind != Token::Kind::word || t[i].lower == "the" || t[i].lower == "to") continue;
                        fill(s, t[i].text);
                        break;
                    }
                }
            }
            if (o.kind == NodeKind::event && o.name == "trigger" && o.settings.empty()) filled = 0;
            const auto lost = static_cast<double>(std::count(used.begin(), used.end(), false));
            const double now = static_cast<double>(filled) * 3 - lost * 4 - static_cast<double>(rank) * 1.5;
            if (now > score) score = now, best = std::move(o), filled_best = filled;
        }
        if (best && filled_best > 0) {
            sure = true;
            // "and wait" at the end of a move
            const ActionInfo* info = place_.catalogue && best->kind == NodeKind::action ? place_.catalogue->action(best->name) : nullptr;
            if (info && waits && info->option("wait")) best->args.push_back("wait");
        }
        return best;
    }

    const std::vector<NodeOffer>& offers_;
    const AssistPlace& place_;
};

// What often follows what. Names of nodes, and a word after a space for one of
// their forms. From how the pieces work together in the game, not from a script
// of anybody. A test checks that all of them exist.
const std::map<std::string, Words>& habits() {
    static const std::map<std::string, Words> table{
        {"spawn", {"wait", "setstate", "accum set", "globalaccum set", "wm_set_round_timelimit", "wm_number_of_objectives", "wm_setwinner", "trigger"}},
        {"trigger", {"wait", "gotomarker", "playsound", "branch", "alertentity", "setstate", "wm_announce", "trigger"}},
        {"dynamited", {"wm_announce", "playsound", "wait", "trigger"}},
        {"defused", {"wm_announce", "playsound", "trigger"}},
        {"death", {"trigger", "wm_announce", "alertentity", "setstate", "wm_objective_status", "globalaccum inc"}},
        {"destroyed", {"trigger", "wm_announce", "setstate", "alertentity", "wm_objective_status"}},
        {"built", {"wm_announce", "setstate", "trigger", "wm_objective_status", "globalaccum set"}},
        {"buildstart", {"setstate", "wm_announce", "playsound"}},
        {"decayed", {"setstate", "wm_announce"}},
        {"activate", {"gotomarker", "trigger", "playsound", "branch", "wait"}},
        {"pain", {"playsound", "setstate", "trigger", "counter"}},
        {"rebirth", {"trigger", "wm_announce", "setstate"}},
        {"mg42", {"trigger", "playsound"}},
        {"player_spawned", {"wait", "big_message", "wm_announce", "sound_all", "cooldown", "trigger"}},
        {"player_near", {"cooldown", "wm_announce", "sound_at", "trigger", "explosion", "once"}},
        {"thing_used", {"in_turns", "counter", "trigger", "wm_announce", "sound_all"}},
        {"every", {"trigger", "wm_announce", "random", "chance", "sound_all"}},
        {"after", {"wm_announce", "trigger", "countdown", "sound_all"}},
        {"number_becomes", {"win", "wm_announce", "trigger", "sound_all"}},
        {"wait", {"trigger", "gotomarker", "playsound", "wm_announce", "alertentity", "setstate"}},
        {"gotomarker", {"wait", "playsound", "gotomarker", "trigger", "faceangles"}},
        {"faceangles", {"wait", "playsound", "faceangles", "trigger"}},
        {"followspline", {"followspline", "trigger", "playsound", "wait"}},
        {"playsound", {"wait", "gotomarker", "wm_announce", "trigger"}},
        {"alertentity", {"wait", "trigger", "wm_announce", "playsound"}},
        {"setstate", {"setstate", "wait", "trigger", "wm_announce"}},
        {"wm_announce", {"wm_objective_status", "playsound", "trigger", "wait", "wm_addteamvoiceannounce"}},
        {"wm_objective_status", {"wm_objective_status", "wm_announce", "trigger", "wm_setwinner"}},
        {"wm_setwinner", {"wm_endround", "wm_announce"}},
        {"wm_set_round_timelimit", {"wm_number_of_objectives", "wm_set_defending_team", "wm_setwinner"}},
        {"wm_number_of_objectives", {"wm_objective_status", "wm_set_defending_team", "wm_setwinner"}},
        {"accum", {"branch", "switch", "accum inc", "trigger", "wait"}},
        {"globalaccum", {"branch", "switch", "globalaccum inc", "trigger", "wait"}},
        {"branch", {"trigger", "wm_announce", "accum set", "wm_setwinner", "gotomarker"}},
        {"check", {"trigger", "wm_announce", "wm_setwinner"}},
        {"switch", {"trigger", "gotomarker", "wm_announce"}},
        {"until", {"trigger", "gotomarker", "wm_announce"}},
        {"all", {"wm_setwinner", "wm_announce", "trigger", "alertentity"}},
        {"counter", {"trigger", "wm_announce", "alertentity", "setstate"}},
        {"once", {"wm_announce", "trigger", "playsound"}},
        {"gate", {"trigger", "gotomarker", "playsound"}},
        {"loop", {"playsound", "alertentity", "setstate", "gotomarker"}},
        {"random", {"playsound", "gotomarker", "trigger"}},
        {"chance", {"playsound", "alertentity", "trigger"}},
        {"sequence", {"trigger", "wait", "playsound"}},
        {"", {"wait", "trigger", "wm_announce", "playsound"}},
    };
    return table;
}

// Events by the class of what the script belongs to.
Words events_for(std::string_view classname, std::string_view block) {
    const auto is = [&](const char* name) { return iequals(classname, name); };
    if (iequals(block, "game_manager")) return {"spawn", "player_spawned", "every", "after", "number_becomes", "trigger"};
    if (iequals(block, "player") || iequals(block, map_event_block)) return {"player_spawned", "player_near", "thing_used", "every", "after", "number_becomes"};
    if (is("func_constructible")) return {"spawn", "built", "death", "buildstart", "decayed", "trigger"};
    if (is("func_explosive")) return {"spawn", "death", "defused", "trigger"};
    if (is("trigger_objective_info")) return {"spawn", "dynamited", "destroyed", "death", "trigger"};
    if (is("script_mover")) return {"spawn", "trigger", "death", "pain", "rebirth", "mg42"};
    // Only these get activate, see multi_trigger in g_trigger.c and use_invisible_user in g_mover.c.
    if (is("func_invisible_user") || is("trigger_multiple") || is("trigger_once")) return {"activate", "spawn", "trigger"};
    if (is("trigger_flagonly") || is("trigger_flagonly_multiple")) return {"death", "spawn", "trigger"};
    if (is("func_button")) return {"thing_used", "spawn", "trigger"};
    if (is("func_door") || is("func_door_rotating")) return {"spawn", "trigger", "thing_used"};
    if (is("misc_mg42") || is("misc_aagun")) return {"spawn", "death", "trigger"};
    if (is("team_WOLF_checkpoint")) return {"trigger axis_capture", "trigger allied_capture", "spawn"};
    if (is("team_CTF_redflag") || is("team_CTF_blueflag")) return {"trigger stolen", "trigger returned", "trigger captured", "trigger dropped", "spawn"};
    return {"spawn", "player_spawned", "player_near", "trigger", "thing_used", "death"};
}

bool can_be_empty(ArgType type) { return type != ArgType::entity && type != ArgType::marker && type != ArgType::scriptname && type != ArgType::trigger && type != ArgType::spline && type != ArgType::speaker && type != ArgType::spawnarea && type != ArgType::goal && type != ArgType::variable && type != ArgType::sound; }

} // namespace

std::vector<std::string> usual_events(std::string_view classname, std::string_view block) {
    std::vector<std::string> out;
    for (const std::string& name : events_for(classname, block)) if (!map_event(name)) out.push_back(name);
    return out;
}

std::vector<std::string> usual_actions(std::string_view after) {
    const auto it = habits().find(ascii_lower(after));
    const auto& list = it != habits().end() ? it->second : habits().at("");
    return {list.begin(), list.end()};
}

std::vector<NodeOffer> understand(const std::vector<NodeOffer>& offers, std::string_view text, const AssistPlace& place) {
    if (text.size() > 600) return {};
    std::vector<NodeOffer> out;
    Reader reader(offers, place);
    const std::vector<std::string> steps = steps_of(text);
    for (const std::string& step : steps) {
        auto offer = reader.step(step);
        // An event begins a chain, it cannot stand inside one.
        if (!offer || (offer->kind == NodeKind::event && (!out.empty() || place.from))) return {};
        fill_in(*offer, place);
        out.push_back(std::move(*offer));
    }
    if (out.size() < 2 && !reader.sure) out.clear();
    return out;
}

// Whether a node needs something that this map does not have.
static bool lacks(const NodeOffer& o, const AssistPlace& place) {
    if (!place.names || o.kind != NodeKind::action) return false;
    const MapNames& map = *place.names;
    return std::any_of(o.settings.begin(), o.settings.end(), [&](const ScriptArg& a) {
        if (a.optional) return false;
        switch (a.type) {
        case ArgType::spline: return map.splines.empty();
        case ArgType::speaker: return map.speakers_known && map.speakers.empty();
        case ArgType::entity:
        case ArgType::marker:
            return std::none_of(map.targetnames.begin(), map.targetnames.end(), [&](const auto& n) {
                if (a.type == ArgType::marker && !n.classname.starts_with("path_corner") && n.classname != "info_train_spline_control") return false;
                return !place.catalogue || !unfit(*place.catalogue, map, o.name, n.name);
            });
        default: return false;
        }
    });
}

std::vector<const NodeOffer*> usually_next(const std::vector<NodeOffer>& offers, const AssistPlace& place, bool events) {
    std::vector<const NodeOffer*> out;
    const auto take = [&](const std::string& what) {
        const std::size_t space = what.find(' ');
        const std::string name = what.substr(0, space), word = space == std::string::npos ? "" : what.substr(space + 1);
        for (const NodeOffer& o : offers) {
            if (o.name != name || (o.kind == NodeKind::event) != events || o.kind == NodeKind::call) continue;
            if (!word.empty() && (o.args.empty() || std::find(o.args.begin(), o.args.end(), word) == o.args.end())) continue;
            if (events && word.empty() && !o.args.empty() && o.settings.empty()) continue; // one that the game sends
            if (std::find(out.begin(), out.end(), &o) == out.end() && out.size() < 7 && !lacks(o, place)) out.push_back(&o);
            return;
        }
    };
    if (events) {
        std::string classname;
        if (place.names) {
            for (const auto& n : place.names->scriptnames) {
                if (iequals(n.name, place.block)) classname = n.classname;
            }
        }
        for (const std::string& name : events_for(classname, place.block)) {
            const bool has = place.graph && !name.starts_with("trigger") && std::any_of(place.graph->nodes.begin(), place.graph->nodes.end(), [&](const Graph::NodePtr& n) { return n->kind == NodeKind::event && iequals(n->block, place.block) && iequals(n->name, name); });
            if (!has) take(name);
        }
        return out;
    }
    const GraphNode* from = place.graph ? place.graph->find(place.from) : nullptr;
    while (from && from->kind == NodeKind::reroute) {
        const auto w = std::find_if(place.graph->wires.begin(), place.graph->wires.end(), [&](const GraphWire& x) { return x.to == from->id; });
        from = w == place.graph->wires.end() || w->from == from->id ? nullptr : place.graph->find(w->from);
        if (from && from->kind == NodeKind::reroute) break;
    }
    const std::string key = from ? ascii_lower(from->name) : "";
    // What this script did there before counts most.
    if (from && place.graph) {
        std::unordered_map<NodeId, const GraphNode*> known;
        for (const Graph::NodePtr& n : place.graph->nodes) known[n->id] = n.get();
        std::map<std::string, int> count;
        for (const GraphWire& w : place.graph->wires) {
            const auto a = known.find(w.from), b = known.find(w.to);
            if (a == known.end() || b == known.end() || a->second->kind != from->kind || !iequals(a->second->name, from->name)) continue;
            if (b->second->kind != NodeKind::action && b->second->kind != NodeKind::flow) continue;
            const bool counts = (iequals(b->second->name, "accum") || iequals(b->second->name, "globalaccum")) && b->second->args.size() > 1;
            ++count[ascii_lower(b->second->name) + (counts ? " " + ascii_lower(b->second->args[1]) : "")];
        }
        std::vector<std::pair<int, std::string>> order;
        for (const auto& [name, n] : count) {
            if (n >= 2) order.emplace_back(-n, name);
        }
        std::sort(order.begin(), order.end());
        for (std::size_t i = 0; i < order.size() && i < 3; ++i) take(order[i].second);
    }
    const auto it = habits().find(key);
    for (const std::string& name : it != habits().end() ? it->second : habits().at("")) take(name);
    return out;
}

void fill_in(NodeOffer& offer, const AssistPlace& place) {
    if (!place.graph || !place.catalogue || offer.kind == NodeKind::comment || offer.kind == NodeKind::frame) return;
    // The nodes before this one, from the last to the first.
    std::vector<const GraphNode*> before;
    std::unordered_map<NodeId, NodeId> back;
    for (const GraphWire& w : place.graph->wires) back.try_emplace(w.to, w.from);
    for (NodeId id = place.from; id != 0 && before.size() < 200;) {
        const GraphNode* n = place.graph->find(id);
        if (!n || std::find(before.begin(), before.end(), n) != before.end()) break;
        before.push_back(n);
        const auto it = back.find(id);
        id = it == back.end() ? 0 : it->second;
    }
    const std::string block = !before.empty() && before.back()->kind == NodeKind::event ? before.back()->block : place.block;
    for (std::size_t i = 0; i < offer.settings.size(); ++i) {
        const ScriptArg& arg = offer.settings[i];
        if (can_be_empty(arg.type) || (i < offer.args.size() && !offer.args[i].empty()) || (arg.optional && i >= offer.args.size())) continue;
        std::string value;
        if (arg.type == ArgType::variable) {
            // The number that was just changed, or the only one.
            for (const GraphNode* n : before) {
                const bool number = n->kind == NodeKind::flow || iequals(n->name, "accum") || iequals(n->name, "globalaccum");
                for (const std::string& a : n->args) {
                    if (value.empty() && number && a.starts_with("$") && place.graph->variable(a.substr(1))) value = a;
                }
            }
            if (value.empty() && place.graph->variables.size() == 1) value = "$" + place.graph->variables[0].name;
        } else {
            for (const GraphNode* n : before) {
                const ActionInfo* info = n->kind == NodeKind::action && value.empty() && arg.type != ArgType::trigger && arg.type != ArgType::sound ? place.catalogue->action(n->name) : nullptr;
                if (!info || info->keys) continue;
                for (const ReadArgs::Part& p : ScriptCatalogue::read_args(*info, n->args).parts) {
                    if (p.arg && p.arg->type == arg.type && p.place < n->args.size() && value.empty()) value = n->args[p.place];
                }
            }
            const auto only = [&](const std::vector<MapNames::Named>& list, std::string_view classname = {}) {
                std::set<std::string> names;
                for (const auto& n : list) {
                    if (!classname.empty() && !iequals(n.classname, classname)) continue;
                    // Never fill in what stops the game.
                    if (&list == &place.names->targetnames && offer.kind == NodeKind::action && unfit(*place.catalogue, *place.names, offer.name, n.name)) continue;
                    names.insert(n.name);
                }
                if (value.empty() && names.size() == 1) value = *names.begin();
            };
            if (place.names) {
                if (arg.type == ArgType::marker) only(place.names->targetnames, "path_corner");
                if (arg.type == ArgType::entity) only(place.names->targetnames);
                if (arg.type == ArgType::spline) only(place.names->splines);
                if (arg.type == ArgType::spawnarea) only(place.names->spawn_areas);
                if (arg.type == ArgType::speaker) only(place.names->speakers);
                if (arg.type == ArgType::goal) only(place.names->objectives);
            }
            if (arg.type == ArgType::trigger) {
                std::set<std::string> heard, told;
                const std::string who = offer.kind == NodeKind::event ? place.block : i > 0 && i - 1 < offer.args.size() ? offer.args[i - 1] : "";
                const std::string target = iequals(who, "self") ? block : who;
                for (const Graph::NodePtr& n : place.graph->nodes) {
                    if (n->kind == NodeKind::event && iequals(n->name, "trigger") && iequals(n->block, target) && !n->args.empty()) heard.insert(n->args[0]);
                    if (n->kind == NodeKind::action && iequals(n->name, "trigger") && n->args.size() > 1 && iequals(n->args[0], target)) told.insert(n->args[1]);
                }
                // An event takes the name that is sent and that nobody hears yet.
                if (offer.kind == NodeKind::event) {
                    std::erase_if(told, [&](const std::string& name) { return heard.contains(name); });
                    if (!told.empty()) value = *told.begin();
                } else if (heard.size() == 1) value = *heard.begin();
            }
        }
        if (value.empty()) continue;
        while (offer.args.size() <= i) offer.args.push_back(offer.settings[offer.args.size()].preset);
        offer.args[i] = value;
    }
}

// ---- Fixes

std::string fix_label(const GraphProblem& p) {
    using Kind = ScriptFix::Kind;
    switch (p.fix.kind) {
    case Kind::none: return {};
    case Kind::name:
        if (map_event(p.fix.to)) return p.node ? "Use the one that works" : "";
        [[fallthrough]];
    case Kind::value: return p.node ? "Change to \"" + p.fix.to + "\"" : "";
    case Kind::remove_value: return p.node ? "Remove \"" + p.fix.from + "\"" : "";
    case Kind::add_event: return "Add that event";
    case Kind::wait_before: return p.node ? "Wait a second before it" : "";
    case Kind::to_top: return p.node ? "Move it to the top" : "";
    case Kind::add_brackets: return p.node ? "Add the brackets" : "";
    case Kind::add_wait: return p.fix_node ? "Let the move before wait" : "";
    case Kind::remove_node: return p.node ? "Delete it" : "";
    case Kind::add_number: return "Make the number \"" + p.fix.to + "\"";
    case Kind::share_number: return "Let all scripts share it";
    }
    return {};
}

// Puts the nodes of an event below each other, as far as it is one line.
static void arrange_chain(Graph& graph, NodeId event) {
    float y = graph.find(event)->y;
    const float x = graph.find(event)->x;
    std::size_t steps = 0;
    for (NodeId id = event; id && steps++ <= graph.nodes.size(); id = graph.next(id)) {
        GraphNode* n = graph.change(id);
        n->x = x, n->y = y;
        y += node_size(*n).h + 22;
        if (output_count(*n) > 1) break;
    }
}

Result<NodeId> apply_fix(Graph& graph, const GraphProblem& p) {
    using Kind = ScriptFix::Kind;
    const auto refuse = [] { return Error{ErrorCode::invalid_argument, "this is not there any more.", {}, "The script changed since. Look at the list again."}; };
    const GraphNode* node = graph.find(p.node);
    switch (p.fix.kind) {
    case Kind::none: return refuse();
    case Kind::name:
        if (!node) return refuse();
        graph.change(p.node)->name = p.fix.to;
        if (const FlowNode* e = map_event(p.fix.to)) {
            GraphNode* n = graph.change(p.node);
            n->block = map_event_block, n->copy = 0, n->origin.reset(), n->args.clear();
            for (const ScriptArg& a : e->settings) n->args.push_back(a.preset);
        }
        return p.node;
    case Kind::value:
    case Kind::remove_value: {
        if (!node) return refuse();
        auto at = std::find_if(node->args.begin(), node->args.end(), [&](const std::string& a) { return iequals(a, p.fix.from); });
        // The same value may stand in more than one place.
        if (p.fix.arg >= 0 && static_cast<std::size_t>(p.fix.arg) < node->args.size() && iequals(node->args[static_cast<std::size_t>(p.fix.arg)], p.fix.from)) at = node->args.begin() + p.fix.arg;
        if (at == node->args.end()) return refuse();
        const std::ptrdiff_t i = at - node->args.begin();
        Words& args = graph.change(p.node)->args;
        if (p.fix.kind == Kind::value) args[static_cast<std::size_t>(i)] = p.fix.to;
        else args.erase(args.begin() + i);
        return p.node;
    }
    case Kind::add_event: {
        GraphNode event;
        event.kind = NodeKind::event;
        const Words words = split_script_words(p.fix.from);
        event.name = words.empty() ? "trigger" : words[0];
        // A name with spaces is one setting.
        if (const std::size_t space = p.fix.from.find(' '); space != std::string::npos) event.args = {p.fix.from.substr(space + 1)};
        event.block = p.fix.to;
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->kind == NodeKind::event && iequals(n->block, event.block) && iequals(n->name, event.name) && n->args == event.args) return refuse();
        }
        // On the right of all others, in line with the node that needs it.
        float right = -1e9f, top = node && node->function.empty() ? node->y : 0;
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->function.empty()) right = std::max(right, n->x + node_size(*n).w);
        }
        event.x = right > -1e9f ? right + 60 : 0, event.y = top;
        return graph.add(std::move(event));
    }
    case Kind::wait_before: {
        if (!node || input_count(*node) == 0) return refuse();
        GraphNode wait;
        wait.name = "wait", wait.args = {"1000"}, wait.function = node->function, wait.x = node->x, wait.y = node->y;
        const float down = node_size(wait).h + 22;
        for (const NodeId id : graph.chain(p.node)) graph.change(id)->y += down;
        const NodeId made = graph.add(std::move(wait));
        for (GraphWire& w : graph.wires) {
            if (w.to == p.node && w.to_pin == 0) w.to = made;
        }
        graph.wires.push_back({made, p.node, 0, 0});
        return made;
    }
    case Kind::to_top: {
        if (!node) return refuse();
        NodeId event = 0;
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->kind != NodeKind::event) continue;
            const auto chain = graph.chain(n->id);
            if (std::find(chain.begin(), chain.end(), p.node) != chain.end()) event = n->id;
        }
        const auto into = [&](NodeId id) { return std::find_if(graph.wires.begin(), graph.wires.end(), [&](const GraphWire& w) { return w.to == id; }); };
        // This one and what else sets up the match right after it.
        static const std::set<std::string> rules{"wm_number_of_objectives", "wm_objective_status", "wm_axis_respawntime", "wm_allied_respawntime", "wm_set_round_timelimit", "wm_set_defending_team", "wm_setwinner", "wm_set_main_objective"};
        NodeId last = p.node;
        while (const NodeId next = graph.next(last)) {
            const GraphNode* n = graph.find(next);
            if (n->kind != NodeKind::action || !rules.contains(ascii_lower(n->name))) break;
            last = next;
        }
        const auto before = into(p.node);
        if (!event || before == graph.wires.end() || before->from == event) return refuse();
        const GraphWire old = *before;
        const NodeId first = graph.next(event), after = graph.next(last);
        graph.disconnect(old.from, old.pin);
        graph.disconnect(last, 0);
        graph.disconnect(event, 0);
        if (auto s = graph.connect({event, p.node, 0, 0}); !s) return s.error();
        if (auto s = graph.connect({last, first, 0, 0}); !s) return s.error();
        if (after) {
            if (auto s = graph.connect({old.from, after, old.pin, 0}); !s) return s.error();
        }
        // Below each other again.
        arrange_chain(graph, event);
        return p.node;
    }
    case Kind::add_brackets: {
        if (!node || node->args.size() < 6 || node->args[2] == "(") return refuse();
        Words& args = graph.change(p.node)->args;
        args.insert(args.begin() + 5, ")");
        args.insert(args.begin() + 2, "(");
        return p.node;
    }
    case Kind::add_wait: {
        const GraphNode* before = graph.find(p.fix_node);
        if (!before || std::any_of(before->args.begin(), before->args.end(), [](const std::string& a) { return iequals(a, "wait"); })) return refuse();
        graph.change(p.fix_node)->args.push_back("wait");
        return p.fix_node;
    }
    case Kind::remove_node:
        if (!node) return refuse();
        graph.remove(p.node);
        return NodeId{0};
    case Kind::add_number: {
        const std::string bad = bad_name(graph, p.fix.to);
        if (!bad.empty()) return Error{ErrorCode::invalid_argument, "this is no good name for a number.", p.fix.to, bad};
        graph.variables.push_back({p.fix.to, "", 0, ""});
        return p.node;
    }
    case Kind::share_number:
        for (GraphVariable& v : graph.variables) {
            if (iequals(v.name, p.fix.to)) {
                v.owner.clear();
                return p.node;
            }
        }
        return refuse();
    }
    return refuse();
}

// ---- What runs what

bool fix_is_safe(const GraphProblem& p) {
    using Kind = ScriptFix::Kind;
    if (fix_label(p).empty()) return false;
    switch (p.fix.kind) {
    case Kind::name:
    case Kind::value:
    case Kind::wait_before:
    case Kind::to_top:
    case Kind::add_brackets:
    case Kind::add_wait:
    case Kind::add_number: return true;
    default: return false; // takes something away, or leaves an empty event behind
    }
}

std::size_t repair_all(Graph& graph, const std::function<std::vector<GraphProblem>(const Graph&)>& check, std::size_t most) {
    std::size_t done = 0;
    std::set<std::pair<NodeId, std::string>> tried; // one that comes back is left alone
    while (done < most) {
        const std::vector<GraphProblem> problems = check(graph);
        bool any = false;
        for (const GraphProblem& p : problems) {
            if (!fix_is_safe(p) || !tried.insert({p.node, p.message}).second || !apply_fix(graph, p)) continue;
            ++done, any = true;
            break;
        }
        if (!any) break;
    }
    return done;
}

std::vector<std::pair<NodeId, NodeId>> told_events(const Graph& graph) {
    std::multimap<std::pair<std::string, std::string>, NodeId> heard;
    std::vector<const GraphNode*> tell;
    bool self = false;
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->kind == NodeKind::event && iequals(n->name, "trigger") && !n->args.empty()) heard.emplace(std::pair{ascii_lower(n->block), ascii_lower(n->args[0])}, n->id);
        if (n->kind != NodeKind::action || !iequals(n->name, "trigger") || n->args.size() < 2) continue;
        tell.push_back(n.get());
        self |= iequals(n->args[0], "self");
    }
    std::unordered_map<NodeId, std::set<std::string>> owners; // only for "self", because it takes longer
    if (self && !heard.empty()) {
        std::unordered_multimap<NodeId, NodeId> next;
        for (const GraphWire& w : graph.wires) next.emplace(w.from, w.to);
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->kind != NodeKind::event) continue;
            const std::string block = ascii_lower(n->block);
            std::vector<NodeId> open{n->id};
            while (!open.empty()) {
                const NodeId id = open.back();
                open.pop_back();
                if (!owners[id].insert(block).second) continue;
                const auto [a, b] = next.equal_range(id);
                for (auto it = a; it != b; ++it) open.push_back(it->second);
            }
        }
    }
    std::vector<std::pair<NodeId, NodeId>> out;
    for (const GraphNode* n : tell) {
        std::set<std::string> blocks{ascii_lower(n->args[0])};
        if (iequals(n->args[0], "self")) blocks = owners[n->id];
        for (const std::string& block : blocks) {
            // The first one that fits runs.
            const auto [a, b] = heard.equal_range({block, ascii_lower(n->args[1])});
            if (a != b) out.emplace_back(n->id, a->second);
        }
    }
    return out;
}

std::string in_words(const Graph& graph, NodeId event, const ScriptCatalogue& catalogue) {
    std::map<std::pair<NodeId, int>, NodeId> next;
    for (const GraphWire& w : graph.wires) next[{w.from, w.pin}] = w.to;
    std::set<NodeId> seen;
    std::string out;
    std::size_t lines = 0;
    const auto line = [&](int depth, const std::string& text) {
        if (++lines <= 60) out += std::string(static_cast<std::size_t>(depth) * 3, ' ') + text + "\n";
    };
    const auto name = [&](const GraphNode& n) {
        const std::string detail = node_summary(n, catalogue);
        return node_title(n, catalogue) + (detail.empty() ? "" : ": " + detail);
    };
    const std::function<void(NodeId, int)> walk = [&](NodeId id, int depth) {
        while (id != 0) {
            const GraphNode* n = graph.find(id);
            if (!n || lines > 60) return;
            if (n->kind != NodeKind::reroute) {
                if (!seen.insert(id).second) return line(depth, "Go on at \"" + node_title(*n, catalogue) + "\" above.");
                const int outputs = output_count(*n);
                const auto to = [&](int pin) {
                    const auto it = next.find({id, pin});
                    return it == next.end() ? NodeId{0} : it->second;
                };
                if (n->kind == NodeKind::flow && outputs > 1) {
                    line(depth, name(*n));
                    for (int pin = 0; pin < outputs; ++pin) {
                        if (!to(pin)) continue;
                        line(depth + 1, output_name(*n, pin) + ":");
                        walk(to(pin), depth + 2);
                    }
                    return;
                }
                line(depth, n->kind == NodeKind::call ? "Do \"" + n->name + "\"" : name(*n));
            }
            const auto it = next.find({id, 0});
            id = it == next.end() ? 0 : it->second;
        }
    };
    if (const GraphNode* n = graph.find(event)) {
        if (n->kind != NodeKind::event) return {};
        line(0, node_title(*n, catalogue) + (n->args.empty() || node_title(*n, catalogue).starts_with("When: ") ? "" : " (" + n->args[0] + ")") + ":");
        const auto it = next.find({event, 0});
        if (it == next.end()) line(1, "nothing happens yet.");
        else walk(it->second, 1);
    }
    if (lines > 60) out += "and more\n";
    if (!out.empty()) out.pop_back();
    return out;
}

} // namespace spline
