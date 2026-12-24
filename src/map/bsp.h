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
};
struct BspSurface {
    std::uint32_t first = 0, count = 0; // in indices
    bool moves = false;                 // of a door and the like, always drawn
};
struct BspMap {
    static constexpr int light_size = 128;
    std::vector<BspVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<BspSurface> surfaces;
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

    int cluster_at(Vec3 place) const; // -1 inside walls and outside the map
    bool sees(int from, int to) const;
    // What the game considers from a cluster. Everything for -1.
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
