#pragma once
// Trees, bushes, grass and rocks to put on the ground. The game has pictures of
// leaves and bark, but not the models, because they are baked into its maps. So
// these are our own shapes, which use the pictures of the installed game.
#include "vfs/model.h"

#include <span>

namespace spline {

struct Plant {
    enum class Group { trees, dry, snow, bushes, grass, rocks };
    const char* file;  // below plant_folder
    const char* name;  // for people
    Group group;
    double space;      // usual distance to another one
    std::span<const char* const> pictures; // files of the game, without them it cannot be shown
};
constexpr std::string_view plant_folder = "models/spline/";
std::span<const Plant> plants();
const Plant* find_plant(std::string_view file); // "models/spline/oak_1.md3" in small letters
Model make_plant(const Plant& plant); // always the same
const char* to_string(Plant::Group group);

} // namespace spline
