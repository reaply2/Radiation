#pragma once
// Reads scripts/*.shader, as far as a preview needs it.
#include "core/result.h"

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

enum class BlendMode { none, alpha, add, filter, other };

// One "tcMod" line, or several of them combined.
struct TexMotion {
    std::array<double, 2> scale{1, 1};
    std::array<double, 2> scroll{0, 0}; // per second
    double rotate = 0;                  // degrees per second
    bool moves() const { return scroll[0] != 0 || scroll[1] != 0 || rotate != 0; }
};

struct ShaderStage {
    std::string map; // may be "$lightmap", "$whiteimage", or "-" for the shader's own name
    BlendMode blend = BlendMode::none;
    double alpha_above = -1; // draw only pixels above this alpha. -1 draws all
    bool alpha_below = false; // the other way round
    bool clamp = false;
    bool environment = false;
    TexMotion motion;
};

struct ShaderDef {
    std::string name; // as written
    std::string editor_image;
    double opacity = 1; // qer_trans
    bool two_sided = false;
    bool nodraw = false, sky = false, fog = false;
    std::vector<ShaderStage> stages;
    std::uint32_t line = 0;
    std::string_view text; // the block in the script, with its braces

    // The stage that shows best what the surface looks like, or null.
    const ShaderStage* main_stage() const;
};

struct ShaderScript {
    std::shared_ptr<const std::string> text; // the views point into it
    std::vector<ShaderDef> shaders;
};
Result<ShaderScript> parse_shader_script(std::string text);

} // namespace spline
