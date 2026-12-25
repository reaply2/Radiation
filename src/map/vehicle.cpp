#include "map/vehicle.h"

#include "core/platform.h"
#include "map/scene.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>

namespace spline {
namespace {

// Measured on the models of the game. As in its own maps, a script_mover has
// simple brushes that players and bullets hit, and "model2" is what they see
// (SP_script_mover in g_script.c).
constexpr Aabb truck_solid[]{{{0, -56, 8}, {164, 56, 50}}, {{164, -56, 8}, {228, 56, 108}}, {{228, -54, 8}, {280, 54, 80}}};
constexpr VehiclePart truck_parts[]{{"models/mapobjects/blitz_sd/blitzwheelsb.md3", "tag_wback", false, {68.7, 0.8, 20.6}, 21}, {"models/mapobjects/blitz_sd/blitzwheelsf.md3", "tag_wfront", false, {239.5, 0.8, 20.6}, 21}};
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
    {"truck", "Truck", "models/mapobjects/blitz_sd/blitzbody.md3", 240, 0, truck_solid, "tag_wback", {68.7, 0.8, 20.6}, 288, truck_parts, "sound/vehicles/truck/truck_idle.wav", "sound/vehicles/truck/truck_move.wav", {}},
    {"churchill", "Churchill tank", "models/mapobjects/tanks_sd/churchhill.md3", 144, 20, churchill_solid, "tag_turret", {0, 0, 48}, 256, churchill_parts, "sound/vehicles/tank/tank_idle.wav", "sound/vehicles/tank/tank_move.wav", churchill_tracks},
    {"jagdpanther", "Jagdpanther tank", "models/mapobjects/tanks_sd/jagdpanther_africa_tracks.md3", 158, 0, jagdpanther_solid, "tag_tank", {17.1, -24.5, 86.2}, 272, jagdpanther_parts, "sound/vehicles/tank/tank_idle.wav", "sound/vehicles/tank/tank_move.wav", jagdpanther_tracks},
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

Result<Route> plan_route(std::span<const Vec3> given, const VehicleKind& kind, const Floor& floor) {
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

Result<VehicleMade> add_vehicle(const VehicleSpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue) {
    const VehicleKind* kind = find_vehicle_kind(spec.kind);
    if (!kind) return Error{ErrorCode::invalid_argument, "There is no vehicle called \"" + spec.kind + "\".", "", "Use one of: truck, churchill, jagdpanther."};
    const auto route = plan_route(spec.corners, *kind, spec.floor);
    if (!route) return route.error();
    VehicleMade out;
    out.legs = route->stop;
    const Vec3 origin = route->points[0].at + Vec3{0, 0, kind->height}, angles = start_angles(*route, *kind);

    // The brushes look along +x. The game turns them with the model, by the key "angles".
    // SOLID 2, COMPASS 16, ALLIED 32, AXIS 64, see SP_script_mover in g_script.c.
    const auto body = with_origin(document, edit, kind->solid, origin, "common/clipweap_metal", "script_mover");
    if (!body) return body.error();
    out.objects.push_back(*body);
    if (auto s = put(edit, *body, {{"_group", spec.base}, {"_vehicle", kind->id}, {"targetname", spec.base}, {"scriptname", spec.base}, {"spawnflags", std::to_string(2 + 16 + (spec.allies ? 32 : 64))}, {"model2", kind->model}, {"angles", text_of(angles)}}); !s) return s.error();

    int number = 0;
    for (const VehiclePart& part : kind->parts) {
        const auto id = add_point_entity(edit, catalogue, "misc_gamemodel", origin + turned(part.at, angles));
        if (!id) return id.error();
        const std::string name = spec.base + "_part" + std::to_string(++number);
        if (auto s = put(edit, *id, {{"_group", spec.base}, {"targetname", name}, {"scriptname", name}, {"model", part.model}, {"angles", text_of(angles)}}); !s) return s.error();
        out.objects.push_back(*id);
    }
    // AXIS_ONLY 1, ALLIED_ONLY 2, see Touch_Multi in g_trigger.c. It travels along.
    const Aabb around[]{{{-kind->area, -kind->area, -96}, {kind->area, kind->area, 128}}};
    const auto area = with_origin(document, edit, around, origin + turned(kind->area_at, angles), "common/trigger", "trigger_multiple");
    if (!area) return area.error();
    if (auto s = put(edit, *area, {{"_group", spec.base}, {"targetname", spec.base + "_area"}, {"scriptname", spec.base + "_area"}, {"spawnflags", spec.allies ? "2" : "1"}, {"wait", "0.1"}, {"_vehicle_area", "1"}}); !s) return s.error();
    out.objects.push_back(*area);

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

std::optional<Vehicle> find_vehicle(const MapContent& map, ObjectId part) {
    const Entity* found = nullptr;
    for (const Entity& e : map.entities) {
        if (e.id == part || std::any_of(e.primitives.begin(), e.primitives.end(), [&](const PrimitivePtr& p) { return p->id == part; })) {
            found = &e;
            break;
        }
    }
    if (!found || !iequals(found->classname(), "script_mover") || !found->find("_vehicle")) {
        const std::string* group = found ? found->find("_group") : nullptr;
        if (!group) return std::nullopt;
        const auto body = std::find_if(map.entities.begin(), map.entities.end(), [&](const Entity& e) { return iequals(e.classname(), "script_mover") && e.find("_vehicle") && e.find("_group") && *e.find("_group") == *group; });
        if (body == map.entities.end()) return std::nullopt;
        found = &*body;
    }
    Vehicle out;
    const std::string* name = found->find("targetname");
    out.kind = find_vehicle_kind(*found->find("_vehicle"));
    if (!out.kind || !name) return std::nullopt;
    out.base = *name;
    out.body = found->id;
    if (const std::string* flags = found->find("spawnflags")) out.allies = (std::atoi(flags->c_str()) & 64) == 0;
    out.objects.push_back(found->id);
    std::vector<std::pair<int, const Entity*>> points;
    const std::string way = ascii_lower(out.base) + "_way", parts = ascii_lower(out.base) + "_part";
    for (const Entity& e : map.entities) {
        const std::string* t = e.find("targetname");
        if (!t) continue;
        const std::string low = ascii_lower(*t);
        if (iequals(e.classname(), "info_train_spline_main") && low.starts_with(way)) points.emplace_back(std::atoi(low.c_str() + way.size()), &e);
        else if (iequals(low, out.base + "_area")) out.area = e.id, out.objects.push_back(e.id);
        else if (low.starts_with(parts)) out.objects.push_back(e.id);
    }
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
    const auto route = plan_route(corners, *v.kind, floor);
    if (!route) return route.error();
    VehicleMade out;
    out.legs = route->stop;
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
    if (auto s = move_to(v.area, origin + turned(v.kind->area_at, angles)); !s) return s.error();
    for (std::size_t i = 0; i < v.kind->parts.size(); ++i) {
        const std::string name = v.base + "_part" + std::to_string(i + 1);
        ObjectId part = 0;
        for (const Entity& e : document.content().entities) if (const std::string* t = e.find("targetname"); t && iequals(*t, name)) part = e.id;
        if (!part) continue;
        if (auto s = move_to(part, origin + turned(v.kind->parts[i].at, angles)); !s) return s.error();
        if (auto s = edit.set_key(part, "angles", text_of(angles)); !s) return s.error();
    }
    for (const ObjectId id : v.points) if (auto s = edit.remove_entity(id); !s) return s.error();
    const auto points = add_points(*route, *v.kind, v.base, corners, edit, catalogue);
    if (!points) return points.error();
    for (const ObjectId id : v.objects) if (std::find(v.points.begin(), v.points.end(), id) == v.points.end()) out.objects.push_back(id);
    out.objects.insert(out.objects.end(), points->begin(), points->end());
    return out;
}

} // namespace spline
