#pragma once
// All changes to a map go through MapEdit, so all of them can be undone.
#include "core/file_io.h"
#include "core/result.h"
#include "core/undo.h"
#include "map/document.h"
#include "map/texture.h"

#include <functional>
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

    const MapDocument& document() const { return document_; }

    Result<ObjectId> add_entity(std::string_view classname);
    Status remove_entity(ObjectId entity); // with its brushes. Not the world.
    Status set_key(ObjectId entity, std::string_view key, std::string_view value);
    Status remove_key(ObjectId entity, std::string_view key);

    ShaderId shader(std::string_view name) { return document_.content_.shaders.intern(name); }
    Result<ObjectId> add_primitive(ObjectId entity, std::variant<Brush, Patch, RawBlock> data, int layer = 0);
    // Many at once, which is much faster than one by one.
    Result<std::vector<ObjectId>> add_primitives(ObjectId entity, std::vector<std::variant<Brush, Patch, RawBlock>> data, int layer = 0);
    Status remove_primitives(std::span<const ObjectId> ids);
    Status remove(std::span<const ObjectId> ids); // entities and primitives mixed. Entities that lose their last brush go too.
    // Copies everything of another map, except its world settings, into this one.
    // Names that link the copied entities to each other get new, unused ones.
    Result<std::vector<ObjectId>> insert(const MapContent& other, Vec3 offset);
    // One primitive becomes several others in the same place.
    Result<std::vector<ObjectId>> replace(ObjectId primitive, std::vector<std::variant<Brush, Patch, RawBlock>> data);
    Status move_to_entity(std::span<const ObjectId> primitives, ObjectId entity);

    // These accept entities too, and then change everything inside them.
    Status translate(std::span<const ObjectId> ids, Vec3 offset);
    Status set_shader(std::span<const ObjectId> ids, std::string_view name);
    Status set_face_shader(ObjectId brush, std::size_t face, std::string_view name);
    Status set_layer(std::span<const ObjectId> ids, int layer);
    // Moves, turns, scales or mirrors. With lock the textures move along.
    Status transform(std::span<const ObjectId> ids, const Transform& change, bool lock);
    using Change = std::function<Status(Primitive&)>;
    Status change(std::span<const ObjectId> ids, const Change& change); // brushes and patches, one by one

    // The way that brushes store their textures. A map with brushes can only go
    // from classic to Valve 220, where nothing moves. An empty one can have any.
    Status set_brush_format(FaceFormat format);

    int add_layer(std::string name, std::array<int, 3> color); // its number
    Status edit_layer(int layer, Layer value);
    Status remove_layer(int layer); // its objects go to the first layer

    bool changed() const;
    void commit();

private:
    template <class Function>
    Status change_primitives(std::span<const ObjectId> ids, const Function& change);
    Result<MapDocument::Location> need(ObjectId id, bool entity) const;
    Status check_new(const std::variant<Brush, Patch, RawBlock>& data) const;

    MapDocument& document_;
    std::unique_ptr<MapCommand> command_;
};

// Does this key name another entity? Not targetname itself.
bool is_link_key(std::string_view key);

std::string format_vector(Vec3 v); // as in a key, without needless zeros
// Pitch, yaw and roll of a rotation.
Vec3 angles_of(const Transform& rotation);

// These objects alone, as a small map. The clipboard uses it.
MapContent copy_objects(const MapContent& map, std::span<const ObjectId> ids);

} // namespace spline
