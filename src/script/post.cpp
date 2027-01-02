#include "script/post.h"

#include "core/platform.h"
#include "map/group.h"
#include "map/mesh.h"
#include "map/scene.h"
#include "map/site.h"
#include "script/templates.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <set>

namespace spline {
namespace {

// Editor keys. The game ignores them. Each part says what it belongs to and what it is.
constexpr const char* kind_key = "_post";
constexpr const char* part_key = "_part";
constexpr double case_half_width = 66, case_half_depth = 18, case_height = 104; // the models of the game at 1.5 times their size

const char* id_of(PostKind kind) { return kind == PostKind::nest ? "nest" : "command_post"; }
const char* team_part(bool allies) { return allies ? "allies" : "axis"; }
bool builds(Builders who, bool allies) { return who == Builders::both || (who == Builders::allies) == allies; }
std::string value(const Entity& e, std::string_view key) { const std::string* v = e.find(key); return v ? *v : std::string(); }

struct Frame {
    Vec3 at;
    double yaw = 0;
    Vec3 ahead, left;
    Frame(Vec3 place, double turn) : at(place), yaw(turn) {
        const double a = turn * std::numbers::pi / 180;
        ahead = {std::cos(a), std::sin(a), 0}, left = {-ahead.y, ahead.x, 0};
    }
    Vec3 point(double x, double y, double z) const { return at + ahead * x + left * y + Vec3{0, 0, z}; }
};

// A box that is turned around the vertical.
Result<ObjectId> add_box(MapDocument& document, MapEdit& edit, ObjectId entity, const Frame& f, const Aabb& b, const char* texture) {
    std::vector<Vec3> corners;
    for (const double x : {b.min.x, b.max.x}) for (const double y : {b.min.y, b.max.y}) for (const double z : {b.min.z, b.max.z}) {
        Vec3 p = f.point(x, y, z);
        for (int i = 0; i < 3; ++i) p[i] = std::round(p[i] * 8) / 8 + 0.0;
        corners.push_back(p);
    }
    auto brush = make_hull(corners, edit.shader(texture), document.content().brush_format);
    if (!brush) return Error{ErrorCode::internal, "a part of it has no volume.", "", ""};
    return edit.add_primitive(entity, std::move(*brush));
}

// Two walls of sandbags in front of the gun, like the front of an arrow.
struct Bags { double ahead, left, turn; };
constexpr Bags bags[] = {{32, -40, 45}, {32, 40, 135}}; // the gunner walks around the gun when it turns, and is not to stand in them

// The gun holds its player at a whole height (clamp_playerbehindgun in g_misc.c).
// Ground that is a thin sheet can be a bit above that, and then the player falls
// through it. So it gets a solid floor below: how high, or nothing when no ground
// of that kind is here.
std::optional<std::pair<Aabb, double>> gun_floor(const MapContent& map, const Frame& f) {
    const auto highest = [&](const Aabb& area) -> std::optional<std::pair<double, double>> {
        Aabb world;
        for (const double x : {area.min.x, area.max.x}) for (const double y : {area.min.y, area.max.y}) world.add(f.point(x, y, 0));
        double low = 1e9, high = -1e9;
        Mesh mesh;
        for (const Entity& e : map.entities) {
            if (&e != &map.entities[0] && !iequals(e.classname(), "func_group")) continue;
            for (const PrimitivePtr& p : e.primitives) {
                if (!p->patch()) continue;
                const Aabb b = bounds_of(*p);
                if (b.empty() || b.max.x < world.min.x || b.min.x > world.max.x || b.max.y < world.min.y || b.min.y > world.max.y || b.min.z > f.at.z + 48 || b.max.z < f.at.z - 48) continue;
                build_mesh(*p, mesh);
                for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                    Vec3 t[3];
                    for (std::size_t k = 0; k < 3; ++k) for (int axis = 0; axis < 3; ++axis) t[k][axis] = static_cast<double>(mesh.vertices[mesh.indices[i + k]].position[static_cast<std::size_t>(axis)]);
                    const double whole = (t[1].x - t[0].x) * (t[2].y - t[0].y) - (t[2].x - t[0].x) * (t[1].y - t[0].y);
                    if (std::abs(whole) < 1e-6) continue; // upright
                    for (double x = area.min.x; x <= area.max.x; x += 8) for (double y = area.min.y; y <= area.max.y; y += 8) {
                        const Vec3 at = f.point(x, y, 0);
                        const double b1 = ((at.x - t[0].x) * (t[2].y - t[0].y) - (t[2].x - t[0].x) * (at.y - t[0].y)) / whole;
                        const double b2 = ((t[1].x - t[0].x) * (at.y - t[0].y) - (at.x - t[0].x) * (t[1].y - t[0].y)) / whole;
                        if (b1 < -1e-6 || b2 < -1e-6 || b1 + b2 > 1 + 1e-6) continue;
                        const double z = t[0].z + b1 * (t[1].z - t[0].z) + b2 * (t[2].z - t[0].z);
                        if (std::abs(z - f.at.z) <= 48) low = std::min(low, z), high = std::max(high, z);
                    }
                }
            }
        }
        return low <= high ? std::optional(std::pair(low, high)) : std::nullopt;
    };
    // From where players take the gun. On a slope only where they stand then, or
    // the floor would be a step in the air. G_EmplacedGunIsMountable wants them no
    // higher than the gun, which is 48 above the floor.
    Aabb area{{-112, -88, 0}, {64, 88, 0}};
    auto z = highest(area);
    if (z && z->second - z->first > 12) area = {{-64, -64, 0}, {64, 64, 0}}, z = highest(area);
    if (!z) return std::nullopt;
    return std::pair(area, std::min(std::ceil(z->second - 0.01), f.at.z + 20));
}

bool is_event(const GraphNode& n, std::string_view block, std::string_view name = {}) {
    return n.kind == NodeKind::event && iequals(n.block, block) && (name.empty() || iequals(n.name, name));
}

bool has_script(const Graph& graph, const std::string& block) {
    return std::any_of(graph.nodes.begin(), graph.nodes.end(), [&](const Graph::NodePtr& n) { return is_event(*n, block, "built"); });
}

// Names that nothing in the map or in the script begins with.
std::string free_base(const MapContent& map, const Graph& graph, const std::string& name) {
    std::string base = ascii_lower(name);
    for (char& c : base) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) c = '_';
    if (base.empty()) base = "post";
    for (int n = 1;; ++n) {
        const std::string wish = base + "_" + std::to_string(n), start = wish + "_";
        const auto ours = [&](const std::string& used) { const std::string low = ascii_lower(used); return low == wish || low.starts_with(start); };
        bool used = false;
        for (const Entity& e : map.entities) used |= ours(value(e, "targetname")) || ours(value(e, "scriptname"));
        for (const Graph::NodePtr& node : graph.nodes) used |= node->kind == NodeKind::event && ours(node->block);
        if (!used) return wish;
    }
}

std::string script_of(const PostSpec& spec, const std::string& base, bool allies) {
    const std::string own = allies ? "Allies" : "Axis", block = base + "_" + team_part(allies);
    if (spec.kind == PostKind::nest) {
        // The gun, its tripod and the sandbags have one name. A gun that was shot
        // to pieces would come back smoking, so it is repaired while nobody sees it.
        const std::string gun = base + "_gun";
        return block + "\n{\n\tspawn\n\t{\n\t\t// The game makes the gun a moment after the start\n\t\twait 200\n\t\tsetstate " + gun + " invisible\n\t}\n\n"
            "\tbuildstart final\n\t{\n\t\tsetstate " + gun + " underconstruction\n\t}\n\n"
            "\tbuilt final\n\t{\n\t\tsetstate " + gun + " default\n\t\tsetstate " + base + "_materials invisible\n\t\twm_announce \"" + own + " built the " + spec.name + "!\"\n\t}\n\n"
            "\tdecayed final\n\t{\n\t\tsetstate " + gun + " invisible\n\t}\n\n"
            "\tdeath\n\t{\n\t\tsetstate " + gun + " invisible\n\t\trepairmg42 " + gun + "\n\t\tsetstate " + base + "_materials default\n\t\twm_announce \"The " + spec.name + " of the " + own + " is destroyed!\"\n\t}\n}\n";
    }
    const std::string open = block + "_open", closed = base + "_closed", team = allies ? "1" : "0", other = allies ? "0" : "1";
    // The sounds are those of the original maps, from vo_axis.sounds and vo_allies.sounds.
    const std::string mine = allies ? "allies_hq_compost_" : "axis_hq_compost_", theirs = allies ? "axis_hq_compost_constructed_allies" : "allies_hq_compost_constructed_axis";
    return block + "\n{\n\tspawn\n\t{\n\t\twait 200\n\t\tsetstate " + open + " invisible\n\t}\n\n"
        "\tbuildstart final\n\t{\n\t\tsetstate " + closed + " invisible\n\t\tsetstate " + open + " underconstruction\n\t}\n\n"
        "\tbuilt final\n\t{\n\t\tsetstate " + closed + " invisible\n\t\tsetstate " + open + " default\n\t\t// Special weapons load faster\n\t\tsethqstatus " + team + " 1\n\t\twm_announce \"" + own + " " + spec.name + " is ready. Charge speed is up!\"\n"
        "\t\twm_teamvoiceannounce " + team + " \"" + mine + "constructed\"\n\t\twm_teamvoiceannounce " + other + " \"" + theirs + "\"\n\t}\n\n"
        "\tdecayed final\n\t{\n\t\tsetstate " + open + " invisible\n\t\tsetstate " + closed + " default\n\t}\n\n"
        "\tdeath\n\t{\n\t\tsetstate " + open + " invisible\n\t\tsetstate " + closed + " default\n\t\tsethqstatus " + team + " 0\n\t\twm_announce \"" + own + " " + spec.name + " is destroyed!\"\n\t\twm_teamvoiceannounce " + team + " \"" + mine + "damaged\"\n\t}\n}\n";
}

struct Kept {
    std::string group;
    std::optional<Vec3> crates; // where somebody moved them
    std::vector<ObjectId> bags; // likewise
    ObjectId gun = 0;
    std::string in_base;        // see team_base.h
    int layer = 0;
};

Result<MadePost> build(PostSpec spec, const std::string& base, const Kept& kept, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph) {
    MadePost out;
    out.base = base;
    const bool nest = spec.kind == PostKind::nest, building = !nest || !spec.ready;
    const Frame frame(spec.place, spec.yaw);
    const auto keys = [&](ObjectId id, const char* part, const std::vector<std::pair<std::string, std::string>>& all) -> Status {
        for (const auto& [key, text] : all) if (auto s = edit.set_key(id, key, text); !s) return s;
        if (auto s = edit.set_key(id, kind_key, id_of(spec.kind)); !s) return s;
        if (auto s = edit.set_key(id, part_key, part); !s) return s;
        if (std::find(out.objects.begin(), out.objects.end(), id) == out.objects.end()) out.objects.push_back(id);
        return {};
    };
    const auto model = [&](const char* part, const std::string& name, Vec3 at, double yaw, const std::string& file, bool skin) -> Status {
        const auto id = add_point_entity(edit, catalogue, "misc_gamemodel", {std::round(at.x), std::round(at.y), std::round(at.z)}, std::fmod(yaw + 720, 360));
        if (!id) return id.error();
        std::vector<std::pair<std::string, std::string>> all{{"targetname", name}, {"model", file + ".md3"}};
        if (skin) all.push_back({"skin", file + ".skin"}), all.push_back({"modelscale", "1.5"});
        return keys(*id, part, all);
    };
    // What stops players. For a nest that is only there when it is built, this is what engineers build.
    const auto body = [&](ObjectId entity) -> Status {
        if (!nest) {
            const auto made = add_box(document, edit, entity, frame, {{-case_half_depth, -case_half_width, 0}, {case_half_depth, case_half_width, case_height}}, "common/clip");
            return made ? Status() : Status(made.error());
        }
        if (!spec.sandbags) {
            const auto made = add_box(document, edit, entity, frame, {{-8, -8, 0}, {8, 8, 16}}, "common/clip");
            return made ? Status() : Status(made.error());
        }
        std::vector<Frame> walls;
        for (const ObjectId id : kept.bags) {
            const Transform t = entity_transform(document.content().entities[document.locate(id).entity]);
            const Vec3 along = t.apply({1, 0, 0}) - t.origin;
            walls.emplace_back(t.origin, std::atan2(along.y, along.x) * 180 / std::numbers::pi);
        }
        if (walls.empty()) for (const Bags& b : bags) walls.emplace_back(frame.point(b.ahead, b.left, 0), spec.yaw + b.turn);
        for (const Frame& f : walls) {
            const auto made = add_box(document, edit, entity, f, {{-56, -12, 0}, {52, 16, 32}}, "common/clipweap");
            if (!made) return made.error();
        }
        return {};
    };
    const auto brushes = [&](const char* classname) { return edit.add_entity(classname); };

    // ---- What is always there
    if (nest) {
        ObjectId gun = kept.gun;
        if (!gun) {
            // Its origin is 24 above the floor, see mg42_spawn in g_misc.c.
            const auto id = add_point_entity(edit, catalogue, "misc_mg42", frame.at + Vec3{0, 0, 24}, spec.yaw);
            if (!id) return id.error();
            gun = *id;
        }
        char arc[32];
        std::snprintf(arc, sizeof arc, "%g", std::clamp(spec.arc, 45.0, 180.0)); // SP_mg42 takes no less than 45
        if (auto s = keys(gun, "gun", {{"targetname", base + "_gun"}, {"harc", arc}}); !s) return s.error();
        if (spec.sandbags && kept.bags.empty()) {
            for (const Bags& b : bags) if (auto s = model("bags", base + "_gun", frame.point(b.ahead, b.left, 0), spec.yaw + b.turn, "models/mapobjects/miltary_trim/sandbag1_45", false); !s) return s.error();
        }
        for (const ObjectId id : kept.bags) if (auto s = keys(id, "bags", {{"targetname", base + "_gun"}}); !s) return s.error();
    } else {
        // The case stops players at all times, so that nobody is inside of it when it opens.
        const double turn = spec.yaw + 90; // the models look to their right
        const std::string radios = "models/mapobjects/radios_sd/compost";
        const char* closed = spec.who == Builders::both ? "neutral" : spec.who == Builders::allies ? "allied" : "axis";
        if (auto s = model("closed", base + "_closed", frame.at, turn, radios + closed + "closed", true); !s) return s.error();
        for (const bool allies : {false, true}) {
            if (!builds(spec.who, allies)) continue;
            if (auto s = model(allies ? "open_allies" : "open_axis", base + "_" + team_part(allies) + "_open", frame.at, turn, radios + (allies ? "allied" : "axis") + "opened", true); !s) return s.error();
        }
    }
    if (nest) {
        if (const auto floor = gun_floor(document.content(), frame)) {
            const auto slab = brushes("func_group");
            if (!slab) return slab.error();
            const Aabb& a = floor->first;
            const double top = floor->second - spec.place.z;
            if (const auto made = add_box(document, edit, *slab, frame, {{a.min.x, a.min.y, top - 16}, {a.max.x, a.max.y, top}}, "common/clip"); !made) return made.error();
            if (auto s = keys(*slab, "floor", {}); !s) return s.error();
        }
    }
    if (!nest || (!building && spec.sandbags)) {
        const auto clip = brushes("func_group");
        if (!clip) return clip.error();
        if (auto s = body(*clip); !s) return s.error();
        if (auto s = keys(*clip, "clip", {}); !s) return s.error();
    }

    // ---- What engineers do
    if (building) {
        const auto& all = document.content().entities;
        // MAX_OID_TRIGGERS in bg_public.h. The game stops at one more.
        if (std::count_if(all.begin(), all.end(), [](const Entity& e) { return iequals(e.classname(), "trigger_objective_info"); }) >= 18) return Error{ErrorCode::too_large, "the map has 18 objective areas and signs already, and the game takes no more.", "", "Delete one of them first, such as the sign of a cabinet."};
        for (const bool allies : {false, true}) {
            if (!builds(spec.who, allies)) continue;
            const auto built = brushes("func_constructible");
            if (!built) return built.error();
            if (nest) {
                if (auto s = body(*built); !s) return s.error();
            } else if (const auto made = add_box(document, edit, *built, frame, {{-12, -48, 8}, {12, 48, 72}}, "common/clip"); !made) return made.error();
            // INVULNERABLE 2, AXIS_CONSTRUCTIBLE 4 and ALLIED_CONSTRUCTIBLE 8, see SP_func_constructible in g_mover.c.
            // Of two with one name each team has its own, see Think_SetupObjectiveInfo in g_trigger.c.
            std::vector<std::pair<std::string, std::string>> k{{"targetname", base}, {"scriptname", base + "_" + team_part(allies)}, {"spawnflags", std::to_string((allies ? 8 : 4) + (spec.can_be_destroyed ? 0 : 2))}, {"constructible_class", "2"}};
            if (spec.seconds > 0) k.push_back({"constructible_duration", std::to_string(static_cast<int>(std::clamp(spec.seconds, 0.5, 60.0) * 1000))});
            if (auto s = keys(*built, allies ? "built_allies" : "built_axis", k); !s) return s.error();
        }
        const auto area = brushes("trigger_objective_info");
        if (!area) return area.error();
        const Aabb work = nest ? Aabb{{-128, -96, 0}, {64, 96, 80}} : Aabb{{-case_half_depth, -80, 0}, {96, 80, 96}};
        if (const auto made = add_box(document, edit, *area, frame, work, "common/trigger"); !made) return made.error();
        // AXIS_OBJECTIVE 1, ALLIED_OBJECTIVE 2 and IS_COMMANDPOST 64, see SP_trigger_objective_info in g_trigger.c.
        const int flags = (builds(spec.who, false) ? 1 : 0) + (builds(spec.who, true) ? 2 : 0) + (nest ? 0 : 64);
        if (auto s = keys(*area, "area", {{"target", base}, {"targetname", base + "_area"}, {"scriptname", base + "_area"}, {"track", "the " + spec.name}, {"shortname", spec.name}, {"spawnflags", std::to_string(flags)}, {"score", "5"}}); !s) return s.error();
        if (nest) {
            // Behind the gun, so that nobody stands in the way of what appears.
            const Vec3 place = kept.crates.value_or(frame.point(-84, 0, 0));
            const auto crates = add_crates(document, edit, catalogue, base, spec.name, {std::round(place.x), std::round(place.y), place.z}, spec.who == Builders::both ? "neutral" : spec.who == Builders::allies ? "allied" : "axis");
            if (!crates) return crates.error();
            for (const ObjectId id : *crates) if (auto s = keys(id, "crates", {}); !s) return s.error();
            if (kept.crates) {
                const auto at = std::find_if(out.objects.begin(), out.objects.end(), [&](ObjectId id) { return value(document.content().entities[document.locate(id).entity], part_key).starts_with("built"); });
                if (const auto site = building_site(document, *at)) if (auto s = fit_area(edit, *site); !s) return s.error();
            }
        }
    }
    // One click selects all of it.
    const std::string group = kept.group.empty() ? free_group_name(document.content(), spec.name) : kept.group;
    for (const ObjectId id : out.objects) {
        if (auto s = edit.set_key(id, "_group", group); !s) return s.error();
        if (!kept.in_base.empty()) if (auto s = edit.set_key(id, "_base", kept.in_base); !s) return s.error();
    }
    if (kept.layer > 0) if (auto s = edit.set_layer(out.objects, kept.layer); !s) return s.error();

    // ---- The script
    for (const bool allies : {false, true}) {
        const std::string block = base + "_" + team_part(allies);
        if (building && builds(spec.who, allies)) {
            if (has_script(graph, block)) continue;
            const auto fresh = add_script_text(graph, script_of(spec, base, allies));
            out.events.insert(out.events.end(), fresh.begin(), fresh.end());
            continue;
        }
        std::set<NodeId> gone;
        for (const Graph::NodePtr& n : graph.nodes) {
            if (is_event(*n, block)) for (const NodeId id : graph.chain(n->id)) gone.insert(id);
        }
        for (const NodeId id : gone) graph.remove(id);
    }
    return out;
}

PostSpec tidy(PostSpec spec) {
    if (spec.name.empty()) spec.name = usual_name(spec.kind);
    // Quotes would end the text for the game.
    std::erase_if(spec.name, [](char c) { return c == '"' || c == '\\' || static_cast<unsigned char>(c) < 32; });
    if (spec.name.size() > 40) spec.name.resize(40);
    if (spec.name.empty()) spec.name = usual_name(spec.kind);
    spec.yaw = std::fmod(std::round(spec.yaw), 360);
    if (spec.yaw < 0) spec.yaw += 360;
    spec.place = {std::round(spec.place.x), std::round(spec.place.y), std::round(spec.place.z)};
    return spec;
}

} // namespace

const char* to_string(Builders who) { return who == Builders::axis ? "Axis" : who == Builders::allies ? "Allies" : "Both teams"; }
const char* usual_name(PostKind kind) { return kind == PostKind::nest ? "MG Nest" : "Command Post"; }

std::optional<FoundPost> find_post(const MapDocument& document, const Graph& graph, ObjectId part) {
    const auto at = document.locate(part);
    if (!at.found() || at.entity == 0) return std::nullopt;
    const std::vector<Entity>& all = document.content().entities;
    const std::string kind = value(all[at.entity], kind_key);
    if (kind.empty()) return std::nullopt;
    FoundPost out;
    out.group = value(all[at.entity], "_group");
    if (out.group.empty()) return std::nullopt; // somebody took it apart
    PostSpec& s = out.spec;
    s.kind = kind == id_of(PostKind::nest) ? PostKind::nest : PostKind::command_post;
    s.ready = true, s.sandbags = false;
    const bool nest = s.kind == PostKind::nest;
    bool axis = false, allies = false;
    const Entity* main = nullptr;
    for (const Entity& e : all) {
        if (value(e, "_group") != out.group || value(e, kind_key) != kind) continue;
        out.parts.push_back(e.id);
        const std::string what = value(e, part_key);
        if (what == (nest ? "gun" : "closed")) main = &e;
        if (what == "bags") s.sandbags = true;
        if (what == "area") s.name = value(e, "shortname");
        if (!what.starts_with("built_")) continue;
        s.ready = false;
        (what == "built_allies" ? allies : axis) = true;
        s.can_be_destroyed = !(std::atoi(value(e, "spawnflags").c_str()) & 2);
        s.seconds = std::atoi(value(e, "constructible_duration").c_str()) / 1000.0;
    }
    if (!main || std::sscanf(value(*main, "origin").c_str(), "%lf %lf %lf", &s.place.x, &s.place.y, &s.place.z) != 3) return std::nullopt;
    s.yaw = std::atof(value(*main, "angle").c_str());
    if (const std::string angles = value(*main, "angles"); !angles.empty()) {
        double pitch = 0, roll = 0;
        std::sscanf(angles.c_str(), "%lf %lf %lf", &pitch, &s.yaw, &roll);
    }
    if (nest) {
        s.place.z -= 24;
        if (const double arc = std::atof(value(*main, "harc").c_str()); arc > 0) s.arc = std::max(arc, 45.0);
    } else s.yaw -= 90;
    if ((s.yaw = std::fmod(s.yaw, 360)) < 0) s.yaw += 360;
    s.who = axis == allies ? Builders::both : allies ? Builders::allies : Builders::axis;
    const std::string name = value(*main, "targetname"), tail = nest ? "_gun" : "_closed";
    if (name.size() > tail.size() && name.ends_with(tail)) out.base = name.substr(0, name.size() - tail.size());
    // A copy gets another name for each part, and only the first one has the script.
    int same = 0;
    for (const Entity& e : all) same += value(e, part_key) == (nest ? "gun" : "closed") && value(e, "targetname") == name;
    if (same > 1) out.base.clear();
    if (s.name.empty()) {
        s.name = out.group;
        if (const auto digits = s.name.find_last_not_of("0123456789"); digits != std::string::npos && digits > 0 && digits + 1 < s.name.size() && s.name[digits] == ' ') s.name.resize(digits);
    }
    if (!nest || !s.ready) {
        out.script = !out.base.empty();
        for (const bool team : {false, true}) if (builds(s.who, team)) out.script = out.script && has_script(graph, out.base + "_" + team_part(team));
    }
    return out;
}

Result<MadePost> add_post(const PostSpec& wanted, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph) {
    const PostSpec spec = tidy(wanted);
    if (spec.kind == PostKind::command_post || !spec.ready) {
        // sethqstatus does nothing without the manager of the match, see G_ScriptAction_SetHQStatus.
        TemplateOptions match;
        match.id = "match", match.place = spec.place;
        if (auto s = add_template(match, document, edit, catalogue, graph); !s) return s.error();
    }
    return build(spec, free_base(document.content(), graph, spec.name), {}, document, edit, catalogue, graph);
}

Result<MadePost> change_post(const FoundPost& found, PostSpec wanted, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph) {
    // Where it stands now counts, also when it was moved or turned by hand.
    wanted.kind = found.spec.kind, wanted.place = found.spec.place, wanted.yaw = found.spec.yaw;
    const std::string old_name = found.spec.name;
    const Vec3 exact = wanted.place;
    wanted = tidy(wanted);
    wanted.place.z = exact.z;
    Kept kept;
    kept.group = found.group;
    std::vector<ObjectId> old;
    for (const ObjectId id : found.parts) {
        const Entity& e = document.content().entities[document.locate(id).entity];
        const std::string part = value(e, part_key);
        if (kept.in_base.empty()) kept.in_base = value(e, "_base");
        if (e.layer > 0) kept.layer = e.layer;
        if (!e.primitives.empty() && e.primitives[0]->layer > 0) kept.layer = e.primitives[0]->layer;
        if (part == "gun") kept.gun = id;
        else if (part == "bags" && wanted.sandbags) kept.bags.push_back(id);
        else old.push_back(id);
        if (iequals(e.classname(), "misc_constructiblemarker")) {
            const Aabb box = bounds_of(document, std::span(&id, 1));
            if (!box.empty()) kept.crates = Vec3{box.center().x, box.center().y, box.min.z};
        }
    }
    if (!old.empty()) if (auto s = edit.remove(old); !s) return s.error();
    const std::string base = found.base.empty() ? free_base(document.content(), graph, wanted.name) : found.base;
    if (wanted.name != old_name) {
        for (const char* team : {"_axis", "_allies"}) {
            std::set<NodeId> nodes;
            for (const Graph::NodePtr& n : graph.nodes) if (is_event(*n, base + team)) for (const NodeId id : graph.chain(n->id)) nodes.insert(id);
            for (const NodeId id : nodes) {
                const GraphNode* n = graph.find(id);
                if (n->kind != NodeKind::action || !iequals(n->name, "wm_announce")) continue;
                std::vector<std::string> args = n->args;
                for (std::string& a : args) if (const auto p = a.find(old_name); p != std::string::npos) a.replace(p, old_name.size(), wanted.name);
                if (args != n->args) graph.change(id)->args = std::move(args);
            }
        }
        // An own name of the group stays. The usual one follows.
        if (kept.group.starts_with(old_name)) kept.group = free_group_name(document.content(), wanted.name);
    }
    if (wanted.kind == PostKind::command_post || !wanted.ready) {
        TemplateOptions match;
        match.id = "match", match.place = wanted.place;
        if (auto s = add_template(match, document, edit, catalogue, graph); !s) return s.error();
    }
    return build(wanted, base, kept, document, edit, catalogue, graph);
}

bool remove_post_script(const FoundPost& found, const MapDocument& document, Graph& graph) {
    if (found.base.empty()) return false;
    std::set<NodeId> gone;
    for (const char* team : {"_axis", "_allies"}) {
        const std::string block = found.base + team;
        const auto& all = document.content().entities;
        if (std::any_of(all.begin(), all.end(), [&](const Entity& e) { return iequals(value(e, "scriptname"), block); })) continue;
        for (const Graph::NodePtr& n : graph.nodes) if (is_event(*n, block)) for (const NodeId id : graph.chain(n->id)) gone.insert(id);
    }
    for (const NodeId id : gone) graph.remove(id);
    return !gone.empty();
}

} // namespace spline
