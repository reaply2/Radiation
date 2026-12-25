#pragma once
// Makes what q3map2 and the game need to blend two textures on a patch: a
// small picture that says where, and shaders that mix them. Ground also gets
// shaders without a second texture, because light is only smooth from patch to
// patch where the shader asks for it.
#include "map/terrain.h"
#include "vfs/shader_index.h"

#include <functional>
#include <map>

namespace spline {

struct BlendFiles {
    std::string shader;                         // for scripts/, empty when nothing is blended
    std::map<std::string, std::string> pictures; // by name below the game folder
    std::vector<std::string> notes;
    bool smooth = false; // some shader asks for smooth light
};
struct BlendSource {
    std::string image; // what the game draws, such as "textures/temperate_sd/grass.tga"
    std::vector<std::string> parameters; // its surfaceparm lines, for steps and the like
    bool plain = true; // solid and still, so that a smooth shader can stand in for it
    bool holes = false; // the picture has see-through parts
};
// Changes the map, so give it a copy that only the compiler sees.
BlendFiles prepare_blends(MapContent& map, const std::function<BlendSource(const std::string& texture)>& look_up);
std::function<BlendSource(const std::string&)> look_up_in(std::shared_ptr<const Vfs> vfs, const ShaderIndex* shaders);

// Skies whose light the user changed (map/sky.h) get a copy of their shader. Each copy
// says in a comment what it is a copy of. Gives the text for scripts/.
constexpr std::string_view copy_mark = "// copy of ";
std::string prepare_skies(MapContent& map, const ShaderIndex* shaders, std::vector<std::string>& notes);

// Many models of the game take their light from lamps nearby as they move, with
// "rgbGen lightingDiffuse". As a part of the map they would be black: RB_CalcDiffuseColor in
// tr_shade_calc.c uses the light of the entity, which the world and brush entities do
// not have. So they get a copy that uses the light of the compiler, with the key _remap.
std::string prepare_models(MapContent& map, const Vfs& vfs, const ShaderIndex& shaders);

} // namespace spline
