#pragma once
#include <imgui.h>

#include <filesystem>

namespace spline {

// The look of the editor. Orange means selected, everywhere.
struct Look {
    bool contrast = false;    // black, white and clear borders
    bool safe_colors = false; // that people who are colour-blind can tell apart
    bool calm = false;        // nothing blinks
};
void apply_theme(float text_size, float display_scale, const Look& look = {});
void load_font(const std::filesystem::path& data_folder);
inline ImFont* code_font = nullptr; // for scripts. Null means the normal one

namespace colors { // apply_theme changes them
inline ImVec4 text{0.88f, 0.89f, 0.91f, 1}, quiet{0.58f, 0.61f, 0.66f, 1}, accent{0.30f, 0.62f, 0.85f, 1}, selected{0.95f, 0.60f, 0.22f, 1},
    good{0.42f, 0.76f, 0.48f, 1}, warning{0.94f, 0.76f, 0.32f, 1}, bad{0.95f, 0.42f, 0.38f, 1};
}

// Dimmed text with a tooltip that explains the thing before it.
void help_marker(const char* text);
// A tooltip after a short rest of the mouse.
void tooltip(const char* text);

} // namespace spline
