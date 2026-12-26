#pragma once
// Pictures of our own for surfaces that have none, because nobody sees them in
// the game: clip, caulk, triggers and so on. Colours and signs say what each does.
#include "vfs/image.h"
#include "vfs/shader_script.h"

#include <optional>

namespace spline {

// For names such as "textures/common/clip". Skies and fog get a picture too.
// Nothing for a surface that the game draws.
std::optional<Image> tool_picture(std::string_view name, const ShaderDef* shader, int side = 128);

} // namespace spline
