#pragma once
// Reads MD3 and MDC models, first frame only. Input is hostile.
#include "core/math.h"
#include "core/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

class Vfs;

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
        std::string name; // skins use it
    };
    std::vector<Surface> surfaces;
    Aabb bounds;
};

Result<Model> parse_model(std::string_view data);
std::string write_model(const Model& model); // as MD3, which reaches 511 units to each side

// A model without pictures of its own gets them from a .skin file next to it,
// as the crates of engineers do. The game does so with the key "skin".
void wear_skin(Model& model, std::string_view skin);
void dress_model(const Vfs& vfs, std::string_view name, Model& model);

} // namespace spline
