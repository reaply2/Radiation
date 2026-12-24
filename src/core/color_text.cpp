#include "core/color_text.h"

#include <algorithm>
#include <cmath>

namespace spline {

namespace {
struct Color {
    float r, g, b;
    const char* name;
};
// g_color_table in q_math.c of both games.
constexpr Color table[text_color_count] = {
    {0, 0, 0, "Black"}, {1, 0, 0, "Red"}, {0, 1, 0, "Green"}, {1, 1, 0, "Yellow"}, {0, 0, 1, "Blue"}, {0, 1, 1, "Cyan"}, {1, 0, 1, "Pink"}, {1, 1, 1, "White"},
    {1, 0.5f, 0, "Orange"}, {0.5f, 0.5f, 0.5f, "Grey"}, {0.75f, 0.75f, 0.75f, "Light grey"}, {0.75f, 0.75f, 0.75f, "Light grey"}, {0, 0.5f, 0, "Dark green"}, {0.5f, 0.5f, 0, "Olive"}, {0, 0, 0.5f, "Dark blue"}, {0.5f, 0, 0, "Dark red"},
    {0.5f, 0.25f, 0, "Brown"}, {1, 0.6f, 0.1f, "Light orange"}, {0, 0.5f, 0.5f, "Teal"}, {0.5f, 0, 0.5f, "Purple"}, {0, 0.5f, 1, "Sky blue"}, {0.5f, 0, 1, "Violet"}, {0.2f, 0.6f, 0.8f, "Steel blue"}, {0.8f, 1, 0.8f, "Pale green"},
    {0, 0.4f, 0.2f, "Forest green"}, {1, 0, 0.2f, "Crimson"}, {0.7f, 0.1f, 0.1f, "Brick red"}, {0.6f, 0.2f, 0, "Rust"}, {0.8f, 0.6f, 0.2f, "Gold"}, {0.6f, 0.6f, 0.2f, "Khaki"}, {1, 1, 0.75f, "Cream"}, {1, 1, 0.5f, "Pale yellow"},
};
int index_of(char code) { return (code - '0') & (text_color_count - 1); } // ColorIndex in q_shared.h

// Q_IsColorString in q_shared.h. ET: Legacy wants a letter that can be seen.
bool code_at(std::string_view text, std::size_t at) {
    return at + 1 < text.size() && text[at] == '^' && text[at + 1] != '^' && text[at + 1] > ' ' && text[at + 1] < 127;
}
} // namespace

std::array<std::uint8_t, 3> text_color(char code) {
    const Color& c = table[index_of(code)];
    const auto byte = [](float v) { return static_cast<std::uint8_t>(std::lround(v * 255)); };
    return {byte(c.r), byte(c.g), byte(c.b)};
}

char text_color_code(int index) { return static_cast<char>('0' + std::clamp(index, 0, text_color_count - 1)); }
const char* text_color_name(int index) { return table[std::clamp(index, 0, text_color_count - 1)].name; }

std::vector<ColorRun> color_runs(std::string_view text) {
    std::vector<ColorRun> out;
    char code = 0;
    std::size_t start = 0;
    const auto end_at = [&](std::size_t at) {
        if (at > start) out.push_back({text.substr(start, at - start), code});
    };
    for (std::size_t i = 0; i < text.size();) {
        if (!code_at(text, i)) {
            ++i;
            continue;
        }
        end_at(i);
        code = text[i + 1];
        i += 2;
        start = i;
    }
    end_at(text.size());
    return out;
}

std::string without_colors(std::string_view text) {
    std::string out;
    for (const ColorRun& run : color_runs(text)) out += run.text;
    return out;
}

std::size_t insert_color(std::string& text, std::size_t from, std::size_t to, char code) {
    from = std::min(from, text.size()), to = std::min(to, text.size());
    if (from > to) std::swap(from, to);
    const bool marked = to > from;
    // Never between ^ and its letter.
    if (from > 0 && code_at(text, from - 1)) --from;
    if (to > 0 && code_at(text, to - 1)) ++to;
    if (marked) {
        // What follows keeps the colour that it had.
        char after = '7';
        for (std::size_t i = 0; i < to;) {
            if (code_at(text, i)) after = text[i + 1], i += 2;
            else ++i;
        }
        // Codes in the marked part would win over the new one.
        std::string part = without_colors(std::string_view(text).substr(from, to - from));
        if (to < text.size() && !code_at(text, to)) part += {'^', after};
        text.replace(from, to - from, part);
    }
    if (from >= 2 && code_at(text, from - 2)) from -= 2;
    if (code_at(text, from)) text[from + 1] = code;
    else text.insert(from, {'^', code});
    return from + 2;
}

} // namespace spline
