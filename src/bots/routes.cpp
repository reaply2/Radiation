#include "bots/routes.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>
#include <set>

namespace spline {

WayGraph::WayGraph(const NavMap& nav, const NavWorld* world) : points_(nav.points), index_(index_of(nav)), world_(world) {
    first_.assign(1, 0);
    first_.reserve(points_.size() + 1);
    for (const WaypointPtr& p : points_) {
        for (const WayId id : p->links) {
            const auto to = index_.find(id);
            if (to == index_.end()) continue;
            const Waypoint& other = *points_[to->second];
            links_.push_back({to->second, static_cast<float>(length(other.at() - p->at())), other.has(nav::block_wall) || (other.has(nav::block_bridge) && p->has(nav::block_bridge))});
        }
        first_.push_back(static_cast<std::uint32_t>(links_.size()));
    }
}

std::optional<std::uint32_t> WayGraph::find(WayId id) const {
    const auto at = index_.find(id);
    return at == index_.end() ? std::nullopt : std::optional(at->second);
}

namespace {
bool may_enter(const Waypoint& w, const Traveller& who) {
    if (w.has(nav::closed)) return false;
    if (!w.has(nav::team_only) || !who.team) return true;
    return (who.team & 2 && w.has(nav::axis)) || (who.team & 4 && w.has(nav::allies)) || (who.disguised && w.has(nav::infiltrator));
}
} // namespace

std::optional<std::uint32_t> WayGraph::nearest(Vec3 place, const Traveller& who, double at_most) const {
    std::vector<std::pair<double, std::uint32_t>> near;
    for (std::uint32_t i = 0; i < points_.size(); ++i) {
        const double d = length(points_[i]->at() - place);
        if (d <= at_most && may_enter(*points_[i], who)) near.emplace_back(d, i);
    }
    if (near.empty()) return std::nullopt;
    const std::size_t look = std::min<std::size_t>(near.size(), world_ ? 12 : 1);
    std::partial_sort(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(look), near.end());
    for (std::size_t i = 0; world_ && i < look; ++i) {
        if (world_->trace(place, points_[near[i].second]->at(), {-1, -1, -1}, {1, 1, 1}, who.state) >= 0.98) return near[i].second;
    }
    return near.front().second;
}

bool WayGraph::open(std::uint32_t from, const Link& link, const Traveller& who) const {
    const Waypoint &a = *points_[from], &b = *points_[link.to];
    if (!may_enter(b, who)) return false;
    if (!link.gate || !world_) return true;
    // ET_PathCheck: a box of ten units, 25 above the points.
    const Vec3 up{0, 0, 25}, low{-5, -5, -5}, high{5, 5, 5};
    if (b.has(nav::block_wall) && world_->trace(a.at() + up, b.at() + up, low, high, who.state) < 1) return false;
    if (a.has(nav::block_bridge) && b.has(nav::block_bridge)) {
        const Vec3 middle = (a.at() + b.at()) * 0.5;
        if (world_->trace(middle, middle - Vec3{0, 0, 48}, low, high, who.state) >= 1) return false;
    }
    return true;
}

namespace {
double weight(const Waypoint& to) { return to.has(nav::prone) ? 3.8 : to.has(nav::crouch) ? 3.2 : to.has(nav::sneak) ? 2 : 1; }
} // namespace

std::vector<float> WayGraph::costs(std::span<const std::uint32_t> from, const Traveller& who) const {
    std::vector<float> out(points_.size(), std::numeric_limits<float>::infinity());
    using Item = std::pair<float, std::uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    for (const std::uint32_t p : from) {
        out[p] = 0;
        queue.push({0.f, p});
    }
    while (!queue.empty()) {
        const auto [cost, p] = queue.top();
        queue.pop();
        if (cost > out[p]) continue;
        for (const Link& l : links(p)) {
            const float to = cost + l.length * static_cast<float>(weight(*points_[l.to]));
            if (to >= out[l.to] || !open(p, l, who)) continue;
            out[l.to] = to;
            queue.push({to, l.to});
        }
    }
    return out;
}

std::optional<WayGraph::Route> WayGraph::route(std::uint32_t from, std::uint32_t to, const Traveller& who) const {
    if (from >= points_.size() || to >= points_.size()) return std::nullopt;
    std::vector<float> cost(points_.size(), std::numeric_limits<float>::infinity());
    std::vector<std::uint32_t> before(points_.size(), UINT32_MAX);
    using Item = std::pair<float, std::uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    const Vec3 goal = points_[to]->at();
    const auto guess = [&](std::uint32_t p) { return static_cast<float>(length(points_[p]->at() - goal) * 0.999); };
    cost[from] = 0;
    queue.push({guess(from), from});
    while (!queue.empty()) {
        const auto [estimate, p] = queue.top();
        queue.pop();
        if (p == to) break;
        if (estimate > cost[p] + guess(p) + 0.01f) continue;
        for (const Link& l : links(p)) {
            const float next = cost[p] + l.length * static_cast<float>(weight(*points_[l.to]));
            if (next >= cost[l.to] || !open(p, l, who)) continue;
            cost[l.to] = next;
            before[l.to] = p;
            queue.push({next + guess(l.to), l.to});
        }
    }
    if (!std::isfinite(cost[to])) return std::nullopt;
    Route out;
    out.cost = cost[to];
    for (std::uint32_t p = to;; p = before[p]) {
        out.points.push_back(p);
        if (p == from) break;
        out.length += length(points_[p]->at() - points_[before[p]]->at());
    }
    std::reverse(out.points.begin(), out.points.end());
    return out;
}

// Tarjan, without recursion.
std::vector<std::uint32_t> WayGraph::islands(const Traveller& who) const {
    const auto n = static_cast<std::uint32_t>(points_.size());
    constexpr std::uint32_t unseen = UINT32_MAX;
    std::vector<std::uint32_t> group(n, unseen), number(n, unseen), low(n, 0), stack;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> calls;
    std::uint32_t counter = 0, groups = 0;
    for (std::uint32_t root = 0; root < n; ++root) {
        if (number[root] != unseen) continue;
        calls.emplace_back(root, 0);
        while (!calls.empty()) {
            const std::uint32_t p = calls.back().first;
            if (calls.back().second == 0) {
                number[p] = low[p] = counter++;
                stack.push_back(p);
            }
            const auto out = links(p);
            bool deeper = false;
            while (calls.back().second < out.size()) {
                const Link& l = out[calls.back().second++];
                if (!open(p, l, who)) continue;
                if (number[l.to] == unseen) {
                    calls.emplace_back(l.to, 0);
                    deeper = true;
                    break;
                }
                if (group[l.to] == unseen) low[p] = std::min(low[p], number[l.to]);
            }
            if (deeper) continue;
            if (low[p] == number[p]) {
                for (std::uint32_t q = unseen; q != p;) {
                    q = stack.back();
                    stack.pop_back();
                    group[q] = groups;
                }
                ++groups;
            }
            calls.pop_back();
            if (!calls.empty()) low[calls.back().first] = std::min(low[calls.back().first], low[p]);
        }
    }
    return group;
}

std::vector<WayProblem> check_ways(const NavMap& nav, const WayGraph& graph, const WayCheck& with, Job* job) {
    std::vector<WayProblem> out;
    const auto stop = [&] { return job && job->cancel_requested(); };
    const auto n = static_cast<std::uint32_t>(graph.size());
    if (n == 0) return out;
    // With every wall gone and everything built: what is separate then always is.
    Traveller best;
    if (with.world) {
        for (const NavWorld::Solid& s : with.world->solids()) {
            if (s.kind == SolidKind::wall) best.state.insert(s.entity);
        }
    }
    const NavWorld::State walls_gone = best.state;
    if (with.world) {
        for (const NavWorld::Solid& s : with.world->solids()) {
            if (s.kind == SolidKind::built) best.state.insert(s.entity);
        }
    }
    const NavFlags old = old_flags();
    for (std::uint32_t i = 0; i < n && !stop(); ++i) {
        const Waypoint& w = graph.point(i);
        const auto links = graph.links(i);
        if (w.flags & old) out.push_back({Severity::info, "The flags " + flags_text(w.flags & old) + " do nothing in ET any more.", "Goals replaced them. The button makes goals from them where it can.", w.id, 0, {}, WayFix::clear_old_flags});
        if (w.has(nav::team_only) && !(w.flags & (nav::axis | nav::allies))) out.push_back({Severity::warning, "Only one team may come here, but no team is chosen.", "Choose Axis or Allies, or switch Team only off.", w.id});
        if (links.empty() && !w.has(nav::teleport)) out.push_back({Severity::warning, "No way leads on from this point.", "Link it with a neighbour.", w.id});
        if (!with.world) continue;
        const NavWorld& world = *with.world;
        const Vec3 at = w.at();
        const bool free_place = w.flags & (nav::climb | nav::elevator | nav::teleport | nav::in_water | nav::under_water);
        const NavWorld::Solid* hit = nullptr;
        if (world.trace(at, at + Vec3{0, 0, 0.5}, {-4, -4, -12}, {4, 4, 12}, {}, &hit) < 1 && hit->kind == SolidKind::solid) {
            out.push_back({Severity::error, "This point is inside something solid.", "Move it out.", w.id, 0, {}, WayFix::remove_point});
            continue;
        }
        if (NavWorld::Floor f; !free_place && !world.floor_below(at - Vec3{0, 0, player::below_origin}, 128, f)) out.push_back({Severity::warning, "There is no floor below this point.", "Move it down onto a floor.", w.id});
        // Bots count as here as soon as they are inside the radius.
        if (w.radius > 24) {
            double room = w.radius;
            for (const Vec3 d : {Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}}) room = std::min(room, w.radius * world.trace(at, at + d * w.radius, {-1, -1, 0}, {1, 1, 8}, {}));
            if (room < w.radius * 0.5) out.push_back({Severity::info, "The radius of " + std::to_string(static_cast<int>(w.radius)) + " reaches through a wall that is " + std::to_string(static_cast<int>(room)) + " away.", "Bots may turn too early and get stuck. Make it smaller.", w.id, 0, {}, WayFix::smaller_radius});
        }
        for (const WayGraph::Link& l : links) {
            const Waypoint& o = graph.point(l.to);
            if ((w.flags | o.flags) & (nav::climb | nav::elevator | nav::teleport | nav::jump_gap)) continue;
            // At the height of the knees, the hips and the head, because stairs and ledges are in the way of one.
            bool clear = false;
            const NavWorld::Solid* what = nullptr;
            for (const double up : {-4.0, 12.0, 30.0}) clear = clear || world.trace(at + Vec3{0, 0, up}, o.at() + Vec3{0, 0, up}, {-2, -2, -2}, {2, 2, 2}, best.state, &what) >= 1 || (what && what->kind == SolidKind::built);
            if (clear) continue;
            if (world.walk(at - Vec3{0, 0, player::below_origin}, o.at() - Vec3{0, 0, player::below_origin}).ok) continue;
            if (o.linked(w.id) && o.id < w.id) continue; // the other direction tells it
            out.push_back({Severity::error, "The link to point " + std::to_string(o.id) + " goes through something solid.", "Remove it, or put a point at the corner.", w.id, o.id, {}, WayFix::remove_link});
        }
    }
    if (stop()) return out;

    // Parts that nobody can leave or enter.
    const std::vector<std::uint32_t> group = graph.islands(best);
    const std::uint32_t groups = *std::max_element(group.begin(), group.end()) + 1;
    if (groups > 1) {
        std::vector<std::size_t> size(groups, 0);
        std::vector<std::uint32_t> first(groups, UINT32_MAX);
        std::vector<bool> in(groups, false), leave(groups, false);
        for (std::uint32_t i = 0; i < n; ++i) {
            ++size[group[i]];
            first[group[i]] = std::min(first[group[i]], i);
            for (const WayGraph::Link& l : graph.links(i)) {
                if (group[l.to] == group[i] || !graph.open(i, l, best)) continue;
                leave[group[i]] = true;
                in[group[l.to]] = true;
            }
        }
        const std::size_t main_group = static_cast<std::size_t>(std::max_element(size.begin(), size.end()) - size.begin());
        for (std::uint32_t g = 0; g < groups; ++g) {
            if (g == main_group || (in[g] && leave[g])) continue;
            const Waypoint& w = graph.point(first[g]);
            const std::string what = size[g] == 1 ? "This point" : "This group of " + std::to_string(size[g]) + " points";
            if (in[g]) out.push_back({Severity::warning, what + " is a trap: bots get in but not out.", "Add a link back, or a way out.", w.id, 0, {}, size[g] == 1 ? WayFix::link_back : WayFix::none});
            else if (!leave[g] && size[g] > 1) out.push_back({Severity::warning, what + " is not connected with the rest.", "Link it with the other points, or remove it.", w.id});
            else if (!leave[g] && !graph.links(first[g]).empty()) out.push_back({Severity::warning, what + " cannot be left.", "Link it with the other points, or remove it.", w.id});
        }
    }

    // Goals that no team can reach.
    if (!with.goals || with.spawns.empty()) return out;
    std::map<int, std::vector<float>> reach;
    for (const int team : {2, 4}) {
        Traveller who = best;
        who.team = team;
        std::set<std::uint32_t> from;
        for (const SpawnPlace& s : with.spawns) {
            if (!(s.teams & team)) continue;
            if (const auto p = graph.nearest(s.feet + Vec3{0, 0, player::below_origin}, who, 512)) from.insert(*p);
        }
        const std::vector<std::uint32_t> list(from.begin(), from.end());
        reach[team] = graph.costs(list, who);
        // Some walls and some constructions are one thing. Try without the constructions too.
        who.state = walls_gone;
        const auto second = graph.costs(list, who);
        for (std::size_t i = 0; i < second.size(); ++i) reach[team][i] = std::min(reach[team][i], second[i]);
    }
    for (const BotGoalPtr& g : with.goals->goals) {
        if (stop()) break;
        const auto at = g->goal ? g->position() : std::nullopt;
        if (!at || g->type() == "ARTILLERY_S" || g->type() == "ARTILLERY_D" || g->type() == "AIRSTRIKE" || g->type() == "MOVER" || g->type() == "ESCORT") continue;
        int teams = g->teams() & 6;
        if (teams == 0) teams = 6;
        bool any = false, near = false;
        for (const int team : {2, 4}) {
            if (!(teams & team)) continue;
            const auto p = graph.nearest(*at, best, 400);
            near = near || p;
            any = any || (p && std::isfinite(reach[team][*p]));
        }
        if (!near) out.push_back({Severity::warning, "There is no waypoint near the goal " + g->name + ".", "Add one, or move the goal.", 0, 0, g->name});
        else if (!any) out.push_back({Severity::warning, "No team can reach the goal " + g->name + ".", "Look at the ways from the spawn points with Preview.", 0, 0, g->name});
    }
    static_cast<void>(nav);
    return out;
}

} // namespace spline
