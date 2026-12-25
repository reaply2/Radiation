#include "map/scene.h"

#include "core/platform.h"
#include "core/profile.h"
#include "map/brush_geometry.h"
#include "map/mesh.h"
#include "map/tokenizer.h"
#include "map/vehicle.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <charconv>
#include <numbers>

namespace spline {
namespace {

bool parse_number(std::string_view text, double& out) {
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc() && end == text.data() + text.size() && std::isfinite(out);
}

double number_key(const Entity& entity, const char* key, double otherwise) {
    const std::string* text = entity.find(key);
    double value = otherwise;
    return text && parse_number(*text, value) ? value : otherwise;
}

} // namespace

// ModelGetTransform in q3map2/model.cpp: scale, then roll, pitch and yaw.
Transform entity_transform(const Entity& entity) {
    Transform out;
    if (const std::string* origin = entity.find("origin")) parse_vector(*origin, out.origin);
    Vec3 scale{1, 1, 1}, angles; // pitch, yaw, roll
    const std::string* text = entity.find("modelscale_vec");
    if (!text || !parse_vector(*text, scale)) {
        const double all = number_key(entity, "modelscale", 1);
        scale = {all, all, all};
    }
    text = entity.find("angles");
    if (!text || !parse_vector(*text, angles)) angles.y = number_key(entity, "angle", 0);
    const auto turn = [](double degrees) { return degrees * std::numbers::pi / 180; };
    const double sp = std::sin(turn(angles.x)), cp = std::cos(turn(angles.x)), sy = std::sin(turn(angles.y)), cy = std::cos(turn(angles.y)), sr = std::sin(turn(angles.z)), cr = std::cos(turn(angles.z));
    out.rows = {{{cy * cp * scale.x, (cy * sp * sr - sy * cr) * scale.y, (cy * sp * cr + sy * sr) * scale.z},
                 {sy * cp * scale.x, (sy * sp * sr + cy * cr) * scale.y, (sy * sp * cr - cy * sr) * scale.z},
                 {-sp * scale.x, cp * sr * scale.y, cp * cr * scale.z}}};
    return out;
}

namespace {

// For classes that the catalogue does not describe.
std::array<float, 3> entity_color(std::string_view name) {
    const auto starts = [&](const char* prefix) { return name.starts_with(prefix); };
    if (starts("light")) return {1.0f, 0.85f, 0.35f};
    if (starts("info_player") || starts("team_CTF")) return {0.35f, 0.85f, 0.45f};
    if (starts("target_") || starts("path_") || starts("info_")) return {0.55f, 0.6f, 1.0f};
    if (starts("trigger_") || starts("func_") || starts("script_")) return {0.95f, 0.55f, 0.3f};
    if (starts("misc_") || starts("props_")) return {0.4f, 0.75f, 0.9f};
    if (starts("weapon_") || starts("item_") || starts("ammo_")) return {0.95f, 0.45f, 0.6f};
    return {0.8f, 0.8f, 0.85f};
}

bool same_keys(const std::vector<KeyValue>& a, const std::vector<KeyValue>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const KeyValue& x, const KeyValue& y) { return x.key == y.key && x.value == y.value; });
}

// Tools of the mapper such as clip and origin.
bool never_seen(const MapContent& map, const Primitive& p) {
    const Brush* brush = p.brush();
    return brush && std::all_of(brush->faces.begin(), brush->faces.end(), [&](const Face& f) {
        const std::string& name = map.shaders.name(f.shader);
        return name.size() > 7 && iequals(std::string_view(name).substr(0, 7), "common/");
    });
}

double hit_triangle(const Ray& ray, Vec3 a, Vec3 b, Vec3 c) {
    const Vec3 ab = b - a, ac = c - a, p = cross(ray.direction, ac);
    const double det = dot(ab, p);
    if (std::abs(det) < 1e-12) return -1;
    const Vec3 s = ray.origin - a, q = cross(s, ab);
    const double u = dot(s, p) / det, v = dot(ray.direction, q) / det;
    if (u < 0 || v < 0 || u + v > 1) return -1;
    return dot(ac, q) / det;
}

} // namespace

bool parse_vector(std::string_view text, Vec3& out) {
    Tokenizer tokens(text);
    Token token;
    Vec3 value;
    for (int i = 0; i < 3; ++i) {
        if (tokens.next(token) != Tokenizer::Status::token || !parse_number(token.text, value[i])) return false;
    }
    if (tokens.next(token) != Tokenizer::Status::end) return false;
    out = value;
    return true;
}

void Scene::clear() {
    objects_.clear();
    free_.clear();
    seen_.clear();
    last_.clear();
    slots_.clear();
    entity_keys_.clear();
    boxes_.clear();
    bvh_.build({});
}

const Scene::Changes& Scene::sync(const MapContent& map, const Hidden* hidden) {
    SPLINE_ZONE("Scene::sync");
    changes_.updated.clear();
    changes_.removed.clear();
    ++stamp_;
    bool structure = false;
    const bool filter = hidden && hidden->any();
    const auto slot_for = [&](ObjectId id, bool& fresh) {
        const auto [it, inserted] = slots_.try_emplace(id, 0);
        fresh = inserted;
        if (inserted) {
            if (free_.empty()) {
                it->second = static_cast<std::uint32_t>(objects_.size());
                objects_.emplace_back();
                seen_.push_back(0);
            } else {
                it->second = free_.back();
                free_.pop_back();
            }
            structure = true;
        }
        seen_[it->second] = stamp_;
        return it->second;
    };
    last_.resize(map.entities.size());
    for (std::size_t e = 0; e < map.entities.size(); ++e) {
        const Entity& entity = map.entities[e];
        // Most primitives are where they were in the last call. Comparing
        // addresses finds them without touching their memory, and an address
        // cannot be used again while the scene holds the object.
        LastEntity& last = last_[e];
        if (last.id != entity.id) last = {entity.id, {}, {}};
        const bool entity_hidden = filter && e != 0 && (hidden->objects.contains(entity.id) || (entity.primitives.empty() && hidden->layer(entity.layer)));
        // A script_mover with "model2" is seen as that model, and its brushes are only what stops
        // players (SP_script_mover in g_script.c). The game turns both, but the map has the
        // brushes unturned, so showing them would only confuse.
        const std::string* seen_as = e == 0 || entity.primitives.empty() ? nullptr : entity.find("model2");
        const std::optional<Vec3> turning = seen_as && !seen_as->empty() ? origin_of_brushes(map, entity) : std::nullopt;
        // The large area around a vehicle would hide it and catch every click. It moves with the vehicle.
        const bool area = e != 0 && entity.find("_vehicle_area");
        last.primitives.resize(entity.primitives.size());
        last.slots.resize(entity.primitives.size());
        for (std::size_t i = 0; i < entity.primitives.size(); ++i) {
            const PrimitivePtr& p = entity.primitives[i];
            if (((turning || area) && never_seen(map, *p)) || (filter && (entity_hidden || hidden->layer(p->layer) || hidden->objects.contains(p->id)))) {
                last.primitives[i] = nullptr;
                continue;
            }
            if (last.primitives[i] == p.get()) {
                seen_[last.slots[i]] = stamp_;
                continue;
            }
            bool fresh = false;
            const std::uint32_t slot = slot_for(p->id, fresh);
            last.primitives[i] = p.get();
            last.slots[i] = slot;
            SceneObject& object = objects_[slot];
            if (!fresh && object.primitive == p && object.entity == entity.id) continue;
            const bool moved = object.primitive != p;
            object.id = p->id;
            object.entity = entity.id;
            object.primitive = p;
            if (moved || fresh) update_bounds(object);
            changes_.updated.push_back(slot);
        }
        if (e == 0 || (!entity.primitives.empty() && !turning) || (entity.primitives.empty() && area) || entity_hidden) continue;
        bool fresh = false;
        const std::uint32_t slot = slot_for(entity.id, fresh);
        auto& known = entity_keys_[entity.id];
        if (!fresh && same_keys(known, entity.keys) && (!turning || objects_[slot].transform.origin == *turning)) continue;
        known = entity.keys;
        SceneObject& object = objects_[slot];
        object.id = object.entity = entity.id;
        object.transform = entity_transform(entity);
        if (turning) object.transform.origin = *turning;
        const Look look = looks_ ? looks_(entity.classname()) : Look{};
        object.color = look.color.value_or(entity_color(entity.classname()));
        object.light = 0;
        if (entity.classname() == "light") {
            // CreateEntityLights in q3map2/light.cpp
            object.light = number_key(entity, "_light", number_key(entity, "light", 300));
            object.light_fade = number_key(entity, "fade", 1);
            if (object.light_fade == 0) object.light_fade = 1;
            object.light_squared = (static_cast<int>(std::clamp(number_key(entity, "spawnflags", 0), 0.0, 1e9)) & 1) != 0;
            // Without a colour of its own a light is white, whatever its box looks like.
            object.color = {1, 1, 1};
            Vec3 color;
            if (const std::string* text = entity.find("_color"); text && parse_vector(*text, color)) {
                const double most = std::max({color.x, color.y, color.z});
                if (most <= 0) object.color = {0, 0, 0};
                else object.color = {static_cast<float>(std::max(0.0, color.x / most)), static_cast<float>(std::max(0.0, color.y / most)), static_cast<float>(std::max(0.0, color.z / most))};
            }
        }
        const std::string* model = turning ? seen_as : entity.find("model");
        object.model = model && !model->starts_with('*') ? normalize_asset_name(*model) : normalize_asset_name(look.model);
        object.box = look.box;
        if (turning) {
            object.box = {};
            for (const PrimitivePtr& p : entity.primitives) {
                const Aabb b = bounds_of(*p);
                if (!b.empty()) object.box.add(b.min - *turning), object.box.add(b.max - *turning);
            }
        }
        update_bounds(object);
        changes_.updated.push_back(slot);
    }
    for (std::uint32_t i = 0; i < objects_.size(); ++i) {
        if (seen_[i] == stamp_ || objects_[i].id == 0) continue; // in this order, to leave most objects untouched
        slots_.erase(objects_[i].id);
        entity_keys_.erase(objects_[i].id);
        objects_[i] = {};
        free_.push_back(i);
        changes_.removed.push_back(i);
        structure = true;
    }
    if (changes_.any()) rebuild_tree(structure);
    return changes_;
}

void Scene::rebuild_tree(bool structure) {
    // A whole new tree costs much more than a few things beside the old one.
    constexpr std::size_t most_loose = 256;
    boxes_.resize(objects_.size());
    for (const std::uint32_t i : changes_.updated) boxes_[i] = objects_[i].bounds;
    for (const std::uint32_t i : changes_.removed) boxes_[i] = {};
    const bool few = changes_.updated.size() + bvh_.loose() <= most_loose;
    if ((structure && !few) || ++refits_ > 500) {
        bvh_.build(boxes_);
        refits_ = 0;
        return;
    }
    if (structure) {
        for (const std::uint32_t i : changes_.updated) bvh_.add(i);
    }
    bvh_.refit(boxes_);
}

void Scene::update_bounds(SceneObject& object) const {
    if (object.primitive) {
        object.bounds = bounds_of(*object.primitive);
        return;
    }
    object.bounds = {};
    if (const Model* found = model(object.model); found && !found->bounds.empty()) {
        for (int corner = 0; corner < 8; ++corner) {
            const Aabb& b = found->bounds;
            object.bounds.add(object.transform.apply({corner & 1 ? b.max.x : b.min.x, corner & 2 ? b.max.y : b.min.y, corner & 4 ? b.max.z : b.min.z}));
        }
        return;
    }
    const Aabb box = object.box.empty() ? Aabb{{-8, -8, -8}, {8, 8, 8}} : object.box;
    object.bounds.add(object.transform.origin + box.min);
    object.bounds.add(object.transform.origin + box.max);
}

std::optional<std::uint32_t> Scene::find(ObjectId id) const {
    const auto it = slots_.find(id);
    return it == slots_.end() ? std::nullopt : std::optional(it->second);
}

const Model* Scene::model(const std::string& name) const {
    if (name.empty()) return nullptr;
    const auto it = models_.find(name);
    return it == models_.end() ? nullptr : it->second.get();
}

const Scene::Changes& Scene::set_model(const std::string& name, std::shared_ptr<const Model> loaded) {
    models_[name] = std::move(loaded);
    changes_.updated.clear();
    changes_.removed.clear();
    for (std::uint32_t i = 0; i < objects_.size(); ++i) {
        if (objects_[i].id == 0 || objects_[i].model != name) continue;
        update_bounds(objects_[i]);
        changes_.updated.push_back(i);
    }
    if (changes_.any()) rebuild_tree(false);
    return changes_;
}

std::optional<Hit> Scene::test(std::uint32_t index, const Ray& ray) const {
    const SceneObject& object = objects_[index];
    if (object.primitive && object.primitive->brush()) {
        // Clip the ray with every side. What is left lies inside the brush.
        const Brush& brush = *object.primitive->brush();
        double enter = 0, leave = Aabb::inf;
        int side = -1;
        for (std::size_t i = 0; i < brush.faces.size(); ++i) {
            const Plane plane = brush.faces[i].plane();
            const double speed = dot(plane.normal, ray.direction), distance = plane.distance_to(ray.origin);
            if (std::abs(speed) < 1e-12) {
                if (distance > 0) return std::nullopt;
            } else if (speed < 0) {
                if (-distance / speed > enter) {
                    enter = -distance / speed;
                    side = static_cast<int>(i);
                }
            } else {
                leave = std::min(leave, -distance / speed);
            }
        }
        // From inside a brush its sides face away, so it is not in the way.
        if (enter > leave || side < 0) return std::nullopt;
        return Hit{index, enter, side};
    }
    double nearest = -1;
    const auto triangle = [&](Vec3 a, Vec3 b, Vec3 c) {
        const double d = hit_triangle(ray, a, b, c);
        if (d > 0 && (nearest < 0 || d < nearest)) nearest = d;
    };
    if (object.primitive) {
        Mesh mesh;
        build_mesh(*object.primitive, mesh);
        const auto at = [&](std::size_t i) {
            const float* p = mesh.vertices[mesh.indices[i]].position;
            return Vec3{p[0], p[1], p[2]};
        };
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) triangle(at(i), at(i + 1), at(i + 2));
    } else if (const Model* found = model(object.model); found && !found->surfaces.empty()) {
        for (const Model::Surface& surface : found->surfaces) {
            const auto at = [&](std::size_t i) {
                const auto& p = surface.vertices[surface.indices[i]].position;
                return object.transform.apply({p[0], p[1], p[2]});
            };
            for (std::size_t i = 0; i + 2 < surface.indices.size(); i += 3) triangle(at(i), at(i + 1), at(i + 2));
        }
    } else {
        nearest = hit_box(ray, object.bounds);
    }
    if (nearest <= 0) return std::nullopt;
    return Hit{index, nearest, -1};
}

std::vector<Hit> Scene::pick(const Ray& ray) const {
    std::vector<Hit> hits;
    bvh_.cast(ray, [&](std::uint32_t index, double) {
        if (hit_box(ray, objects_[index].bounds) < 0) return -1.0;
        if (const auto hit = test(index, ray)) hits.push_back(*hit);
        return -1.0; // keep looking, the caller wants all of them
    });
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.distance != b.distance ? a.distance < b.distance : a.object < b.object; });
    return hits;
}

Aabb Scene::bounds() const {
    Aabb all;
    for (const SceneObject& object : objects_) all.add(object.bounds);
    return all;
}

} // namespace spline
