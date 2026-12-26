#pragma once
// Reads a compiled map, to show what the game will draw. Only for looking:
// nothing here writes. The layout is that of qfiles.h in the game source.
#include "core/math.h"
#include "core/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct BspVertex {
    float position[3];
    float light[3];      // place in the light pictures: x, y, layer. Layer -1 uses the colour
    std::uint32_t color; // 0xAABBGGRR
    float st[2];         // place in the texture
};
struct BspSurface {
    std::uint32_t first = 0, count = 0; // in indices
    bool moves = false;                 // of a door and the like, always drawn
    bool sky = false;
    bool curved = false;                // a patch
    std::uint32_t shader = 0;           // in shaders
};
struct BspMap {
    static constexpr int light_size = 128;
    std::vector<BspVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<BspSurface> surfaces;
    std::vector<std::string> shaders; // names, such as "textures/common/caulk"
    std::vector<std::uint8_t> lights; // light_size x light_size x RGB each
    int light_count = 0;
    struct Node {
        float plane[4];
        std::int32_t child[2]; // negative is -(leaf + 1)
    };
    struct Leaf {
        std::int32_t cluster = -1;
        std::uint32_t first = 0, count = 0; // in leaf_surfaces
    };
    std::vector<Node> nodes;
    std::vector<Leaf> leaves;
    std::vector<std::uint32_t> leaf_surfaces;
    int clusters = 0, cluster_bytes = 0; // 0 without visibility data
    std::vector<std::uint8_t> vis;

    // The light in the air, for models that move. R_LoadLightGrid in tr_bsp.c
    float grid_origin[3] = {}, grid_size[3] = {64, 64, 128};
    int grid_count[3] = {};
    std::vector<std::uint8_t> grid; // empty when it does not fit

    float light_at(Vec3 place) const; // how bright a model is there, 0 to 1
    int cluster_at(Vec3 place) const; // -1 inside walls and outside the map
    bool sees(int from, int to) const;
    // What the game considers from a cluster. Everything for -1.
    // Without the sky.
    std::vector<std::uint32_t> visible_indices(int cluster) const;
};
// Hostile input: every number is checked.
Result<BspMap> parse_bsp(std::string_view data);

struct BspPortal {
    int clusters[2] = {};
    std::vector<Vec3> points;
};
Result<std::vector<BspPortal>> parse_portals(std::string_view text); // a .prt file

} // namespace spline
