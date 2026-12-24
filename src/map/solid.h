#pragma once
// Makes models solid. The game only draws a misc_model (SP_misc_model in
// g_misc.c frees it), so players walk through it. The key "_solid" on it asks
// for a shape, and compiling adds simple brushes that nobody sees in its place:
//   shape  a few solids that follow the model, such as seat, back and legs
//   box    one box around it
// Compared with the flag 2 of q3map2, which makes a brush of each triangle
// (ClipModel in model.cpp), that is smooth to walk along and cheap for the game.
#include "map/shapes.h"
#include "vfs/model.h"
#include "vfs/shader_index.h"

#include <memory>

namespace spline {

constexpr const char* model_solid_key = "_solid";
enum class Solidity { none, shape, box };
Solidity solidity_of(const Entity& entity); // none for everything that is no model of the world

// Leaves are not solid, and nothing whose shader says so.
bool is_soft(const ShaderIndex* shaders, std::string_view shader);
std::string model_file(const Vfs& vfs, const std::string& name); // or an empty string
// In the space of the model, but with its scale. At most 12 of them.
std::vector<Brush> solid_parts(const Model& model, Vec3 scale, bool one_box, const std::vector<bool>& soft_surfaces, ShaderId shader);

// For the copy of a map that goes to the compiler or to the bots. Gives how many models became solid.
std::size_t add_solids(MapContent& map, const Vfs& vfs, const ShaderIndex& shaders, std::vector<std::string>* notes = nullptr);
bool has_solids(const MapContent& map);

} // namespace spline
