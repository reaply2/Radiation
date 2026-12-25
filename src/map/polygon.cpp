#include "map/polygon.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spline {
namespace {

double turn(Flat a, Flat b, Flat c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
double gap(Flat a, Flat b) { return std::hypot(a.x - b.x, a.y - b.y); }
double off_line(Flat p, Flat a, Flat b) {
    const double dx = b.x - a.x, dy = b.y - a.y, d = dx * dx + dy * dy, t = d > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / d, 0.0, 1.0) : 0;
    return std::hypot(p.x - a.x - dx * t, p.y - a.y - dy * t);
}
bool crossing(Flat a, Flat b, Flat c, Flat d) {
    return turn(a, b, c) * turn(a, b, d) < 0 && turn(c, d, a) * turn(c, d, b) < 0;
}

// One ring out of a shape with holes: each hole is joined to the outside by a line that is walked twice.
Ring bridged(const std::vector<Ring>& shape) {
    Ring out = shape[0];
    if (area_of(out) < 0) std::reverse(out.begin(), out.end());
    std::vector<Ring> holes(shape.begin() + 1, shape.end());
    for (Ring& h : holes) if (area_of(h) > 0) std::reverse(h.begin(), h.end());
    std::erase_if(holes, [](const Ring& h) { return h.size() < 3; });
    const auto right = [](const Ring& r) { return std::max_element(r.begin(), r.end(), [](Flat a, Flat b) { return a.x < b.x; })->x; };
    std::sort(holes.begin(), holes.end(), [&](const Ring& a, const Ring& b) { return right(a) > right(b); });
    for (std::size_t n = 0; n < holes.size(); ++n) {
        const Ring& hole = holes[n];
        double best = std::numeric_limits<double>::max();
        std::size_t from = 0, to = hole.size();
        for (std::size_t j = 0; j < hole.size(); ++j) {
            for (std::size_t i = 0; i < out.size(); ++i) {
                const double d = gap(out[i], hole[j]);
                if (d >= best) continue;
                bool free = true;
                const auto blocks = [&](const Ring& r) { for (std::size_t k = 0; k < r.size() && free; ++k) free = !crossing(out[i], hole[j], r[k], r[(k + 1) % r.size()]); };
                blocks(out);
                for (std::size_t m = n; m < holes.size() && free; ++m) blocks(holes[m]);
                // The line must leave the corner towards the inside.
                const Flat before = out[(i + out.size() - 1) % out.size()], after = out[(i + 1) % out.size()];
                const bool wide = turn(before, out[i], after) < 0, l = turn(out[i], after, hole[j]) > 0, r = turn(before, out[i], hole[j]) > 0;
                if (free && (wide ? l || r : l && r)) best = d, from = i, to = j;
            }
        }
        if (to == hole.size()) continue; // it stays closed
        Ring next(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(from) + 1);
        for (std::size_t k = 0; k <= hole.size(); ++k) next.push_back(hole[(to + k) % hole.size()]);
        next.insert(next.end(), out.begin() + static_cast<std::ptrdiff_t>(from), out.end());
        out = std::move(next);
    }
    return out;
}

} // namespace

double area_of(const Ring& r) {
    double sum = 0;
    for (std::size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) sum += (r[j].x - r[0].x) * (r[i].y - r[0].y) - (r[i].x - r[0].x) * (r[j].y - r[0].y);
    return sum / 2;
}
bool contains(const Ring& r, Flat p) {
    bool in = false;
    for (std::size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) if ((r[i].y > p.y) != (r[j].y > p.y) && p.x < (r[j].x - r[i].x) * (p.y - r[i].y) / (r[j].y - r[i].y) + r[i].x) in = !in;
    return in;
}
bool contains(const std::vector<Ring>& shape, Flat p) {
    if (shape.empty() || !contains(shape[0], p)) return false;
    return std::none_of(shape.begin() + 1, shape.end(), [&](const Ring& hole) { return contains(hole, p); });
}

Ring simplified(const Ring& ring, double tolerance) {
    Ring r;
    for (const Flat p : ring) if (r.empty() || !(r.back() == p)) r.push_back(p);
    while (r.size() > 1 && r.front() == r.back()) r.pop_back();
    // The least important corner goes first, until all matter.
    while (r.size() > 3) {
        double least = std::numeric_limits<double>::max();
        std::size_t which = 0;
        for (std::size_t i = 0; i < r.size(); ++i) {
            const double d = off_line(r[i], r[(i + r.size() - 1) % r.size()], r[(i + 1) % r.size()]);
            if (d < least) least = d, which = i;
        }
        if (least > tolerance) break;
        r.erase(r.begin() + static_cast<std::ptrdiff_t>(which));
    }
    return r.size() >= 3 && std::abs(area_of(r)) > 1e-9 ? r : Ring{};
}

Ring hull_of(std::vector<Flat> p) {
    std::sort(p.begin(), p.end(), [](Flat a, Flat b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
    p.erase(std::unique(p.begin(), p.end()), p.end());
    if (p.size() < 3) return {};
    Ring h;
    for (const bool upper : {false, true}) {
        const std::size_t begin = h.size();
        for (std::size_t n = 0; n < p.size(); ++n) {
            const Flat q = upper ? p[p.size() - 1 - n] : p[n];
            while (h.size() >= begin + 2 && turn(h[h.size() - 2], h.back(), q) <= 0) h.pop_back();
            h.push_back(q);
        }
        h.pop_back();
    }
    return h.size() >= 3 ? h : Ring{};
}

Ring clipped(const Ring& ring, double x0, double y0, double x1, double y1) {
    Ring r = ring;
    for (int side = 0; side < 4 && !r.empty(); ++side) {
        const auto depth = [&](Flat p) { return side == 0 ? p.x - x0 : side == 1 ? x1 - p.x : side == 2 ? p.y - y0 : y1 - p.y; };
        Ring next;
        for (std::size_t i = 0; i < r.size(); ++i) {
            const Flat a = r[i], b = r[(i + 1) % r.size()];
            const double da = depth(a), db = depth(b);
            if (da >= 0) next.push_back(a);
            if ((da < 0) != (db < 0)) {
                const double t = da / (da - db);
                next.push_back({std::round(a.x + (b.x - a.x) * t), std::round(a.y + (b.y - a.y) * t)});
            }
        }
        r = std::move(next);
    }
    return hull_of(std::move(r));
}

std::vector<Ring> convex_parts(const std::vector<Ring>& shape) {
    if (shape.empty() || shape[0].size() < 3) return {};
    Ring r = bridged(shape);
    const double whole = area_of(r);
    std::vector<Ring> parts;
    // Cut off ears, the most regular ones first, which gives fewer slivers.
    while (r.size() > 3) {
        double best = -1;
        std::size_t ear = r.size();
        for (std::size_t i = 0; i < r.size(); ++i) {
            const Flat a = r[(i + r.size() - 1) % r.size()], b = r[i], c = r[(i + 1) % r.size()];
            const double t = turn(a, b, c);
            if (t < 0) continue;
            if (t == 0) { ear = i, best = 0; break; } // no corner at all
            bool free = true;
            for (const Flat p : r) if (!(p == a) && !(p == b) && !(p == c) && turn(a, b, p) >= 0 && turn(b, c, p) >= 0 && turn(c, a, p) >= 0) { free = false; break; }
            if (!free) continue;
            const double longest = std::max({gap(a, b), gap(b, c), gap(c, a)}), good = t / (longest * longest);
            if (good > best) best = good, ear = i;
        }
        if (ear == r.size()) return {};
        const Flat a = r[(ear + r.size() - 1) % r.size()], b = r[ear], c = r[(ear + 1) % r.size()];
        if (best > 0) parts.push_back({a, b, c});
        r.erase(r.begin() + static_cast<std::ptrdiff_t>(ear));
    }
    if (r.size() == 3 && area_of(r) > 0) parts.push_back(r);
    double sum = 0;
    for (const Ring& p : parts) sum += area_of(p);
    if (std::abs(sum - whole) > std::abs(whole) * 0.001 + 1) return {};
    // Join neighbours as long as the result stays convex.
    for (bool again = parts.size() < 2000; again;) {
        again = false;
        for (std::size_t i = 0; i < parts.size() && !again; ++i) {
            for (std::size_t j = i + 1; j < parts.size() && !again; ++j) {
                const Ring &a = parts[i], &b = parts[j];
                for (std::size_t k = 0; k < a.size() && !again; ++k) {
                    for (std::size_t m = 0; m < b.size() && !again; ++m) {
                        if (!(a[k] == b[(m + 1) % b.size()]) || !(a[(k + 1) % a.size()] == b[m])) continue;
                        Ring both;
                        for (std::size_t n = 0; n < a.size(); ++n) both.push_back(a[(k + 1 + n) % a.size()]);
                        for (std::size_t n = 2; n < b.size(); ++n) both.push_back(b[(m + n) % b.size()]);
                        bool convex = true;
                        for (std::size_t n = 0; n < both.size() && convex; ++n) convex = turn(both[n], both[(n + 1) % both.size()], both[(n + 2) % both.size()]) >= 0;
                        if (!convex) continue;
                        Ring clean = hull_of(both);
                        if (std::abs(area_of(clean) - area_of(a) - area_of(b)) > 0.5) continue;
                        parts[i] = std::move(both);
                        parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(j));
                        again = true;
                    }
                }
            }
        }
    }
    return parts;
}

std::optional<Ring> inset(const Ring& r, double distance) {
    const double sign = area_of(r) > 0 ? 1 : -1;
    Ring out;
    for (std::size_t i = 0; i < r.size(); ++i) {
        const Flat a = r[(i + r.size() - 1) % r.size()], b = r[i], c = r[(i + 1) % r.size()];
        const double la = gap(a, b), lb = gap(b, c);
        if (la < 1e-9 || lb < 1e-9) return std::nullopt;
        const Flat na{-(b.y - a.y) / la * sign, (b.x - a.x) / la * sign}, nb{-(c.y - b.y) / lb * sign, (c.x - b.x) / lb * sign};
        const double k = 1 + na.x * nb.x + na.y * nb.y;
        if (k < 0.15) return std::nullopt; // too sharp
        out.push_back({b.x + (na.x + nb.x) / k * distance, b.y + (na.y + nb.y) / k * distance});
    }
    for (std::size_t i = 0; i < r.size(); ++i) {
        const std::size_t j = (i + 1) % r.size();
        if ((out[j].x - out[i].x) * (r[j].x - r[i].x) + (out[j].y - out[i].y) * (r[j].y - r[i].y) <= 0) return std::nullopt;
        for (std::size_t k = 0; k < r.size(); ++k) if (crossing(out[i], out[j], r[k], r[(k + 1) % r.size()]) || (k != i && k != j && (k + 1) % r.size() != i && crossing(out[i], out[j], out[k], out[(k + 1) % r.size()]))) return std::nullopt;
    }
    return out;
}

FlatBox smallest_box(const Ring& ring) {
    FlatBox best;
    double least = std::numeric_limits<double>::max();
    const Ring h = hull_of(ring);
    for (std::size_t i = 0; i < h.size(); ++i) {
        const Flat a = h[i], b = h[(i + 1) % h.size()];
        const double l = gap(a, b);
        if (l < 1e-9) continue;
        const Flat u{(b.x - a.x) / l, (b.y - a.y) / l}, v{-u.y, u.x};
        double u0 = 1e30, u1 = -1e30, v0 = 1e30, v1 = -1e30;
        for (const Flat p : h) {
            const double pu = p.x * u.x + p.y * u.y, pv = p.x * v.x + p.y * v.y;
            u0 = std::min(u0, pu), u1 = std::max(u1, pu), v0 = std::min(v0, pv), v1 = std::max(v1, pv);
        }
        if ((u1 - u0) * (v1 - v0) >= least) continue;
        least = (u1 - u0) * (v1 - v0);
        const auto at = [&](double pu, double pv) { return Flat{u.x * pu + v.x * pv, u.y * pu + v.y * pv}; };
        if (u1 - u0 >= v1 - v0) best = {{at(u0, v0), at(u1, v0), at(u1, v1), at(u0, v1)}, u1 - u0, v1 - v0};
        else best = {{at(u1, v0), at(u1, v1), at(u0, v1), at(u0, v0)}, v1 - v0, u1 - u0};
    }
    return best;
}

} // namespace spline
