#include "map/site.h"

#include "core/platform.h"
#include "map/scene.h"
#include "map/solid.h"

#include <algorithm>

namespace spline {
namespace {

void add_model(const Entity& e, Aabb& body, const Extent& extent) {
    const Aabb known = extent ? extent(e.id) : Aabb{};
    Vec3 p;
    if (!known.empty()) body.add(known);
    else if (const std::string* text = e.find("origin"); text && parse_vector(*text, p)) body.add(p + Vec3{-32, -32, 0}), body.add(p + Vec3{32, 32, 32});
}

std::vector<ObjectId> models_of(const MapContent& map, const std::string& name) {
    std::vector<ObjectId> out;
    for (const Entity& e : map.entities) {
        const std::string* target = e.find("target");
        if (iequals(e.classname(), "misc_model") && target && iequals(*target, name)) out.push_back(e.id);
    }
    return out;
}

} // namespace

Result<ObjectId> one_entity(MapDocument& document, MapEdit& edit, std::span<const ObjectId> objects, std::string_view classname, const std::string& name, Aabb& body, const Extent& extent) {
    std::vector<ObjectId> brushes, models;
    for (const ObjectId id : objects) {
        const auto at = document.locate(id);
        if (!at.found()) continue;
        const Entity& e = document.content().entities[at.entity];
        if (!at.is_primitive() && iequals(e.classname(), "misc_model")) models.push_back(id);
        else if (at.is_primitive() || !e.primitives.empty()) brushes.push_back(id);
    }
    body = {};
    if (!brushes.empty()) body = bounds_of(document, brushes);
    std::vector<Vec3> places;
    for (const ObjectId id : models) {
        Vec3 origin;
        if (const std::string* text = document.content().entities[document.locate(id).entity].find("origin"); text && parse_vector(*text, origin)) places.push_back(origin);
    }
    ObjectId made = 0;
    if (!brushes.empty()) {
        const auto id = make_entity(document, edit, brushes, classname);
        if (!id) return id;
        made = *id;
    } else if (!places.empty()) {
        // The game needs a brush for it, so a small one that nobody sees is inside.
        ShapeSpec spec;
        spec.box = {places[0] + Vec3{-4, -4, 0}, places[0] + Vec3{4, 4, 8}};
        const auto shape = add_shape(document, edit, spec, {"common/clip", "common/clip", "common/clip"});
        if (!shape) return shape.error();
        const auto id = make_entity(document, edit, *shape, classname);
        if (!id) return id;
        made = *id;
    } else return ObjectId{0};
    for (const ObjectId id : models) add_model(document.content().entities[document.locate(id).entity], body, extent);
    for (const ObjectId id : models) {
        if (auto s = edit.set_key(id, "target", name); !s) return s.error();
        if (!document.content().entities[document.locate(id).entity].find(model_solid_key)) {
            if (auto s = edit.set_key(id, model_solid_key, "shape"); !s) return s.error();
        }
    }
    return made;
}

bool can_be_built(const MapDocument& document, ObjectId id) {
    const auto at = document.locate(id);
    if (!at.found()) return false;
    if (at.entity == 0) return at.is_primitive();
    const Entity& e = document.content().entities[at.entity];
    return iequals(e.classname(), "misc_model") ? !e.find("target") : iequals(e.classname(), "func_group") && !e.find("_terrain");
}

std::optional<BuildingSite> building_site(const MapDocument& document, ObjectId part) {
    const auto at = document.locate(part);
    if (!at.found() || at.entity == 0) return std::nullopt;
    const std::vector<Entity>& all = document.content().entities;
    const Entity& e = all[at.entity];
    const auto value = [](const Entity& x, const char* key) { const std::string* v = x.find(key); return v ? *v : std::string(); };
    const auto named = [&](const char* classname, const char* key, const std::string& name) -> const Entity* {
        for (const Entity& x : all) if (!name.empty() && iequals(x.classname(), classname) && iequals(value(x, key), name)) return &x;
        return nullptr;
    };
    std::string name;
    if (iequals(e.classname(), "func_constructible")) name = value(e, "targetname");
    else if (iequals(e.classname(), "trigger_objective_info") || iequals(e.classname(), "misc_model")) name = value(e, "target");
    else if (iequals(e.classname(), "misc_constructiblemarker") || iequals(e.classname(), "misc_gamemodel")) {
        // The crates have the name of the marker, and the marker points at the area.
        if (const Entity* marker = named("misc_constructiblemarker", "targetname", value(e, "targetname"))) {
            if (const Entity* area = named("trigger_objective_info", "targetname", value(*marker, "target"))) name = value(*area, "target");
        }
    }
    const Entity* built = named("func_constructible", "targetname", name);
    if (!built) return std::nullopt;
    BuildingSite out{built->id, 0, {}, name};
    if (const Entity* area = named("trigger_objective_info", "target", name)) {
        out.area = area->id;
        if (const Entity* marker = named("misc_constructiblemarker", "target", value(*area, "targetname"))) {
            out.crates.push_back(marker->id);
            for (const Entity& x : all) if (iequals(x.classname(), "misc_gamemodel") && !value(*marker, "targetname").empty() && iequals(value(x, "targetname"), value(*marker, "targetname"))) out.crates.push_back(x.id);
        }
    }
    return out;
}

// Without it nobody sees that there is something to build. As in the maps of
// the game: crates to see, and a marker around them that stops players and
// that bots look for (SP_misc_constructiblemarker in g_misc.c). The model of
// the marker itself would be drawn without its skin, see CG_Mover in cg_ents.c.
// Both have one name, and setstate changes everything with that name.
Result<std::vector<ObjectId>> add_crates(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const std::string& base, const std::string& name, Vec3 place, const std::string& whose) {
    const std::string id = base + "_materials";
    if (!catalogue.find("misc_constructiblemarker") || !catalogue.find("misc_gamemodel")) return std::vector<ObjectId>{};
    const auto put = [&](ObjectId object, std::initializer_list<std::pair<const char*, std::string>> keys) -> Status {
        for (const auto& [key, value] : keys) if (auto s = edit.set_key(object, key, value); !s) return s;
        return {};
    };
    const auto box = [&](const Aabb& b, const char* texture) {
        ShapeSpec spec;
        spec.box = b;
        return add_shape(document, edit, spec, {texture, texture, texture});
    };
    const auto shape = box({{place.x - 32, place.y - 32, place.z}, {place.x + 32, place.y + 32, place.z + 48}}, "common/clip");
    if (!shape) return shape.error();
    const auto marker = make_entity(document, edit, *shape, "misc_constructiblemarker");
    if (!marker) return marker.error();
    if (auto s = put(*marker, {{"_group", id}, {"targetname", id}, {"scriptname", id}, {"target", base + "_area"}, {"description", name}}); !s) return s.error();
    const auto origin = box({{place.x - 4, place.y - 4, place.z}, {place.x + 4, place.y + 4, place.z + 8}}, "common/origin");
    if (!origin) return origin.error();
    if (auto s = edit.move_to_entity(*origin, *marker); !s) return s.error();
    const auto model = add_point_entity(edit, catalogue, "misc_gamemodel", place + Vec3{0, 0, 4});
    if (!model) return model.error();
    if (auto s = put(*model, {{"_group", id}, {"targetname", id}, {"model", "models/mapobjects/cmarker/cmarker_crates.md3"}, {"skin", "models/mapobjects/cmarker/" + whose + "_crates.skin"}}); !s) return s.error();
    return std::vector<ObjectId>{*marker, *model};
}

Status fit_area(MapEdit& edit, const BuildingSite& site, const Extent& extent) {
    const MapDocument& document = edit.document();
    if (!site.area) return {};
    Aabb body = bounds_of(document, std::span(&site.built, 1));
    for (const ObjectId id : models_of(document.content(), site.name)) add_model(document.content().entities[document.locate(id).entity], body, extent);
    std::vector<Aabb> boxes;
    const auto add = [&](const Aabb& b) { if (!b.empty()) boxes.push_back({b.min - Vec3{64, 64, 16}, b.max + Vec3{64, 64, 48}}); };
    add(body);
    if (!site.crates.empty()) add(bounds_of(document, std::span(site.crates.data(), 1)));
    std::vector<ObjectId> old;
    for (const PrimitivePtr& p : document.content().entities[document.locate(site.area).entity].primitives) old.push_back(p->id);
    std::vector<std::variant<Brush, Patch, RawBlock>> fresh;
    const ShaderId shader = edit.shader("common/trigger");
    for (const Aabb& box : boxes) {
        ShapeSpec spec;
        spec.box = box, spec.shader = shader, spec.format = document.content().brush_format;
        for (Brush& b : make_shape(spec)) fresh.emplace_back(std::move(b));
    }
    if (fresh.empty()) return {};
    if (const auto made = edit.add_primitives(site.area, std::move(fresh)); !made) return made.error();
    return old.empty() ? Status() : edit.remove_primitives(old);
}

Status move_crates(MapDocument& document, MapEdit& edit, const BuildingSite& site, Vec3 place, const Extent& extent) {
    if (site.crates.empty()) return Error{ErrorCode::not_found, "this has no crates.", "", ""};
    const Aabb box = bounds_of(document, std::span(site.crates.data(), 1));
    const Vec3 by = place - Vec3{box.center().x, box.center().y, box.min.z};
    if (auto s = edit.translate(site.crates, by); !s) return s;
    return fit_area(edit, site, extent);
}

Status build_instead(MapDocument& document, MapEdit& edit, const BuildingSite& site, std::span<const ObjectId> objects, const Extent& extent) {
    const auto at = document.locate(site.built);
    if (!at.found()) return Error{ErrorCode::not_found, "the thing to build is no longer there.", "", ""};
    for (const ObjectId id : objects) {
        const auto place = document.locate(id);
        if (!place.found()) continue;
        const Entity& e = document.content().entities[place.entity];
        if (e.id == site.built || e.id == site.area || std::find(site.crates.begin(), site.crates.end(), e.id) != site.crates.end()) return Error{ErrorCode::invalid_argument, "this belongs to the building site already.", "", "Click something else in the map."};
    }
    std::size_t same = 0;
    for (const Entity& e : document.content().entities) if (const std::string* called = e.find("targetname"); called && iequals(e.classname(), "func_constructible") && iequals(*called, site.name)) ++same;
    if (same > 1) return Error{ErrorCode::invalid_argument, "each team builds its own part here.", "", "Delete this one and add a new command post in the other place."};
    const Entity before = document.content().entities[at.entity];
    std::vector<ObjectId> old;
    std::vector<ObjectId> tools; // the brush inside a model has no use on its own
    for (const PrimitivePtr& p : before.primitives) {
        const Brush* b = p->brush();
        const bool hidden = b && std::all_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return ascii_lower(document.content().shaders.name(f.shader)) == "common/clip"; });
        (hidden ? tools : old).push_back(p->id);
    }
    for (const ObjectId id : models_of(document.content(), site.name)) {
        if (auto s = edit.remove_key(id, "target"); !s) return s;
    }
    Aabb body;
    const auto fresh = one_entity(document, edit, objects, "func_constructible", site.name, body, extent);
    if (!fresh) return fresh.error();
    if (*fresh == 0) return Error{ErrorCode::invalid_argument, "engineers cannot build this.", "", "Click a block, a shape or a model."};
    for (const KeyValue& kv : before.keys) {
        if (!iequals(kv.key, "classname")) if (auto s = edit.set_key(*fresh, kv.key, kv.value); !s) return s;
    }
    if (!old.empty()) {
        if (const auto world = make_entity(document, edit, old, "worldspawn"); !world) return world.error();
    }
    if (document.locate(site.built).found() && *fresh != site.built) {
        if (auto s = edit.remove_entity(site.built); !s) return s;
    }
    BuildingSite now = site;
    now.built = *fresh;
    return fit_area(edit, now, extent);
}

} // namespace spline
