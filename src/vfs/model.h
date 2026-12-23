#pragma once
// Reads MD3 and MDC models, first frame only. Input is hostile.
#include "core/math.h"
#include "core/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct Model {
    struct Vertex {
        std::array<float, 3> position;
        std::array<float, 3> normal;
        std::array<float, 2> uv;
    };
    struct Surface {
        std::string shader; // as in the game, such as "models/mapobjects/tank/hull"
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices; // three per triangle, counter-clockwise from outside
    };
    std::vector<Surface> surfaces;
    Aabb bounds;
};

Result<Model> parse_model(std::string_view data);

} // namespace spline
