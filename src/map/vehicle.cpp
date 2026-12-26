#include "map/vehicle.h"

#include "core/platform.h"
#include "map/scene.h"
#include "map/site.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>

namespace spline {
namespace {

// Measured on the models of the game. As in its own maps, a script_mover has
// simple brushes that players and bullets hit, and "model2" is what they see
// (SP_script_mover in g_script.c).
// The back is a tray with a wall on the left, on the right and before the cab. It is open behind.
constexpr Aabb truck_solid[]{{{-1, -57, 8}, {164, 57, 54}}, {{0, 52, 54}, {162, 57, 84}}, {{0, -57, 54}, {162, -52, 84}}, {{162, -57, 54}, {166, 57, 84}}, {{164, -56, 8}, {228, 56, 108}}, {{228, -54, 8}, {280, 54, 80}}};
constexpr Aabb flat_truck_solid[]{{{0, -56, 8}, {164, 56, 50}}, {{164, -56, 8}, {228, 56, 108}}, {{228, -54, 8}, {280, 54, 80}}}; // until 2026-12-25
constexpr VehiclePart truck_parts[]{{"models/mapobjects/blitz_sd/blitzwheelsb.md3", "tag_wback", false, {68.7, 0.8, 20.6}, 21}, {"models/mapobjects/blitz_sd/blitzwheelsf.md3", "tag_wfront", false, {239.5, 0.8, 20.6}, 21}};
constexpr VehiclePart truck_cargo[]{{"", "tag_obj1", false, {26.3, 24.3, 53.7}, 0}, {"", "tag_obj2", false, {23.2, -25.3, 53.7}, 0}};
constexpr Aabb churchill_solid[]{{{-148, -72, -18}, {144, 72, 48}}, {{-60, -38, 48}, {44, 38, 84}}};
constexpr VehiclePart churchill_parts[]{{"models/mapobjects/tanks_sd/churchhill_turret.md3", "tag_turret", false, {0, 0, 48}, 0}};
constexpr std::pair<const char*, const char*> churchill_tracks[]{{"models/mapobjects/tanks_sd/bits_r", "models/mapobjects/tanks_sd/bits_forward"}, {"models/mapobjects/tanks_sd/bits_l", "models/mapobjects/tanks_sd/bits_forward"},
                                                                 {"models/mapobjects/tanks_sd/wheel_r", "models/mapobjects/tanks_sd/wheel_forward"}, {"models/mapobjects/tanks_sd/wheel_l", "models/mapobjects/tanks_sd/wheel_forward"}};
constexpr Aabb jagdpanther_solid[]{{{-184, -78, 4}, {158, 78, 84}}, {{-60, -56, 84}, {60, 56, 128}}};
constexpr VehiclePart jagdpanther_parts[]{{"models/mapobjects/tanks_sd/jagdpanther_africa_shell.md3", "tag_tank", false, {17.1, -24.5, 86.2}, 0}, {"models/mapobjects/tanks_sd/jagdpanther_africa_turret.md3", "tag_turret", true, {83.3, 0, 96.8}, 0}};
constexpr std::pair<const char*, const char*> jagdpanther_tracks[]{{"models/mapobjects/tanks_sd/jag_tracks_left", "models/mapobjects/tanks_sd/jag_tracks_alt_forward"}, {"models/mapobjects/tanks_sd/jag_tracks_right", "models/mapobjects/tanks_sd/jag_tracks_alt_forward"},
                                                                   {"models/mapobjects/tanks_sd/jag_wheels_left", "models/mapobjects/tanks_sd/jag_wheels_alt_forward"}, {"models/mapobjects/tanks_sd/jag_wheels_right", "models/mapobjects/tanks_sd/jag_wheels_alt_forward"},
                                                                   {"models/mapobjects/tanks_sd/jag_cogs_left", "models/mapobjects/tanks_sd/jag_cogs_alt_forward"}, {"models/mapobjects/tanks_sd/jag_cogs_right", "models/mapobjects/tanks_sd/jag_cogs_alt_forward"}};
// The area is a square around its tag, so it does not matter how the vehicle stands.
constexpr VehicleKind kinds[]{
    {"truck", "Truck", "models/mapobjects/blitz_sd/blitzbody.md3", 240, 0, truck_solid, "tag_wback", {68.7, 0.8, 20.6}, 288, truck_parts, "sound/vehicles/truck/truck_idle.wav", "sound/vehicles/truck/truck_move.wav",
     "models/mapobjects/blitz_sd/blitzbody_damaged.MD3", "sound/vehicles/truck/truck_stop.wav", "tag_wfront", false, {239.5, 0.8, 20.6}, 1050, "gfx/limbo/cm_truck", truck_cargo, {}},
    {"churchill", "Churchill tank", "models/mapobjects/tanks_sd/churchhill.md3", 144, 20, churchill_solid, "tag_turret", {0, 0, 48}, 256, churchill_parts, "sound/vehicles/tank/tank_idle.wav", "sound/vehicles/tank/tank_move.wav",
     "models/mapobjects/tanks_sd/churchhill_broken.md3", "sound/vehicles/tank/tank_stop.wav", "tag_turret", false, {0, 0, 48}, 1200, "gfx/limbo/cm_churchill", {}, churchill_tracks, "browning"},
    {"jagdpanther", "Jagdpanther tank", "models/mapobjects/tanks_sd/jagdpanther_africa_tracks.md3", 158, 0, jagdpanther_solid, "tag_tank", {17.1, -24.5, 86.2}, 272, jagdpanther_parts, "sound/vehicles/tank/tank_idle.wav", "sound/vehicles/tank/tank_move.wav",
     "models/mapobjects/tanks_sd/jagdpanther_africa_tracks2.md3", "sound/vehicles/tank/tank_stop.wav", "tag_smoke", true, {-108.7, 0, 86.2}, 1200, "gfx/limbo/cm_jagdpanther", {}, jagdpanther_tracks, "mg42"},
};

std::string text_of(double v) {
    char buffer[32];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof buffer, std::round(v * 8) / 8 + 0.0); // no "-0"
    return ec == std::errc() ? std::string(buffer, end) : "0";
}
std::string text_of(Vec3 v) { return text_of(v.x) + " " + text_of(v.y) + " " + text_of(v.z); }

double flat(Vec3 v) { return std::hypot(v.x, v.y); }
Vec3 mix(Vec3 a, Vec3 b, double t) { return a + (b - a) * t; }

// A line of many short pieces, and how far along each of them begins.
struct Line {
    std::vector<Vec3> at;
    std::vector<double> along;
    double length() const { return along.empty() ? 0 : along.back(); }
    void add(Vec3 p) {
        along.push_back(at.empty() ? 0 : along.back() + spline::length(p - at.back()));
        at.push_back(p);
    }
    Vec3 place(double s) const {
        const auto it = std::lower_bound(along.begin(), along.end(), s);
        if (it == along.begin()) return at.front();
        if (it == along.end()) return at.back();
        const auto i = static_cast<std::size_t>(it - along.begin());
        const double part = along[i] - along[i - 1];
        return part < 1e-9 ? at[i] : mix(at[i - 1], at[i], (s - along[i - 1]) / part);
    }
};

Vec3 turned(Vec3 v, Vec3 angles) {
    Entity e;
    e.keys.push_back({"angles", text_of(angles.x) + " " + text_of(angles.y) + " " + text_of(angles.z)});
    return entity_transform(e).direction(v);
}

Status put(MapEdit& edit, ObjectId id, std::initializer_list<std::pair<const char*, std::string>> keys) {
    for (const auto& [key, value] : keys) {
        if (auto s = edit.set_key(id, key, value); !s) return s;
    }
    return {};
}

Result<ObjectId> solid(MapDocument& document, MapEdit& edit, const Aabb& box, const char* texture) {
    ShapeSpec spec;
    spec.box = box;
    const auto made = add_shape(document, edit, spec, {texture, texture, texture});
    if (!made) return made.error();
    if (made->empty()) return Error{ErrorCode::internal, "a block of the vehicle was not made.", "", ""};
    return made->front();
}

// Brushes with an origin, as an entity.
Result<ObjectId> with_origin(MapDocument& document, MapEdit& edit, std::span<const Aabb> boxes, Vec3 origin, const char* texture, const char* classname) {
    std::vector<ObjectId> brushes;
    for (const Aabb& b : boxes) {
        const auto id = solid(document, edit, {b.min + origin, b.max + origin}, texture);
        if (!id) return id;
        brushes.push_back(*id);
    }
    const auto entity = make_entity(document, edit, brushes, classname);
    if (!entity) return entity;
    const auto middle = solid(document, edit, {origin - Vec3{4, 4, 4}, origin + Vec3{4, 4, 4}}, "common/origin");
    if (!middle) return middle;
    const ObjectId ids[]{*middle};
    if (auto s = edit.move_to_entity(ids, *entity); !s) return s.error();
    return entity;
}

std::string point_name(const std::string& base, std::size_t i) { return base + "_way" + std::to_string(i + 1); }

Result<std::vector<ObjectId>> add_points(const Route& route, const VehicleKind& kind, const std::string& base, std::span<const Vec3> corners, MapEdit& edit, const Catalogue& catalogue) {
    std::vector<ObjectId> out;
    for (std::size_t i = 0; i < route.points.size(); ++i) {
        const RoutePoint& p = route.points[i];
        const Vec3 at = p.at + Vec3{0, 0, kind.height};
        const auto id = add_point_entity(edit, catalogue, "info_train_spline_main", at);
        if (!id) return id.error();
        if (auto s = put(edit, *id, {{"_group", base}, {"targetname", point_name(base, i)}}); !s) return s.error();
        if (i + 1 < route.points.size()) {
            if (auto s = edit.set_key(*id, "target", point_name(base, i + 1)); !s) return s.error();
        }
        if (p.corner >= 0) {
            if (auto s = edit.set_key(*id, "_corner", text_of(corners[static_cast<std::size_t>(p.corner)] - at)); !s) return s.error();
        }
        out.push_back(*id);
    }
    return out;
}

} // namespace

std::span<const VehicleKind> vehicle_kinds() { return kinds; }
const VehicleKind* find_vehicle_kind(std::string_view id) {
    const auto it = std::find_if(std::begin(kinds), std::end(kinds), [&](const VehicleKind& k) { return iequals(k.id, id); });
    return it == std::end(kinds) ? nullptr : it;
}

Result<Route> plan_route(std::span<const Vec3> given, const VehicleKind& kind, const Floor& floor, std::span<const Vec3> blocks, bool fit) {
    if (given.size() < 2) return Error{ErrorCode::invalid_argument, "the way needs a start and an end.", "", "Click at least two places."};
    if (given.size() > max_route_corners) return Error{ErrorCode::too_large, "the way has more than " + std::to_string(max_route_corners) + " corners.", "", "Leave some out."};
    for (std::size_t i = 0; i < given.size(); ++i) {
        if (!std::isfinite(given[i].x + given[i].y + given[i].z) || std::abs(given[i].x) > 65536 || std::abs(given[i].y) > 65536 || std::abs(given[i].z) > 65536) return Error{ErrorCode::invalid_argument, "a corner of the way is outside of the map.", "", ""};
        if (i && flat(given[i] - given[i - 1]) < 48) return Error{ErrorCode::invalid_argument, "corners " + std::to_string(i) + " and " + std::to_string(i + 1) + " of the way are too close together.", "", "Move one of them, or remove it."};
    }
    // Round corners. Each inner corner knows where the curve passes it.
    Line rough;
    std::vector<double> corner_at(given.size(), 0);
    rough.add(given[0]);
    for (std::size_t i = 1; i + 1 < given.size(); ++i) {
        const Vec3 in = given[i] - given[i - 1], out = given[i + 1] - given[i];
        const Vec3 a = given[i] - in * (std::min(256.0, length(in) / 2) / length(in)), b = given[i] + out * (std::min(256.0, length(out) / 2) / length(out));
        for (int k = 0; k <= 8; ++k) {
            const double t = k / 8.0;
            rough.add(mix(mix(a, given[i], t), mix(given[i], b, t), t));
            if (k == 4) corner_at[i] = rough.length();
        }
    }
    rough.add(given.back());
    corner_at.back() = rough.length();

    // Along the ground, in short steps, so that it stays on a bridge or under a roof.
    Line line;
    std::vector<double> marks(given.size(), 0); // the corners again, on the new line
    constexpr double step = 32;
    double last = 0, height = given[0].z;
    std::size_t next = 0;
    const auto walk = [&](double s) {
        Vec3 p = rough.place(s);
        const double guess = height + (p.z - rough.place(last).z);
        if (floor) {
            const auto found = floor(p.x, p.y, guess + 48);
            height = found && *found > guess - 192 ? *found : guess;
            p.z = height;
        } else height = p.z;
        last = s;
        line.add(p);
    };
    for (double s = 0; next < given.size();) {
        if (corner_at[next] <= s + 0.01) {
            walk(corner_at[next]);
            marks[next++] = line.length();
            if (next == given.size()) break;
        } else walk(s);
        s = std::max(s + step, last + 0.02);
        if (next < given.size() && s > corner_at[next]) s = corner_at[next];
    }
    Route route;
    route.length = line.length();
    if (route.length < kind.length + 64) return Error{ErrorCode::invalid_argument, "the way is too short for this vehicle.", "", "It needs at least " + std::to_string(static_cast<int>(kind.length) + 64) + " units."};

    // Points where they must be: corners, and the place where its front reaches the end.
    struct Mark { double at; int corner; bool stop; };
    std::vector<Mark> must;
    for (std::size_t i = 0; i < marks.size(); ++i) must.push_back({marks[i], static_cast<int>(i), false});
    const double stop = route.length - kind.length;
    const auto near = std::min_element(must.begin(), must.end(), [&](const Mark& a, const Mark& b) { return std::abs(a.at - stop) < std::abs(b.at - stop); });
    if (std::abs(near->at - stop) < 24 && near->corner != 0 && near + 1 != must.end()) near->stop = true;
    else must.insert(std::upper_bound(must.begin(), must.end(), stop, [](double s, const Mark& m) { return s < m.at; }), {stop, -1, true});
    // Roadblocks: it waits a little before each. Its origin is behind its front.
    double front = 0;
    for (const Aabb& b : kind.solid) front = std::max(front, b.max.x);
    std::vector<double> holds, used;
    for (const Vec3 block : blocks) {
        double best = 1e18, along = 0;
        for (std::size_t i = 1; i < line.at.size(); ++i) {
            const Vec3 a = line.at[i - 1], d = line.at[i] - a;
            const double size = d.x * d.x + d.y * d.y;
            const double t = size < 1e-9 ? 0 : std::clamp(((block.x - a.x) * d.x + (block.y - a.y) * d.y) / size, 0.0, 1.0);
            const Vec3 p = a + d * t;
            // A way that crosses itself on a bridge passes twice, so the height counts too.
            const double away = length(block - p);
            if (away < best) best = away, along = line.along[i - 1] + (line.along[i] - line.along[i - 1]) * t;
        }
        // With `fit` they follow a new way, and keep their distance as far as there is room.
        if (fit) {
            const double from = 48 + front + 72, to = std::max(from, stop + front + 72);
            along = std::clamp(along, from, to);
            for (const double other : used) if (std::abs(along - other) < 256) along = other + 256 <= to ? other + 256 : std::max(from, other - 256);
            used.push_back(along);
        }
        const double hold = along - front - 72;
        if (hold < 48 - 1e-6) return Error{ErrorCode::invalid_argument, "a roadblock is too close to where the vehicle starts.", "", "Put it at least " + std::to_string(static_cast<int>(front) + 128) + " units further along the way."};
        if (hold > stop + 1e-6) return Error{ErrorCode::invalid_argument, "a roadblock is behind the place where the vehicle stops.", "", "Put it further back on the way."};
        RouteBlock b;
        b.at = line.place(along);
        const Vec3 facing = line.place(std::min(along + 24, route.length)) - line.place(std::max(along - 24, 0.0));
        b.yaw = std::round(std::atan2(facing.y, facing.x) * 180 / std::numbers::pi);
        b.at = {std::round(b.at.x), std::round(b.at.y), std::floor(b.at.z)};
        route.blocks.push_back(b);
        double use = hold;
        for (const Mark& m : must) if (m.at > 1 && std::abs(m.at - hold) < 24) use = m.at;
        holds.push_back(use);
        if (std::none_of(must.begin(), must.end(), [&](const Mark& m) { return m.at == use; })) must.insert(std::upper_bound(must.begin(), must.end(), use, [](double s, const Mark& m) { return s < m.at; }), {use, -1, false});
    }
    // Between them the game drives straight on, so more points come where the ground bends.
    const auto far_off = [&](double a, double b) {
        const Vec3 from = line.place(a), to = line.place(b);
        double most = 0;
        for (double s = a + step / 2; s < b; s += step / 2) {
            const Vec3 on = line.place(s), straight = mix(from, to, (s - a) / (b - a));
            most = std::max({most, std::abs(on.z - straight.z), flat(on - straight)});
        }
        return most;
    };
    const auto between = [&](auto&& self, double a, double b) -> void {
        const double size = b - a;
        if (size <= 256 && (size < 80 || far_off(a, b) <= 6)) return;
        const double middle = (a + b) / 2;
        self(self, a, middle);
        route.points.push_back({line.place(middle), -1});
        self(self, middle, b);
    };
    for (std::size_t i = 0; i < must.size(); ++i) {
        if (i) between(between, must[i - 1].at, must[i].at);
        if (must[i].stop) route.stop = route.points.size();
        for (std::size_t k = 0; k < holds.size(); ++k) if (holds[k] == must[i].at) route.blocks[k].leg = route.points.size();
        route.points.push_back({line.place(must[i].at), must[i].corner});
    }
    for (RoutePoint& p : route.points) p.at = {std::round(p.at.x), std::round(p.at.y), std::ceil(p.at.z * 8 - 0.01) / 8};
    if (route.points.size() > max_route_points) return Error{ErrorCode::too_large, "the way is too long. It would need " + std::to_string(route.points.size()) + " points, and " + std::to_string(max_route_points) + " fit.", "", "Make it shorter, or lead it over smoother ground."};
    return route;
}

Vec3 start_angles(const Route& route, const VehicleKind& kind) {
    // As the game does it for TR_SPLINE in BG_EvaluateTrajectory: towards the place ahead on the way.
    double left = kind.length;
    Vec3 ahead = route.points.back().at;
    for (std::size_t i = 1; i < route.points.size(); ++i) {
        const Vec3 a = route.points[i - 1].at, b = route.points[i].at;
        const double size = length(b - a);
        if (size >= left) {
            ahead = mix(a, b, left / size);
            break;
        }
        left -= size;
    }
    const Vec3 d = ahead - route.points.front().at;
    return {-std::atan2(d.z, flat(d)) * 180 / std::numbers::pi, std::atan2(d.y, d.x) * 180 / std::numbers::pi, 0};
}

namespace {

const std::string& key_of(const Entity& e, std::string_view key) {
    static const std::string none;
    const std::string* v = e.find(key);
    return v ? *v : none;
}

// Where a vehicle stands in the map.
struct Stand {
    MapDocument& document;
    MapEdit& edit;
    const Catalogue& catalogue;
    const VehicleKind& kind;
    std::string base;
    bool allies;
    Vec3 origin, angles;
    std::vector<ObjectId> made;

    // Everything that hangs on it knows its place, so that all of it can move together.
    Status keep(ObjectId id, Vec3 at, double yaw, const std::string& name, std::initializer_list<std::pair<const char*, std::string>> keys) {
        made.push_back(id);
        if (auto s = put(edit, id, {{"_group", base}, {"_vehicle_at", text_of(at)}, {"targetname", name}, {"scriptname", name}}); !s) return s;
        if (yaw != 0) if (auto s = edit.set_key(id, "_vehicle_yaw", text_of(yaw)); !s) return s;
        return put(edit, id, keys);
    }
    Status model(const char* file, Vec3 at, double yaw, const std::string& name) {
        const auto id = add_point_entity(edit, catalogue, "misc_gamemodel", origin + turned(at, angles));
        return id ? keep(*id, at, yaw, name, {{"model", file}, {"angles", text_of(angles + Vec3{0, yaw, 0})}}) : Status(id.error());
    }
    Status area(const char* classname, const Aabb& box, Vec3 at, const std::string& name, std::initializer_list<std::pair<const char*, std::string>> keys) {
        const Aabb boxes[]{box};
        const auto id = with_origin(document, edit, boxes, origin + turned(at, angles), "common/trigger", classname);
        if (!id) return id.error();
        if (auto s = edit.set_key(*id, "_vehicle_area", "1"); !s) return s;
        return keep(*id, at, 0, name, keys);
    }
    // As the truck of goldrush: the script_mover dies and comes back, and engineers repair a
    // func_constructible that nobody sees, see script_mover_use in g_script.c.
    Status repairs(int health, const std::string& name) {
        const std::string fix = base + "_repair";
        if (auto s = area("trigger_objective_info", {{-kind.area + 64, -kind.area + 64, -96}, {kind.area - 64, kind.area - 64, 96}}, kind.area_at, fix + "_area",
                          {{"target", fix}, {"track", "the " + name}, {"shortname", name}, {"override", "The " + name + " has been repaired"}, {"customalliesimage", kind.map_icon}, {"customaxisimage", kind.map_icon},
                           // ALLIED_OBJECTIVE 2 or AXIS_OBJECTIVE 1, MESSAGE_OVERRIDE 4, TANK 8
                           {"spawnflags", allies ? "14" : "13"}}); !s) return s;
        // In the ground under the start, where no explosion reaches it (CanDamage in g_combat.c),
        // and of a texture that stops nobody. START_BUILT 1, AXIS 4 or ALLIED 8, NO_AAS_BLOCKING 32.
        const Vec3 below{0, 0, -96 - kind.height};
        const Aabb box{below + Vec3{-8, -8, -8}, below + Vec3{8, 8, 8}};
        const auto hidden = solid(document, edit, {box.min + origin, box.max + origin}, "common/trigger");
        if (!hidden) return hidden.error();
        const ObjectId ids[]{*hidden};
        const auto built = make_entity(document, edit, ids, "func_constructible");
        if (!built) return built.error();
        if (auto s = edit.set_key(*built, "_vehicle_area", "1"); !s) return s;
        if (auto s = keep(*built, below, 0, fix, {{"spawnflags", allies ? "41" : "37"}, {"constructible_class", "2"}, {"constructible_health", std::to_string(health)}, {"track", base}}); !s) return s;
        // BLACK 1, START_OFF comes from the script, see SP_target_smoke in g_target.c.
        const auto smoke = add_point_entity(edit, catalogue, "target_smoke", origin + turned(kind.smoke_at, angles));
        if (!smoke) return smoke.error();
        return keep(*smoke, kind.smoke_at, 0, base + "_smoke", {{"spawnflags", "5"}, {"start_size", "16"}, {"end_size", "48"}});
    }
};

std::string mover_flags(bool allies, bool damage, bool gun) { // SOLID 2, EXPLOSIVEDAMAGEONLY 4, RESURECTABLE 8, COMPASS 16, ALLIED 32, AXIS 64, MOUNTED_GUN 128, see SP_script_mover in g_script.c
    return std::to_string(2 + (damage ? 4 + 8 : 0) + 16 + (allies ? 32 : 64) + (gun ? 128 : 0));
}

Status set_body(MapEdit& edit, ObjectId body, const VehicleKind& kind, const std::string& base, bool allies, int health, const std::string& name, bool gun) {
    if (auto s = put(edit, body, {{"_name", name}, {"spawnflags", mover_flags(allies, health > 0, gun && *kind.gun)}}); !s) return s;
    // The part with "tag_player", where the gun and the eyes of the player go. Without it the game takes
    // the body, which has no such tag, and puts both into the middle of the tank (script_mover_spawn in
    // g_script.c, CG_AttachBitsToTank in cg_ents.c). It is there without the gun too, for who ticks MOUNTED_GUN.
    if (*kind.gun) if (auto s = put(edit, body, {{"tagent", base + "_part1"}, {"gun", kind.gun}}); !s) return s;
    if (health > 0) return put(edit, body, {{"health", std::to_string(health)}, {"description", name}});
    for (const char* key : {"health", "description"}) {
        const auto at = edit.document().locate(body);
        if (at.found() && edit.document().content().entities[at.entity].find(key)) if (auto s = edit.remove_key(body, key); !s) return s;
    }
    return {};
}

const Entity* entity_of(const MapContent& map, ObjectId id) {
    const auto it = std::find_if(map.entities.begin(), map.entities.end(), [&](const Entity& e) { return e.id == id; });
    return it == map.entities.end() ? nullptr : &*it;
}

std::vector<Vec3> places_of(const Vehicle& v) {
    std::vector<Vec3> out;
    for (const Roadblock& b : v.blocks) out.push_back(b.at);
    return out;
}

Result<Stand> stand_of(const Vehicle& v, MapDocument& document, MapEdit& edit, const Catalogue& catalogue) {
    const Entity* body = entity_of(document.content(), v.body);
    const auto origin = body ? origin_of_brushes(document.content(), *body) : std::nullopt;
    if (!origin) return Error{ErrorCode::not_found, "the vehicle " + v.base + " has lost its brush with common/origin.", "", "Delete it and make a new one."};
    Vec3 angles;
    if (const std::string* text = body->find("angles")) static_cast<void>(parse_vector(*text, angles));
    return Stand{document, edit, catalogue, *v.kind, v.base, v.allies, *origin, angles, {}};
}

} // namespace

Result<VehicleMade> add_vehicle(const VehicleSpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue) {
    const VehicleKind* kind = find_vehicle_kind(spec.kind);
    if (!kind) return Error{ErrorCode::invalid_argument, "There is no vehicle called \"" + spec.kind + "\".", "", "Use one of: truck, churchill, jagdpanther."};
    const auto route = plan_route(spec.corners, *kind, spec.floor, spec.blocks, true);
    if (!route) return route.error();
    VehicleMade out;
    out.legs = route->stop, out.blocks = route->blocks;
    Stand stand{document, edit, catalogue, *kind, spec.base, spec.allies, route->points[0].at + Vec3{0, 0, kind->height}, start_angles(*route, *kind), {}};

    // The brushes look along +x. The game turns them with the model, by the key "angles".
    const auto body = with_origin(document, edit, kind->solid, stand.origin, "common/clipweap_metal", "script_mover");
    if (!body) return body.error();
    out.objects.push_back(*body);
    if (auto s = put(edit, *body, {{"_group", spec.base}, {"_vehicle", kind->id}, {"targetname", spec.base}, {"scriptname", spec.base}, {"model2", kind->model}, {"angles", text_of(stand.angles)}}); !s) return s.error();
    if (auto s = set_body(edit, *body, *kind, spec.base, spec.allies, spec.health, spec.name, spec.gun); !s) return s.error();

    int number = 0;
    for (const VehiclePart& part : kind->parts) if (auto s = stand.model(part.model, part.at, 0, spec.base + "_part" + std::to_string(++number)); !s) return s.error();
    // AXIS_ONLY 1, ALLIED_ONLY 2, see Touch_Multi in g_trigger.c. It travels along.
    if (auto s = stand.area("trigger_multiple", {{-kind->area, -kind->area, -96}, {kind->area, kind->area, 128}}, kind->area_at, spec.base + "_area", {{"spawnflags", spec.allies ? "2" : "1"}, {"wait", "0.1"}}); !s) return s.error();
    if (spec.health > 0) if (auto s = stand.repairs(spec.health, spec.name); !s) return s.error();
    out.objects.insert(out.objects.end(), stand.made.begin(), stand.made.end());

    const auto points = add_points(*route, *kind, spec.base, spec.corners, edit, catalogue);
    if (!points) return points.error();
    out.objects.insert(out.objects.end(), points->begin(), points->end());
    return out;
}

std::optional<Vec3> origin_of_brushes(const MapContent& map, const Entity& entity) {
    for (const PrimitivePtr& p : entity.primitives) {
        const Brush* brush = p->brush();
        if (!brush || brush->faces.empty()) continue;
        std::string name = ascii_lower(map.shaders.name(brush->faces[0].shader));
        if (name.starts_with("textures/")) name.erase(0, 9);
        if (name == "common/origin") return bounds_of(*p).center();
    }
    return std::nullopt;
}

bool renew_truck_body(MapContent& map, Entity& body) {
    const std::string* kind = body.find("_vehicle");
    const auto origin = kind && iequals(*kind, "truck") ? origin_of_brushes(map, body) : std::nullopt;
    if (!origin || body.primitives.size() != std::size(flat_truck_solid) + 1) return false;
    std::vector<PrimitivePtr> kept;
    std::size_t old = 0;
    std::uint32_t shader = 0;
    for (const PrimitivePtr& p : body.primitives) {
        const Aabb at = bounds_of(*p);
        const bool known = p->brush() && !p->brush()->faces.empty() && std::any_of(std::begin(flat_truck_solid), std::end(flat_truck_solid), [&](const Aabb& b) { return length(at.min - b.min - *origin) < 0.5 && length(at.max - b.max - *origin) < 0.5; });
        if (known) ++old, shader = p->brush()->faces[0].shader;
        else kept.push_back(p);
    }
    if (old != std::size(flat_truck_solid)) return false; // somebody made it different
    for (const Aabb& b : truck_solid) {
        auto made = std::make_shared<Primitive>();
        made->id = map.next_id++;
        made->data = make_box(b.min + *origin, b.max + *origin, shader, map.brush_format);
        kept.push_back(std::move(made));
    }
    body.primitives = std::move(kept);
    return true;
}

std::optional<Vehicle> find_vehicle(const MapContent& map, ObjectId part) {
    const Entity* found = nullptr;
    for (const Entity& e : map.entities) {
        if (e.id == part || std::any_of(e.primitives.begin(), e.primitives.end(), [&](const PrimitivePtr& p) { return p->id == part; })) {
            found = &e;
            break;
        }
    }
    if (!found) return std::nullopt;
    if (!iequals(found->classname(), "script_mover") || !found->find("_vehicle")) {
        // A roadblock and the boxes to steal know their vehicle, and the rest is in one group with it.
        std::string owner = key_of(*found, "_vehicle_of");
        if (owner.empty()) owner = key_of(*found, "_group");
        if (owner.empty()) return std::nullopt;
        const auto body = std::find_if(map.entities.begin(), map.entities.end(), [&](const Entity& e) { return iequals(e.classname(), "script_mover") && e.find("_vehicle") && iequals(key_of(e, "targetname"), owner); });
        if (body == map.entities.end()) return std::nullopt;
        found = &*body;
    }
    Vehicle out;
    const std::string* name = found->find("targetname");
    out.kind = find_vehicle_kind(*found->find("_vehicle"));
    if (!out.kind || !name) return std::nullopt;
    out.base = *name;
    out.body = found->id;
    out.name = key_of(*found, "_name");
    out.health = std::clamp(std::atoi(key_of(*found, "health").c_str()), 0, 100000);
    if (const std::string* flags = found->find("spawnflags")) out.allies = (std::atoi(flags->c_str()) & 64) == 0, out.gun = *out.kind->gun && (std::atoi(flags->c_str()) & 128) != 0;
    out.objects.push_back(found->id);
    std::vector<std::pair<int, const Entity*>> points;
    const std::string way = ascii_lower(out.base) + "_way", parts = ascii_lower(out.base) + "_part";
    for (const Entity& e : map.entities) {
        const std::string low = ascii_lower(key_of(e, "targetname"));
        if (iequals(key_of(e, "_vehicle_of"), out.base)) {
            if (iequals(e.classname(), "func_constructible")) {
                Roadblock b;
                b.base = key_of(e, "targetname"), b.name = key_of(e, "_name"), b.built = e.id;
                b.number = std::clamp(std::atoi(key_of(e, "_vehicle_number").c_str()), 1, max_roadblocks);
                b.width = std::atof(key_of(e, "_width").c_str());
                Aabb box;
                for (const PrimitivePtr& p : e.primitives) box.add(bounds_of(*p).min), box.add(bounds_of(*p).max);
                if (box.empty() || b.base.empty()) continue;
                b.at = {box.center().x, box.center().y, box.min.z};
                for (const Entity& x : map.entities) {
                    const std::string mine = key_of(x, "targetname");
                    if (!iequals(key_of(x, "_group"), b.base) && !iequals(key_of(x, "_group"), b.base + "_materials") && x.id != e.id) continue;
                    b.objects.push_back(x.id);
                    Vec3 angles;
                    if (iequals(mine, b.base + "_parts") && parse_vector(key_of(x, "angles"), angles)) b.yaw = angles.y + 45;
                }
                out.blocks.push_back(std::move(b));
            } else {
                out.crate_objects.push_back(e.id);
                if (e.classname().starts_with("team_CTF_")) out.crates = std::clamp(std::atoi(key_of(e, "count").c_str()), 1, 2), out.crate_name = key_of(e, "_name");
            }
            continue;
        }
        if (low.empty() || e.id == found->id) continue;
        if (iequals(e.classname(), "info_train_spline_main") && low.starts_with(way)) points.emplace_back(std::atoi(low.c_str() + way.size()), &e);
        else if (iequals(low, out.base + "_area")) out.area = e.id, out.objects.push_back(e.id);
        else if (low.starts_with(parts) || (e.find("_vehicle_at") && iequals(key_of(e, "_group"), out.base))) out.objects.push_back(e.id);
    }
    std::sort(out.blocks.begin(), out.blocks.end(), [](const Roadblock& a, const Roadblock& b) { return a.number < b.number; });
    std::sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [number, e] : points) {
        out.points.push_back(e->id);
        out.objects.push_back(e->id);
        Vec3 offset;
        if (const std::string* text = e->find("_corner"); text && parse_vector(*text, offset)) out.corners.push_back(entity_transform(*e).origin + offset);
    }
    return out;
}

Result<VehicleMade> change_vehicle_route(const Vehicle& v, std::span<const Vec3> corners, const Floor& floor, MapDocument& document, MapEdit& edit, const Catalogue& catalogue) {
    const auto route = plan_route(corners, *v.kind, floor, places_of(v), true);
    if (!route) return route.error();
    VehicleMade out;
    out.legs = route->stop, out.blocks = route->blocks;
    const Vec3 origin = route->points[0].at + Vec3{0, 0, v.kind->height}, angles = start_angles(*route, *v.kind);
    // What somebody changed on the parts stays. Only their places are new.
    const auto move_to = [&](ObjectId id, Vec3 to) -> Status {
        const auto at = document.locate(id);
        if (!at.found()) return {};
        const Entity& e = document.content().entities[at.entity];
        const std::optional<Vec3> from = e.primitives.empty() ? std::optional(entity_transform(e).origin) : origin_of_brushes(document.content(), e);
        return from ? edit.translate(std::span(&id, 1), to - *from) : Status();
    };
    if (auto s = move_to(v.body, origin); !s) return s.error();
    if (auto s = edit.set_key(v.body, "angles", text_of(angles)); !s) return s.error();
    for (const ObjectId id : v.objects) {
        const Entity* e = entity_of(document.content(), id);
        if (!e || id == v.body || std::find(v.points.begin(), v.points.end(), id) != v.points.end()) continue;
        Vec3 at;
        if (!parse_vector(key_of(*e, "_vehicle_at"), at)) {
            // Made by an older version.
            if (id == v.area) at = v.kind->area_at;
            for (std::size_t i = 0; i < v.kind->parts.size(); ++i) if (iequals(key_of(*e, "targetname"), v.base + "_part" + std::to_string(i + 1))) at = v.kind->parts[i].at;
        }
        const double yaw = std::atof(key_of(*e, "_vehicle_yaw").c_str());
        const bool point = e->primitives.empty();
        if (iequals(e->classname(), "func_constructible")) {
            // It has no brush with an origin, because the game would move it away from the ground.
            Aabb box;
            for (const PrimitivePtr& p : e->primitives) box.add(bounds_of(*p).min), box.add(bounds_of(*p).max);
            if (auto s = edit.translate(std::span(&id, 1), origin + at - box.center()); !s) return s.error();
            continue;
        }
        if (auto s = move_to(id, origin + turned(at, angles)); !s) return s.error();
        if (point) if (auto s = edit.set_key(id, "angles", text_of(angles + Vec3{0, yaw, 0})); !s) return s.error();
    }
    for (const ObjectId id : v.points) if (auto s = edit.remove_entity(id); !s) return s.error();
    const auto points = add_points(*route, *v.kind, v.base, corners, edit, catalogue);
    if (!points) return points.error();
    for (std::size_t i = 0; i < v.blocks.size(); ++i) if (auto s = move_roadblock(v.blocks[i], route->blocks[i], floor, document, edit); !s) return s.error();
    for (const ObjectId id : v.objects) if (std::find(v.points.begin(), v.points.end(), id) == v.points.end()) out.objects.push_back(id);
    out.objects.insert(out.objects.end(), points->begin(), points->end());
    return out;
}

Result<VehicleMade> change_vehicle_kind(const Vehicle& v, const VehicleKind& kind, const Floor& floor, MapDocument& document, MapEdit& edit, const Catalogue& catalogue) {
    if (v.crates > static_cast<int>(kind.cargo.size())) return Error{ErrorCode::invalid_argument, std::string("the ") + kind.name + " has no room for the " + v.crate_name + ".", "", "Only the truck can carry something. Take that away first."};
    const Entity* old = entity_of(document.content(), v.body);
    if (!old) return Error{ErrorCode::not_found, "the vehicle is no longer there.", "", ""};
    const std::vector<KeyValue> keys = old->keys; // what somebody added stays
    Vec3 crates;
    for (const ObjectId id : v.crate_objects) if (const Entity* e = entity_of(document.content(), id); e && e->primitives.empty()) crates = entity_transform(*e).origin - Vec3{0, 0, 8};
    for (const ObjectId id : v.objects) if (auto s = edit.remove_entity(id); !s) return s.error();
    VehicleSpec spec;
    spec.kind = kind.id, spec.base = v.base, spec.allies = v.allies, spec.corners = v.corners, spec.floor = floor, spec.name = v.name.empty() ? "Truck" : v.name;
    // Another kind has its own usual health, but a number that somebody chose stays.
    spec.health = v.health == v.kind->health ? kind.health : v.health;
    spec.gun = v.gun || !*v.kind->gun;
    spec.blocks = places_of(v);
    auto made = add_vehicle(spec, document, edit, catalogue);
    if (!made) return made;
    for (const KeyValue& kv : keys) {
        const Entity* now = entity_of(document.content(), made->objects[0]);
        if (now && !now->find(kv.key)) if (kv.key != "health" && kv.key != "description" && kv.key != "tagent" && kv.key != "gun") if (auto s = edit.set_key(made->objects[0], kv.key, kv.value); !s) return s.error();
    }
    for (std::size_t i = 0; i < v.blocks.size(); ++i) if (auto s = move_roadblock(v.blocks[i], made->blocks[i], floor, document, edit); !s) return s.error();
    if (v.crates > 0) {
        const auto fresh = find_vehicle(document.content(), made->objects[0]);
        if (fresh) if (auto s = set_vehicle_cargo(*fresh, v.crates, crates, v.crate_name, document, edit, catalogue); !s) return s.error();
    }
    return made;
}

Status set_vehicle_health(const Vehicle& v, int health, const std::string& name, MapDocument& document, MapEdit& edit, const Catalogue& catalogue) {
    if (health < 0 || health > 100000) return Error{ErrorCode::invalid_argument, "the health of a vehicle is a number from 1 to 100000.", "", ""};
    auto stand = stand_of(v, document, edit, catalogue);
    if (!stand) return stand.error();
    std::vector<ObjectId> old;
    for (const Entity& e : document.content().entities) {
        const std::string t = key_of(e, "targetname");
        if (iequals(t, v.base + "_repair") || iequals(t, v.base + "_repair_area") || iequals(t, v.base + "_smoke")) old.push_back(e.id);
    }
    for (const ObjectId id : old) if (auto s = edit.remove_entity(id); !s) return s;
    if (auto s = set_body(edit, v.body, *v.kind, v.base, v.allies, health, name, v.gun); !s) return s;
    return health > 0 ? stand->repairs(health, name) : Status();
}

Status set_vehicle_gun(const Vehicle& v, bool gun, MapEdit& edit) {
    if (gun && !*v.kind->gun) return Error{ErrorCode::invalid_argument, std::string("the ") + v.kind->name + " has no gun for players.", "", "Choose a tank first."};
    return set_body(edit, v.body, *v.kind, v.base, v.allies, v.health, v.name.empty() ? v.kind->name : v.name, gun);
}

Status set_vehicle_cargo(const Vehicle& v, int crates, Vec3 place, const std::string& name, MapDocument& document, MapEdit& edit, const Catalogue& catalogue) {
    if (crates < 0 || crates > static_cast<int>(v.kind->cargo.size())) {
        return Error{ErrorCode::invalid_argument, v.kind->cargo.empty() ? std::string("the ") + v.kind->name + " has no room for this." : "it has room for " + std::to_string(v.kind->cargo.size()) + " crates.", "", v.kind->cargo.empty() ? "Change it into a truck first." : ""};
    }
    auto stand = stand_of(v, document, edit, catalogue);
    if (!stand) return stand.error();
    std::vector<ObjectId> old = v.crate_objects;
    for (const Entity& e : document.content().entities) {
        const std::string t = ascii_lower(key_of(e, "targetname")), b = ascii_lower(v.base);
        if (t == b + "_load" || t.starts_with(b + "_gold") || t.starts_with(b + "_glow")) old.push_back(e.id);
    }
    for (const ObjectId id : old) if (auto s = edit.remove_entity(id); !s) return s;
    if (crates == 0) return {};
    // Allies carry what Axis own, the red flag, see Team_TouchEnemyFlag in g_team.c. It stays until
    // "count" of them are gone, and has no targetname, because then it would not be there at first
    // (FinishSpawningItem in g_items.c).
    const std::string crate = v.base + "_crate";
    const auto item = add_point_entity(edit, catalogue, v.allies ? "team_CTF_redflag" : "team_CTF_blueflag", place + Vec3{0, 0, 8});
    if (!item) return item.error();
    if (auto s = put(edit, *item, {{"_group", crate}, {"_vehicle_of", v.base}, {"_name", name}, {"scriptname", crate}, {"message", "the " + name}, {"model", "models/mapobjects/goldbox_sd/goldbox.md3"}, {"count", std::to_string(crates)}}); !s) return s;
    const auto around = solid(document, edit, {place + Vec3{-64, -64, 0}, place + Vec3{64, 64, 96}}, "common/trigger");
    if (!around) return around.error();
    const ObjectId ids[]{*around};
    const auto area = make_entity(document, edit, ids, "trigger_objective_info");
    if (!area) return area.error();
    if (auto s = put(edit, *area, {{"_group", crate}, {"_vehicle_of", v.base}, {"targetname", crate + "_area"}, {"scriptname", crate + "_area"}, {"_vehicle_area", "1"}, {"track", "the " + name}, {"shortname", name}, {"customalliesimage", "gfx/limbo/cm_goldbars"}, {"customaxisimage", "gfx/limbo/cm_goldbars"}, {"spawnflags", v.allies ? "17" : "18"}}); !s) return s;
    // RED_FLAG 1, BLUE_FLAG 2, see Touch_flagonly_multiple in g_trigger.c.
    if (auto s = stand->area("trigger_flagonly_multiple", {{-144, -144, -48}, {144, 144, 112}}, {68.7, 0.8, 20.6}, v.base + "_load", {{"spawnflags", v.allies ? "1" : "2"}}); !s) return s;
    for (int i = 0; i < crates; ++i) {
        const Vec3 at = v.kind->cargo[static_cast<std::size_t>(i)].at;
        // Red blocks show how many are missing, as in goldrush. The tag looks backwards, and the script turns them once more.
        if (auto s = stand->model("models/mapobjects/goldbox_sd/goldbox_trans_red.md3", at, 270, v.base + "_glow" + std::to_string(i + 1)); !s) return s;
        if (auto s = stand->model("models/mapobjects/goldbox_sd/goldbox.md3", at, 270, v.base + "_gold" + std::to_string(i + 1)); !s) return s;
        // Both are in one place, and at first only the red one is there. So the editor shows that one.
        if (auto s = edit.set_key(stand->made.back(), "_vehicle_area", "1"); !s) return s;
    }
    return {};
}

Result<Roadblock> add_roadblock(const Vehicle& v, const RoadblockSpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue) {
    int number = 1;
    while (std::any_of(v.blocks.begin(), v.blocks.end(), [&](const Roadblock& b) { return b.number == number; })) ++number;
    if (number > max_roadblocks) return Error{ErrorCode::too_large, "a way can have " + std::to_string(max_roadblocks) + " roadblocks.", "", "Remove one first."};
    for (const Roadblock& b : v.blocks) if (length(b.at - spec.at) < 192) return Error{ErrorCode::invalid_argument, "another roadblock is too close.", "", "Leave some room between them."};
    const Vec3 places[]{spec.at};
    const auto route = plan_route(v.corners, *v.kind, spec.floor, places);
    if (!route) return route.error();
    const RouteBlock& to = route->blocks[0];
    Roadblock out;
    out.base = spec.base, out.name = spec.name, out.number = number, out.width = std::clamp(spec.width, 96.0, 640.0), out.at = {}, out.yaw = 0;
    const double half = out.width / 2;

    // First across the x axis at the middle of the map, and then all of it goes to its place.
    // AXIS_CONSTRUCTIBLE 4, ALLIED_CONSTRUCTIBLE 8. With class 3 only dynamite breaks it, see
    // g_constructible_classes in g_mover.c. Its brush is what stops players, and the models are what they see.
    const auto wall = solid(document, edit, {{-24, -half, 0}, {24, half, 48}}, "common/clipweap_metal");
    if (!wall) return wall.error();
    const ObjectId walls[]{*wall};
    const auto built = make_entity(document, edit, walls, "func_constructible");
    if (!built) return built.error();
    out.built = *built;
    out.objects.push_back(*built);
    if (auto s = put(edit, *built, {{"_group", out.base}, {"_vehicle_of", v.base}, {"_vehicle_number", std::to_string(number)}, {"_name", out.name}, {"_width", text_of(out.width)}, {"_vehicle_area", "1"}, {"targetname", out.base}, {"scriptname", out.base}, {"spawnflags", v.allies ? "4" : "8"}, {"constructible_class", "3"}, {"track", out.base}}); !s) return s.error();
    const int teeth = std::max(1, static_cast<int>(std::lround(out.width / 96)));
    for (int i = 0; i < teeth; ++i) {
        const auto id = add_point_entity(edit, catalogue, "misc_gamemodel", {0, -half + out.width * (i + 0.5) / teeth, 10});
        if (!id) return id.error();
        if (auto s = put(edit, *id, {{"_group", out.base}, {"targetname", out.base + "_parts"}, {"scriptname", out.base + "_parts"}, {"model", "models/mapobjects/miltary_trim/dragon_teeth_wils.md3"}, {"angles", "0 -45 0"}}); !s) return s.error();
        out.objects.push_back(*id);
    }
    const auto crates = add_crates(document, edit, catalogue, out.base, out.name, {0, (half + 72) * (spec.other_side ? -1 : 1), 0}, v.allies ? "axis" : "allied");
    if (!crates) return crates.error();
    out.objects.insert(out.objects.end(), crates->begin(), crates->end());
    // Only the models are seen, in the game and here. What stops players and the area are around them.
    if (!crates->empty()) if (auto s = edit.set_key(crates->front(), "_vehicle_area", "1"); !s) return s.error();
    const auto space = solid(document, edit, {{-88, -half - 64, 0}, {88, half + 64, 96}}, "common/trigger");
    if (!space) return space.error();
    const ObjectId spaces[]{*space};
    const auto area = make_entity(document, edit, spaces, "trigger_objective_info");
    if (!area) return area.error();
    const std::string name = "the " + out.name, builders = v.allies ? "Axis" : "Allies", attackers = v.allies ? "Allies" : "Axis";
    if (auto s = put(edit, *area, {{"_group", out.base}, {"target", out.base}, {"targetname", out.base + "_area"}, {"scriptname", out.base + "_area"}, {"_vehicle_area", "1"}, {"track", name}, {"shortname", out.name},
                                   {v.allies ? "infoAxis" : "infoAllied", "Build " + name + " to stop the vehicle."}, {v.allies ? "infoAllied" : "infoAxis", "Destroy " + name + " with dynamite to let the vehicle pass."}}); !s) return s.error();
    out.objects.push_back(*area);
    if (auto s = move_roadblock(out, to, spec.floor, document, edit); !s) return s.error();
    out.at = to.at, out.yaw = to.yaw;
    return out;
}

Status remove_roadblock(const Roadblock& block, MapEdit& edit) {
    for (const ObjectId id : block.objects) if (auto s = edit.remove_entity(id); !s) return s;
    return {};
}

Status move_roadblock(const Roadblock& block, const RouteBlock& to, const Floor& floor, MapDocument& document, MapEdit& edit) {
    double turn = std::remainder(to.yaw - block.yaw, 360.0);
    if (std::abs(turn) < 0.5) turn = 0;
    if (turn == 0 && length(to.at - block.at) < 0.5) return {};
    Transform change;
    const double c = std::cos(turn * std::numbers::pi / 180), s = std::sin(turn * std::numbers::pi / 180);
    if (turn != 0) change.rows[0] = {c, -s, 0}, change.rows[1] = {s, c, 0};
    change.origin = to.at - change.direction(block.at);
    if (auto done = edit.transform(block.objects, change, false); !done) return done;
    const auto site = building_site(document, block.built);
    if (!site) return {};
    if (!site->crates.empty() && floor) {
        const Aabb box = bounds_of(document, std::span(site->crates.data(), 1));
        if (const auto z = floor(box.center().x, box.center().y, to.at.z + 128); z && std::abs(*z - box.min.z) < 256) {
            if (auto done = edit.translate(site->crates, {0, 0, *z - box.min.z}); !done) return done;
        }
    }
    return fit_area(edit, *site);
}

} // namespace spline
