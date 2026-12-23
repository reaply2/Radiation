#pragma once
// All changes to a map go through MapEdit, so all of them can be undone.
#include "core/file_io.h"
#include "core/result.h"
#include "core/undo.h"
#include "map/document.h"

#include <span>

namespace spline {

class MapDocument {
public:
    MapDocument(); // a new map with an empty worldspawn
    explicit MapDocument(MapContent content);
    MapDocument(const MapDocument&) = delete;
    MapDocument& operator=(const MapDocument&) = delete;

    const MapContent& content() const { return content_; }
    UndoStack& history() { return history_; }
    const UndoStack& history() const { return history_; }

    struct Location {
        std::uint32_t entity = UINT32_MAX;    // index into content().entities
        std::uint32_t primitive = UINT32_MAX; // index into its primitives, or none for an entity id
        bool found() const { return entity != UINT32_MAX; }
        bool is_primitive() const { return primitive != UINT32_MAX; }
    };
    Location locate(ObjectId id) const;

private:
    friend class MapEdit;
    friend class MapCommand;
    MapContent content_;
    UndoStack history_;
    mutable std::vector<Location> index_; // by id, rebuilt when objects move
    mutable bool index_valid_ = false;
};

class MapCommand;

// One undo step. Changes apply at once. Without commit() the destructor takes
// them all back, so a failed edit leaves no trace.
class MapEdit {
public:
    MapEdit(MapDocument& document, std::string label);
    ~MapEdit();
    MapEdit(const MapEdit&) = delete;
    MapEdit& operator=(const MapEdit&) = delete;

    Result<ObjectId> add_entity(std::string_view classname);
    Status remove_entity(ObjectId entity); // with its brushes. Not the world.
    Status set_key(ObjectId entity, std::string_view key, std::string_view value);
    Status remove_key(ObjectId entity, std::string_view key);

    ShaderId shader(std::string_view name) { return document_.content_.shaders.intern(name); }
    Result<ObjectId> add_primitive(ObjectId entity, std::variant<Brush, Patch, RawBlock> data, int layer = 0);
    Status remove_primitives(std::span<const ObjectId> ids);
    Status move_to_entity(std::span<const ObjectId> primitives, ObjectId entity);

    // These accept entities too, and then change everything inside them.
    Status translate(std::span<const ObjectId> ids, Vec3 offset);
    Status set_shader(std::span<const ObjectId> ids, std::string_view name);
    Status set_face_shader(ObjectId brush, std::size_t face, std::string_view name);
    Status set_layer(std::span<const ObjectId> ids, int layer);

    bool changed() const;
    void commit();

private:
    template <class Change>
    Status change_primitives(std::span<const ObjectId> ids, const Change& change);
    Result<MapDocument::Location> need(ObjectId id, bool entity) const;

    MapDocument& document_;
    std::unique_ptr<MapCommand> command_;
};

} // namespace spline
