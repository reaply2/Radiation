#include "map/edit.h"

#include "core/profile.h"
#include "map/scene.h"

#include <algorithm>
#include <charconv>
#include <cstdio>

namespace spline {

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
    using Op = std::variant<Replace, Splice, Keys, LayerChange, EntityChange>;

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

Result<ObjectId> MapEdit::add_primitive(ObjectId entity, std::variant<Brush, Patch, RawBlock> data, int layer) {
    const auto at = need(entity, true);
    if (!at) return at.error();
    MapContent& map = document_.content_;
    if (const Brush* brush = std::get_if<Brush>(&data)) {
        // q3map2 reads every brush in the format of the first one.
        if (brush->format != map.brush_format) {
            return Error{ErrorCode::invalid_argument, "the brush uses another texture format than the rest of the map.", "", ""};
        }
        if (brush->faces.size() < 4) return Error{ErrorCode::invalid_argument, "a brush needs at least four sides.", "", ""};
        for (const Face& face : brush->faces) {
            if (!std::all_of(face.points.begin(), face.points.end(), is_finite)) {
                return Error{ErrorCode::invalid_argument, "a coordinate is not a number.", "", ""};
            }
        }
    }
    auto primitive = std::make_shared<Primitive>();
    primitive->id = map.next_id++;
    primitive->layer = layer;
    primitive->data = std::move(data);
    const ObjectId id = primitive->id;
    const std::size_t end = map.entities[at->entity].primitives.size();
    command_->run(MapCommand::Splice{at->entity, {}, {{end, std::move(primitive)}}});
    return id;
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

template <class Change>
Status MapEdit::change_primitives(std::span<const ObjectId> ids, const Change& change) {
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

} // namespace spline
