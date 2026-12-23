#include "map/tokenizer.h"

namespace spline {
namespace {

bool is_space(char c) { return static_cast<unsigned char>(c) <= 32; }

// Length of the comment that starts at the offset. 0 for none, npos when a
// block comment never ends. A line comment stops before the line break.
std::size_t comment_length(std::string_view text, std::size_t at) {
    const char c = text[at];
    const char d = at + 1 < text.size() ? text[at + 1] : '\0';
    if (c == ';' || c == '#' || (c == '/' && d == '/')) {
        const std::size_t end = text.find('\n', at);
        return (end == std::string_view::npos ? text.size() : end) - at;
    }
    if (c == '/' && d == '*') {
        const std::size_t end = text.find("*/", at + 2);
        return end == std::string_view::npos ? std::string_view::npos : end + 2 - at;
    }
    return 0;
}

} // namespace

Tokenizer::Status Tokenizer::next(Token& token) {
    const std::size_t start = offset_;
    const std::uint32_t start_line = line_;
    const auto count_lines = [this](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i) line_ += text_[i] == '\n';
    };
    token.has_comment = false;
    while (offset_ < text_.size()) {
        if (is_space(text_[offset_])) {
            line_ += text_[offset_++] == '\n';
            continue;
        }
        const std::size_t comment = comment_length(text_, offset_);
        if (comment == std::string_view::npos) return Status::unterminated_comment;
        if (comment == 0) break;
        token.has_comment = true;
        count_lines(offset_, offset_ + comment);
        offset_ += comment;
    }
    token.trivia = text_.substr(start, offset_ - start);
    token.line = line_;
    token.new_line = line_ != start_line;
    if (offset_ >= text_.size()) {
        token.text = token.raw = {};
        token.quoted = false;
        return Status::end;
    }
    const std::size_t begin = offset_;
    token.quoted = text_[begin] == '"';
    if (token.quoted) {
        const std::size_t end = text_.find('"', begin + 1);
        if (end == std::string_view::npos) return Status::unterminated_quote;
        count_lines(begin, end);
        offset_ = end + 1;
        token.raw = text_.substr(begin, offset_ - begin);
        token.text = token.raw.substr(1, token.raw.size() - 2);
    } else {
        while (offset_ < text_.size() && !is_space(text_[offset_]) && text_[offset_] != ';') ++offset_;
        token.raw = token.text = text_.substr(begin, offset_ - begin);
    }
    return Status::token;
}

std::vector<std::string> collect_comments(std::string_view trivia) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at < trivia.size();) {
        const std::size_t length = is_space(trivia[at]) ? 0 : comment_length(trivia, at);
        if (length == 0) {
            ++at;
            continue;
        }
        if (length == std::string_view::npos) break;
        std::string_view comment = trivia.substr(at, length);
        while (!comment.empty() && is_space(comment.back())) comment.remove_suffix(1);
        out.emplace_back(comment);
        at += length;
    }
    return out;
}

} // namespace spline
