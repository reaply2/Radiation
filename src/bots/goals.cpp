#include "bots/goals.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace spline {

bool GmValue::operator==(const GmValue& o) const { return kind == o.kind && text == o.text && vector == o.vector && table == o.table; }

GmValue GmValue::string(std::string s) {
    GmValue v;
    v.kind = Kind::text;
    v.text = std::move(s);
    return v;
}
GmValue GmValue::number(double n) {
    GmValue v;
    v.kind = Kind::number;
    char buffer[400];
    if (n == std::floor(n) && std::abs(n) < 1e9) std::snprintf(buffer, sizeof buffer, "%.0f", n);
    else std::snprintf(buffer, sizeof buffer, "%.3f", n);
    v.text = buffer;
    return v;
}
GmValue GmValue::vec(Vec3 p) {
    GmValue v;
    v.kind = Kind::vector;
    v.vector = p;
    return v;
}
GmValue GmValue::list(const std::vector<Vec3>& items) {
    GmValue v;
    v.kind = Kind::table;
    for (std::size_t i = 0; i < items.size(); ++i) v.table.push_back({"[" + std::to_string(i) + "]", vec(items[i])});
    return v;
}

const GmValue* BotGoal::find(std::string_view key) const {
    for (const GmField& f : fields) {
        if (f.key == key) return &f.value;
    }
    return nullptr;
}
void BotGoal::set(std::string_view key, GmValue value) {
    raw.clear();
    for (GmField& f : fields) {
        if (f.key != key) continue;
        f.value = std::move(value);
        return;
    }
    fields.push_back({std::string(key), std::move(value)});
}
void BotGoal::remove(std::string_view key) {
    if (std::erase_if(fields, [&](const GmField& f) { return f.key == key; })) raw.clear();
}
std::string BotGoal::type() const {
    std::string out;
    if (const GmValue* v = find("GoalType"); v && v->kind == GmValue::Kind::text) out = v->text;
    else if (name.starts_with("ARTILLERY_S_") || name.starts_with("ARTILLERY_D_")) out = name.substr(0, 11);
    else out = name.substr(0, name.find('_'));
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}
std::optional<Vec3> BotGoal::position() const {
    const GmValue* v = find("Position");
    return v && v->kind == GmValue::Kind::vector ? std::optional(v->vector) : std::nullopt;
}
std::vector<Vec3> BotGoal::aims() const {
    std::vector<Vec3> out;
    if (const GmValue* v = find("AimVectors")) {
        for (const GmField& f : v->table) {
            if (f.value.kind == GmValue::Kind::vector) out.push_back(f.value.vector);
        }
    }
    return out;
}
double BotGoal::number(std::string_view key, double otherwise) const {
    const GmValue* v = find(key);
    double out = 0;
    if (!v || v->kind != GmValue::Kind::number || std::from_chars(v->text.data(), v->text.data() + v->text.size(), out).ec != std::errc{}) return otherwise;
    return std::isfinite(out) ? out : otherwise;
}

const BotGoal* GoalFile::find(std::string_view name) const {
    for (const BotGoalPtr& g : goals) {
        if (g->goal && g->name == name) return g.get();
    }
    return nullptr;
}
std::string GoalFile::free_name(const std::string& wish) const {
    std::string out = wish;
    for (int n = 2; find(out); ++n) out = wish + "_" + std::to_string(n);
    return out;
}

namespace {

class GmReader {
public:
    explicit GmReader(std::string_view text) : text_(text) {}
    std::size_t at = 0;

    Error fail(std::string what) const {
        const auto line = 1 + std::count(text_.begin(), text_.begin() + static_cast<std::ptrdiff_t>(std::min(at, text_.size())), '\n');
        return Error{ErrorCode::unsupported, std::move(what), "line " + std::to_string(line), "The editor changes goal files that only hold a table _MG with plain values. This one stays as it is."};
    }
    void space() {
        while (at < text_.size()) {
            if (std::isspace(static_cast<unsigned char>(text_[at]))) ++at;
            else if (text_.substr(at, 2) == "//") at = std::min(text_.find('\n', at), text_.size());
            else if (text_.substr(at, 2) == "/*") {
                const std::size_t end = text_.find("*/", at + 2);
                at = end == std::string_view::npos ? text_.size() : end + 2;
            } else break;
        }
    }
    char peek() const { return at < text_.size() ? text_[at] : '\0'; }
    bool take(char c) {
        if (peek() != c) return false;
        ++at;
        return true;
    }
    std::string_view word() {
        const std::size_t from = at;
        while (at < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[at])) || text_[at] == '_')) ++at;
        return text_.substr(from, at - from);
    }
    bool quoted(std::string& out) {
        const char q = peek();
        if (q != '"' && q != '\'' && q != '`') return false;
        for (std::size_t i = at + 1; i < text_.size(); ++i) {
            if (text_[i] == q) {
                out = text_.substr(at + 1, i - at - 1);
                at = i + 1;
                return true;
            }
            if (text_[i] == '\\' && q == '"' && i + 1 < text_.size()) ++i;
        }
        return false;
    }
    bool number(double& out) {
        const std::size_t from = at;
        if (peek() == '-' || peek() == '+') ++at;
        while (at < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[at])) || text_[at] == '.' || ((text_[at] == '-' || text_[at] == '+') && (text_[at - 1] == 'e' || text_[at - 1] == 'E')))) ++at;
        const std::string_view s = text_.substr(from, at - from);
        const std::string_view digits = s.starts_with('+') ? s.substr(1) : s;
        const auto r = std::from_chars(digits.data(), digits.data() + digits.size(), out);
        if (r.ec == std::errc{} && r.ptr == digits.data() + digits.size() && std::isfinite(out)) return true;
        at = from;
        return false;
    }
    Result<std::string> key() {
        const std::size_t from = at;
        if (take('[')) {
            space();
            std::string s;
            double n = 0;
            if (!quoted(s) && !number(n)) return fail("a key in brackets is no number or text.");
            space();
            if (!take(']')) return fail("a \"]\" is missing.");
        } else if (word().empty()) {
            return fail("a name was expected here.");
        }
        return std::string(text_.substr(from, at - from));
    }
    Result<GmValue> value(int depth = 0) {
        GmValue out;
        const std::size_t from = at;
        double n = 0;
        if (depth > 16) return fail("tables are nested too deeply.");
        if (quoted(out.text)) {
            out.kind = GmValue::Kind::text;
            if (text_[from] != '"') { // keep the other kinds of quotes
                out.kind = GmValue::Kind::other;
                out.text = text_.substr(from, at - from);
            }
            return out;
        }
        if (take('{')) {
            out.kind = GmValue::Kind::table;
            if (auto s = fields(out.table, depth + 1); !s) return s.error();
            return out;
        }
        if (number(n)) {
            out.kind = GmValue::Kind::number;
            out.text = text_.substr(from, at - from);
            return out;
        }
        std::string name(word());
        while (peek() == '.') { // such as TEAM.AXIS
            ++at;
            name += "." + std::string(word());
        }
        if (name.empty()) return fail("a value was expected here.");
        space();
        if (!take('(')) {
            out.text = name;
            return out;
        }
        if (name != "Vec3" && name != "Vector3") return fail("the function " + name + " is called.");
        out.kind = GmValue::Kind::vector;
        for (int i = 0; i < 3; ++i) {
            space();
            if (!number(out.vector[i])) return fail("a vector needs three numbers.");
            space();
            if (!take(i < 2 ? ',' : ')')) return fail("a vector needs three numbers.");
        }
        return out;
    }
    Status fields(std::vector<GmField>& out, int depth) { // after the opening brace, up to and with the closing one
        for (;;) {
            space();
            if (take('}')) return {};
            const std::size_t from = at;
            auto k = key();
            space();
            GmField f;
            if (k && take('=')) {
                f.key = std::move(*k);
                space();
            } else {
                at = from; // a list, which numbers its items by itself
            }
            auto v = value(depth);
            if (!v) return v.error();
            f.value = std::move(*v);
            out.push_back(std::move(f));
            space();
            if (!take(',')) {
                if (peek() != '}') return fail("a comma or \"}\" was expected here.");
            }
        }
    }

private:
    std::string_view text_;
};

std::string fixed(double v) {
    char buffer[400];
    std::snprintf(buffer, sizeof buffer, "%.3f", v == 0 ? 0.0 : v);
    return buffer;
}

void print(const GmValue& v, int depth, std::string& out) {
    switch (v.kind) {
    case GmValue::Kind::text: out += '"' + v.text + '"'; break;
    case GmValue::Kind::vector: out += "Vec3(" + fixed(v.vector.x) + ", " + fixed(v.vector.y) + ", " + fixed(v.vector.z) + ")"; break;
    case GmValue::Kind::table: {
        const std::string tabs(static_cast<std::size_t>(depth), '\t');
        out += "\n" + tabs + "{\n";
        for (const GmField& f : v.table) {
            out += tabs + "\t" + (f.key.empty() ? "" : f.key + " = ");
            print(f.value, depth + 1, out);
            out += ",\n";
        }
        out += tabs + "}";
        break;
    }
    default: out += v.text.empty() ? "null" : v.text;
    }
}

} // namespace

Result<GoalFile> read_goals(std::string_view text) {
    GoalFile out;
    if (text.size() > max_goals_size) return Error{ErrorCode::too_large, "the goal file is larger than 16 MB.", "", ""};
    GmReader in(text);
    in.space();
    if (in.word() != "global") return in.fail("the file does not begin with \"global _MG\".");
    in.space();
    if (in.word() != "_MG") return in.fail("the file does not begin with \"global _MG\".");
    in.space();
    if (!in.take('=')) return in.fail("a \"=\" was expected here.");
    in.space();
    if (!in.take('{')) return in.fail("a \"{\" was expected here.");
    out.head = text.substr(0, in.at);
    for (;;) {
        const std::size_t before = in.at;
        in.space();
        const std::size_t from = in.at;
        if (in.take('}')) {
            out.tail = text.substr(before);
            break;
        }
        BotGoal goal;
        goal.lead = text.substr(before, from - before);
        auto key = in.key();
        if (!key) return key.error();
        in.space();
        if (!in.take('=')) return in.fail("a \"=\" was expected here.");
        in.space();
        auto value = in.value();
        if (!value) return value.error();
        goal.goal = value->kind == GmValue::Kind::table;
        goal.name = *key;
        if (goal.name.starts_with("[\"") && goal.name.size() > 4) goal.name = goal.name.substr(2, goal.name.size() - 4);
        goal.fields = std::move(value->table);
        const std::size_t end = in.at;
        in.space();
        const bool comma = in.take(',');
        goal.raw = text.substr(from, (comma ? in.at : end) - from);
        if (!comma && in.peek() != '}') return in.fail("a comma or \"}\" was expected here.");
        out.goals.push_back(std::make_shared<const BotGoal>(std::move(goal)));
    }
    // Only a semicolon and comments may follow.
    in.space();
    in.take(';');
    in.space();
    if (in.at < text.size()) return in.fail("there is more in the file than the table.");
    return out;
}

std::string write_goals(const GoalFile& file) {
    std::string out = file.head.empty() ? "global _MG = \n{" : file.head;
    const bool versioned = std::any_of(file.goals.begin(), file.goals.end(), [](const BotGoalPtr& g) { return !g->goal && g->name == "Version"; });
    for (const BotGoalPtr& g : file.goals) {
        out += g->raw.empty() && g->lead.find('\n') == std::string::npos ? "\n\t" + g->lead : g->lead;
        if (!g->raw.empty()) {
            const bool last = versioned && g == file.goals.back();
            out += g->raw + (last || g->raw.ends_with(',') ? "" : ",");
            continue;
        }
        const bool word = !g->name.empty() && !std::isdigit(static_cast<unsigned char>(g->name[0])) && std::all_of(g->name.begin(), g->name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
        out += (word ? g->name : "[\"" + g->name + "\"]") + " = ";
        std::string table;
        GmValue v;
        v.kind = GmValue::Kind::table;
        v.table = g->fields;
        std::stable_sort(v.table.begin(), v.table.end(), [](const GmField& a, const GmField& b) { return a.key < b.key; });
        print(v, 1, table);
        out += table + ",";
    }
    // GoalManager::Load wants it.
    if (!versioned) out += "\n\tVersion = 1,";
    return out + (file.tail.empty() ? "\n};\n" : file.tail.starts_with('}') ? "\n" + file.tail : file.tail);
}

const std::vector<GoalType>& goal_types() {
    // From scripts/mapgoals and global_scripts/mapgoals of Omni-bot 0.83.
    static const std::vector<GoalType> all{
        {"DEFEND", "Defend", "Bots of the team that holds something stand here and watch.", true},
        {"ATTACK", "Attack", "Bots of the attacking team take a position here.", true},
        {"CAMP", "Camp", "A bot waits here for a while.", true},
        {"SNIPE", "Sniper", "A covert ops with a rifle lies in wait here.", true},
        {"PLANTMINE", "Mine", "An engineer puts a mine here."},
        {"MOBILEMG42", "Mobile MG 42", "A soldier sets up a machine gun here.", true},
        {"CAPPOINT", "Bring it here", "Where bots carry stolen documents or gold."},
        {"ROUTE", "Route point", "A place that a route in the script can lead through."},
        {"ESCORT", "Escort", "Bots walk beside a vehicle."},
        {"PLANT", "Blow up", "The game adds it for walls and buildings that dynamite can destroy.", false, true},
        {"BUILD", "Build", "The game adds it for everything an engineer can build.", false, true},
        {"FLAG", "Take", "The game adds it for documents and gold.", false, true},
        {"CHECKPOINT", "Flag", "The game adds it for flags to capture.", false, true},
        {"MOUNTMG42", "Use MG 42", "The game adds it for machine guns.", false, true},
        {"REPAIRMG42", "Repair MG 42", "The game adds it for machine guns.", false, true},
        {"HEALTHCAB", "Health cabinet", "The game adds it for cabinets.", false, true},
        {"AMMOCAB", "Ammo cabinet", "The game adds it for cabinets.", false, true},
        {"MOVER", "Vehicle", "The game adds it for things that move by script.", false, true},
    };
    return all;
}

const GoalType* find_goal_type(std::string_view type) {
    for (const GoalType& t : goal_types()) {
        if (type == t.type) return &t;
    }
    return nullptr;
}

BotGoal make_goal(std::string_view type, std::string_view name, Vec3 position, std::optional<Vec3> look, int teams) {
    BotGoal g;
    g.name = std::string(type) + "_" + goal_word(name);
    g.set("GoalType", GmValue::string(std::string(type)));
    g.set("Position", GmValue::vec(position));
    if (type == "DEFEND" || type == "ATTACK" || type == "ROUTE") g.set("Radius", GmValue::number(35));
    else if (type != "CAPPOINT") g.set("MinRadius", GmValue::number(32));
    else g.set("Radius", GmValue::number(25));
    if (look) g.set("AimVectors", GmValue::list({normalized(*look)}));
    if (type == "DEFEND" || type == "ATTACK" || type == "CAMP" || type == "SNIPE" || type == "MOBILEMG42") {
        const int wait = type == "SNIPE" ? 60 : type == "MOBILEMG42" ? 30 : 15;
        g.set("MinCampTime", GmValue::number(wait));
        g.set("MaxCampTime", GmValue::number(wait * 2));
    }
    g.set("TeamAvailability", GmValue::number(teams));
    return g;
}

std::string goal_word(std::string_view name) {
    std::string out;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '^' && i + 1 < name.size() && name[i + 1] != '^') { // Q_CleanStr
            ++i;
            continue;
        }
        if (c == '-' || c == ' ') out += '_';
        else if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') out += c;
    }
    if (out.size() > 4 && (out.starts_with("the_") || out.starts_with("The_"))) out.erase(0, 4);
    return out;
}

} // namespace spline
