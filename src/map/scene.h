#pragma once
// What can be seen and clicked in a map. It follows the document and tells the
// renderer what changed. No OpenGL here.
#include "map/bvh.h"
#include "map/document.h"
#include "vfs/model.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace spline {

struct SceneObject {
    ObjectId id = 0;     // the brush, patch or point entity. 0 for a free slot
    ObjectId entity = 0; // the entity it belongs to
    PrimitivePtr primitive; // null for a point entity
    // Point entities:
    std::string model; // file name, or empty
    Transform transform;
    Aabb box; // around the origin
    std::array<float, 3> color{1, 1, 1};
    // For lights. The preview follows the rules q3map2 has for ET.
    double light = 0, light_fade = 1;
    bool light_squared = false; // weaker with the square of the distance, not in a straight line
    Aabb bounds;
};

struct Hit {
    std::uint32_t object = 0; // index into Scene::objects()
    double distance = 0;
    int side = -1; // of a brush
};

class Scene {
public:
    // Slots that differ since the last call. A slot keeps its number while its
    // object exists.
    struct Changes {
        std::vector<std::uint32_t> updated; // new or changed
        std::vector<std::uint32_t> removed;
        bool any() const { return !updated.empty() || !removed.empty(); }
    };
    // Objects that the user hid are not part of the scene at all.
    struct Hidden {
        std::unordered_set<ObjectId> objects; // an entity stands for all its brushes
        std::vector<bool> layers;
        bool any() const { return !objects.empty() || std::find(layers.begin(), layers.end(), true) != layers.end(); }
        bool layer(int n) const { return n >= 0 && static_cast<std::size_t>(n) < layers.size() && layers[static_cast<std::size_t>(n)]; }
    };
    const Changes& sync(const MapContent& map, const Hidden* hidden = nullptr);
    // How point entities look, by class name.
    struct Look {
        Aabb box;
        std::optional<std::array<float, 3>> color;
        std::string model; // for entities that have no model of their own
    };
    using Looks = std::function<Look(std::string_view)>;
    void set_looks(Looks looks) { looks_ = std::move(looks); }
    void clear();

    const std::vector<SceneObject>& objects() const { return objects_; }
    std::optional<std::uint32_t> find(ObjectId id) const;

    // The scene asks for models by name and works with a box until they come.
    const Changes& set_model(const std::string& name, std::shared_ptr<const Model> model);
    const Model* model(const std::string& name) const;

    void visible(const Frustum& frustum, std::vector<std::uint32_t>& out) const { bvh_.visible(frustum, out); }
    // Everything on the ray, nearest first, so repeated clicks can go deeper.
    std::vector<Hit> pick(const Ray& ray) const;
    Aabb bounds() const;

private:
    void update_bounds(SceneObject& object) const;
    std::optional<Hit> test(std::uint32_t index, const Ray& ray) const;
    void rebuild_tree(bool structure);

    std::vector<SceneObject> objects_;
    std::vector<std::uint32_t> free_;
    std::vector<std::uint32_t> seen_; // stamp of the last sync that found this slot
    std::uint32_t stamp_ = 0;
    struct LastEntity {
        ObjectId id = 0;
        std::vector<const Primitive*> primitives;
        std::vector<std::uint32_t> slots;
    };
    std::vector<LastEntity> last_; // as in the last sync
    std::unordered_map<ObjectId, std::uint32_t> slots_;
    std::unordered_map<ObjectId, std::vector<KeyValue>> entity_keys_;
    std::unordered_map<std::string, std::shared_ptr<const Model>> models_;
    std::vector<Aabb> boxes_;
    Bvh bvh_;
    int refits_ = 0;
    Looks looks_;
    Changes changes_;
};

// "1 2 3" as a vector. False when it is not three numbers.
bool parse_vector(std::string_view text, Vec3& out);

// Where a point entity stands and how it is turned.
Transform entity_transform(const Entity& entity);

} // namespace spline
