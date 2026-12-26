#pragma once
// Sorts what the game has by what it shows, and gives names of folders that
// people can read. The game has no such order: everything comes from the names,
// and for surfaces also from the material that steps sound like.
#include "vfs/shader_script.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace spline {

struct AssetGroup {
    const char* name;
    const char* help;
};
// In the order to show them. The last one holds what fits nowhere else.
std::span<const AssetGroup> texture_groups();
std::span<const AssetGroup> model_groups();
std::span<const AssetGroup> sound_groups();
// An index into the list above. Names in lower case with forward slashes.
std::uint8_t texture_group(std::string_view name, const ShaderDef* shader);
std::uint8_t model_group(std::string_view name);
std::uint8_t sound_group(std::string_view name);

// "egypt_walls_sd" becomes "Egypt walls".
std::string folder_title(std::string_view folder);

} // namespace spline
