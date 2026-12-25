#pragma once
// Ground made of patches: laying it out, sculpting it, and blending other
// textures over it. The painted places are kept in a comment inside the patch,
//   // blend temperate_sd/rock temperate_sd/mud 000110220...
// with one digit per control point, because a .map file has no room for them.
// 0 is the texture of the patch itself, 1 the first name, and so on.
// Every other program ignores it and shows the first texture.
#include "map/building.h"

#include <functional>
#include <map>
#include <optional>

namespace spline {

constexpr const char* terrain_key = "_terrain"; // on the func_group that holds the ground

struct TerrainSpec {
    double x0 = 0, y0 = 0, x1 = 1024, y1 = 1024, z = 0; // the area, any two corners
    double spacing = 64;   // between control points
    std::string texture;   // without "textures/"
    double repeat = 256;   // units until the texture begins again
    bool closed = true;    // a hidden floor below, so that nobody falls through and the map does not leak there
    std::string sky = {};       // with a name: also a box of sky around it
    double sky_height = 1024;
};
constexpr double terrain_depth = 256; // between the ground and the floor below
constexpr std::size_t max_terrain_points = 40000;
Result<std::vector<ObjectId>> add_terrain(MapDocument& document, MapEdit& edit, const TerrainSpec& spec);

bool is_terrain(const Entity& entity);
// For a map where the ground became part of something else, such as a wall to
// blow up: it is ground again, and the entity gets a block of its own on top.
Status free_ground(MapEdit& edit, ObjectId entity, std::string_view texture);

enum class SculptMode { raise, lower, smooth, flatten };
struct SculptBrush {
    SculptMode mode = SculptMode::raise;
    Vec3 center;
    double radius = 256;
    double amount = 8;     // units, or the share from 0 to 1 for smooth and flatten
    double lowest = -1e9;  // never goes below
};
// Changes heights only. Patches that share an edge must come together, and stay joined.
void sculpt(std::map<ObjectId, Patch>& patches, const SculptBrush& brush);

struct PatchBlend {
    std::vector<std::string> textures; // without "textures/", at most max_blend
    std::vector<std::uint8_t> on;      // one per point: 0, or the number of a texture from 1
};
constexpr std::size_t max_blend = 6;
std::optional<PatchBlend> blend_of(const Patch& patch); // nothing when there is none, or when it does not fit
void set_blend(Patch& patch, const std::optional<PatchBlend>& blend);
// Paints the points inside. An empty texture brings the first one back. False
// when the patch has as many textures as it can have.
bool paint_blend(Patch& patch, const std::function<bool(Vec3)>& inside, const std::string& texture);
bool paint_blend(Patch& patch, Vec3 center, double radius, const std::string& texture); // a circle seen from above

} // namespace spline
