#pragma once
// Stairs that remember how they were made. The func_group with the steps has the
// key "_stairs", which the game and the compiler ignore. With it the steps can be
// made again in another size: as many as the height needs, each as high as wanted.
//
// The key only counts while the brushes still look like it says. Stairs that were
// turned, mirrored or stretched are found again, and what somebody changed by hand
// is never thrown away without asking.
#include "map/edit.h"
#include "map/shapes.h"

namespace spline {

constexpr const char* stairs_key = "_stairs";

struct Stairs {
    bool spiral = false;
    Aabb box;                      // of a spiral: around the whole circle, also when it only makes a part of it
    Heading heading = Heading::east; // up. A spiral begins on the side where one comes from
    double step = 16;              // the highest that one step may be
    bool fit = true;               // makes new steps when the size changes
    bool railing = false;          // posts and a handrail: on both sides, or on the outside of a spiral
    // Only for spirals.
    double degrees = 360, middle = 32, thickness = 16; // from the first step to the last, width of the pole or hole, of a step
    bool pole = true, right = false, solid = false;    // turns right on the way up. Solid: filled down to the ground

    static constexpr double most_degrees = 11520; // 256 steps of 45
    int steps() const;
    double rise() const { return box.size().z / steps(); }
    double depth() const;     // of one step, for the feet. In the middle of a spiral step
    double headroom() const;  // between two turns. 0 when no turn is above another
};
constexpr double player_headroom = 80; // a player is 72 high, and needs some more to walk up

std::vector<Brush> make_stairs(const Stairs& stairs, ShaderId shader, FaceFormat format);
Result<ObjectId> add_stairs(MapDocument& document, MapEdit& edit, const Stairs& stairs, const std::string& surface);

struct FoundStairs {
    ObjectId entity = 0;
    Stairs stairs;       // as they are now
    int count = 0;       // of steps that are there. Stretched ones are fewer or more than stairs.steps()
    bool as_made = true; // false when somebody changed the steps by hand
    bool marked = true;  // false for straight ones from an older version, without the key
};
// With `fit` on, and as many steps as the size needs now. A spiral turns on with
// each new step, by as much as its other steps do, and loses the turn of those that go.
Stairs fitted(const FoundStairs& found);
// Gives a new brush the textures of an old one, side by side.
void wear_look(Brush& fresh, const Brush& old);
// These whole objects, as far as they are stairs.
std::vector<FoundStairs> find_stairs(const MapDocument& document, std::span<const ObjectId> ids);
// New steps in place of the old ones, with their textures. Without `fit` only the key changes.
Status change_stairs(MapDocument& document, MapEdit& edit, ObjectId entity, const Stairs& stairs, bool make_new = true);

// Scales, and then lets stairs that fit themselves make new steps.
Status scale(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const Transform& change, bool lock);

} // namespace spline
