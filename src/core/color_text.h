#pragma once
// Colours in the texts of the game: ^1 and what follows it is red. Both games
// have the same table.
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

constexpr int text_color_count = 32;
std::array<std::uint8_t, 3> text_color(char code); // red, green, blue of the letter behind ^
char text_color_code(int index);                   // 0 to 31
const char* text_color_name(int index);

struct ColorRun {
    std::string_view text;
    char code = 0; // 0 where no colour was chosen yet
};
// The parts of one colour, without the codes. They point into the text.
std::vector<ColorRun> color_runs(std::string_view text);
std::string without_colors(std::string_view text);

// Colours the marked part, or what follows the place when nothing is marked. A
// code that stands there already is replaced. Gives the place behind the code.
std::size_t insert_color(std::string& text, std::size_t from, std::size_t to, char code);

} // namespace spline
