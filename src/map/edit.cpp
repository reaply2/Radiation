#include "map/edit.h"

#include "core/profile.h"
#include "map/group.h"
#include "map/scene.h"
#include "map/shapes.h"
#include "map/vehicle.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace spline {
std::optional<std::string> moved_prefab_place(const std::string& old, const Transform& change); // prefab.cpp

class MapCommand final : public Command {
public:
    MapCommand(MapDocument& document, std::string label) : Command(std::move(label)), document_(document), renumber_before_(document.content_.renumber) {}

    struct Replaced {
        std::size_t index;
        PrimitivePtr before, after;
    };
    struct Item {
        std::size_t index;
        PrimitivePtr primitive;
    };
    struct Replace {
        std::size_t entity;
        std::vector<Replaced> items;
    };
    struct Splice { // removed are old positions, inserted are new positions, both ascending
        std::size_t entity;
        std::vector<Item> removed, inserted;
    };
    struct Keys {
        std::size_t entity;
        std::vector<KeyValue> before, after;
    };
    struct LayerChange {
        std::size_t entity;
        int before, after;
    };
    struct EntityChange {
        std::size_t index;
        Entity entity;
        bool insert;
    };
    struct Layers {
        std::vector<Layer> before, after;
        bool changed_before;
    };
    struct Format {
        FaceFormat before, after;
    };
    using Op = std::variant<Replace, Splice, Keys, LayerChange, EntityChange, Layers, Format>;

    void run(Op op) {
        apply(op, true);
        memory_ += size_of(op);
        renumber_after_ = document_.content_.renumber;
        ops_.push_back(std::move(op));
    }
    void undo() override {
        for (auto it = ops_.rbegin(); it != ops_.rend(); ++it) apply(*it, false);
        document_.content_.renumber = renumber_before_;
    }
    void redo() override {
        for (const Op& op : ops_) apply(op, true);
        if (renumber_after_) document_.content_.renumber = true;
    }
    std::size_t memory_bytes() const override { return memory_; }
    bool empty() const { return ops_.empty(); }

private:
    void apply(const Op& op, bool forward) {
        MapContent& map = document_.content_;
        if (const auto* replace = std::get_if<Replace>(&op)) {
            auto& primitives = map.entities[replace->entity].primitives;
            for (const Replaced& item : replace->items) primitives[item.index] = forward ? item.after : item.before;
        } else if (const auto* splice = std::get_if<Splice>(&op)) {
            const auto& out = forward ? splice->removed : splice->inserted;
            const auto& in = forward ? splice->inserted : splice->removed;
            rebuild(map.entities[splice->entity].primitives, out, in);
            document_.index_valid_ = false;
            map.renumber = true;
        } else if (const auto* keys = std::get_if<Keys>(&op)) {
            map.entities[keys->entity].keys = forward ? keys->after : keys->before;
        } else if (const auto* layer = std::get_if<LayerChange>(&op)) {
            map.entities[layer->entity].layer = forward ? layer->after : layer->before;
        } else if (const auto* change = std::get_if<EntityChange>(&op)) {
            const auto at = map.entities.begin() + static_cast<std::ptrdiff_t>(change->index);
            if (change->insert == forward) map.entities.insert(at, change->entity);
            else map.entities.erase(at);
            document_.index_valid_ = false;
            map.renumber = true;
        } else if (const auto* layers = std::get_if<Layers>(&op)) {
            map.layers = forward ? layers->after : layers->before;
            map.layers_changed = forward || layers->changed_before;
        } else if (const auto* format = std::get_if<Format>(&op)) {
            map.brush_format = forward ? format->after : format->before;
        }
    }

    // One pass, so removing thousands of brushes stays fast.
    static void rebuild(std::vector<PrimitivePtr>& list, const std::vector<Item>& out, const std::vector<Item>& in) {
        std::vector<PrimitivePtr> result;
        result.reserve(list.size() - out.size() + in.size());
        std::size_t next_out = 0, next_in = 0;
        const auto insert_here = [&] {
            while (next_in < in.size() && in[next_in].index == result.size()) result.push_back(in[next_in++].primitive);
        };
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (next_out < out.size() && out[next_out].index == i) {
                ++next_out;
                continue;
            }
            insert_here();
            result.push_back(std::move(list[i]));
        }
        insert_here();
        list.swap(result);
    }

    static std::size_t size_of(const Primitive& p) {
        std::size_t bytes = sizeof(Primitive);
        if (const Brush* b = p.brush()) bytes += b->faces.capacity() * sizeof(Face);
        if (const Patch* q = p.patch()) bytes += q->points.capacity() * sizeof(PatchPoint);
        return bytes;
    }
    static std::size_t size_of(const std::vector<KeyValue>& keys) {
        std::size_t bytes = keys.capacity() * sizeof(KeyValue);
        for (const KeyValue& kv : keys) bytes += kv.key.capacity() + kv.value.capacity();
        return bytes;
    }
    static std::size_t size_of(const Op& op) {
        std::size_t bytes = sizeof(Op);
        if (const auto* replace = std::get_if<Replace>(&op)) {
            for (const Replaced& item : replace->items) bytes += sizeof(Replaced) + size_of(*item.before) + size_of(*item.after);
        } else if (const auto* splice = std::get_if<Splice>(&op)) {
            for (const auto* items : {&splice->removed, &splice->inserted}) {
                for (const Item& item : *items) bytes += sizeof(Item) + size_of(*item.primitive);
            }
        } else if (const auto* keys = std::get_if<Keys>(&op)) {
            bytes += size_of(keys->before) + size_of(keys->after);
        } else if (const auto* change = std::get_if<EntityChange>(&op)) {
            bytes += size_of(change->entity.keys);
            for (const PrimitivePtr& p : change->entity.primitives) bytes += sizeof(p) + size_of(*p);
        }
        return bytes;
    }

    MapDocument& document_;
    std::vector<Op> ops_;
    std::size_t memory_ = 0;
    // So that undoing everything gives back the original file, byte for byte.
    bool renumber_before_;
    bool renumber_after_ = false;
};

MapDocument::MapDocument() {
    Entity world;
    world.id = content_.next_id++;
    world.keys.push_back({"classname", "worldspawn", {}, {}, {}});
    content_.entities.push_back(std::move(world));
    content_.renumber = true;
}

MapDocument::MapDocument(MapContent content) : content_(std::move(content)) {}

MapDocument::Location MapDocument::locate(ObjectId id) const {
    if (!index_valid_) {
        index_.assign(content_.next_id, {});
        for (std::uint32_t e = 0; e < content_.entities.size(); ++e) {
            const Entity& entity = content_.entities[e];
            index_[entity.id] = {e, UINT32_MAX};
            for (std::uint32_t p = 0; p < entity.primitives.size(); ++p) index_[entity.primitives[p]->id] = {e, p};
        }
        index_valid_ = true;
    }
    return id < index_.size() ? index_[id] : Location{};
}

namespace {

Error no_object(ObjectId id, const char* kind) {
    return {ErrorCode::not_found, std::string("there is no ") + kind + " with this id.", "object " + std::to_string(id),
            "It may have been deleted. Query the map again."};
}

Status check_text(std::string_view text, const char* what, bool allow_empty) {
    std::string problem;
    if (text.empty() && !allow_empty) problem = "cannot be empty";
    else if (text.size() > 1023) problem = "is longer than 1,023 characters, which the map compiler cannot read";
    else if (text.find('"') != std::string_view::npos) problem = "cannot contain a quote mark, because the map format has no way to store it";
    else if (text == "$include") problem = "cannot be \"$include\", because the map compiler treats it as a command";
    else {
        for (const char c : text) {
            if (static_cast<unsigned char>(c) < 32) problem = "cannot contain line breaks or control characters";
        }
    }
    if (problem.empty()) return {};
    return Error{ErrorCode::invalid_argument, std::string(what) + " " + problem + ".", "", ""};
}

std::string format_vector(Vec3 v) {
    std::string out;
    for (int i = 0; i < 3; ++i) {
        char buffer[400];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), v[i], std::chars_format::fixed);
        if (i) out.push_back(' ');
        out.append(buffer, result.ptr);
    }
    return out;
}

} // namespace

MapEdit::MapEdit(MapDocument& document, std::string label)
    : document_(document), command_(std::make_unique<MapCommand>(document, std::move(label))) {}

MapEdit::~MapEdit() {
    if (command_) command_->undo();
}

bool MapEdit::changed() const { return command_ && !command_->empty(); }

void MapEdit::commit() {
    if (changed()) document_.history_.push(std::move(command_));
    command_.reset();
}

Result<MapDocument::Location> MapEdit::need(ObjectId id, bool entity) const {
    const auto at = document_.locate(id);
    if (!at.found() || at.is_primitive() == entity) return no_object(id, entity ? "entity" : "brush or patch");
    return at;
}

Result<ObjectId> MapEdit::add_entity(std::string_view classname) {
    if (auto s = check_text(classname, "The class name", false); !s) return s.error();
    if (classname == "worldspawn") return Error{ErrorCode::invalid_argument, "a map has exactly one worldspawn.", "", ""};
    Entity entity;
    entity.id = document_.content_.next_id++;
    entity.keys.push_back({"classname", std::string(classname), {}, {}, {}});
    const ObjectId id = entity.id;
    command_->run(MapCommand::EntityChange{document_.content_.entities.size(), std::move(entity), true});
    return id;
}

Status MapEdit::remove_entity(ObjectId id) {
    const auto at = need(id, true);
    if (!at) return at.error();
    if (at->entity == 0) return Error{ErrorCode::invalid_argument, "the world cannot be deleted.", "object " + std::to_string(id), ""};
    command_->run(MapCommand::EntityChange{at->entity, document_.content_.entities[at->entity], false});
    return {};
}

Status MapEdit::set_key(ObjectId id, std::string_view key, std::string_view value) {
    const auto at = need(id, true);
    if (!at) return at.error();
    if (auto s = check_text(key, "The key", false); !s) return s;
    if (auto s = check_text(value, "The value", true); !s) return s;
    const Entity& entity = document_.content_.entities[at->entity];
    if (key == "classname") {
        const bool was = entity.classname() == "worldspawn", becomes = value == "worldspawn";
        if (was != becomes) return Error{ErrorCode::invalid_argument, "the world cannot change its class, and no other entity can become the world.", "object " + std::to_string(id), ""};
    }
    std::vector<KeyValue> keys = entity.keys;
    const auto it = std::find_if(keys.rbegin(), keys.rend(), [&](const KeyValue& kv) { return kv.key == key; });
    if (it == keys.rend()) {
        keys.push_back({std::string(key), std::string(value), {}, {}, {}});
    } else {
        if (it->value == value) return {};
        it->value = value;
        it->raw = {};
        if (!it->comment.empty()) {
            // The comment stood between key and value. Keep it on its own line.
            MapContent& map = document_.content_;
            std::string lead(it->lead.value_or(map.newline));
            lead.append(map.newline).append(it->comment).append(map.newline);
            it->lead = std::string_view(map.text->pieces.emplace_back(std::move(lead)));
            it->comment.clear();
        }
    }
    command_->run(MapCommand::Keys{at->entity, entity.keys, std::move(keys)});
    return {};
}

Status MapEdit::remove_key(ObjectId id, std::string_view key) {
    const auto at = need(id, true);
    if (!at) return at.error();
    if (key == "classname") return Error{ErrorCode::invalid_argument, "every entity needs a class name.", "object " + std::to_string(id), ""};
    const Entity& entity = document_.content_.entities[at->entity];
    std::vector<KeyValue> keys = entity.keys;
    if (std::erase_if(keys, [&](const KeyValue& kv) { return kv.key == key; }) == 0) {
        return Error{ErrorCode::not_found, "this entity has no key \"" + std::string(key) + "\".", "object " + std::to_string(id), ""};
    }
    document_.content_.renumber = true; // also makes the writer keep neighbours apart
    command_->run(MapCommand::Keys{at->entity, entity.keys, std::move(keys)});
    return {};
}

Status MapEdit::set_brush_format(FaceFormat format) {
    const MapContent& map = document_.content_;
    const FaceFormat before = map.brush_format;
    if (format == before) return {};
    std::vector<MapCommand::Replace> changes;
    for (std::size_t e = 0; e < map.entities.size(); ++e) {
        MapCommand::Replace change{e, {}};
        const auto& primitives = map.entities[e].primitives;
        for (std::size_t i = 0; i < primitives.size(); ++i) {
            const Primitive& p = *primitives[i];
            if (std::holds_alternative<RawBlock>(p.data)) return Error{ErrorCode::unsupported, "a block in this map cannot be read, so its textures cannot be converted.", "object " + std::to_string(p.id), "Look for it in Problems, and repair or delete it first."};
            const Brush* old = p.brush();
            if (!old) continue;
            if (old->format != FaceFormat::quake || format != FaceFormat::valve220) return Error{ErrorCode::unsupported, "only a map in the classic format can be converted, and only to Valve 220.", "object " + std::to_string(p.id), ""};
            auto fresh = std::make_shared<Primitive>(p);
            fresh->raw = {};
            for (Face& face : std::get<Brush>(fresh->data).faces) to_valve220(face);
            std::get<Brush>(fresh->data).format = format;
            change.items.push_back({i, primitives[i], std::move(fresh)});
        }
        if (!change.items.empty()) changes.push_back(std::move(change));
    }
    for (MapCommand::Replace& change : changes) command_->run(std::move(change));
    command_->run(MapCommand::Format{before, format});
    return {};
}

Status MapEdit::check_new(const std::variant<Brush, Patch, RawBlock>& data) const {
    if (const Brush* brush = std::get_if<Brush>(&data)) {
        // q3map2 reads every brush in the format of the first one.
        if (brush->format != document_.content_.brush_format) {
            return Error{ErrorCode::invalid_argument, "the brush uses another texture format than the rest of the map.", "", ""};
        }
        if (brush->faces.size() < 4) return Error{ErrorCode::invalid_argument, "a brush needs at least four sides.", "", ""};
        for (const Face& face : brush->faces) {
            if (!std::all_of(face.points.begin(), face.points.end(), is_finite)) {
                return Error{ErrorCode::invalid_argument, "a coordinate is not a number.", "", ""};
            }
        }
    } else if (const Patch* patch = std::get_if<Patch>(&data)) {
        if (patch->points.size() != static_cast<std::size_t>(patch->width) * static_cast<std::size_t>(patch->height)) return Error{ErrorCode::invalid_argument, "the patch has the wrong number of points.", "", ""};
        if (!std::all_of(patch->points.begin(), patch->points.end(), [](const PatchPoint& p) { return is_finite(p.position); })) return Error{ErrorCode::invalid_argument, "a coordinate is not a number.", "", ""};
    }
    return {};
}

Result<ObjectId> MapEdit::add_primitive(ObjectId entity, std::variant<Brush, Patch, RawBlock> data, int layer) {
    const auto at = need(entity, true);
    if (!at) return at.error();
    MapContent& map = document_.content_;
    if (auto s = check_new(data); !s) return s.error();
    auto primitive = std::make_shared<Primitive>();
    primitive->id = map.next_id++;
    primitive->layer = layer;
    primitive->data = std::move(data);
    const ObjectId id = primitive->id;
    const std::size_t end = map.entities[at->entity].primitives.size();
    command_->run(MapCommand::Splice{at->entity, {}, {{end, std::move(primitive)}}});
    return id;
}

Result<std::vector<ObjectId>> MapEdit::add_primitives(ObjectId entity, std::vector<std::variant<Brush, Patch, RawBlock>> data, int layer) {
    const auto at = need(entity, true);
    if (!at) return at.error();
    MapContent& map = document_.content_;
    std::vector<ObjectId> ids;
    MapCommand::Splice splice{at->entity, {}, {}};
    std::size_t end = map.entities[at->entity].primitives.size();
    for (auto& item : data) {
        if (auto s = check_new(item); !s) return s.error();
        auto primitive = std::make_shared<Primitive>();
        primitive->id = map.next_id++;
        primitive->layer = layer;
        primitive->data = std::move(item);
        ids.push_back(primitive->id);
        splice.inserted.push_back({end++, std::move(primitive)});
    }
    if (!ids.empty()) command_->run(std::move(splice));
    return ids;
}

Result<std::vector<ObjectId>> MapEdit::replace(ObjectId id, std::vector<std::variant<Brush, Patch, RawBlock>> data) {
    const auto at = need(id, false);
    if (!at) return at.error();
    MapContent& map = document_.content_;
    const PrimitivePtr old = map.entities[at->entity].primitives[at->primitive];
    std::vector<ObjectId> ids;
    MapCommand::Splice splice{at->entity, {{at->primitive, old}}, {}};
    for (std::size_t i = 0; i < data.size(); ++i) {
        if (auto s = check_new(data[i]); !s) return s.error();
        auto primitive = std::make_shared<Primitive>();
        // The first one takes the place of the old one, so that a selection stays valid.
        primitive->id = i == 0 ? id : map.next_id++;
        primitive->layer = old->layer;
        primitive->data = std::move(data[i]);
        ids.push_back(primitive->id);
        splice.inserted.push_back({at->primitive + i, std::move(primitive)});
    }
    command_->run(std::move(splice));
    return ids;
}

Status MapEdit::remove(std::span<const ObjectId> ids) {
    std::vector<ObjectId> primitives;
    std::vector<ObjectId> owners;
    for (const ObjectId id : ids) {
        const auto at = document_.locate(id);
        if (!at.found()) return no_object(id, "object");
        if (at.is_primitive()) {
            primitives.push_back(id);
            owners.push_back(document_.content_.entities[at.entity].id);
        }
    }
    if (auto s = remove_primitives(primitives); !s) return s;
    std::sort(owners.begin(), owners.end());
    owners.erase(std::unique(owners.begin(), owners.end()), owners.end());
    for (const ObjectId id : owners) {
        const auto at = document_.locate(id);
        if (at.entity == 0 || !document_.content_.entities[at.entity].primitives.empty()) continue;
        if (auto s = remove_entity(id); !s) return s;
    }
    for (const ObjectId id : ids) {
        if (!document_.locate(id).found() || document_.locate(id).is_primitive()) continue;
        if (auto s = remove_entity(id); !s) return s;
    }
    return {};
}

Status MapEdit::remove_primitives(std::span<const ObjectId> ids) {
    std::vector<MapDocument::Location> places;
    for (const ObjectId id : ids) {
        const auto at = need(id, false);
        if (!at) return at.error();
        places.push_back(*at);
    }
    const auto key = [](const MapDocument::Location& l) { return std::pair(l.entity, l.primitive); };
    std::sort(places.begin(), places.end(), [&](const auto& a, const auto& b) { return key(a) < key(b); });
    places.erase(std::unique(places.begin(), places.end(), [&](const auto& a, const auto& b) { return key(a) == key(b); }), places.end());
    for (std::size_t i = 0; i < places.size();) {
        MapCommand::Splice splice{places[i].entity, {}, {}};
        for (; i < places.size() && places[i].entity == splice.entity; ++i) {
            splice.removed.push_back({places[i].primitive, document_.content_.entities[splice.entity].primitives[places[i].primitive]});
        }
        command_->run(std::move(splice));
    }
    return {};
}

Status MapEdit::move_to_entity(std::span<const ObjectId> ids, ObjectId entity) {
    if (const auto at = need(entity, true); !at) return at.error();
    std::vector<PrimitivePtr> moved;
    for (const ObjectId id : ids) {
        const auto at = need(id, false);
        if (!at) return at.error();
        const PrimitivePtr& p = document_.content_.entities[at->entity].primitives[at->primitive];
        if (std::find(moved.begin(), moved.end(), p) == moved.end()) moved.push_back(p);
    }
    if (auto s = remove_primitives(ids); !s) return s;
    const auto target = document_.locate(entity).entity;
    MapCommand::Splice splice{target, {}, {}};
    std::size_t end = document_.content_.entities[target].primitives.size();
    for (PrimitivePtr& p : moved) splice.inserted.push_back({end++, std::move(p)});
    command_->run(std::move(splice));
    return {};
}

template <class Function>
Status MapEdit::change_primitives(std::span<const ObjectId> ids, const Function& change) {
    const MapContent& map = document_.content_;
    std::vector<MapDocument::Location> places;
    for (const ObjectId id : ids) {
        const auto at = document_.locate(id);
        if (!at.found()) return no_object(id, "object");
        if (at.is_primitive()) {
            places.push_back(at);
        } else {
            for (std::uint32_t p = 0; p < map.entities[at.entity].primitives.size(); ++p) places.push_back({at.entity, p});
        }
    }
    const auto key = [](const MapDocument::Location& l) { return std::pair(l.entity, l.primitive); };
    std::sort(places.begin(), places.end(), [&](const auto& a, const auto& b) { return key(a) < key(b); });
    places.erase(std::unique(places.begin(), places.end(), [&](const auto& a, const auto& b) { return key(a) == key(b); }), places.end());
    for (std::size_t i = 0; i < places.size();) {
        MapCommand::Replace replace{places[i].entity, {}};
        for (; i < places.size() && places[i].entity == replace.entity; ++i) {
            const PrimitivePtr& before = map.entities[replace.entity].primitives[places[i].primitive];
            auto after = std::make_shared<Primitive>(*before);
            if (auto s = change(*after); !s) return s;
            replace.items.push_back({places[i].primitive, before, std::move(after)});
        }
        command_->run(std::move(replace));
    }
    return {};
}

Status MapEdit::translate(std::span<const ObjectId> ids, Vec3 offset) {
    SPLINE_ZONE("MapEdit::translate");
    if (!is_finite(offset)) return Error{ErrorCode::invalid_argument, "the distance is not a number.", "", ""};
    std::vector<ObjectId> entities(ids.begin(), ids.end());
    std::sort(entities.begin(), entities.end());
    entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
    for (const ObjectId id : entities) {
        const auto at = document_.locate(id);
        if (!at.found()) return no_object(id, "object");
        if (at.is_primitive() || at.entity == 0) continue;
        if (const std::string* place = document_.content_.entities[at.entity].find("_prefab_at")) {
            if (const auto now = moved_prefab_place(*place, Transform::move(offset))) {
                if (auto s = set_key(id, "_prefab_at", *now); !s) return s;
            }
        }
        const std::string* text = document_.content_.entities[at.entity].find("origin");
        if (!text) continue;
        Vec3 origin;
        if (!parse_vector(*text, origin)) {
            return Error{ErrorCode::corrupt, "the origin \"" + *text + "\" is not three numbers.", "object " + std::to_string(id), "Correct the origin first."};
        }
        if (auto s = set_key(id, "origin", format_vector(origin + offset)); !s) return s;
    }
    return change_primitives(ids, [&](Primitive& p) -> Status {
        if (auto* brush = std::get_if<Brush>(&p.data)) {
            for (Face& face : brush->faces) {
                for (Vec3& point : face.points) point = point + offset;
            }
        } else if (auto* patch = std::get_if<Patch>(&p.data)) {
            for (PatchPoint& point : patch->points) point.position = point.position + offset;
        } else {
            return Error{ErrorCode::unsupported, "this block type cannot be moved.", "object " + std::to_string(p.id), "Edit it in a text editor."};
        }
        p.raw = {};
        return {};
    });
}

Status MapEdit::set_shader(std::span<const ObjectId> ids, std::string_view name) {
    if (auto s = check_text(name, "The texture name", false); !s) return s;
    const ShaderId id = shader(name);
    return change_primitives(ids, [&](Primitive& p) -> Status {
        if (auto* brush = std::get_if<Brush>(&p.data)) {
            for (Face& face : brush->faces) face.shader = id;
        } else if (auto* patch = std::get_if<Patch>(&p.data)) {
            patch->shader = id;
        } else {
            return Error{ErrorCode::unsupported, "this block type has no texture that can be changed.", "object " + std::to_string(p.id), ""};
        }
        p.raw = {};
        return {};
    });
}

Status MapEdit::set_face_shader(ObjectId brush_id, std::size_t face, std::string_view name) {
    if (auto s = check_text(name, "The texture name", false); !s) return s;
    const ShaderId id = shader(name);
    return change_primitives(std::span(&brush_id, 1), [&](Primitive& p) -> Status {
        auto* brush = std::get_if<Brush>(&p.data);
        if (!brush || face >= brush->faces.size()) return Error{ErrorCode::invalid_argument, "this brush has no such side.", "object " + std::to_string(p.id), ""};
        brush->faces[face].shader = id;
        p.raw = {};
        return {};
    });
}

Status MapEdit::set_layer(std::span<const ObjectId> ids, int layer) {
    if (layer < 0 || (layer > 0 && static_cast<std::size_t>(layer) >= document_.content_.layers.size())) {
        return Error{ErrorCode::not_found, "there is no layer " + std::to_string(layer) + ".", "", ""};
    }
    for (const ObjectId id : ids) {
        const auto at = document_.locate(id);
        if (at.found() && !at.is_primitive()) {
            command_->run(MapCommand::LayerChange{at.entity, document_.content_.entities[at.entity].layer, layer});
        }
    }
    return change_primitives(ids, [&](Primitive& p) -> Status {
        p.layer = layer;
        return {};
    });
}

Status MapEdit::change(std::span<const ObjectId> ids, const Change& change) {
    return change_primitives(ids, [&](Primitive& p) -> Status {
        if (auto s = change(p); !s) return s;
        p.raw = {};
        return {};
    });
}

namespace {

// Pitch, yaw and roll of a rotation, the reverse of AngleVectors in q_math.c.
Vec3 angles_of(const Transform& t) {
    const Vec3 forward = normalized(t.column(0)), left = normalized(t.column(1)), up = normalized(t.column(2));
    const double degrees = 180 / 3.14159265358979323846;
    const double flat = std::hypot(forward.x, forward.y);
    Vec3 out;
    out.x = -std::atan2(forward.z, flat) * degrees;
    if (flat > 1e-6) {
        out.y = std::atan2(forward.y, forward.x) * degrees;
        out.z = std::atan2(left.z, up.z) * degrees;
    } else {
        out.y = std::atan2(-left.x, left.y) * degrees;
    }
    for (int i = 0; i < 3; ++i) {
        const double near = std::round(out[i] * 1000) / 1000;
        out[i] = near < 0 ? near + 360 : near + 0.0;
        if (out[i] >= 360) out[i] -= 360;
    }
    return out;
}

} // namespace

Status MapEdit::transform(std::span<const ObjectId> ids, const Transform& change, bool lock) {
    SPLINE_ZONE("MapEdit::transform");
    if (!is_finite(change.origin) || !(std::abs(change.determinant()) > 1e-9)) return Error{ErrorCode::invalid_argument, "the result would have no size.", "", ""};
    Transform plain = change;
    plain.origin = {};
    const bool only_moves = plain.rows == Transform{}.rows;
    const bool turns = !only_moves && std::abs(plain.determinant() - 1) < 1e-6 && std::abs(length(plain.column(0)) - 1) < 1e-6 && std::abs(length(plain.column(1)) - 1) < 1e-6;
    std::vector<ObjectId> entities(ids.begin(), ids.end());
    std::sort(entities.begin(), entities.end());
    entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
    std::unordered_map<ObjectId, Vec3> only_moved; // brushes that stay as they are, by how far they go
    for (const ObjectId id : entities) {
        const auto at = document_.locate(id);
        if (!at.found()) return no_object(id, "object");
        if (at.is_primitive() || at.entity == 0) continue;
        if (turns) {
            // The game turns the brushes of a vehicle by its "angles", so here only the angles turn.
            const Entity& body = document_.content_.entities[at.entity];
            if (const auto middle = body.find("_vehicle") ? origin_of_brushes(document_.content_, body) : std::nullopt) {
                Transform now = entity_transform(body), both;
                for (std::size_t c = 0; c < 3; ++c) {
                    const Vec3 column = plain.direction(now.column(c));
                    for (std::size_t r = 0; r < 3; ++r) both.rows[r][c] = column[static_cast<int>(r)];
                }
                for (const PrimitivePtr& p : body.primitives) only_moved[p->id] = change.apply(*middle) - *middle;
                if (auto s = set_key(id, "angles", format_vector(angles_of(both))); !s) return s;
            }
            Vec3 corner; // of its way, from the point that has it
            if (const std::string* text = document_.content_.entities[at.entity].find("_corner"); text && parse_vector(*text, corner)) {
                if (auto s = set_key(id, "_corner", format_vector(plain.direction(corner))); !s) return s;
            }
        }
        if (const std::string* place = document_.content_.entities[at.entity].find("_prefab_at")) {
            if (const auto now = moved_prefab_place(*place, change)) {
                if (auto s = set_key(id, "_prefab_at", *now); !s) return s;
            }
        }
        const Entity& entity = document_.content_.entities[at.entity];
        const std::string* text = entity.find("origin");
        if (!text) continue;
        const Transform old = entity_transform(entity);
        Vec3 origin;
        if (!parse_vector(*text, origin)) return Error{ErrorCode::corrupt, "the origin \"" + *text + "\" is not three numbers.", "object " + std::to_string(id), "Correct the origin first."};
        const Vec3 moved = change.apply(origin);
        const bool point = entity.primitives.empty();
        Vec3 rounded = moved;
        for (int i = 0; i < 3; ++i) rounded[i] = std::round(moved[i] * 1000) / 1000 + 0.0;
        if (auto s = set_key(id, "origin", format_vector(rounded)); !s) return s;
        if (!turns || !point) continue;
        Transform both;
        for (std::size_t c = 0; c < 3; ++c) {
            const Vec3 column = plain.direction(old.column(c));
            for (std::size_t r = 0; r < 3; ++r) both.rows[r][c] = column[static_cast<int>(r)];
        }
        const Vec3 angles = angles_of(both);
        const Entity& now = document_.content_.entities[at.entity];
        const bool has_angles = now.find("angles") != nullptr;
        if (!has_angles && angles.x == 0 && angles.z == 0) {
            const Vec3 yaw{angles.y, 0, 0};
            const std::string all = format_vector(yaw);
            if (auto s = set_key(id, "angle", all.substr(0, all.find(' '))); !s) return s;
        } else {
            if (auto s = set_key(id, "angles", format_vector(angles)); !s) return s;
        }
    }
    return change_primitives(ids, [&](Primitive& p) -> Status {
        const auto moved = only_moved.find(p.id);
        Transform here = change;
        if (moved != only_moved.end()) here = {}, here.origin = moved->second;
        if (auto* brush = std::get_if<Brush>(&p.data)) spline::transform(*brush, here, lock);
        else if (auto* patch = std::get_if<Patch>(&p.data)) spline::transform(*patch, change);
        else return Error{ErrorCode::unsupported, "this block type cannot be moved.", "object " + std::to_string(p.id), "Edit it in a text editor."};
        p.raw = {};
        return {};
    });
}

// ---- Layers

int MapEdit::add_layer(std::string name, std::array<int, 3> color) {
    const MapContent& map = document_.content_;
    std::vector<Layer> layers = map.layers;
    // Objects without a layer belong to number 0, so that one needs a name first.
    if (layers.empty()) layers.push_back({"Main", -1, {200, 200, 200}});
    std::erase_if(name, [](char c) { return c == '"' || static_cast<unsigned char>(c) < 32; });
    layers.push_back({name.empty() ? "Layer" : std::move(name), -1, color});
    const int number = static_cast<int>(layers.size()) - 1;
    command_->run(MapCommand::Layers{map.layers, std::move(layers), map.layers_changed});
    return number;
}

Status MapEdit::edit_layer(int layer, Layer value) {
    const MapContent& map = document_.content_;
    if (layer < 0 || static_cast<std::size_t>(layer) >= map.layers.size()) return Error{ErrorCode::not_found, "there is no layer " + std::to_string(layer) + ".", "", ""};
    if (auto s = check_text(value.name, "The layer name", false); !s) return s;
    std::vector<Layer> layers = map.layers;
    layers[static_cast<std::size_t>(layer)] = std::move(value);
    command_->run(MapCommand::Layers{map.layers, std::move(layers), map.layers_changed});
    return {};
}

Status MapEdit::remove_layer(int layer) {
    const MapContent& map = document_.content_;
    if (layer <= 0 || static_cast<std::size_t>(layer) >= map.layers.size()) {
        return Error{ErrorCode::invalid_argument, layer == 0 ? "the first layer cannot be removed, because it holds everything that has no other layer." : "there is no layer " + std::to_string(layer) + ".", "", ""};
    }
    const auto renumber = [&](int old) { return old == layer ? 0 : old > layer ? old - 1 : old; };
    std::vector<ObjectId> changed;
    for (std::size_t e = 0; e < map.entities.size(); ++e) {
        if (const int now = renumber(map.entities[e].layer); now != map.entities[e].layer) command_->run(MapCommand::LayerChange{e, map.entities[e].layer, now});
        for (const PrimitivePtr& p : map.entities[e].primitives) {
            if (p->layer >= layer) changed.push_back(p->id);
        }
    }
    if (auto s = change_primitives(changed, [&](Primitive& p) -> Status {
            p.layer = renumber(p.layer);
            return {};
        }); !s) return s;
    std::vector<Layer> layers = map.layers;
    layers.erase(layers.begin() + layer);
    for (Layer& l : layers) l.parent = l.parent == layer ? -1 : l.parent > layer ? l.parent - 1 : l.parent;
    command_->run(MapCommand::Layers{map.layers, std::move(layers), map.layers_changed});
    return {};
}

// ---- Copies

bool is_link_key(std::string_view key) {
    return (key.starts_with("target") && key != "targetname" && key != "targetShaderName" && key != "targetShaderNewName" && key != "targetshadername" && key != "targetshadernewname") || key.starts_with("control");
}

MapContent copy_objects(const MapContent& map, std::span<const ObjectId> ids) {
    MapContent out;
    out.text = map.text; // the copies point into it
    out.shaders = map.shaders;
    out.brush_format = map.brush_format;
    out.renumber = true;
    out.next_id = map.next_id;
    const std::unordered_set<ObjectId> wanted(ids.begin(), ids.end());
    const auto add = [&](Entity& to, const PrimitivePtr& p) {
        auto copy = std::make_shared<Primitive>(*p);
        copy->lead.reset();
        copy->layer = 0;
        to.primitives.push_back(std::move(copy));
    };
    for (std::size_t e = 0; e < map.entities.size(); ++e) {
        const Entity& entity = map.entities[e];
        const bool whole = e != 0 && wanted.contains(entity.id);
        Entity copy;
        copy.id = entity.id;
        for (const KeyValue& kv : entity.keys) {
            if (e != 0 || kv.key == "classname") copy.keys.push_back({kv.key, kv.value, {}, {}, {}});
        }
        for (const PrimitivePtr& p : entity.primitives) {
            if (whole || wanted.contains(p->id)) add(copy, p);
        }
        // A single brush of a door is copied as a plain brush.
        if (e == 0) out.entities.push_back(std::move(copy));
        else if (whole) out.entities.push_back(std::move(copy));
        else for (const PrimitivePtr& p : copy.primitives) out.entities[0].primitives.push_back(p);
    }
    return out;
}

Result<std::vector<ObjectId>> MapEdit::insert(const MapContent& other, Vec3 offset) {
    MapContent& map = document_.content_;
    std::vector<ObjectId> made;
    // Names used on both ends inside the copy.
    const auto& is_link = is_link_key;
    std::unordered_set<std::string_view> defined, taken;
    std::unordered_map<std::string, std::string> renamed;
    for (const Entity& entity : other.entities) {
        if (const std::string* name = entity.find("targetname")) defined.insert(*name);
    }
    for (const Entity& entity : map.entities) {
        if (const std::string* name = entity.find("targetname")) taken.insert(*name);
    }
    std::unordered_set<std::string> fresh;
    for (const Entity& entity : other.entities) {
        for (const KeyValue& kv : entity.keys) {
            if (!(is_link(kv.key)) || !defined.contains(kv.value) || !taken.contains(kv.value) || renamed.contains(kv.value)) continue;
            std::string base = kv.value;
            if (const std::size_t digits = base.find_last_not_of("0123456789"); digits != std::string::npos && digits + 1 < base.size() && base[digits] == '_') base.resize(digits);
            std::string name;
            for (int n = 2;; ++n) {
                name = base + "_" + std::to_string(n);
                if (!taken.contains(name) && !defined.contains(name) && !fresh.contains(name)) break;
            }
            fresh.insert(name);
            renamed[kv.value] = name;
        }
    }
    // The copy of a prefab is a copy of its own.
    std::unordered_set<std::string> prefabs;
    std::unordered_map<std::string, std::string> new_prefabs;
    for (const Entity& entity : map.entities) {
        if (const std::string* id = entity.find("_prefab_id")) prefabs.insert(*id);
    }
    for (const Entity& entity : other.entities) {
        const std::string* id = entity.find("_prefab_id");
        if (!id || new_prefabs.contains(*id)) continue;
        std::string fresh_id = *id;
        for (std::size_t n = prefabs.size() + 1; prefabs.contains(fresh_id); ++n) fresh_id = std::to_string(n);
        prefabs.insert(fresh_id);
        new_prefabs[*id] = fresh_id;
    }
    // And so is that of a group.
    std::unordered_map<std::string, std::string> new_groups;
    std::set<std::string> new_names;
    for (const Group& g : find_groups(other)) new_names.insert(new_groups[g.name] = free_group_name(map, g.name, new_names));
    std::vector<ShaderId> shaders(other.shaders.size());
    for (ShaderId i = 0; i < shaders.size(); ++i) shaders[i] = shader(other.shaders.name(i));
    for (std::size_t e = 0; e < other.entities.size(); ++e) {
        const Entity& entity = other.entities[e];
        std::vector<std::variant<Brush, Patch, RawBlock>> data;
        for (const PrimitivePtr& p : entity.primitives) {
            if (p->brush()) {
                Brush brush = *p->brush();
                for (Face& face : brush.faces) face.shader = shaders[face.shader];
                if (brush.format != map.brush_format) {
                    // Both of these count in pixels, so one can become the other.
                    if (brush.format == FaceFormat::brush_primitives || map.brush_format == FaceFormat::brush_primitives) return Error{ErrorCode::unsupported, "these brushes store their textures in another way than this map.", "", "Copy them between maps of the same format."};
                    if (map.brush_format == FaceFormat::valve220) for (Face& face : brush.faces) to_valve220(face);
                    else for (Face& face : brush.faces) set_projection(face, map.brush_format, texture_projection(face, brush.format), face.points[0]);
                    brush.format = map.brush_format;
                }
                data.emplace_back(std::move(brush));
            } else if (p->patch()) {
                Patch patch = *p->patch();
                patch.shader = shaders[patch.shader];
                data.emplace_back(std::move(patch));
            }
        }
        ObjectId owner = map.entities[0].id;
        if (e != 0 && entity.classname() != "worldspawn") {
            const auto id = add_entity(entity.classname());
            if (!id) return id.error();
            owner = *id;
            for (const KeyValue& kv : entity.keys) {
                const auto it = renamed.find(kv.value);
                const bool rename = it != renamed.end() && (kv.key == "targetname" || is_link(kv.key));
                if (kv.key == "_base" && !new_groups.contains(kv.value)) continue; // the base itself was not copied
                if (const auto group = kv.key == "_group" || kv.key == "_base" ? new_groups.find(kv.value) : new_groups.end(); group != new_groups.end()) {
                    if (auto s = set_key(owner, kv.key, group->second); !s) return s.error();
                    continue;
                }
                if (kv.key == "_prefab_id") {
                    if (auto s = set_key(owner, kv.key, new_prefabs[kv.value]); !s) return s.error();
                    continue;
                }
                if (auto s = set_key(owner, kv.key, rename ? it->second : kv.value); !s) return s.error();
            }
            made.push_back(owner);
        }
        const auto ids = add_primitives(owner, std::move(data));
        if (!ids) return ids.error();
        if (owner == map.entities[0].id) made.insert(made.end(), ids->begin(), ids->end());
    }
    if (offset != Vec3{}) {
        if (auto s = transform(made, Transform::move(offset), true); !s) return s.error();
    }
    return made;
}

} // namespace spline
