#pragma once
// What a player bumps into and stands on. The map as convex solids, tested with
// boxes the size of a player, as the game does (bg_public.h, bg_pmove.c).
#include "map/document.h"
#include "vfs/shader_index.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace spline {

namespace player {
constexpr double half_width = 18, below_origin = 24; // playerMins and playerMaxs
constexpr double heights[3] = {72, 48, 40};          // standing, crouched, prone: 48, 24 and 16 above the origin
constexpr double step = 18, walkable = 0.7;          // STEPSIZE, MIN_WALK_NORMAL
constexpr double jump = 44;                          // a little below 270 * 270 / (2 * 800)
constexpr double safe_drop = 220;                    // falls hurt from about here, see PM_CrashLand
}

struct SurfaceKind {
    bool solid = true; // for players
    bool water = false, ladder = false;
};
using SurfaceLookup = std::function<SurfaceKind(std::string_view shader)>;
// From the name alone, for maps without game files.
SurfaceKind surface_by_name(std::string_view shader);
// With the surfaceparms of the game files.
SurfaceLookup surfaces_of(std::shared_ptr<const ShaderIndex> shaders);

enum class SolidKind : std::uint8_t {
    solid,
    door,  // opens for players
    wall,  // func_explosive: there until it is destroyed
    built, // func_constructible: there once it is built
    water,
    ladder,
    hurt,  // nobody should go there
};

class NavWorld {
public:
    struct Solid {
        std::uint32_t first = 0, count = 0; // planes
        Aabb box;
        SolidKind kind = SolidKind::solid;
        bool hidden = false; // a brush with caulk on top, which only closes the map below a landscape
        ObjectId entity = 0, object = 0;
    };
    static NavWorld build(const MapContent& map, const SurfaceLookup& surfaces);

    // Which feet heights are blocked above one point, by one solid.
    struct Span {
        double low[3]; // for the three heights of a player
        double high;
        double slope; // z of the normal on top
        std::uint32_t solid;
    };
    // With a width of 0 it is about the point itself, and not about a player there.
    void column(double x, double y, std::vector<Span>& out, double half_width = player::half_width) const;

    enum Mark : std::uint8_t { door = 1, wall = 2, built = 4, water = 8, deep_water = 16, hurt = 32 };
    struct Floor {
        float z = 0;             // where the feet are
        std::uint8_t stance = 0; // 0 standing, 1 crouched, 2 prone: the most that fits
        std::uint8_t marks = 0;
    };
    // All places to stand above one point, from below. Doors, walls and things
    // to build do not count as in the way, but leave a mark.
    void floors(const std::vector<Span>& column, std::vector<Floor>& out, bool on_walls = false) const; // also on what can be blown up

    // The changes of the map that the caller wants to see: walls that are gone
    // and things that are built, by entity.
    using State = std::unordered_set<ObjectId>;
    bool there(const Solid& solid, const State& state) const;
    // Moves a box along a line. 1 when nothing is in the way. Doors are open.
    double trace(Vec3 from, Vec3 to, Vec3 low, Vec3 high, const State& state, const Solid** hit = nullptr) const;
    // Can a player walk straight from one floor to the other? Feet positions.
    struct Walk {
        bool ok = false;
        std::uint8_t stance = 0, marks = 0; // the most on the way
    };
    Walk walk(Vec3 from, Vec3 to) const;
    // The floor under a point, at most this far down. False when there is none.
    bool floor_below(Vec3 feet, double depth, Floor& out) const;

    const std::vector<Solid>& solids() const { return solids_; }
    const Aabb& bounds() const { return bounds_; }

private:
    void add(std::span<const Plane> planes, const Aabb& box, SolidKind kind, ObjectId entity, ObjectId object);
    void sort_into_tiles();
    template <class F>
    void around(double x0, double y0, double x1, double y1, F&& f) const;

    std::vector<Plane> planes_;
    std::vector<Solid> solids_;
    Aabb bounds_;
    static constexpr double tile = 128;
    int tiles_x_ = 0, tiles_y_ = 0;
    std::vector<std::uint32_t> tile_first_, tile_items_;
};

} // namespace spline
