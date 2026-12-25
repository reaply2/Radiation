#include "map/everyday.h"

#include "core/platform.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_set>

namespace spline {
namespace {

Error wrong(std::string what, std::string hint) { return {ErrorCode::invalid_argument, std::move(what), "", std::move(hint)}; }

// Capital letters do not matter to the game, so they do not matter here.
bool holds(const std::string& text, const std::string& small, bool whole) {
    const std::string t = ascii_lower(text);
    return whole ? t == small : t.find(small) != std::string::npos;
}
std::string with_new(const std::string& text, const std::string& small, const std::string& fresh, bool whole) {
    if (whole) return fresh;
    const std::string t = ascii_lower(text);
    std::string out;
    std::size_t from = 0;
    for (std::size_t at; (at = t.find(small, from)) != std::string::npos; from = at + small.size()) out += text.substr(from, at - from) + fresh;
    return out + text.substr(from);
}

struct Target {
    const Entity* entity;
    bool keys;                            // the entity itself is meant too
    std::vector<const Primitive*> parts;
};
std::vector<Target> targets(const MapDocument& document, std::span<const ObjectId> within) {
    std::vector<Target> out;
    const auto& entities = document.content().entities;
    if (within.empty()) {
        for (const Entity& e : entities) {
            Target t{&e, true, {}};
            for (const PrimitivePtr& p : e.primitives) t.parts.push_back(p.get());
            out.push_back(std::move(t));
        }
        return out;
    }
    std::map<std::uint32_t, std::set<std::uint32_t>> some;
    std::set<std::uint32_t> all;
    for (const ObjectId id : within) {
        const auto at = document.locate(id);
        if (!at.found()) continue;
        if (at.is_primitive()) some[at.entity].insert(at.primitive);
        else all.insert(at.entity), some[at.entity];
    }
    for (const auto& [index, parts] : some) {
        const Entity& e = entities[index];
        Target t{&e, all.contains(index), {}};
        for (std::uint32_t i = 0; i < e.primitives.size(); ++i) if (t.keys || parts.contains(i)) t.parts.push_back(e.primitives[i].get());
        out.push_back(std::move(t));
    }
    return out;
}

bool key_fits(const ReplaceSpec& spec, const std::string& key) { return key != "classname" && (spec.key.empty() || iequals(spec.key, key)); }
bool textured(const std::string& key) { return iequals(key, "_terrain"); } // our own marks are not for people

} // namespace

Replaced find_all(const MapDocument& document, const ReplaceSpec& spec, std::span<const ObjectId> within) {
    Replaced out;
    if (spec.find.empty()) return out;
    const std::string small = ascii_lower(spec.find);
    const MapContent& map = document.content();
    std::vector<bool> fits(map.shaders.size());
    for (ShaderId i = 0; i < fits.size(); ++i) fits[i] = spec.textures && holds(map.shaders.name(i), small, spec.whole);
    for (const Target& t : targets(document, within)) {
        if (spec.values && t.keys) {
            std::size_t here = 0;
            for (const KeyValue& k : t.entity->keys) here += key_fits(spec, k.key) && !textured(k.key) && holds(k.value, small, spec.whole);
            if (here) out.values += here, out.objects.push_back(t.entity->id);
        }
        for (const Primitive* p : t.parts) {
            std::size_t here = 0;
            if (const Brush* b = p->brush()) here = static_cast<std::size_t>(std::count_if(b->faces.begin(), b->faces.end(), [&](const Face& f) { return fits[f.shader]; }));
            else if (const Patch* q = p->patch()) here = fits[q->shader];
            if (here) out.surfaces += here, out.objects.push_back(p->id);
        }
    }
    return out;
}

Result<Replaced> replace_all(MapDocument& document, MapEdit& edit, const ReplaceSpec& spec, std::span<const ObjectId> within) {
    const Replaced found = find_all(document, spec, within);
    if (found.objects.empty()) return wrong("\"" + spec.find + "\" is nowhere in " + (within.empty() ? "the map." : "the selection."), "Check the spelling, or search for a part of it.");
    if (found.surfaces && (spec.with.empty() || spec.with.find_first_of(" \t\"{}") != std::string::npos)) {
        if (spec.whole || spec.with.find_first_of(" \t\"{}") != std::string::npos) return wrong("a texture needs a name without spaces.", "Type its name, or choose one in Assets.");
    }
    if (spec.with.find_first_of("\"\n") != std::string::npos) return wrong("the map format has no quotation marks in values.", "Leave them out.");
    const std::string small = ascii_lower(spec.find);
    std::vector<ObjectId> parts;
    for (const ObjectId id : found.objects) {
        const auto at = document.locate(id);
        if (at.is_primitive()) {
            parts.push_back(id);
            continue;
        }
        const std::vector<KeyValue> keys = document.content().entities[at.entity].keys;
        for (const KeyValue& k : keys) {
            if (!key_fits(spec, k.key) || textured(k.key) || !holds(k.value, small, spec.whole)) continue;
            const std::string value = with_new(k.value, small, spec.with, spec.whole);
            if (auto s = value.empty() ? edit.remove_key(id, k.key) : edit.set_key(id, k.key, value); !s) return s.error();
        }
    }
    if (!parts.empty()) {
        std::map<ShaderId, ShaderId> fresh;
        const std::size_t count = document.content().shaders.size();
        for (ShaderId i = 0; i < count; ++i) {
            const std::string name = document.content().shaders.name(i);
            if (!holds(name, small, spec.whole)) continue;
            const std::string now = with_new(name, small, spec.with, spec.whole);
            if (now.empty()) return wrong("a texture would have no name left.", "Type what to put there instead.");
            fresh[i] = edit.shader(now);
        }
        const auto change = [&](ShaderId& s) { if (const auto f = fresh.find(s); f != fresh.end()) s = f->second; };
        if (auto s = edit.change(parts, [&](Primitive& p) -> Status {
                if (auto* b = std::get_if<Brush>(&p.data)) for (Face& f : b->faces) change(f.shader);
                if (auto* q = std::get_if<Patch>(&p.data)) change(q->shader);
                return {};
            }); !s) return s.error();
    }
    return found;
}

// ---- Kinds

const char* to_string(ThingKind kind) {
    constexpr const char* names[] = {"Walls and floors", "Detail", "Curves", "Ground", "Clips and hints", "Areas", "Models", "Lights", "Spawn points", "Doors and movers", "Other things"};
    return names[static_cast<std::size_t>(kind)];
}
const char* describe(ThingKind kind) {
    constexpr const char* texts[] = {"Solid blocks that divide the map for the compiler.", "Blocks that are only decoration for the compiler.", "Curved surfaces, without the ground.", "Terrain from the Ground tool.",
                                     "Blocks that are not drawn in the game: clips, hints and ladders.", "Triggers and objective areas.", "Trees, furniture and other models.", "Lights of every kind.", "Where players appear.",
                                     "Shapes that belong to an entity, such as doors.", "Sounds, targets, cabinets and everything else without a shape."};
    return texts[static_cast<std::size_t>(kind)];
}
ThingKind kind_of(const MapContent& map, const Entity& entity, const Primitive* primitive) {
    const std::string name = ascii_lower(entity.classname());
    if (name.starts_with("trigger_") || name == "func_leaky" || name == "misc_constructiblemarker") return ThingKind::areas;
    if (!primitive) {
        if (name.starts_with("light") || name == "dlight" || name == "corona") return ThingKind::lights;
        if (name.starts_with("team_ctf_") && name.ends_with("spawn")) return ThingKind::spawns;
        if (name == "team_wolf_objective" || name.starts_with("info_player_")) return ThingKind::spawns;
        if (name == "misc_model" || name == "misc_gamemodel") return ThingKind::models;
        return ThingKind::points;
    }
    const bool world = name == "worldspawn" || name == "func_group";
    if (entity.find("_terrain")) return ThingKind::ground;
    if (!world) return ThingKind::parts;
    if (primitive->patch()) return ThingKind::curves;
    const Brush* b = primitive->brush();
    if (!b) return ThingKind::detail;
    const auto tool = [&](const Face& f) { return ascii_lower(map.shaders.name(f.shader)).starts_with("common/") && !iequals(map.shaders.name(f.shader), hidden_surface); };
    if (!b->faces.empty() && std::any_of(b->faces.begin(), b->faces.end(), tool)) return ThingKind::tools;
    return !b->faces.empty() && (b->faces[0].flags[0] & contents_detail) ? ThingKind::detail : ThingKind::structural;
}

std::vector<ObjectId> all_alike(const MapDocument& document, std::span<const ObjectId> ids) {
    const MapContent& map = document.content();
    // The texture on most of its sides, without those that nobody sees.
    const auto main_texture = [&](const Primitive& p) -> std::string {
        if (const Patch* q = p.patch()) return ascii_lower(map.shaders.name(q->shader));
        std::map<std::string, int> count;
        if (const Brush* b = p.brush()) for (const Face& f : b->faces) count[ascii_lower(map.shaders.name(f.shader))] += is_hidden_surface(map.shaders.name(f.shader)) ? 1 : 100;
        const auto best = std::max_element(count.begin(), count.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        return best == count.end() ? std::string() : best->first;
    };
    std::set<std::string> classes, textures;
    for (const ObjectId id : ids) {
        const auto at = document.locate(id);
        if (!at.found()) continue;
        const Entity& e = map.entities[at.entity];
        if (at.is_primitive() && (at.entity == 0 || iequals(e.classname(), "func_group"))) textures.insert(main_texture(*e.primitives[at.primitive]) + (e.primitives[at.primitive]->patch() ? "|curve" : ""));
        else if (at.entity != 0) classes.insert(ascii_lower(e.classname()));
    }
    std::vector<ObjectId> out;
    for (const Entity& e : map.entities) {
        const bool world = &e == &map.entities.front();
        if (!world && classes.contains(ascii_lower(e.classname()))) {
            out.push_back(e.id);
            continue;
        }
        if (textures.empty() || (!world && !iequals(e.classname(), "func_group"))) continue;
        for (const PrimitivePtr& p : e.primitives) if (textures.contains(main_texture(*p) + (p->patch() ? "|curve" : ""))) out.push_back(p->id);
    }
    return out;
}

// ---- Sides that nobody sees

namespace {
using Piece = std::vector<Vec3>;
double area_of(const Piece& p) {
    Vec3 sum;
    for (std::size_t i = 2; i < p.size(); ++i) sum = sum + cross(p[i - 1] - p[0], p[i] - p[0]);
    return length(sum) / 2;
}
// Cuts a piece in two along a plane through an edge.
void split(const Piece& p, Vec3 normal, double at, Piece& inside, Piece& outside) {
    for (std::size_t i = 0; i < p.size(); ++i) {
        const Vec3 a = p[i], b = p[(i + 1) % p.size()];
        const double da = dot(a, normal) - at, db = dot(b, normal) - at;
        if (da <= 0.01) inside.push_back(a);
        if (da >= -0.01) outside.push_back(a);
        if ((da < -0.01 && db > 0.01) || (da > 0.01 && db < -0.01)) {
            const Vec3 m = a + (b - a) * (da / (da - db));
            inside.push_back(m), outside.push_back(m);
        }
    }
}
struct Side {
    ObjectId brush;
    std::size_t entity, face;
    Vec3 normal;
    double at;
    Piece outline;
    Aabb box;
    bool solid, wanted;
};
} // namespace

Result<std::size_t> hide_covered_sides(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const std::function<bool(const std::string&)>& solid) {
    const MapContent& map = document.content();
    const std::vector<ObjectId> chosen = ids.empty() ? std::vector<ObjectId>() : primitives_of(map, document, ids);
    const std::unordered_set<ObjectId> wanted(chosen.begin(), chosen.end());
    std::vector<int> see(map.shaders.size()); // bit 1: nobody can look through it. Bit 2: it is drawn
    for (ShaderId i = 0; i < see.size(); ++i) {
        const std::string name = ascii_lower(map.shaders.name(i));
        const bool caulk = name == hidden_surface;
        see[i] = (caulk || (!name.starts_with("common/") && solid(name)) ? 1 : 0) | (name.starts_with("common/") ? 0 : 2);
    }
    // Sides on the same plane that face each other are found by the place of the plane.
    std::map<std::array<long long, 4>, std::vector<std::size_t>> by_plane;
    std::vector<Side> sides;
    const auto place_of = [](Vec3 n, double d) { return std::array<long long, 4>{std::llround(n.x * 200), std::llround(n.y * 200), std::llround(n.z * 200), std::llround(d * 2)}; };
    for (std::size_t entity = 0; entity < map.entities.size(); ++entity) {
        const Entity& e = map.entities[entity];
        if (e.find("_terrain")) continue;
        // Brushes of one door stay together, but a door does not hide a wall for long.
        const std::size_t body = entity == 0 || iequals(e.classname(), "func_group") ? 0 : entity;
        for (const PrimitivePtr& p : e.primitives) {
            const Brush* b = p->brush();
            if (!b) continue;
            const BrushShape shape = build_shape(*b);
            if (!shape.usable()) continue;
            // All of it must be solid. A window in a frame covers nothing.
            const bool whole = std::all_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return see[f.shader] & 1; });
            for (std::size_t i = 0; i < b->faces.size() && i < shape.sides.size(); ++i) {
                if (shape.sides[i].size() < 3) continue;
                Side s{p->id, body, i, {}, 0, shape.sides[i], {}, whole, (see[b->faces[i].shader] & 2) && (ids.empty() || wanted.contains(p->id))};
                const Plane plane = b->faces[i].plane();
                s.normal = plane.normal, s.at = dot(plane.normal, s.outline[0]);
                for (const Vec3 v : s.outline) s.box.add(v);
                if (whole) by_plane[place_of(s.normal, s.at)].push_back(sides.size());
                sides.push_back(std::move(s));
            }
        }
    }
    std::map<ObjectId, std::vector<std::size_t>> hide;
    std::size_t count = 0;
    for (const Side& s : sides) {
        if (!s.wanted) continue;
        std::vector<Piece> left{s.outline};
        const auto key = place_of(s.normal * -1, -s.at);
        for (long long shift = -1; shift <= 1 && !left.empty(); ++shift) {
            auto near = key;
            near[3] += shift;
            const auto found = by_plane.find(near);
            if (found == by_plane.end()) continue;
            for (const std::size_t index : found->second) {
                const Side& o = sides[index];
                if (o.brush == s.brush || o.entity != s.entity || std::abs(o.at + s.at) > 0.05 || dot(o.normal, s.normal) > -0.99999) continue;
                bool apart = false;
                for (int axis = 0; axis < 3; ++axis) apart |= o.box.min[axis] > s.box.max[axis] + 0.1 || o.box.max[axis] < s.box.min[axis] - 0.1;
                if (apart) continue;
                std::vector<Piece> rest;
                for (const Piece& piece : left) {
                    Piece now = piece;
                    Vec3 middle;
                    for (const Vec3 v : o.outline) middle = middle + v * (1.0 / static_cast<double>(o.outline.size()));
                    for (std::size_t i = 0; i < o.outline.size() && now.size() >= 3; ++i) {
                        const Vec3 a = o.outline[i], b = o.outline[(i + 1) % o.outline.size()];
                        Vec3 n = normalized(cross(b - a, o.normal));
                        if (dot(middle - a, n) > 0) n = n * -1.0; // away from the middle
                        Piece in, out;
                        split(now, n, dot(a, n), in, out);
                        if (out.size() >= 3 && area_of(out) > 0.05) rest.push_back(std::move(out));
                        now = std::move(in);
                    }
                }
                left = std::move(rest);
                if (left.empty() || left.size() > 400) break;
            }
        }
        double seen = 0;
        for (const Piece& p : left) seen += area_of(p);
        if (seen > 0.5) continue;
        hide[s.brush].push_back(s.face), ++count;
    }
    if (hide.empty()) return std::size_t{0};
    const ShaderId caulk = edit.shader(hidden_surface);
    std::vector<ObjectId> brushes;
    for (const auto& [id, faces] : hide) brushes.push_back(id);
    if (auto st = edit.change(brushes, [&](Primitive& p) -> Status {
            auto& faces = std::get<Brush>(p.data).faces;
            for (const std::size_t i : hide[p.id]) faces[i].shader = caulk;
            return {};
        }); !st) return st.error();
    return count;
}

// ---- Numbers

std::vector<MapNumber> map_numbers(const MapContent& map) {
    // The limits stand in qfiles.h, q_shared.h and bg_public.h of the original game.
    MapNumber brushes{"Blocks", "Solid blocks, those of trees and other models not counted.", 0, 16384};
    MapNumber sides{"Sides of blocks", "All blocks together.", 0, 0x100000};
    MapNumber curves{"Curves and pieces of ground", "Each is made of many triangles.", 0, 0};
    MapNumber textures{"Textures", "Different ones, with their shaders.", 0, 1024};
    MapNumber live{"Things in the running game", "Doors, areas, items, spawn points, moving models and so on. Players, bullets and dropped weapons need a part of the limit too, so stay below 700.", 0, 1024};
    MapNumber moving{"Shapes that belong to entities", "Doors, areas and everything else made of blocks that is not a part of the world.", 0, 2048};
    MapNumber lights{"Lights", "They are gone after compiling, and only make it slower.", 0, 0};
    MapNumber models{"Models that are built in", "Trees, furniture and so on. They become a part of the map.", 0, 0};
    MapNumber areas{"Objective areas", "Of the kind trigger_objective_info. With more than this the map does not load.", 0, 18};
    MapNumber spawns{"Places in the spawn list", "Of the kind team_WOLF_objective.", 0, 16};
    MapNumber text{"Text of all things", "Characters of their keys and values.", 0, 0x40000};
    std::set<ShaderId> used;
    for (const Entity& e : map.entities) {
        const std::string name = ascii_lower(e.classname());
        bool brush = false;
        for (const PrimitivePtr& p : e.primitives) {
            if (const Brush* b = p->brush()) {
                ++brushes.count, sides.count += b->faces.size(), brush = true;
                for (const Face& f : b->faces) used.insert(f.shader);
            } else if (const Patch* q = p->patch()) ++curves.count, used.insert(q->shader), brush = true;
        }
        // These are built into the map or thrown away, see q3map2 and SP_light in g_misc.c.
        if (name == "worldspawn" || name == "func_group" || name == "_decal" || name == "misc_skybox") continue;
        if (name == "light" || name == "lightjunior") {
            ++lights.count;
            continue;
        }
        if (name == "misc_model") {
            ++models.count;
            continue;
        }
        ++live.count;
        moving.count += brush;
        areas.count += name == "trigger_objective_info";
        spawns.count += name == "team_wolf_objective";
        for (const KeyValue& k : e.keys) text.count += k.key.size() + k.value.size() + 6;
    }
    textures.count = used.size();
    return {brushes, sides, curves, textures, live, moving, areas, spawns, lights, models, text};
}

// ---- Behaviours

std::span<const BehaviourInfo> behaviours() {
    static constexpr BehaviourInfo all[] = {
        {"lift", "Lift", "Goes up when somebody stands on it, and comes back down.", "How far up", 16, 2048, 128, "Speed", 20, 600, 120, true},
        {"door", "Door that opens by itself", "Slides away when somebody comes near.", "How much stays visible", 0, 64, 8, "Speed", 20, 1000, 200, true},
        {"button_door", "Door with a button", "A small button appears beside it. Press the use key at it to open the door.", "Seconds it stays open", 1, 60, 4, "Speed", 20, 1000, 200, true},
        {"fan", "Fan or wheel", "Turns all the time, around the direction in which it is thin.", "", 0, 0, 0, "Degrees in a second", 5, 1080, 180, true},
        {"float", "Floating up and down", "For a boat, a buoy or a hanging lamp.", "How far", 1, 512, 8, "Seconds for one round", 0.5, 60, 4, true},
        {"flicker", "Flickering light", "Adds a light that flickers like a broken lamp or a fire.", "", 0, 0, 0, "", 0, 0, 0, false},
        {"hurt", "Area that hurts", "For fire, barbed wire or deep holes. The area goes around what you chose.", "Damage in a second", 1, 1000, 20, "", 0, 0, 0, false},
        {"heal", "Area that heals", "For a first aid room. The area goes around what you chose.", "Health in a second", 1, 100, 10, "", 0, 0, 0, false},
        {"teleport", "Teleporter", "Who walks into it comes out at another place, which you can move.", "", 0, 0, 0, "", 0, 0, 0, false},
    };
    return all;
}

Result<std::vector<ObjectId>> add_behaviour(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, std::span<const ObjectId> ids, const BehaviourSpec& spec, const Extent& extent) {
    const auto all = behaviours();
    const auto info = std::find_if(all.begin(), all.end(), [&](const BehaviourInfo& b) { return spec.id == b.id; });
    if (info == all.end()) return wrong("there is no behaviour \"" + spec.id + "\".", "");
    if (ids.empty()) return wrong("nothing is selected.", "Select what should do it.");
    const auto text = [](double v) { std::string s = std::to_string(v); s.erase(s.find_last_not_of('0') + 1); if (s.ends_with('.')) s.pop_back(); return s; };
    const double amount = std::clamp(spec.amount, info->low, info->high), speed = std::clamp(spec.speed, info->slow, info->fast);
    std::vector<ObjectId> out;
    const auto keys = [&](ObjectId id, std::initializer_list<std::pair<const char*, std::string>> list) -> Status {
        for (const auto& [k, v] : list) if (auto s = edit.set_key(id, k, v); !s) return s;
        return {};
    };
    const auto area = [&](const char* classname, Aabb box) -> Result<ObjectId> {
        ShapeSpec shape;
        shape.box = box;
        const auto made = add_shape(document, edit, shape, {"common/trigger", "common/trigger", "common/trigger"});
        if (!made) return made.error();
        return make_entity(document, edit, *made, classname);
    };
    if (!info->shapes) {
        Aabb box = bounds_of(document, ids);
        for (const ObjectId id : ids) { // models are as large as they look
            const auto at = document.locate(id);
            if (at.found() && !at.is_primitive() && extent) if (const Aabb b = extent(id); !b.empty()) box.add(b.min), box.add(b.max);
        }
        if (box.empty()) return wrong("what is selected has no place.", "Select a shape or a thing in the map.");
        const Vec3 middle = box.center();
        if (spec.id == "flicker") {
            Vec3 at = middle;
            const auto first = document.locate(ids[0]);
            if (box.max.z - box.min.z > 8 && !iequals(document.content().entities[first.entity].classname(), "light")) at.z = box.min.z - 8; // below a lamp, so that it is not inside
            const auto id = add_point_entity(edit, catalogue, "dlight", at);
            if (!id) return id.error();
            // Style 1 is "mmnmmommommnonmmonqnmmo", see predef_lightstyles in g_misc.c. FORCEACTIVE is 1.
            if (auto s = keys(*id, {{"style", "1"}, {"color", "1 0.8 0.5"}, {"spawnflags", "1"}}); !s) return s.error();
            return std::vector<ObjectId>{*id};
        }
        // Somebody who stands beside it is inside.
        Aabb around{{box.min.x - 16, box.min.y - 16, box.min.z}, {box.max.x + 16, box.max.y + 16, std::max(box.max.z + 16, box.min.z + 72)}};
        const auto id = area(spec.id == "hurt" ? "trigger_hurt" : spec.id == "heal" ? "trigger_heal" : "trigger_teleport", around);
        if (!id) return id.error();
        out.push_back(*id);
        if (spec.id == "hurt") {
            // SLOW 16 is once in a second, see hurt_touch in g_trigger.c.
            if (auto s = keys(*id, {{"dmg", text(std::round(amount))}, {"spawnflags", "16"}}); !s) return s.error();
        } else if (spec.id == "heal") {
            if (auto s = keys(*id, {{"healrate", text(std::round(amount))}}); !s) return s.error();
        } else {
            const auto exit = add_point_entity(edit, catalogue, "misc_teleporter_dest", {std::round(around.max.x + 160), std::round(middle.y), std::round(box.min.z + 32)});
            if (!exit) return exit.error();
            const std::string name = unused_name(document.content(), "teleporter");
            if (auto s = keys(*exit, {{"targetname", name}}); !s) return s.error();
            if (auto s = keys(*id, {{"target", name}}); !s) return s.error();
            out.push_back(*exit);
        }
        return out;
    }
    Aabb body;
    const char* classname = spec.id == "lift" ? "func_plat" : spec.id == "fan" ? "func_rotating" : spec.id == "float" ? "func_bobbing" : "func_door";
    const bool models = std::any_of(ids.begin(), ids.end(), [&](ObjectId id) { const auto at = document.locate(id); return at.found() && !at.is_primitive() && iequals(document.content().entities[at.entity].classname(), "misc_model"); });
    const bool by_itself = spec.id == "lift" || spec.id == "door";
    // A model can only join something with a targetname, and with one the game makes
    // no area that starts a door or a lift, see SP_func_door and SP_func_plat in g_mover.c.
    if (models && by_itself) return wrong("a model cannot do this by itself.", "Select only blocks, or choose the door with a button.");
    const std::string name = unused_name(document.content(), spec.id);
    const auto id = one_entity(document, edit, ids, classname, name, body, extent);
    if (!id) return id.error();
    if (*id == 0) return wrong("this needs a shape.", "Select blocks or models. A thing without a shape cannot do it.");
    if (models || spec.id == "button_door") {
        if (auto s = edit.set_key(*id, "targetname", name); !s) return s.error();
    } else if (document.content().entities[document.locate(*id).entity].find("targetname")) {
        if (auto s = edit.remove_key(*id, "targetname"); !s) return s.error();
    }
    out.push_back(*id);
    if (spec.id == "lift") {
        // The game wants it at the top, see SP_func_plat in g_mover.c.
        if (auto s = edit.translate(std::span(&*id, 1), {0, 0, amount}); !s) return s.error();
        if (auto s = keys(*id, {{"height", text(amount)}, {"speed", text(speed)}}); !s) return s.error();
    } else if (spec.id == "float") {
        if (auto s = keys(*id, {{"height", text(amount)}, {"speed", text(speed)}}); !s) return s.error();
    } else if (spec.id == "fan") {
        const Vec3 size = body.size(), c = body.center();
        // START_ON 1, X_AXIS 4, Y_AXIS 8, as SP_func_rotating reads them: 4 turns the roll, which is the axis x.
        const char* flags = size.z <= size.x && size.z <= size.y ? "1" : size.x <= size.y ? "5" : "9";
        if (auto s = keys(*id, {{"spawnflags", flags}, {"speed", text(speed)}}); !s) return s.error();
        ShapeSpec origin;
        origin.box = {{c.x - 4, c.y - 4, c.z - 4}, {c.x + 4, c.y + 4, c.z + 4}};
        const auto made = add_shape(document, edit, origin, {"common/origin", "common/origin", "common/origin"});
        if (!made) return made.error();
        if (auto s = edit.move_to_entity(*made, *id); !s) return s.error();
    } else {
        const Vec3 size = body.size();
        const bool along_x = size.x >= size.y;
        // It slides along its longer side, into the wall.
        if (auto s = keys(*id, {{"angle", along_x ? "0" : "90"}, {"speed", text(speed)}, {"type", "1"}}); !s) return s.error();
        if (spec.id == "door") {
            if (auto s = keys(*id, {{"lip", text(amount)}, {"wait", "3"}}); !s) return s.error();
        } else {
            if (auto s = keys(*id, {{"lip", "8"}, {"wait", text(amount)}}); !s) return s.error();
            // On both sides of the wall, beside the door and 48 above the floor.
            const double thick = along_x ? size.y : size.x;
            for (const int side : {-1, 1}) {
                Vec3 at = body.center();
                at[along_x ? 0 : 1] = (along_x ? body.min.x : body.min.y) - 24;
                at[along_x ? 1 : 0] += side * (thick / 2 + 8);
                at.z = body.min.z + 48;
                ShapeSpec shape;
                shape.box = {{at.x - (along_x ? 6 : 4), at.y - (along_x ? 4 : 6), at.z - 6}, {at.x + (along_x ? 6 : 4), at.y + (along_x ? 4 : 6), at.z + 6}};
                std::string look = "common/caulk";
                const auto parts = primitives_of(document.content(), document, std::span(&*id, 1));
                if (!parts.empty()) {
                    const auto where = document.locate(parts[0]);
                    if (const Brush* b = document.content().entities[where.entity].primitives[where.primitive]->brush(); b && !b->faces.empty()) look = document.content().shaders.name(b->faces[0].shader);
                }
                const auto made = add_shape(document, edit, shape, {look, look, look});
                if (!made) return made.error();
                const auto button = make_entity(document, edit, *made, "func_button");
                if (!button) return button.error();
                if (auto s = keys(*button, {{"target", name}, {"angle", along_x ? (side < 0 ? "90" : "270") : (side < 0 ? "0" : "180")}, {"wait", text(amount)}, {"lip", "2"}}); !s) return s.error();
                out.push_back(*button);
            }
        }
    }
    return out;
}

} // namespace spline
