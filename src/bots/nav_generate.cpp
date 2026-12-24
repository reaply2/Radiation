#include "bots/nav_generate.h"

#include "map/scene.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <queue>
#include <unordered_map>

namespace spline {

std::vector<SpawnPlace> spawn_places(const MapContent& map) {
    std::vector<SpawnPlace> out;
    for (const Entity& e : map.entities) {
        const std::string_view name = e.classname();
        const int teams = name == "team_CTF_redspawn" || name == "team_CTF_redplayer" ? 2 : name == "team_CTF_bluespawn" || name == "team_CTF_blueplayer" ? 4 : name == "info_player_deathmatch" || name == "info_player_start" ? 6 : 0;
        const std::string* origin = teams ? e.find("origin") : nullptr;
        Vec3 at;
        if (origin && parse_vector(*origin, at)) out.push_back({at - Vec3{0, 0, player::below_origin}, teams, e.id});
    }
    return out;
}

namespace {

constexpr double grid = 16;
constexpr int around[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
constexpr std::uint32_t none = UINT32_MAX;
// Points do not stand in these. Bots go through them from one side to the other.
constexpr std::uint8_t gates = NavWorld::door | NavWorld::wall | NavWorld::built;

struct Cancelled {};

class Generator {
public:
    Generator(const NavWorld& world, const MapContent& map, const NavMap& old, const GenerateOptions& options, JobSystem& jobs, Job* job)
        : world_(world), map_(map), old_(old), options_(options), jobs_(jobs), job_(job) {}

    Result<Generated> run() {
        if (world_.solids().empty()) return Error{ErrorCode::invalid_argument, "the map has no solid brushes yet.", "", "Build a room first."};
        sample();
        connect();
        if (!reach()) return Error{ErrorCode::invalid_argument, "there is no place where a player can stand.", "", "Players need a floor of 36 by 36 units with 72 units of room above."};
        measure();
        choose();
        divide();
        link();
        return finish();
    }

private:
    struct Node {
        std::uint32_t cell;
        NavWorld::Floor floor;
    };
    enum class Way : std::uint8_t { jump, drop, ladder };
    struct Special {
        std::uint32_t from, to;
        Way way;
    };
    struct Made { // a waypoint to be
        std::uint32_t node = none;
        std::uint32_t old = none; // index in old_
        NavFlags flags = 0;
        std::vector<std::uint32_t> links;
    };

    void step(float progress, const char* text) {
        if (!job_) return;
        if (job_->cancel_requested()) throw Cancelled{};
        job_->report(progress, text);
    }
    Vec3 feet(std::uint32_t n) const {
        const Node& node = nodes_[n];
        return {x0_ + grid * (node.cell % static_cast<std::uint32_t>(width_)), y0_ + grid * (node.cell / static_cast<std::uint32_t>(width_)), node.floor.z};
    }

    void sample() {
        step(0, "Looking for floors");
        const Aabb& b = world_.bounds();
        x0_ = std::floor(b.min.x / grid) * grid;
        y0_ = std::floor(b.min.y / grid) * grid;
        width_ = static_cast<int>((b.max.x - x0_) / grid) + 2;
        height_ = static_cast<int>((b.max.y - y0_) / grid) + 2;
        const auto cells = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
        first_.assign(cells + 1, 0);
        constexpr int strip = 8;
        const auto strips = static_cast<std::size_t>((height_ + strip - 1) / strip);
        std::vector<std::vector<Node>> parts(strips);
        jobs_.parallel_for(strips, 1, [&](std::size_t from, std::size_t to) {
            std::vector<NavWorld::Span> spans;
            std::vector<NavWorld::Floor> floors;
            for (std::size_t s = from; s < to; ++s) {
                if (job_ && job_->cancel_requested()) return;
                for (int y = static_cast<int>(s) * strip; y < std::min(height_, (static_cast<int>(s) + 1) * strip); ++y) {
                    for (int x = 0; x < width_; ++x) {
                        world_.column(x0_ + grid * x, y0_ + grid * y, spans);
                        if (spans.empty()) continue;
                        world_.floors(spans, floors);
                        const auto cell = static_cast<std::uint32_t>(y) * static_cast<std::uint32_t>(width_) + static_cast<std::uint32_t>(x);
                        for (const NavWorld::Floor& f : floors) {
                            if (f.marks & NavWorld::hurt) continue;
                            parts[s].push_back({cell, f});
                            ++first_[cell + 1];
                        }
                    }
                }
            }
        });
        step(0.3f, "Finding ways between them");
        for (std::size_t i = 1; i < first_.size(); ++i) first_[i] += first_[i - 1];
        nodes_.reserve(first_.back());
        for (const auto& p : parts) nodes_.insert(nodes_.end(), p.begin(), p.end());
    }

    void connect() {
        next_.assign(nodes_.size(), {none, none, none, none, none, none, none, none});
        const std::size_t chunk = 4096, chunks = nodes_.size() / chunk + 1;
        std::vector<std::vector<Special>> parts(chunks);
        jobs_.parallel_for(chunks, 1, [&](std::size_t from, std::size_t to) {
            std::vector<NavWorld::Span> spans, here;
            for (std::size_t c = from; c < to; ++c) {
                if (job_ && job_->cancel_requested()) return;
                for (std::size_t n = c * chunk; n < std::min(nodes_.size(), (c + 1) * chunk); ++n) connect(static_cast<std::uint32_t>(n), parts[c], spans, here);
            }
        });
        for (const auto& p : parts) specials_.insert(specials_.end(), p.begin(), p.end());
        if (options_.ladders) ladders();
        step(0.5f, "Finding what players can reach");
    }

    static bool blocked(const NavWorld& world, const std::vector<NavWorld::Span>& column, double low, double high, int stance) {
        return std::any_of(column.begin(), column.end(), [&](const NavWorld::Span& s) {
            const SolidKind k = world.solids()[s.solid].kind;
            return (k == SolidKind::solid || k == SolidKind::door || k == SolidKind::wall) && s.low[stance] < high && s.high > low + 0.1;
        });
    }

    void connect(std::uint32_t n, std::vector<Special>& specials, std::vector<NavWorld::Span>& spans, std::vector<NavWorld::Span>& here) {
        const Node node = nodes_[n];
        const int x = static_cast<int>(node.cell) % width_, y = static_cast<int>(node.cell) / width_;
        const double z = node.floor.z;
        bool have_here = false;
        for (std::size_t d = 0; d < 8; ++d) {
            const int nx = x + around[d][0], ny = y + around[d][1];
            if (nx < 0 || ny < 0 || nx >= width_ || ny >= height_) continue;
            const auto cell = static_cast<std::size_t>(ny) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(nx);
            std::uint32_t walk = none, below = none, above = none;
            for (std::uint32_t m = first_[cell]; m < first_[cell + 1]; ++m) {
                const double dz = nodes_[m].floor.z - z;
                if (std::abs(dz) <= player::step || (std::abs(dz) <= 2.4 * player::step && world_.walk(feet(n), feet(m)).ok)) walk = m;
                else if (dz < 0) below = m; // the highest one, because they are sorted
                else if (above == none) above = m;
            }
            next_[n][d] = walk;
            if (walk != none || d % 2 != 0) continue; // jumps and drops go straight along the grid
            const Vec3 there{x0_ + grid * nx, y0_ + grid * ny, z};
            if (options_.drops && below != none && z - nodes_[below].floor.z <= player::safe_drop) {
                world_.column(there.x, there.y, spans);
                if (!blocked(world_, spans, nodes_[below].floor.z, z, std::max(node.floor.stance, nodes_[below].floor.stance))) specials.push_back({n, below, Way::drop});
            }
            if (above != none) {
                const double rise = nodes_[above].floor.z - z;
                // From deep water players swim up and climb out.
                const double most = node.floor.marks & NavWorld::deep_water ? 64 : player::jump;
                if (options_.jumps && rise <= most && nodes_[above].floor.stance < 2) {
                    if (!have_here) world_.column(there.x - grid * around[d][0], there.y - grid * around[d][1], here);
                    have_here = true;
                    if (!blocked(world_, here, z, z + rise, std::min<int>(node.floor.stance, 1))) specials.push_back({n, above, Way::jump});
                }
            }
        }
    }

    std::uint32_t nearest(Vec3 p, double sideways, double up, double down, const std::vector<bool>* only = nullptr) const {
        const int reach = static_cast<int>(sideways / grid) + 1;
        const int cx = static_cast<int>(std::lround((p.x - x0_) / grid)), cy = static_cast<int>(std::lround((p.y - y0_) / grid));
        std::uint32_t best = none;
        double least = Aabb::inf;
        for (int y = std::max(cy - reach, 0); y <= std::min(cy + reach, height_ - 1); ++y) {
            for (int x = std::max(cx - reach, 0); x <= std::min(cx + reach, width_ - 1); ++x) {
                const auto cell = static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x);
                for (std::uint32_t n = first_[cell]; n < first_[cell + 1]; ++n) {
                    if (only && !(*only)[n]) continue;
                    const Vec3 d = feet(n) - p;
                    if (d.z > up || d.z < -down || d.x * d.x + d.y * d.y > sideways * sideways) continue;
                    const double far_away = d.x * d.x + d.y * d.y + 4 * d.z * d.z;
                    if (far_away < least) {
                        least = far_away;
                        best = n;
                    }
                }
            }
        }
        return best;
    }

    void ladders() {
        for (const NavWorld::Solid& s : world_.solids()) {
            if (s.kind != SolidKind::ladder) continue;
            Vec3 at = s.box.center();
            const double reach = std::max(s.box.max.x - s.box.min.x, s.box.max.y - s.box.min.y) / 2 + 48;
            at.z = s.box.min.z;
            const std::uint32_t bottom = nearest(at, reach, 48, 72);
            at.z = s.box.max.z;
            const std::uint32_t top = nearest(at, reach + 24, 24, 72);
            if (bottom == none || top == none || nodes_[top].floor.z < nodes_[bottom].floor.z + 40) continue;
            specials_.push_back({bottom, top, Way::ladder});
            specials_.push_back({top, bottom, Way::ladder});
        }
    }

    bool reach() {
        std::vector<std::uint32_t> special_first(nodes_.size() + 1, 0), special_at(specials_.size());
        for (const Special& s : specials_) ++special_first[s.from + 1];
        for (std::size_t i = 1; i < special_first.size(); ++i) special_first[i] += special_first[i - 1];
        auto fill = special_first;
        for (std::uint32_t i = 0; i < specials_.size(); ++i) special_at[fill[specials_[i].from]++] = i;

        inside_.assign(nodes_.size(), false);
        std::vector<std::uint32_t> queue;
        const auto visit = [&](std::uint32_t n) {
            if (n == none || inside_[n]) return;
            inside_[n] = true;
            queue.push_back(n);
        };
        const auto spread = [&] {
            for (std::size_t i = 0; i < queue.size(); ++i) {
                const std::uint32_t n = queue[i];
                for (const std::uint32_t m : next_[n]) visit(m);
                for (std::uint32_t k = special_first[n]; k < special_first[n + 1]; ++k) visit(specials_[special_at[k]].to);
            }
        };
        std::size_t lost = 0;
        for (const SpawnPlace& s : spawn_places(map_)) {
            const std::uint32_t n = nearest(s.feet, 24, player::step, 256);
            if (n == none) ++lost;
            visit(n);
        }
        // Points that somebody made are a start too.
        for (const WaypointPtr& w : old_.points) {
            if (!w->generated) visit(nearest(w->at() - Vec3{0, 0, player::below_origin}, 32, 24, 48));
        }
        for (const Entity& e : map_.entities) {
            const std::string* health = e.classname() == "func_explosive" ? e.find("health") : nullptr;
            const std::string* type = health ? e.find("constructible_class") : nullptr;
            if (type && std::atoi(type->c_str()) >= 2 && std::atoi(health->c_str()) <= 0) {
                const std::string* name = e.find("scriptname");
                notes_.push_back("Bots will not blow up the wall \"" + (name ? *name : std::to_string(e.id)) + "\", because its health is 0. Set the key health to 100.");
            }
        }
        if (lost) notes_.push_back(std::to_string(lost) + (lost == 1 ? " spawn point has" : " spawn points have") + " no floor below.");
        if (queue.empty()) {
            // Without a start everything counts that has a ceiling or the sky above.
            notes_.push_back("The map has no spawn point with a floor, so the waypoints may also cover places outside.");
            const double top = world_.bounds().max.z;
            for (std::uint32_t n = 0; n < nodes_.size(); ++n) {
                const Vec3 p = feet(n) + Vec3{0, 0, 41};
                if (world_.trace(p, {p.x, p.y, top + 64}, {-1, -1, 0}, {1, 1, 1}, {}) < 1) visit(n);
            }
        }
        spread();
        places_ = queue.size();
        return !queue.empty();
    }

    // How far each place is from the nearest edge or wall, in steps.
    void measure() {
        step(0.55f, "Placing points");
        room_.assign(nodes_.size(), 0);
        std::vector<std::uint32_t> queue;
        const auto edge = [&](std::uint32_t n) {
            return std::any_of(next_[n].begin(), next_[n].end(), [&](std::uint32_t m) { return m == none || !inside_[m] || ((nodes_[m].floor.marks ^ nodes_[n].floor.marks) & gates) || nodes_[m].floor.stance != nodes_[n].floor.stance; });
        };
        std::vector<bool> seen(nodes_.size(), false);
        for (std::uint32_t n = 0; n < nodes_.size(); ++n) {
            if (!inside_[n] || !edge(n)) continue;
            seen[n] = true;
            queue.push_back(n);
        }
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const std::uint32_t n = queue[i];
            for (const std::uint32_t m : next_[n]) {
                if (m == none || seen[m] || !inside_[m]) continue;
                seen[m] = true;
                room_[m] = static_cast<std::uint16_t>(std::min(room_[n] + 1, 65535));
                queue.push_back(m);
            }
        }
    }

    bool in_area(Vec3 p) const {
        if (!options_.area) return true;
        const Aabb& a = *options_.area;
        return p.x >= a.min.x && p.x <= a.max.x && p.y >= a.min.y && p.y <= a.max.y && p.z >= a.min.z - 32 && p.z <= a.max.z + 32;
    }

    void choose() {
        std::vector<bool> covered(nodes_.size(), false);
        std::vector<std::uint32_t> queue, seen(nodes_.size(), 0);
        std::vector<std::uint16_t> far_away(nodes_.size(), 0);
        std::uint32_t stamp = 0;
        const int spread = std::max(3, static_cast<int>(options_.spacing / grid));
        const auto cover = [&](std::uint32_t from) {
            queue.assign(1, from);
            seen[from] = ++stamp;
            far_away[from] = 0;
            for (std::size_t i = 0; i < queue.size(); ++i) {
                const std::uint32_t n = queue[i];
                covered[n] = true;
                if (far_away[n] >= spread) continue;
                for (std::size_t d = 0; d < 8; d += 2) {
                    const std::uint32_t m = next_[n][d];
                    if (m == none || seen[m] == stamp || !inside_[m]) continue;
                    seen[m] = stamp;
                    far_away[m] = static_cast<std::uint16_t>(far_away[n] + 1);
                    queue.push_back(m);
                }
            }
        };
        for (std::uint32_t i = 0; i < old_.points.size(); ++i) {
            const Waypoint& w = *old_.points[i];
            if (w.generated && in_area(w.at())) continue;
            Made m;
            m.old = i;
            m.node = nearest(w.at() - Vec3{0, 0, player::below_origin}, 32, 24, 48, &inside_);
            if (m.node != none && by_node_.contains(m.node)) m.node = none; // two points at one place
            if (m.node != none) {
                by_node_[m.node] = static_cast<std::uint32_t>(made_.size());
                cover(m.node);
            }
            made_.push_back(std::move(m));
        }
        std::vector<std::uint32_t> order;
        for (std::uint32_t n = 0; n < nodes_.size(); ++n) {
            if (inside_[n] && !(nodes_[n].floor.marks & gates) && in_area(feet(n))) order.push_back(n);
        }
        // Wide places first, so that points stand in the middle. Far more room does not matter.
        const auto weight = [&](std::uint32_t n) { return std::min<int>(room_[n], spread / 2) - nodes_[n].floor.stance * 100; };
        std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) { return weight(a) > weight(b); });
        for (const std::uint32_t n : order) {
            if (covered[n]) continue;
            add(n);
            cover(n);
            if (made_.size() % 256 == 0) step(0.6f, "Placing points");
        }
    }

    std::uint32_t add(std::uint32_t node) {
        const auto [at, fresh] = by_node_.emplace(node, static_cast<std::uint32_t>(made_.size()));
        if (fresh) made_.push_back({node, none, 0, {}});
        return at->second;
    }

    // Gives every place to the point that is nearest on foot.
    void divide() {
        step(0.7f, "Linking points");
        owner_.assign(nodes_.size(), none);
        parent_.assign(nodes_.size(), none);
        cost_.assign(nodes_.size(), std::numeric_limits<float>::infinity());
        using Item = std::pair<float, std::uint32_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
        for (std::uint32_t i = 0; i < made_.size(); ++i) {
            if (made_[i].node == none) continue;
            owner_[made_[i].node] = i;
            cost_[made_[i].node] = 0;
            queue.push({0.f, made_[i].node});
        }
        while (!queue.empty()) {
            const auto [cost, n] = queue.top();
            queue.pop();
            if (cost > cost_[n]) continue;
            for (std::size_t d = 0; d < 8; ++d) {
                const std::uint32_t m = next_[n][d];
                if (m == none || !inside_[m]) continue;
                // Rather through the middle than along a wall.
                const float to = cost + (d % 2 ? 1.414f : 1.f) * (room_[m] == 0 ? 2.f : 1.f);
                if (to >= cost_[m]) continue;
                cost_[m] = to;
                owner_[m] = owner_[n];
                parent_[m] = n;
                queue.push({to, m});
            }
        }
    }

    bool kept(std::uint32_t made) const { return made_[made].old != none; }

    void join(std::uint32_t a, std::uint32_t b) {
        auto& links = made_[a].links;
        if (a != b && std::find(links.begin(), links.end(), b) == links.end()) links.push_back(b);
    }

    // Puts points along a walked path so that each stretch is straight.
    void lay(const std::vector<std::uint32_t>& path) {
        std::vector<std::pair<std::size_t, NavFlags>> stops; // where a point must be
        const std::size_t end = path.size() - 1;
        const auto marks = [&](std::size_t i) { return nodes_[path[i]].floor.marks; };
        const auto stance = [&](std::size_t i) { return nodes_[path[i]].floor.stance; };
        stops.emplace_back(0, 0);
        for (std::size_t i = 1; i <= end; ++i) {
            NavFlags flags = 0;
            if (marks(i) & gates) {
                std::size_t last = i;
                std::uint8_t all = 0;
                while (last < end && marks(last) & gates) all |= marks(last++);
                if (all & NavWorld::door) flags |= nav::door;
                if (all & NavWorld::wall) flags |= nav::block_wall;
                if (all & NavWorld::built) flags |= nav::block_bridge;
                stops.back().first == i - 1 ? void(stops.back().second |= flags) : void(stops.emplace_back(i - 1, flags));
                stops.emplace_back(last, flags);
                i = last;
            } else if (stance(i) != stance(i - 1)) {
                const std::size_t lower = stance(i) > stance(i - 1) ? i : i - 1;
                if (stops.back().first < lower) stops.emplace_back(lower, 0);
            }
        }
        if (stops.back().first != end) stops.emplace_back(end, 0);
        std::uint32_t previous = add(path[0]);
        made_[previous].flags |= stops[0].second;
        for (std::size_t s = 1; s < stops.size(); ++s) {
            const bool gate = (stops[s].second & stops[s - 1].second) != 0;
            std::size_t from = stops[s - 1].first;
            while (from < stops[s].first) {
                std::size_t to = stops[s].first;
                while (to > from + 1) {
                    const NavWorld::Walk w = world_.walk(feet(path[from]), feet(path[to]));
                    if (w.ok && w.stance <= std::max(stance(from), stance(to)) && (gate || !(w.marks & gates))) break;
                    to = from + std::max<std::size_t>(1, (to - from) * 3 / 4);
                }
                const std::uint32_t point = add(path[to]);
                if (to == stops[s].first) made_[point].flags |= stops[s].second;
                if (!kept(previous) || !kept(point)) {
                    join(previous, point);
                    join(point, previous);
                }
                previous = point;
                from = to;
            }
        }
    }

    std::vector<std::uint32_t> way_from_owner(std::uint32_t n) const {
        std::vector<std::uint32_t> out;
        for (; n != none; n = parent_[n]) out.push_back(n);
        std::reverse(out.begin(), out.end());
        return out;
    }

    void link() {
        struct Best {
            std::uint32_t a = none, b = none;
            float cost = std::numeric_limits<float>::infinity();
        };
        const auto key = [](std::uint32_t a, std::uint32_t b) { return static_cast<std::uint64_t>(a) << 32 | b; };
        std::unordered_map<std::uint64_t, Best> pairs;
        for (std::uint32_t n = 0; n < nodes_.size(); ++n) {
            if (!inside_[n] || owner_[n] == none) continue;
            for (std::size_t d = 0; d < 4; ++d) {
                const std::uint32_t m = next_[n][d];
                if (m == none || !inside_[m] || owner_[m] == none || owner_[m] == owner_[n]) continue;
                const bool swap = owner_[n] > owner_[m];
                Best& best = pairs[swap ? key(owner_[m], owner_[n]) : key(owner_[n], owner_[m])];
                const float cost = cost_[n] + cost_[m];
                if (cost < best.cost) best = {swap ? m : n, swap ? n : m, cost};
            }
        }
        // The same order on every computer.
        std::vector<std::pair<std::uint64_t, Best>> sorted(pairs.begin(), pairs.end());
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::size_t done = 0;
        for (const auto& [k, best] : sorted) {
            if (++done % 256 == 0) step(0.7f + 0.25f * static_cast<float>(done) / static_cast<float>(sorted.size()), "Linking points");
            const std::uint32_t a = static_cast<std::uint32_t>(k >> 32), b = static_cast<std::uint32_t>(k);
            if (kept(a) && kept(b)) continue;
            auto path = way_from_owner(best.a);
            const auto back = way_from_owner(best.b);
            path.insert(path.end(), back.rbegin(), back.rend());
            lay(path);
        }
        // Jumps, drops and ladders between points that are not neighbours on foot.
        std::unordered_map<std::uint64_t, std::pair<Special, float>> others;
        for (const Special& s : specials_) {
            if (!inside_[s.from] || !inside_[s.to]) continue;
            const std::uint32_t a = owner_[s.from], b = owner_[s.to];
            if (a == none || b == none || (a == b && s.way != Way::ladder) || (kept(a) && kept(b))) continue;
            if (s.way != Way::ladder && pairs.contains(a < b ? key(a, b) : key(b, a))) continue;
            // Bots with room to stand on both sides do not fall off again.
            const float cost = cost_[s.from] + cost_[s.to] + (room_[s.to] == 0 ? 2.f : 0.f);
            const auto [at, fresh] = others.emplace(s.way == Way::ladder ? key(s.from, s.to) | std::uint64_t{1} << 63 : key(a, b), std::pair(s, cost));
            if (!fresh && cost < at->second.second) at->second = {s, cost};
        }
        std::vector<std::pair<std::uint64_t, std::pair<Special, float>>> list(others.begin(), others.end());
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [k, item] : list) {
            const Special& s = item.first;
            if ((nodes_[s.from].floor.marks | nodes_[s.to].floor.marks) & gates) continue;
            lay(way_from_owner(s.from));
            lay(way_from_owner(s.to));
            const std::uint32_t from = add(s.from), to = add(s.to);
            join(from, to);
            if (s.way == Way::jump) made_[to].flags |= nav::jump_low;
            if (s.way == Way::ladder) {
                made_[from].flags |= nav::climb;
                made_[to].flags |= nav::climb;
            }
        }
    }

    Result<Generated> finish() {
        step(0.97f, "Writing them down");
        Generated out;
        out.nav = old_;
        out.nav.points.clear();
        out.places = places_;
        std::vector<WayId> ids(made_.size());
        for (std::size_t i = 0; i < made_.size(); ++i) ids[i] = kept(static_cast<std::uint32_t>(i)) ? old_.points[made_[i].old]->id : out.nav.next_id++;
        std::unordered_map<WayId, bool> stays;
        for (std::size_t i = 0; i < made_.size(); ++i) stays[ids[i]] = true;
        for (std::size_t i = 0; i < made_.size(); ++i) {
            const Made& m = made_[i];
            if (kept(static_cast<std::uint32_t>(i))) {
                ++out.kept;
                const WaypointPtr& before = old_.points[m.old];
                std::vector<WayId> links;
                for (const WayId l : before->links) {
                    if (stays.contains(l)) links.push_back(l);
                }
                for (const std::uint32_t l : m.links) {
                    if (std::find(links.begin(), links.end(), ids[l]) == links.end()) links.push_back(ids[l]);
                }
                if (links == before->links && !(m.flags & ~before->flags)) {
                    out.nav.points.push_back(before);
                    continue;
                }
                Waypoint w = *before;
                w.links = std::move(links);
                w.flags |= m.flags;
                out.nav.points.push_back(std::make_shared<const Waypoint>(std::move(w)));
                continue;
            }
            Waypoint w;
            w.id = ids[i];
            w.place(feet(m.node) + Vec3{0, 0, player::below_origin});
            w.flags = m.flags;
            const NavWorld::Floor& f = nodes_[m.node].floor;
            if (f.stance == 1) w.flags |= nav::crouch;
            if (f.stance == 2) w.flags |= nav::prone;
            if (f.marks & NavWorld::water) w.flags |= nav::in_water;
            if (f.marks & NavWorld::deep_water) w.flags |= nav::under_water;
            w.radius = static_cast<float>(std::clamp(room_[m.node] * grid, 16.0, 48.0));
            if (w.flags & (nav::door | nav::block_wall | nav::block_bridge | nav::climb | nav::jump_low)) w.radius = std::min(w.radius, 24.f);
            w.generated = true;
            for (const std::uint32_t l : m.links) w.links.push_back(ids[l]);
            out.nav.points.push_back(std::make_shared<const Waypoint>(std::move(w)));
            ++out.added;
        }
        if (out.nav.points.size() > max_waypoints) return Error{ErrorCode::too_large, "that would be more than 65,536 waypoints.", "", "Choose a larger distance between them."};
        out.removed = old_.points.size() - out.kept;
        out.notes = std::move(notes_);
        return out;
    }

    const NavWorld& world_;
    const MapContent& map_;
    const NavMap& old_;
    const GenerateOptions& options_;
    JobSystem& jobs_;
    Job* job_;
    double x0_ = 0, y0_ = 0;
    int width_ = 0, height_ = 0;
    std::vector<Node> nodes_;             // by cell, from below
    std::vector<std::uint32_t> first_;    // node of each cell
    std::vector<std::array<std::uint32_t, 8>> next_;
    std::vector<Special> specials_;
    std::vector<bool> inside_;
    std::vector<std::uint16_t> room_;
    std::vector<Made> made_;
    std::unordered_map<std::uint32_t, std::uint32_t> by_node_;
    std::vector<std::uint32_t> owner_, parent_;
    std::vector<float> cost_;
    std::vector<std::string> notes_;
    std::size_t places_ = 0;
};

} // namespace

Result<Generated> generate_waypoints(const NavWorld& world, const MapContent& map, const NavMap& existing, const GenerateOptions& options, JobSystem& jobs, Job* job) {
    GenerateOptions checked = options;
    if (!std::isfinite(checked.spacing)) checked.spacing = 224;
    checked.spacing = std::clamp(checked.spacing, 64.0, 1024.0);
    try {
        return Generator(world, map, existing, checked, jobs, job).run();
    } catch (const Cancelled&) {
        return Error{ErrorCode::cancelled, "stopped. The waypoints are as before.", "", ""};
    }
}

} // namespace spline
