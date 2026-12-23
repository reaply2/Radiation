#pragma once
// Splits .map text into tokens the way q3map2 does (GetToken in
// tools/quake3/common/scriplib.cpp), and keeps the text between tokens.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct Token {
    std::string_view text; // without quotes
    std::string_view raw;  // with quotes
    std::string_view trivia; // spaces and comments before the token
    std::uint32_t line = 0;
    bool quoted = false;
    bool has_comment = false; // in trivia
    bool new_line = false;    // the token is on a later line than the one before

    bool is(std::string_view symbol) const { return !quoted && text == symbol; }
};

class Tokenizer {
public:
    enum class Status { token, end, unterminated_quote, unterminated_comment };

    explicit Tokenizer(std::string_view text) : text_(text) {}

    // At the end of the text, token.trivia holds whatever is left.
    Status next(Token& token);

    struct Position {
        std::size_t offset;
        std::uint32_t line;
    };
    Position position() const { return {offset_, line_}; }
    void seek(Position p) {
        offset_ = p.offset;
        line_ = p.line;
    }
    std::string_view text() const { return text_; }

private:
    std::string_view text_;
    std::size_t offset_ = 0;
    std::uint32_t line_ = 1;
};

// The comments inside a piece of trivia, each without surrounding spaces.
std::vector<std::string> collect_comments(std::string_view trivia);

} // namespace spline
