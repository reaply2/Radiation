#pragma once
// The light that comes from a sky. It belongs to the shader of the sky, which
// the user cannot change, so changes are kept in keys of the world:
//   _sky_light_1  "<texture> <sun> <r> <g> <b> <amount> <direction> <height> <softness> <other suns> <sky> <own colour> <r> <g> <b> <glow>"
// and so on for other skies. The compiler and the game get a copy of the shader
// with these lines in it. The lines are those of q3map2, see ParseShaderFile in shaders.cpp.
#include "map/edit.h"

#include <array>
#include <optional>

namespace spline {

struct SkyLight {
    std::string texture; // as on a brush, such as "skies/sd_siwa"
    bool sun = false;
    std::array<double, 3> sun_color{1, 1, 1};
    double sun_amount = 100;             // 100 is a fairly bright sun
    double direction = 0, height = 45;   // degrees of where the sun stands: 0 is east, 90 north. Height 90 is above
    double softness = 0;                 // degrees. Shadows get soft edges
    bool other_suns = false;             // keep the weaker suns of the shader
    double sky = 0;                      // from all sides, q3map_skylight
    bool own_color = false;              // instead of that of the picture
    std::array<double, 3> sky_color{1, 1, 1};
    double glow = 0;                     // of the surfaces, q3map_surfacelight
    friend bool operator==(const SkyLight&, const SkyLight&) = default;
};
struct SkyShader {
    SkyLight light;
    int suns = 0;
};
// What the text of a shader says. The strongest sun is the sun.
SkyShader read_sky(std::string texture, std::string_view shader);
// The same shader with other light. `shader` and the result are the block with its braces.
std::string change_sky(std::string_view shader, const SkyLight& light);

std::vector<SkyLight> sky_lights(const MapContent& map); // those that were changed
Status set_sky_light(MapEdit& edit, const SkyLight& light);
Status reset_sky_light(MapEdit& edit, std::string_view texture);

Vec3 sun_way(double direction, double height); // from the ground to the sun

} // namespace spline
