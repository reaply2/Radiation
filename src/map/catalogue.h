#pragma once
// What the game source says about each entity class. The data comes from
// tools/make_catalogue.cpp.
#include "core/math.h"
#include "core/result.h"
#include "vfs/vfs.h"

#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct EntityKey {
    std::string name, text;
};

struct EntityClass {
    std::string name, text;
    std::array<float, 3> color{0.8f, 0.8f, 0.85f};
    bool brush = false; // made from brushes, not placed at a point
    Aabb box;           // around the origin, empty when it is not known
    std::string model;  // only a picture for the editor
    std::vector<std::string> flags; // by bit, empty for bits without a meaning
    std::vector<EntityKey> keys;
    bool original = false, legacy = false; // which game has it

    bool in(GameKind game) const { return game == GameKind::et260b ? original : legacy; }
    // A key without its description, such as one that a mapper made up, gives null.
    const EntityKey* key(std::string_view key_name) const;
};

class Catalogue {
public:
    static Result<Catalogue> load(const std::filesystem::path& file);
    static Result<Catalogue> parse(std::string_view json);

    const EntityClass* find(std::string_view name) const; // capitals do not matter, as in the game
    const std::map<std::string, EntityClass>& classes() const { return classes_; }
    bool empty() const { return classes_.empty(); }

private:
    std::map<std::string, EntityClass> classes_; // by lower case name
};

} // namespace spline
