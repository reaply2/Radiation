#pragma once
#include "map/check.h"
#include "vfs/shader_index.h"

namespace spline {

struct MissingAsset {
    std::string name;
    bool model = false; // otherwise a texture
    bool has_shader = false; // a script names it, but none of its pictures exist
    std::size_t uses = 0;
    ObjectId object = 0; // the first one that uses it
};

// Textures and models that the map names but the game cannot find.
std::vector<MissingAsset> find_missing_assets(const MapContent& map, const Vfs& vfs, const ShaderIndex& shaders);

// Things made of brushes that nobody can see in the game, because all their
// textures are a sky or are not drawn. Those that are invisible on purpose,
// such as areas and clip brushes, are left out.
std::vector<MapProblem> find_unseen(const MapContent& map, const ShaderIndex& shaders);

// Textures with more layers than the game has room for.
std::vector<MapProblem> find_heavy_shaders(const MapContent& map, const ShaderIndex& shaders);

} // namespace spline
