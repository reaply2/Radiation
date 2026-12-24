#include "bots/bot_files.h"

#include "bots/bot_script.h"
#include "core/platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <ctime>
#include <unordered_set>

namespace fs = std::filesystem;

namespace spline {

class BotDocument::Step final : public Command {
public:
    Step(BotDocument& document, std::string label, BotData before, BotData after) : Command(std::move(label)), document_(document), before_(std::move(before)), after_(std::move(after)) {
        const auto lists = [](const BotData& d) { return (d.nav.points.size() + d.goals.goals.size()) * sizeof(WaypointPtr) + 2000; };
        std::size_t fresh = 0;
        for (std::size_t i = 0; i < after_.nav.points.size(); ++i) fresh += i >= before_.nav.points.size() || before_.nav.points[i] != after_.nav.points[i];
        bytes_ = lists(before_) + lists(after_) + fresh * 300;
    }
    void undo() override { document_.show(before_); }
    void redo() override { document_.show(after_); }
    std::size_t memory_bytes() const override { return bytes_; }

private:
    BotDocument& document_;
    BotData before_, after_;
    std::size_t bytes_ = 0;
};

namespace {
template <class T>
bool same_list(const std::vector<T>& a, const std::vector<T>& b) { // points to the same things, or to equal ones
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const T& x, const T& y) { return x == y || *x == *y; });
}
bool same(const BotData& a, const BotData& b) { return a.plan == b.plan && same_list(a.goals.goals, b.goals.goals) && same_list(a.nav.points, b.nav.points) && a.nav.comment == b.nav.comment; }
} // namespace

void BotDocument::show(const BotData& data) {
    const WayId next = std::max(data_.nav.next_id, data.nav.next_id); // a number is never given twice
    data_ = data;
    data_.nav.next_id = next;
    ++version_;
}

Status BotDocument::edit(std::string label, const std::function<Status(BotData&)>& change) {
    drop_preview();
    BotData after = data_;
    if (const Status status = change(after); !status) return status;
    if (same(data_, after)) return {};
    BotData before = data_;
    show(after);
    history_.push(std::make_unique<Step>(*this, std::move(label), std::move(before), std::move(after)));
    return {};
}

Status BotDocument::preview(const std::function<Status(BotData&)>& change) {
    BotData after = before_ ? *before_ : data_;
    if (const Status status = change(after); !status) return status;
    if (!before_) before_ = std::make_unique<BotData>(data_);
    show(after);
    return {};
}

void BotDocument::drop_preview() {
    if (!before_) return;
    const std::unique_ptr<BotData> before = std::move(before_);
    show(*before);
}

void BotDocument::keep_preview(std::string label) {
    if (!before_) return;
    const std::unique_ptr<BotData> before = std::move(before_);
    if (!same(*before, data_)) history_.push(std::make_unique<Step>(*this, std::move(label), *before, data_));
}

void BotDocument::undo() {
    drop_preview();
    history_.undo();
}
void BotDocument::redo() {
    drop_preview();
    history_.redo();
}
void BotDocument::replace(BotData data) {
    before_.reset();
    data_ = std::move(data);
    history_ = UndoStack{std::size_t{256} << 20};
    ++version_;
}

// ---------------------------------------------------------------- waypoints

const Waypoint* find_point(const NavMap& nav, WayId id) {
    const auto at = std::find_if(nav.points.begin(), nav.points.end(), [&](const WaypointPtr& p) { return p->id == id; });
    return at == nav.points.end() ? nullptr : at->get();
}

WayId add_point(NavMap& nav, Vec3 position) {
    Waypoint w;
    w.id = nav.next_id++;
    w.place(position);
    nav.points.push_back(std::make_shared<const Waypoint>(std::move(w)));
    return nav.points.back()->id;
}

void change_points(NavMap& nav, const std::vector<WayId>& ids, const std::function<void(Waypoint&)>& change) {
    const std::unordered_set<WayId> set(ids.begin(), ids.end());
    for (WaypointPtr& p : nav.points) {
        if (!set.contains(p->id)) continue;
        Waypoint w = *p;
        change(w);
        if (w == *p) continue;
        w.id = p->id;
        w.generated = false;
        p = std::make_shared<const Waypoint>(std::move(w));
    }
}

void remove_points(NavMap& nav, const std::vector<WayId>& ids) {
    const std::unordered_set<WayId> set(ids.begin(), ids.end());
    std::erase_if(nav.points, [&](const WaypointPtr& p) { return set.contains(p->id); });
    for (WaypointPtr& p : nav.points) {
        if (std::none_of(p->links.begin(), p->links.end(), [&](WayId l) { return set.contains(l); })) continue;
        Waypoint w = *p; // still a generated one, because nobody touched it
        std::erase_if(w.links, [&](WayId l) { return set.contains(l); });
        p = std::make_shared<const Waypoint>(std::move(w));
    }
}

void set_link(NavMap& nav, WayId from, WayId to, LinkMode mode) {
    if (from == to || !find_point(nav, from) || !find_point(nav, to)) return;
    const auto set = [&](WayId a, WayId b, bool on) {
        change_points(nav, {a}, [&](Waypoint& w) {
            if (!on) std::erase(w.links, b);
            else if (!w.linked(b)) w.links.push_back(b);
        });
    };
    set(from, to, mode != LinkMode::none);
    set(to, from, mode == LinkMode::both);
}

WayId split_link(NavMap& nav, WayId a, WayId b) {
    const Waypoint *x = find_point(nav, a), *y = find_point(nav, b);
    if (!x || !y || (!x->linked(b) && !y->linked(a))) return 0;
    const bool there = x->linked(b), back = y->linked(a);
    const NavFlags common = x->flags & y->flags;
    const float radius = std::min(x->radius, y->radius);
    const WayId middle = add_point(nav, (x->at() + y->at()) * 0.5);
    change_points(nav, {middle}, [&](Waypoint& w) {
        w.flags = common;
        w.radius = radius;
    });
    set_link(nav, a, b, LinkMode::none);
    if (there) {
        set_link(nav, a, middle, back ? LinkMode::both : LinkMode::one_way);
        set_link(nav, middle, b, back ? LinkMode::both : LinkMode::one_way);
    } else {
        set_link(nav, b, middle, LinkMode::one_way);
        set_link(nav, middle, a, LinkMode::one_way);
    }
    return middle;
}

WayId merge_points(NavMap& nav, const std::vector<WayId>& ids) {
    std::vector<const Waypoint*> all;
    for (const WayId id : ids) {
        if (const Waypoint* w = find_point(nav, id)) all.push_back(w);
    }
    if (all.size() < 2) return 0;
    const std::unordered_set<WayId> set(ids.begin(), ids.end());
    Waypoint one = *all.front();
    Vec3 sum;
    for (const Waypoint* w : all) {
        sum = sum + w->at();
        one.flags |= w->flags;
        if (one.name.empty()) one.name = w->name;
        for (const auto& p : w->properties) {
            if (std::none_of(one.properties.begin(), one.properties.end(), [&](const auto& q) { return q.first == p.first; })) one.properties.push_back(p);
        }
        for (const WayId l : w->links) {
            if (!set.contains(l) && !one.linked(l)) one.links.push_back(l);
        }
    }
    std::erase_if(one.links, [&](WayId l) { return set.contains(l); });
    one.place(sum * (1.0 / static_cast<double>(all.size())));
    one.generated = false;
    const WayId id = one.id;
    std::erase_if(nav.points, [&](const WaypointPtr& p) { return p->id != id && set.contains(p->id); });
    for (WaypointPtr& p : nav.points) {
        if (p->id == id) {
            p = std::make_shared<const Waypoint>(one);
            continue;
        }
        if (std::none_of(p->links.begin(), p->links.end(), [&](WayId l) { return set.contains(l); })) continue;
        Waypoint w = *p;
        std::erase_if(w.links, [&](WayId l) { return set.contains(l); });
        w.links.push_back(id);
        p = std::make_shared<const Waypoint>(std::move(w));
    }
    return id;
}

std::vector<WayId> mirror_points(NavMap& nav, const std::vector<WayId>& ids, int axis, double center) {
    std::unordered_map<WayId, WayId> copy;
    std::vector<WayId> out;
    for (const WayId id : ids) {
        if (!find_point(nav, id) || copy.contains(id)) continue;
        copy[id] = nav.next_id++;
        out.push_back(copy[id]);
    }
    for (const WayId id : ids) {
        const Waypoint* from = find_point(nav, id);
        if (!from || find_point(nav, copy[id])) continue;
        Waypoint w = *from;
        w.id = copy[id];
        w.generated = false;
        Vec3 p = w.at();
        p[axis] = 2 * center - p[axis];
        w.place(p);
        w.facing[static_cast<std::size_t>(axis)] = -w.facing[static_cast<std::size_t>(axis)];
        // The other half belongs to the other team, and left becomes right.
        const auto swap = [&](NavFlags a, NavFlags b) {
            if (w.has(a) != w.has(b)) w.flags ^= a | b;
        };
        swap(nav::axis, nav::allies);
        swap(nav::strafe_left, nav::strafe_right);
        std::vector<WayId> links;
        for (const WayId l : w.links) {
            if (const auto to = copy.find(l); to != copy.end()) links.push_back(to->second);
        }
        w.links = std::move(links);
        nav.points.push_back(std::make_shared<const Waypoint>(std::move(w)));
    }
    return out;
}

// -------------------------------------------------------------------- files

BotPaths bot_files_of(const fs::path& map) {
    const auto beside = [&](const char* ending) {
        fs::path out = map.parent_path() / map.stem();
        out += ending;
        return out;
    };
    return {beside(".way"), beside("_goals.gm"), beside(".gm"), beside(".bots")};
}

std::string write_plan_file(const BotData& data) {
    using json = nlohmann::ordered_json;
    json out = {{"version", 1}, {"generated", json::array()}};
    for (const WaypointPtr& w : data.nav.points) {
        if (w->generated) out["generated"].push_back({w->id, w->position[0], w->position[1], w->position[2]});
    }
    const auto switches = [](const std::vector<GoalSwitch>& list) {
        json a = json::array();
        for (const GoalSwitch& s : list) a.push_back({{"goals", s.goals}, {"teams", s.teams}, {"on", s.on}});
        return a;
    };
    out["start"] = switches(data.plan.start);
    out["reactions"] = json::array();
    for (const BotReaction& r : data.plan.reactions) out["reactions"].push_back({{"text", r.text}, {"node", r.node}, {"switches", switches(r.switches)}});
    out["routes"] = json::array();
    for (const BotRoute& r : data.plan.routes) out["routes"].push_back({{"goal", r.goal}, {"points", r.points}, {"weight", r.weight}});
    return out.dump(1, '\t', false, json::error_handler_t::replace) + "\n";
}

Status read_plan_file(std::string_view text, BotData& data) {
    const auto bad = [] { return Error{ErrorCode::corrupt, "the file of the editor about bots is damaged.", "", "Waypoints and goals are fine. Points that the editor made count as made by hand now."}; };
    try {
        const nlohmann::json in = nlohmann::json::parse(text);
        if (in.at("version").get<int>() != 1) return Error{ErrorCode::unsupported, "the file about bots comes from a newer version of the editor.", "", "Update the editor."};
        std::unordered_map<WayId, std::array<float, 3>> generated;
        for (const auto& g : in.at("generated")) generated[g.at(0).get<WayId>()] = {g.at(1).get<float>(), g.at(2).get<float>(), g.at(3).get<float>()};
        BotPlan plan;
        const auto switches = [](const nlohmann::json& list) {
            std::vector<GoalSwitch> out;
            for (const auto& s : list) out.push_back({s.at("goals").get<std::string>(), s.at("teams").get<int>() & 6, s.at("on").get<bool>()});
            return out;
        };
        plan.start = switches(in.at("start"));
        for (const auto& r : in.at("reactions")) plan.reactions.push_back({r.at("text").get<std::string>(), r.at("node").get<std::uint32_t>(), switches(r.at("switches"))});
        for (const auto& r : in.at("routes")) plan.routes.push_back({r.at("goal").get<std::string>(), r.at("points").get<std::vector<std::string>>(), r.at("weight").get<double>()});
        // A point that somebody moved in the game is theirs.
        for (WaypointPtr& p : data.nav.points) {
            const auto g = generated.find(p->id);
            if (g == generated.end() || g->second != p->position) continue;
            Waypoint w = *p;
            w.generated = true;
            p = std::make_shared<const Waypoint>(std::move(w));
        }
        data.plan = std::move(plan);
        return {};
    } catch (const nlohmann::json::exception&) {
        return bad();
    }
}

namespace {
constexpr std::uint64_t max_text = 32u << 20;
}

OpenedBots open_bots(const fs::path& map) {
    OpenedBots out;
    if (map.empty()) return out;
    const BotPaths files = bot_files_of(map);
    const auto load = [](const fs::path& path, FileStamp* stamp, std::optional<Error>* error) -> std::optional<std::string> {
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) return std::nullopt;
        auto read = read_file(path, max_way_size);
        if (!read) {
            if (error) *error = read.error();
            return std::nullopt;
        }
        if (stamp) *stamp = stamp_of(*read);
        return std::move(*read);
    };
    if (const auto text = load(files.way, &out.way, &out.way_error)) {
        auto read = read_way(*text);
        if (read) {
            out.data.nav = std::move(read->nav);
            for (std::string& n : read->notes) out.notes.push_back(path_to_utf8(files.way.filename()) + ": " + n);
        } else {
            out.way_error = read.error();
        }
    }
    if (const auto text = load(files.goals, &out.goals, &out.goals_error)) {
        auto read = read_goals(*text);
        if (read) out.data.goals = std::move(*read);
        else out.goals_error = read.error();
    }
    for (auto* error : {&out.way_error, &out.goals_error}) {
        if (*error) (*error)->where = path_to_utf8(error == &out.way_error ? files.way : files.goals) + ((*error)->where.empty() ? "" : ", " + (*error)->where);
    }
    std::optional<Error> gm_error;
    if (auto text = load(files.script, &out.gm, &gm_error)) out.script = std::move(*text);
    if (gm_error) out.notes.push_back(gm_error->text());
    if (const auto text = load(files.plan, nullptr, nullptr)) {
        if (const Status s = read_plan_file(*text, out.data); !s) out.notes.push_back(s.error().text());
    }
    return out;
}

Result<OpenedBots> save_bots(const fs::path& map, const BotData& data, const OpenedBots& from, const SaveBotsOptions& options) {
    const BotPaths files = bot_files_of(map);
    OpenedBots out = from;
    out.data = data;
    out.notes.clear();
    struct Write {
        const fs::path* path;
        std::string text;
        FileStamp* stamp;
    };
    std::vector<Write> writes;
    // All is made and checked before the first file changes.
    // A file of version 9 stays one until somebody chooses otherwise.
    const int version = data.nav.version == 9 ? 9 : options.way_version;
    if (!from.way_error && (!data.nav.empty() || from.way.exists)) {
        if (!same_ways(data.nav, from.data.nav) || !from.way.exists || version != from.data.nav.version) {
            NavMap nav = data.nav;
            const std::time_t now = std::time(nullptr);
            std::tm local{};
#ifdef _WIN32
            localtime_s(&local, &now);
#else
            localtime_r(&now, &local);
#endif
            char time[32] = "";
            std::strftime(time, sizeof time, "%Y-%m-%d %H:%M:%S", &local);
            nav.time = time;
            auto text = write_way(nav, version);
            if (!text) return text.error();
            const auto back = read_way(*text);
            std::string reason;
            if (!back || !same_ways(back->nav, data.nav, &reason)) return Error{ErrorCode::internal, "the waypoints would not come back the same from the file: " + (back ? reason : back.error().message), path_to_utf8(files.way), "Nothing was written."};
            out.data.nav.version = version;
            writes.push_back({&files.way, std::move(*text), &out.way});
        }
    }
    if (!from.goals_error && (!data.goals.goals.empty() || from.goals.exists)) {
        std::string text = write_goals(data.goals);
        const auto back = read_goals(text);
        const auto count = [](const GoalFile& f) { return std::count_if(f.goals.begin(), f.goals.end(), [](const BotGoalPtr& g) { return g->goal; }); };
        if (!back || count(*back) != count(data.goals)) return Error{ErrorCode::internal, "the goals would not come back the same from the file.", path_to_utf8(files.goals), "Look for a goal with quotes or brackets in a setting. Nothing was written."};
        if (!(data.goals == from.data.goals) || !from.goals.exists) writes.push_back({&files.goals, std::move(text), &out.goals});
    }
    // Bots need a script to start, also an empty one.
    if (!data.plan.empty() || !data.nav.empty() || from.gm.exists) {
        std::string text = update_bot_script(from.script, data.plan);
        if (text != from.script) {
            out.script = text;
            writes.push_back({&files.script, std::move(text), &out.gm});
        }
    }
    const FileStamp known[] = {from.way, from.goals, from.gm};
    if (!options.replace) {
        for (const Write& w : writes) {
            const FileStamp& expected = w.stamp == &out.way ? known[0] : w.stamp == &out.goals ? known[1] : known[2];
            const auto now = stamp_file(*w.path, max_way_size);
            if (!now) return now.error();
            if (!(*now == expected)) return Error{ErrorCode::conflict, "another program changed this file since it was opened.", path_to_utf8(*w.path), "Open it again to take over that change, or replace it. A backup stays."};
        }
    }
    for (Write& w : writes) {
        if (auto s = save_file(*w.path, w.text, {.backups = options.backups}); !s) return s.error();
        *w.stamp = stamp_of(w.text);
    }
    std::error_code ec;
    const bool plan_there = fs::is_regular_file(files.plan, ec);
    if (!data.empty() || plan_there) {
        const std::string text = write_plan_file(data);
        const auto old = plan_there ? read_file(files.plan, max_text) : Result<std::string>(std::string());
        if (!old || *old != text) {
            if (auto s = save_file(files.plan, text, {.backups = 1}); !s) return s.error();
        }
    }
    return out;
}

} // namespace spline
