#pragma once
#include "map/document.h"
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

} // namespace spline
