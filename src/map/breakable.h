#pragma once
// Makes things break: windows, crates, doors, and walls where only a ragged
// hole goes and the rest stays. Works without a script.
#include "map/site.h"

namespace spline {

// What it takes. The numbers are those of the key constructible_weaponclass,
// see SP_func_explosive in g_mover.c and G_Damage in g_combat.c.
enum class BreakBy { anything = 0, explosion = 1, satchel = 2, dynamite = 3 };
enum class BreakStuff { glass, wood, metal, brick, rock, fabric }; // looks and sound of the pieces

struct BreakSpec {
    BreakBy by = BreakBy::anything;
    BreakStuff stuff = BreakStuff::wood;
    int health = 60;
    bool hole = false;       // only a part of a wall, a floor or a ceiling
    double width = 112, height = 112;
    std::optional<Vec3> place; // the middle of the hole. Without it, the middle of the wall, down to its foot
    bool rubble = false;     // lies there afterwards
    unsigned seed = 1;
};
struct BreakResult {
    ObjectId broken = 0;          // the part that goes away
    std::vector<ObjectId> all;    // with the rubble
};
Result<BreakResult> make_breakable(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const BreakSpec& spec, const Extent& extent = {});
// Good settings for something that looks like this texture.
BreakSpec usual_break(std::string_view texture);
const char* to_string(BreakBy by);
const char* to_string(BreakStuff stuff); // as shown. The game knows them by the same words in small letters

} // namespace spline
