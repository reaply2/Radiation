// What the editor does to the selection, and what it hides, fixes and keeps
// for after a crash.
#include "ui/editor.h"

#include "core/log.h"
#include "core/platform.h"
#include "map/terrain.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>

namespace fs = std::filesystem;

namespace spline {

namespace {

Status done(const Result<std::vector<ObjectId>>& result) { return result ? Status() : Status(result.error()); }

Aabb around(Vec3 half) { return {-half, half}; }

} // namespace

void Editor::set_sizes(Scene& scene) const {
    scene.set_looks([known = catalogue](std::string_view name) {
        Scene::Look look;
        const EntityClass* c = known->find(name);
        if (!c) return look;
        look.box = c->box.empty() ? around({8, 8, 8}) : c->box;
        // Black and the lone green of lights say nothing on a dark background.
        const float most = std::max({c->color[0], c->color[1], c->color[2]});
        if (most > 0.25f) look.color = c->color;
        look.model = c->model;
        // Models that the game chooses itself: mg42_spawn, SP_misc_cabinet_health and SP_misc_cabinet_supply in g_misc.c.
        if (name == "misc_mg42") look.model = "editor/mg42";
        if (name == "misc_cabinet_health") look.model = "models/mapobjects/supplystands/stand_health.md3";
        if (name == "misc_cabinet_supply") look.model = "models/mapobjects/supplystands/stand_ammo.md3";
        return look;
    });
}

void Editor::set_catalogue(Catalogue loaded) {
    catalogue = std::make_shared<const Catalogue>(std::move(loaded));
    set_sizes(scene_);
    check_soon();
}

void Editor::show_changes() {
    scene_changed(scene_.sync(document_->content(), &hidden_));
    ++selection_version; // the outline follows moved objects
    check_soon();
}

std::span<const ObjectId> Editor::targets(const char* what) {
    if (selection_.empty()) report(Severity::info, std::string("Select something to ") + what + " first.");
    return selection_;
}

// ---- Selection

ObjectId Editor::whole(ObjectId object) const {
    const auto at = document_->locate(object);
    return at.found() && at.is_primitive() && at.entity != 0 ? document_->content().entities[at.entity].id : object;
}

bool Editor::locked(const SceneObject& object) const {
    if (locked_.empty() && locked_layers_.empty()) return false;
    if (locked_.contains(object.id) || locked_.contains(object.entity)) return true;
    int layer = 0;
    if (object.primitive) layer = object.primitive->layer;
    else if (const auto at = document_->locate(object.id); at.found()) layer = document_->content().entities[at.entity].layer;
    return locked_layers_.contains(layer);
}

void Editor::select_face(FaceRef face, bool add) {
    std::vector<FaceRef> faces = add ? faces_ : std::vector<FaceRef>();
    if (const auto it = std::find(faces.begin(), faces.end(), face); it != faces.end()) faces.erase(it);
    else faces.push_back(face);
    select_faces(std::move(faces));
}

void Editor::select_faces(std::vector<FaceRef> faces) {
    selection_.clear();
    faces_ = std::move(faces);
    ++selection_version;
}

std::vector<ObjectId> Editor::inside(const std::function<bool(const Aabb&)>& test) const {
    // A group counts when all of it is inside.
    std::map<ObjectId, bool> found;
    for (const SceneObject& object : scene_.objects()) {
        if (object.id == 0 || locked(object) || (!object.primitive && !settings.entities)) continue;
        const bool in = test(object.bounds);
        const auto [it, fresh] = found.emplace(whole(object.id), in);
        if (!fresh) it->second = it->second && in;
    }
    for (const Group& group : find_groups(document_->content())) {
        bool all = true;
        for (const ObjectId part : group.parts) {
            if (const auto it = found.find(part); it != found.end()) all = all && it->second;
        }
        for (const ObjectId part : group.parts) {
            if (const auto it = found.find(part); it != found.end()) it->second = all;
        }
    }
    std::vector<ObjectId> out;
    for (const auto& [id, in] : found) {
        if (in) out.push_back(id);
    }
    return out;
}

void Editor::select_all() {
    select(inside([](const Aabb&) { return true; }));
}

void Editor::select_inverse() {
    std::vector<ObjectId> all = inside([](const Aabb&) { return true; });
    const std::unordered_set<ObjectId> old(selection_.begin(), selection_.end());
    std::erase_if(all, [&](ObjectId id) { return old.contains(id); });
    select(std::move(all));
}

void Editor::select_same_texture() {
    std::unordered_set<ShaderId> wanted;
    const auto& entities = document_->content().entities;
    for (const FaceRef& f : chosen_faces()) {
        const auto at = document_->locate(f.brush);
        wanted.insert(entities[at.entity].primitives[at.primitive]->brush()->faces[static_cast<std::size_t>(f.side)].shader);
    }
    if (wanted.empty()) return report(Severity::info, "Select a side with this texture first: Shift+click.");
    std::vector<FaceRef> out;
    for (const SceneObject& object : scene_.objects()) {
        const Brush* brush = object.id != 0 && object.primitive ? object.primitive->brush() : nullptr;
        if (!brush || locked(object)) continue;
        for (std::size_t i = 0; i < brush->faces.size(); ++i) {
            if (wanted.contains(brush->faces[i].shader)) out.push_back({object.id, static_cast<int>(i)});
        }
    }
    select_faces(std::move(out));
}

std::vector<ObjectId> Editor::touching(const Aabb& box) const {
    std::vector<ObjectId> out;
    for (const SceneObject& object : scene_.objects()) {
        if (object.id != 0 && object.primitive && object.bounds.intersects(box)) out.push_back(object.id);
    }
    return out;
}

std::vector<ObjectId> Editor::selected_entities() const {
    std::vector<ObjectId> out;
    std::unordered_set<ObjectId> seen;
    for (const ObjectId id : selection_) {
        const ObjectId entity = whole(id);
        const auto at = document_->locate(entity);
        if (at.found() && !at.is_primitive() && seen.insert(entity).second) out.push_back(entity);
    }
    return out;
}

bool Editor::has_brushes() const {
    return std::any_of(selection_.begin(), selection_.end(), [&](ObjectId id) {
        const auto at = document_->locate(id);
        return at.found() && (at.is_primitive() || !document_->content().entities[at.entity].primitives.empty());
    });
}

// ---- Changes

void Editor::delete_selection() {
    if (const auto ids = targets("delete"); !ids.empty()) edit("Delete", [&](MapEdit& e) { return e.remove(ids); });
}

std::string Editor::copy() const { return selection_.empty() ? std::string() : write_map(copy_objects(document_->content(), selection_)); }

void Editor::duplicate(Vec3 offset) {
    const auto ids = targets("copy");
    if (ids.empty()) return;
    std::vector<ObjectId> made;
    if (edit("Duplicate", [&](MapEdit& e) {
            auto copies = e.insert(copy_objects(document_->content(), ids), offset);
            if (copies) made = *copies;
            return done(copies);
        })) select(std::move(made));
}

void Editor::paste(const std::string& text, std::optional<Vec3> center) {
    if (text.find('{') == std::string::npos) return report(Severity::info, "The clipboard holds no map objects. Copy some first.");
    auto parsed = parse_map(text, "clipboard");
    if (!parsed) return report(parsed.error());
    Vec3 offset;
    if (center) {
        const MapDocument other(parsed->map);
        std::vector<ObjectId> all;
        for (const Entity& entity : other.content().entities) all.push_back(entity.id);
        const Aabb box = bounds_of(other, all);
        if (!box.empty()) {
            // The middle of the bottom goes to this place.
            offset = *center - Vec3{box.center().x, box.center().y, box.min.z};
            for (int i = 0; i < 3; ++i) offset[i] = std::round(offset[i] / settings.grid_size) * settings.grid_size;
        }
    }
    std::vector<ObjectId> made;
    if (edit("Paste", [&](MapEdit& e) {
            auto copies = e.insert(parsed->map, offset);
            if (copies) made = *copies;
            return done(copies);
        })) select(std::move(made));
}

void Editor::select_alike() {
    if (!targets("find more of").empty()) select(all_alike(*document_, selection_));
}

void Editor::select_in_box(bool touching) {
    if (targets("look around").empty()) return;
    const Aabb box = selection_bounds();
    std::vector<ObjectId> found = inside([&](const Aabb& b) {
        for (int i = 0; i < 3; ++i) {
            if (touching ? b.min[i] > box.max[i] + 0.01 || b.max[i] < box.min[i] - 0.01 : b.min[i] < box.min[i] - 0.01 || b.max[i] > box.max[i] + 0.01) return false;
        }
        return true;
    });
    if (!touching) std::erase_if(found, [&](ObjectId id) { return selected(id); }); // the frame itself is not meant
    if (found.empty()) return report(Severity::info, "There is nothing else inside of it.");
    select(std::move(found));
}

void Editor::hide_covered() {
    std::size_t count = 0;
    const auto solid = [&](const std::string& name) {
        if (is_sky(name)) return true;
        const auto* entry = assets ? assets->shaders.find("textures/" + name) : nullptr;
        return !entry || !(entry->def.opacity < 1 || entry->def.blend() != BlendMode::none || std::any_of(entry->def.stages.begin(), entry->def.stages.end(), [](const ShaderStage& s) { return s.alpha_above >= 0; }) || entry->def.nodraw || entry->def.fog);
    };
    if (!edit("Hide unseen sides", [&](MapEdit& e) -> Status {
            const auto done = hide_covered_sides(*document_, e, selection_, solid);
            if (!done) return done.error();
            count = *done;
            return {};
        }) && !count) return;
    report(Severity::info, count ? std::to_string(count) + " sides that other blocks cover are not drawn any more." : "No side is covered completely by other blocks.");
}

void Editor::import_map(const std::filesystem::path& path) {
    jobs.submit("Read map", [this, path](Job&) {
        auto loaded = std::make_shared<Result<LoadedMap>>(load_map_file(path));
        jobs.post_to_main([this, loaded, path] {
            if (!*loaded) return report(loaded->error());
            std::vector<ObjectId> made;
            if (!edit("Add another map", [&](MapEdit& e) -> Status {
                    auto copies = e.insert((*loaded)->parsed.map, {});
                    if (!copies) return copies.error();
                    made = std::move(*copies);
                    return {};
                })) return;
            report(Severity::info, "Added " + std::to_string(made.size()) + " objects of " + path_to_utf8(path.filename()) + ". They are selected, so you can move them all at once.");
            select(std::move(made));
        });
    });
}

void Editor::nudge(Vec3 offset) {
    if (!selection_.empty()) edit("Move", [&](MapEdit& e) { return e.transform(selection_, Transform::move(offset), settings.texture_lock); });
}

static Vec3 turning_point(const Aabb& box, double grid) {
    Vec3 middle = box.center();
    // On the grid, or brushes would leave it when their sides turn.
    for (int i = 0; i < 3; ++i) middle[i] = std::round(middle[i] / grid) * grid;
    return middle;
}

void Editor::turn(Vec3 axis, double degrees) {
    if (const auto ids = targets("turn"); !ids.empty()) {
        const auto entities = selected_entities();
        const bool one_point = ids.size() == 1 && !has_brushes() && entities.size() == 1;
        Vec3 center = turning_point(selection_bounds(), std::min(settings.grid_size, 8.0));
        if (one_point) {
            const auto at = document_->locate(entities[0]);
            center = entity_transform(document_->content().entities[at.entity]).origin;
        }
        edit("Turn", [&](MapEdit& e) { return e.transform(ids, Transform::rotate(axis, degrees, center), settings.texture_lock); });
    }
}

void Editor::drop_to_ground() {
    const auto ids = targets("drop");
    if (ids.empty()) return;
    struct Unit {
        std::vector<ObjectId> ids;
        Aabb box;
    };
    std::vector<Unit> units;
    std::set<ObjectId> seen;
    const auto add_bounds = [&](ObjectId id, Aabb& box) {
        if (const auto slot = scene_.find(id)) box.add(scene_.objects()[*slot].bounds);
        else if (const auto at = document_->locate(id); at.found() && !at.is_primitive()) {
            for (const PrimitivePtr& p : document_->content().entities[at.entity].primitives) if (const auto part = scene_.find(p->id)) box.add(scene_.objects()[*part].bounds);
        }
    };
    for (const ObjectId id : ids) {
        if (seen.contains(id)) continue;
        Unit unit;
        for (const ObjectId part : with_parts(document_->content(), id)) {
            if (std::find(ids.begin(), ids.end(), part) == ids.end() && part != id) continue;
            seen.insert(part);
            unit.ids.push_back(part);
            add_bounds(part, unit.box);
        }
        if (unit.ids.empty()) unit.ids.push_back(id), add_bounds(id, unit.box);
        if (!unit.box.empty()) units.push_back(std::move(unit));
    }
    std::size_t moved = 0;
    std::vector<std::pair<std::vector<ObjectId>, double>> falls;
    for (const Unit& unit : units) {
        const auto own = [&](const SceneObject& o) { return std::find(unit.ids.begin(), unit.ids.end(), o.id) != unit.ids.end() || std::find(unit.ids.begin(), unit.ids.end(), o.entity) != unit.ids.end(); };
        // The middle and the corners, a little inside. The highest floor below one of them stops it.
        const Vec3 c = unit.box.center(), half = unit.box.size() * 0.45;
        const double start = unit.box.min.z + std::min(unit.box.size().z * 0.5, 16.0);
        double floor = -1e30;
        for (const auto& [x, y] : {std::pair(0, 0), std::pair(1, 1), std::pair(1, -1), std::pair(-1, 1), std::pair(-1, -1)}) {
            for (const Hit& hit : scene_.pick({{c.x + half.x * x, c.y + half.y * y, start}, {0, 0, -1}})) {
                const SceneObject& o = scene_.objects()[hit.object];
                if (own(o) || !o.primitive) continue;
                if (const auto at = document_->locate(o.entity); at.found() && document_->content().entities[at.entity].classname().starts_with("trigger_")) continue;
                floor = std::max(floor, start - hit.distance);
                break;
            }
        }
        if (floor > -1e29 && std::abs(floor - unit.box.min.z) > 0.01) falls.emplace_back(unit.ids, std::round((floor - unit.box.min.z) * 8) / 8), ++moved;
    }
    if (falls.empty()) return report(Severity::info, "There is nothing below it, or it stands on the ground already.");
    edit("Drop to the ground", [&](MapEdit& e) -> Status {
        for (const auto& [parts, by] : falls) if (auto s = e.transform(parts, Transform::move({0, 0, by}), settings.texture_lock); !s) return s;
        return {};
    });
}

void Editor::flip(int axis) {
    if (const auto ids = targets("mirror"); !ids.empty()) {
        Vec3 factor{1, 1, 1};
        factor[axis] = -1;
        edit("Mirror", [&](MapEdit& e) { return e.transform(ids, Transform::scale(factor, selection_bounds().center()), settings.texture_lock); });
    }
}

void Editor::hollow() {
    const auto ids = targets("make hollow");
    if (ids.empty()) return;
    std::vector<ObjectId> made;
    if (edit("Make hollow", [&](MapEdit& e) {
            auto result = hollow_out(*document_, e, ids, settings.wall);
            if (result) made = *result;
            return done(result);
        })) select(std::move(made));
}

void Editor::carve() {
    const auto ids = targets("cut out of its surroundings");
    if (ids.empty()) return;
    std::vector<Brush> holes;
    const auto mine = primitives_of(document_->content(), *document_, ids);
    for (const ObjectId id : mine) {
        const auto at = document_->locate(id);
        if (const Brush* brush = document_->content().entities[at.entity].primitives[at.primitive]->brush()) holes.push_back(*brush);
    }
    std::vector<ObjectId> others = touching(selection_bounds());
    const std::unordered_set<ObjectId> own(mine.begin(), mine.end());
    std::erase_if(others, [&](ObjectId id) { return own.contains(id); });
    edit("Cut out", [&](MapEdit& e) -> Status {
        const auto count = spline::carve(*document_, e, holes, others);
        if (!count) return count.error();
        if (*count == 0) return Error{ErrorCode::invalid_argument, "nothing overlaps the selected brushes.", "", "Move them into the brush that should get the hole."};
        return {};
    });
}

void Editor::join() {
    const auto ids = targets("join");
    if (ids.empty()) return;
    ObjectId made = 0;
    if (edit("Join", [&](MapEdit& e) -> Status {
            const auto one = spline::join(*document_, e, ids);
            if (!one) return one.error();
            made = *one;
            return {};
        })) select({made});
}

void Editor::make_entity(std::string_view classname) {
    const auto ids = targets("turn into an entity");
    if (ids.empty()) return;
    ObjectId made = 0;
    const auto primitives = primitives_of(document_->content(), *document_, ids);
    if (edit(classname == "worldspawn" ? "Move to world" : "Make entity", [&](MapEdit& e) -> Status {
            const auto one = spline::make_entity(*document_, e, ids, classname);
            if (!one) return one.error();
            made = *one;
            return {};
        })) select(classname == "worldspawn" ? primitives : std::vector<ObjectId>{made});
}

void Editor::group() {
    const auto ids = targets("group");
    if (ids.empty()) return;
    std::vector<ObjectId> made;
    if (edit("Group", [&](MapEdit& e) {
            auto parts = make_group(*document_, e, ids);
            if (parts) made = *parts;
            return done(parts);
        })) {
        select(std::move(made));
        report(Severity::info, "Made a group. One click selects all of it, and a second click one part. Its name is in the Outliner under Groups.");
    }
}

void Editor::ungroup() {
    const std::vector<ObjectId> entities = selected_entities();
    std::vector<std::string> names;
    std::vector<ObjectId> plain; // made by another editor or an earlier version
    for (const ObjectId id : entities) {
        const Entity& e = document_->content().entities[document_->locate(id).entity];
        if (const std::string* name = e.find("_group"); name && !name->empty()) {
            if (std::find(names.begin(), names.end(), *name) == names.end()) names.push_back(*name);
        } else if (e.classname() == "func_group" && !e.find("_prefab") && !is_terrain(e)) plain.push_back(id);
    }
    if (names.empty() && plain.empty()) return report(Severity::info, "Select a group first. What is selected now is in none.");
    std::vector<ObjectId> freed;
    if (edit("Ungroup", [&](MapEdit& e) -> Status {
            for (const std::string& name : names) {
                const auto parts = remove_group(*document_, e, name);
                if (!parts) return parts.error();
                freed.insert(freed.end(), parts->begin(), parts->end());
            }
            if (plain.empty()) return {};
            const auto brushes = primitives_of(document_->content(), *document_, plain);
            const auto world = spline::make_entity(*document_, e, plain, "worldspawn");
            freed.insert(freed.end(), brushes.begin(), brushes.end());
            return world ? Status() : Status(world.error());
        })) select(std::move(freed));
}

void Editor::ungroup(const std::string& name) {
    std::vector<ObjectId> freed;
    if (edit("Ungroup", [&](MapEdit& e) {
            auto parts = remove_group(*document_, e, name);
            if (parts) freed = *parts;
            return done(parts);
        })) select(std::move(freed));
}

void Editor::set_detail(bool detail) {
    if (const auto ids = targets("change"); !ids.empty()) edit(detail ? "Make detail" : "Make structural", [&](MapEdit& e) { return spline::set_detail(e, ids, detail); });
}

void Editor::connect_selection() {
    const auto entities = selected_entities();
    if (entities.size() < 2) return report(Severity::info, "Select two entities first: the one that starts it, then Ctrl+click the one that reacts.");
    edit("Connect", [&](MapEdit& e) -> Status {
        for (std::size_t i = 0; i + 1 < entities.size(); ++i) {
            if (auto s = connect(*document_, e, entities[i], entities.back()); !s) return s;
        }
        return {};
    });
}

void Editor::ready_room() {
    std::vector<ObjectId> made;
    if (edit("Add ready room", [&](MapEdit& e) {
            auto room = add_ready_room(*document_, e, *catalogue, {settings.texture, settings.floor_texture, settings.ceiling_texture});
            if (room) made = *room;
            return done(room);
        })) select(std::move(made));
}

Extent Editor::extent() const {
    return [this](ObjectId id) {
        const auto slot = scene_.find(id);
        return slot && scene_.model(scene_.objects()[*slot].model) ? scene_.objects()[*slot].bounds : Aabb{};
    };
}

bool Editor::edit_both(const std::string& what, const std::function<Status(MapEdit&, Graph&)>& change) {
    Graph graph = script.graph();
    const std::string label = std::string(objective_step) + what + " (" + std::to_string(++objectives_) + ")";
    if (!edit(label.c_str(), [&](MapEdit& e) { return change(e, graph); })) return false;
    return script.edit(label.c_str(), [&](Graph& g) { g = std::move(graph); return Status{}; });
}

bool Editor::edit_vehicle(const std::string& what, const std::function<Status(const VehicleWork&)>& change) {
    return edit_both(what, [&](MapEdit& e, Graph& g) { return change({*document_, e, g, *catalogue, road_floor()}); });
}

bool Editor::can_drive_on(const SceneObject& object) const {
    if (!object.primitive) return false;
    const auto at = document_->locate(object.id);
    if (!at.found()) return false;
    const std::string name = ascii_lower(document_->content().entities[at.entity].classname());
    if (document_->content().entities[at.entity].find("_vehicle_of")) return false; // a roadblock on the way
    if (at.entity != 0 && name != "func_group" && !name.starts_with("func_")) return false; // triggers, and other vehicles
    const Brush* brush = object.primitive->brush();
    if (!brush) return true;
    // Clip, hints and the like. Caulk is as solid as any wall.
    const auto tool = [&](const Face& f) { const std::string shader = ascii_lower(document_->content().shaders.name(f.shader)); return shader.starts_with("common/") && shader != "common/caulk"; };
    return !std::all_of(brush->faces.begin(), brush->faces.end(), tool);
}

Floor Editor::road_floor() const {
    return [this](double x, double y, double z) -> std::optional<double> {
        for (const Hit& hit : scene_.pick({{x, y, z}, {0, 0, -1}})) {
            if (can_drive_on(scene_.objects()[hit.object])) return z - hit.distance;
        }
        return std::nullopt;
    };
}

bool Editor::add_objective(TemplateOptions options) {
    options.extent = extent();
    if (!options.floor) options.floor = road_floor();
    if (options.name.empty() && options.id != "match") {
        report(Severity::error, "Give the objective a name first, such as \"Old Wall\".");
        return false;
    }
    Graph graph = script.graph();
    TemplateResult made;
    const std::string label = std::string(objective_step) + (options.id == "match" ? "Rules of the match" : options.name) + " (" + std::to_string(++objectives_) + ")";
    if (!edit(label.c_str(), [&](MapEdit& e) -> Status {
            auto result = add_template(options, *document_, e, *catalogue, graph);
            if (!result) return result.error();
            made = std::move(*result);
            return {};
        })) {
        // Without a change in the map there can still be one in the script.
        if (made.next.empty()) return false;
    }
    if (!script.edit(label.c_str(), [&](Graph& g) { g = std::move(graph); return Status{}; })) return false;
    if (!made.objects.empty()) select(made.objects);
    report(Severity::info, made.next);
    return true;
}

void Editor::snap_to_grid() {
    const auto ids = targets("put on the grid");
    if (ids.empty()) return;
    const double grid = settings.grid_size;
    edit("Put on grid", [&](MapEdit& e) -> Status {
        const auto snap = [&](Vec3 p) {
            for (int i = 0; i < 3; ++i) p[i] = std::round(p[i] / grid) * grid;
            return p;
        };
        for (const ObjectId id : selected_entities()) {
            const auto at = document_->locate(id);
            const std::string* text = at.entity == 0 ? nullptr : document_->content().entities[at.entity].find("origin");
            Vec3 origin;
            if (!text || !parse_vector(*text, origin)) continue;
            if (auto s = e.transform(std::span(&id, 1), Transform::move(snap(origin) - origin), settings.texture_lock); !s) return s;
        }
        return e.change(ids, [&](Primitive& p) -> Status {
            if (auto* patch = std::get_if<Patch>(&p.data)) {
                for (PatchPoint& point : patch->points) point.position = snap(point.position);
            }
            auto* brush = std::get_if<Brush>(&p.data);
            if (!brush) return {};
            std::vector<Vec3> corners = corners_of(build_shape(*brush));
            for (Vec3& c : corners) c = snap(c);
            auto fresh = make_hull(corners, brush->faces.empty() ? 0 : brush->faces[0].shader, brush->format);
            if (!fresh) return Error{ErrorCode::invalid_argument, "a brush is too small for this grid.", "", "Choose a smaller grid."};
            // Each new side takes the texture of the old side that looks the same way.
            for (Face& face : fresh->faces) {
                const Face* best = nullptr;
                double most = -2;
                for (const Face& old : brush->faces) {
                    const double same = dot(old.plane().normal, face.plane().normal);
                    if (same > most) most = same, best = &old;
                }
                if (!best) continue;
                face.shader = best->shader;
                face.tex = best->tex;
                face.flags = best->flags;
                face.has_flags = best->has_flags;
            }
            brush->faces = std::move(fresh->faces);
            return {};
        });
    });
}

void Editor::set_key(const std::string& key, const std::string& value) {
    const std::vector<ObjectId> entities = selected_entities();
    const ObjectId world = document_->content().entities[0].id;
    edit("Change value", [&](MapEdit& e) -> Status {
        for (const ObjectId id : entities.empty() ? std::vector<ObjectId>{world} : entities) {
            const auto at = document_->locate(id);
            const std::string* old = document_->content().entities[at.entity].find(key);
            if (value.empty() ? !old : old && *old == value) continue;
            if (auto s = value.empty() ? e.remove_key(id, key) : e.set_key(id, key, value); !s) return s;
        }
        return {};
    });
}

void Editor::set_flag(int bit, bool on) {
    std::vector<ObjectId> entities = selected_entities();
    if (entities.empty()) entities.push_back(document_->content().entities[0].id);
    edit("Change value", [&](MapEdit& e) -> Status {
        for (const ObjectId id : entities) {
            const std::string* old = document_->content().entities[document_->locate(id).entity].find("spawnflags");
            const auto before = static_cast<std::uint32_t>(std::clamp(old ? std::strtod(old->c_str(), nullptr) : 0.0, 0.0, 4294967295.0));
            const std::uint32_t after = on ? before | 1u << bit : before & ~(1u << bit); // the others of each stay
            if (after == before) continue;
            if (auto s = after ? e.set_key(id, "spawnflags", std::to_string(after)) : e.remove_key(id, "spawnflags"); !s) return s;
        }
        return {};
    });
}

// ---- Textures

bool Editor::is_sky(const std::string& name) const {
    const auto* entry = assets ? assets->shaders.find("textures/" + name) : nullptr;
    return entry ? entry->def.sky : ascii_lower(name).starts_with("skies/");
}

bool Editor::can_be_seen(const std::string& name) const {
    if (name.empty() || is_sky(name) || ascii_lower(name).starts_with("common/")) return false;
    const auto* entry = assets ? assets->shaders.find("textures/" + name) : nullptr;
    return !entry || !(entry->def.nodraw || entry->def.fog);
}

std::string Editor::solid_texture() const {
    for (const std::string& name : {settings.texture, settings.solid_texture}) {
        if (can_be_seen(name)) return name;
    }
    return Settings().solid_texture;
}

void Editor::use_texture(const std::string& name) {
    settings.texture = name;
    if (can_be_seen(name)) settings.solid_texture = name;
    save_settings_soon();
}

std::vector<FaceRef> Editor::chosen_faces() const {
    if (!faces_.empty()) return faces_;
    std::vector<FaceRef> out;
    for (const ObjectId id : primitives_of(document_->content(), *document_, selection_)) {
        const auto at = document_->locate(id);
        const Brush* brush = document_->content().entities[at.entity].primitives[at.primitive]->brush();
        for (std::size_t i = 0; brush && i < brush->faces.size(); ++i) out.push_back({id, static_cast<int>(i)});
    }
    return out;
}

Status Editor::change_faces(MapEdit& step, const FaceChange& change, const PatchChange& patch_change) const {
    std::map<ObjectId, std::vector<int>> sides;
    for (const FaceRef& f : chosen_faces()) sides[f.brush].push_back(f.side);
    std::vector<ObjectId> ids;
    for (const auto& [id, list] : sides) ids.push_back(id);
    if (patch_change && faces_.empty()) {
        for (const ObjectId id : primitives_of(document_->content(), *document_, selection_)) {
            const auto at = document_->locate(id);
            if (document_->content().entities[at.entity].primitives[at.primitive]->patch()) ids.push_back(id);
        }
    }
    if (ids.empty()) return Error{ErrorCode::invalid_argument, "no surface is selected.", "", "Shift+click a side of a brush, or select whole brushes."};
    const auto size_of = [&](ShaderId shader) { return texture_size ? texture_size(document_->content().shaders.name(shader)) : TextureSize{}; };
    return step.change(ids, [&](Primitive& p) -> Status {
        if (auto* patch = std::get_if<Patch>(&p.data)) {
            patch_change(*patch, size_of(patch->shader));
            return {};
        }
        auto* brush = std::get_if<Brush>(&p.data);
        if (!brush) return {};
        const BrushShape shape = build_shape(*brush);
        for (const int side : sides[p.id]) {
            const auto i = static_cast<std::size_t>(side);
            if (i < shape.sides.size() && shape.sides[i].size() >= 3) change(brush->faces[i], brush->format, shape.sides[i], size_of(brush->faces[i].shader));
        }
        return {};
    });
}

void Editor::edit_faces(const char* label, const FaceChange& change, const PatchChange& patch) {
    edit(label, [&](MapEdit& step) { return change_faces(step, change, patch); });
}

void Editor::apply_texture(const std::string& name) {
    use_texture(name);
    if (faces_.empty() && selection_.empty()) return;
    edit("Set texture", [&](MapEdit& step) -> Status {
        if (faces_.empty()) return step.set_shader(selection_, name);
        for (const FaceRef& f : faces_) {
            if (auto s = step.set_face_shader(f.brush, static_cast<std::size_t>(f.side), name); !s) return s;
        }
        return {};
    });
}

// ---- Hiding and locking

void Editor::hide_selection() {
    if (targets("hide").empty()) return;
    hidden_.objects.insert(selection_.begin(), selection_.end());
    select({});
    show_changes();
}

void Editor::hide_others() {
    if (targets("keep in view").empty()) return;
    std::unordered_set<ObjectId> kept;
    for (const ObjectId id : selection_) kept.insert(whole(id));
    const auto& entities = document_->content().entities;
    for (std::size_t i = 0; i < entities.size(); ++i) {
        if (i > 0) {
            if (!kept.contains(entities[i].id)) hidden_.objects.insert(entities[i].id);
            continue;
        }
        for (const PrimitivePtr& p : entities[i].primitives) {
            if (!kept.contains(p->id)) hidden_.objects.insert(p->id);
        }
    }
    show_changes();
}

void Editor::set_kind_hidden(ThingKind kind, bool hide) {
    hidden_kinds_ = hide ? hidden_kinds_ | (1u << static_cast<int>(kind)) : hidden_kinds_ & ~(1u << static_cast<int>(kind));
    const MapContent& map = document_->content();
    const auto set = [&](ObjectId id) {
        if (hide) hidden_.objects.insert(id);
        else hidden_.objects.erase(id);
    };
    for (const Entity& e : map.entities) {
        if (e.primitives.empty()) {
            if (&e != &map.entities.front() && kind_of(map, e, nullptr) == kind) set(e.id);
        } else for (const PrimitivePtr& p : e.primitives) if (kind_of(map, e, p.get()) == kind) set(p->id);
    }
    std::vector<ObjectId> left = selection_;
    if (hide && std::erase_if(left, [&](ObjectId id) { return hidden_.objects.contains(id); })) select(std::move(left));
    show_changes();
}

void Editor::show_all() {
    hidden_kinds_ = 0;
    hidden_ = {};
    show_changes();
}

void Editor::set_layer_hidden(int layer, bool hide) {
    if (layer < 0) return;
    if (hidden_.layers.size() <= static_cast<std::size_t>(layer)) hidden_.layers.resize(static_cast<std::size_t>(layer) + 1);
    hidden_.layers[static_cast<std::size_t>(layer)] = hide;
    show_changes();
}

void Editor::set_object_hidden(ObjectId id, bool hide) {
    if (hide) hidden_.objects.insert(id);
    else hidden_.objects.erase(id);
    show_changes();
}

void Editor::set_layer_locked(int layer, bool lock) {
    if (lock) locked_layers_.insert(layer);
    else locked_layers_.erase(layer);
    select({});
}

void Editor::set_object_locked(ObjectId id, bool lock) {
    if (lock) locked_.insert(id);
    else locked_.erase(id);
    std::vector<ObjectId> kept = selection_;
    std::erase_if(kept, [&](ObjectId s) { return locked_.contains(s) || locked_.contains(whole(s)); });
    select(std::move(kept));
}

// ---- Problems

void Editor::fix(const Problem& problem) {
    edit("Fix problem", [&](MapEdit& e) { return apply_fix(e, problem.object, problem.fix, solid_texture(), extent()); });
    if (problem.fix == Fix::free_ground && document_->locate(problem.object).found()) {
        select({problem.object});
        report(Severity::info, "The ground is ground again, and a new block stands in the middle of it. Move it to where you want it, together with the area around it.");
    }
}

void Editor::fix_all() {
    const std::vector<Problem> all = problems_;
    std::size_t fixed = 0;
    edit("Fix problems", [&](MapEdit& e) -> Status {
        for (const Problem& p : all) {
            if (p.fix == Fix::none || !document_->locate(p.object).found()) continue;
            if (auto s = apply_fix(e, p.object, p.fix, solid_texture(), extent()); !s) return s;
            ++fixed;
        }
        return {};
    });
    report(Severity::info, "Fixed " + std::to_string(fixed) + (fixed == 1 ? " problem." : " problems.") + " Undo takes it back.");
}

// ---- Copies for after a crash

fs::path Editor::autosave_file() const { return data_folder / "autosave" / (std::to_string(process_id()) + ".map"); }

double Editor::seconds_to_autosave() const {
    if (data_folder.empty() || settings.autosave_minutes <= 0 || autosave_job_ || !modified() || ((script.text.state() == ScriptText::State::in_step || script.text.buffer.version() == autosaved_text_) && document_->history().state() == autosaved_state_ && script.document().history().state() == autosaved_script_ && bots.document().history().state() == autosaved_bots_)) return -1;
    const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - changed_at_).count();
    return std::max(settings.autosave_minutes * 60 - waited, 0.0);
}

namespace {
// The map itself goes last, because it is what the next start looks for.
void remove_copy(fs::path file) {
    std::error_code ec;
    fs::remove(typed_file_of(file), ec);
    fs::remove(graph_file_of(script_file_of(file)), ec);
    fs::remove(script_file_of(file), ec);
    const BotPaths bots = bot_files_of(file);
    for (const fs::path& f : {bots.way, bots.goals, bots.script, bots.plan}) fs::remove(f, ec);
    fs::remove(file, ec);
    fs::remove(file.replace_extension(".json"), ec);
}
} // namespace

void Editor::script_changed() { changed_at_ = std::chrono::steady_clock::now(); }

void Editor::autosave() {
    if (data_folder.empty() || autosave_job_) return;
    autosaved_state_ = document_->history().state();
    autosaved_script_ = script.document().history().state();
    autosaved_bots_ = bots.document().history().state();
    autosaved_text_ = script.text.buffer.version();
    // Text that is not in the nodes yet lies beside them.
    std::optional<std::string> typed;
    if (script.text.state() != ScriptText::State::in_step) typed = script.text.buffer.text();
    autosave_written_ = true;
    autosave_job_ = jobs.submit("Keep a copy", [this, map = document_->content(), file = autosave_file(), original = path_, graph = script.graph(), scripts = script.catalogue, kind = game(), bot_data = bots.data(), bot_script = bots.opened().script, typed, &system = jobs](Job&) {
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        // The note goes first, so that a copy always says where it belongs.
        const nlohmann::json note{{"original", path_to_utf8(original)}};
        fs::path note_file = file;
        note_file.replace_extension(".json");
        Status status = save_file(note_file, note.dump(), {.backups = 0});
        if (status && !(graph.nodes.empty() && graph.blocks.empty() && graph.tail.empty())) {
            if (const auto s = save_script(script_file_of(file), graph, compile_graph(graph, *scripts, kind), {.backups = 0}); !s) status = s.error();
        }
        if (typed) {
            if (status) status = save_file(typed_file_of(file), *typed, {.backups = 0});
        } else fs::remove(typed_file_of(file), ec);
        if (status && !bot_data.empty()) {
            OpenedBots from;
            from.script = bot_script;
            if (const auto s = save_bots(file, bot_data, from, {.replace = true, .backups = 0}); !s) status = s.error();
        }
        if (status) status = save_file(file, write_map(map), {.backups = 0});
        system.post_to_main([this, status] {
            autosave_job_.reset();
            if (!status) {
                report(status.error());
            } else {
                for (const fs::path& old : replaced_copies_) remove_copy(old);
                replaced_copies_.clear();
            }
            if (!modified()) remove_autosave();
        });
    });
}

void Editor::remove_autosave() {
    if (!autosave_written_ || autosave_job_) return;
    autosave_written_ = false;
    remove_copy(autosave_file());
}

void Editor::open_recovered(const Recovered& item) {
    const Recovered copy = item;
    std::erase_if(recovered, [&](const Recovered& r) { return r.file == copy.file; });
    open_file(copy.file, copy);
}

void Editor::forget_recovered() {
    for (const Recovered& item : recovered) remove_copy(item.file);
    recovered.clear();
}

} // namespace spline
