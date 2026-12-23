#include "core/platform.h"
#include "core/profile.h"
#include "map/io.h"
#include "map/tokenizer.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace spline {
namespace {

constexpr std::size_t max_token = 1023; // MAXTOKEN in q3map2, minus the terminator
constexpr int max_patch_size = 31;      // MAX_PATCH_SIZE in q3map2.h
constexpr std::string_view layer_mark = "//@$&";

bool parse_number(const Token& token, double& out) {
    std::string_view text = token.text;
    if (text.starts_with('+')) text.remove_prefix(1);
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc() && end == text.data() + text.size() && std::isfinite(out);
}

bool parse_int(std::string_view text, std::int32_t& out) {
    if (text.starts_with('+')) text.remove_prefix(1);
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc() && end == text.data() + text.size();
}


std::string_view trim(std::string_view text) {
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= 32) text.remove_prefix(1);
    while (!text.empty() && static_cast<unsigned char>(text.back()) <= 32) text.remove_suffix(1);
    return text;
}

// Thrown inside one block only. parse_block catches it and keeps the raw text.
struct BadBlock {
    std::string reason;
    std::uint32_t line;
};

class Parser {
public:
    Parser(std::string text, std::string_view file_name) : name_(file_name) {
        map_.text->file = std::move(text);
        tokens_ = Tokenizer(map_.text->file);
    }

    Result<ParsedMap> run() {
        const std::string_view text = tokens_.text();
        const std::size_t first_break = text.find('\n');
        if (first_break != std::string_view::npos && first_break > 0 && text[first_break - 1] == '\r') map_.newline = "\r\n";
        if (text.starts_with("\xEF\xBB\xBF")) {
            return Error{ErrorCode::unsupported, "the file starts with a UTF-8 byte order mark, which the map compiler cannot read.",
                         name_, "Save it as plain text without a byte order mark."};
        }
        Token token;
        for (;;) {
            if (!next(token)) return failure_;
            if (at_end_) {
                map_.tail = take_layers(token.trivia);
                break;
            }
            if (!token.is("{")) {
                return error(token.line, "expected \"{\" to start an entity, but found \"" + shorten(token.text) + "\".");
            }
            Entity& entity = map_.entities.emplace_back();
            entity.id = map_.next_id++;
            entity.lead = take_layers(token.trivia);
            entity.layer = layer_;
            if (!parse_entity(entity)) return failure_;
        }
        check_whole_map();
        return ParsedMap{std::move(map_), std::move(diagnostics_)};
    }

private:
    static std::string shorten(std::string_view text) {
        return text.size() <= 40 ? std::string(text) : std::string(text.substr(0, 40)) + "...";
    }

    Error error(std::uint32_t line, std::string message) {
        return {ErrorCode::corrupt, std::move(message), std::string(name_) + ":" + std::to_string(line),
                "Fix that line in a text editor, or open a backup."};
    }

    void report(Severity severity, std::uint32_t line, ObjectId object, std::string message) {
        if (diagnostics_.size() < 1000) diagnostics_.push_back({severity, std::move(message), line, object});
    }

    // False when the text is broken. Sets at_end_ at the end of the file.
    bool next(Token& token) {
        const std::uint32_t line = tokens_.position().line;
        switch (tokens_.next(token)) {
        case Tokenizer::Status::token:
            at_end_ = false;
            if (token.text.size() > max_token && !warned_token_) {
                warned_token_ = true;
                report(Severity::error, token.line, 0, "This value is longer than 1,023 characters, so the map compiler will stop here.");
            }
            return true;
        case Tokenizer::Status::end: at_end_ = true; return true;
        case Tokenizer::Status::unterminated_quote: failure_ = error(line, "a quote is opened but never closed."); return false;
        case Tokenizer::Status::unterminated_comment: failure_ = error(line, "a /* comment is never closed."); return false;
        }
        return false;
    }

    // Applies NetRadiant's layer lines. They stay in the text.
    std::string_view take_layers(std::string_view trivia) {
        if (trivia.find(layer_mark) == std::string_view::npos) return trivia;
        for (std::size_t at = 0; at < trivia.size();) {
            const std::size_t end = std::min(trivia.find('\n', at), trivia.size());
            const std::string_view line = trim(trivia.substr(at, end - at));
            if (const int number = layer_number(line); number >= 0) layer_ = number;
            else if (line.starts_with(layer_mark)) define_layer(line);
            at = end + 1;
        }
        return trivia;
    }

    void define_layer(std::string_view line) {
        Tokenizer tokens(line.substr(layer_mark.size()));
        Token word, value;
        if (tokens.next(word) != Tokenizer::Status::token || tokens.next(value) != Tokenizer::Status::token) return;
        // Definitions count only at the top, before the first entity.
        if (!word.is("layerdef") || map_.entities.size() != 1 || map_.entities[0].lead) return;
        Layer layer;
        layer.name = value.text;
        for (int* number : {&layer.parent, &layer.color[0], &layer.color[1], &layer.color[2]}) {
            std::int32_t parsed = 0;
            if (tokens.next(value) != Tokenizer::Status::token || !parse_int(value.text, parsed)) return;
            *number = parsed;
        }
        map_.layers.push_back(std::move(layer));
    }

    bool parse_entity(Entity& entity) {
        Token token;
        for (;;) {
            if (!next(token)) return false;
            if (at_end_) {
                failure_ = error(token.line, "the file ends inside an entity. A \"}\" is missing.");
                return false;
            }
            if (token.is("}")) {
                entity.tail = take_layers(token.trivia);
                return true;
            }
            if (token.is("{")) {
                auto primitive = std::make_shared<Primitive>();
                primitive->id = map_.next_id++;
                primitive->lead = take_layers(token.trivia);
                primitive->layer = layer_;
                if (!parse_block(*primitive, token)) return false;
                entity.primitives.push_back(std::move(primitive));
                continue;
            }
            KeyValue kv;
            kv.lead = take_layers(token.trivia);
            kv.key = token.text;
            const char* begin = token.raw.data();
            const std::uint32_t line = token.line;
            if (!next(token)) return false;
            if (at_end_ || token.is("}") || token.is("{")) {
                failure_ = error(line, "the key \"" + shorten(kv.key) + "\" has no value.");
                return false;
            }
            if (token.new_line) {
                report(Severity::error, line, entity.id, "The value of \"" + shorten(kv.key) + "\" is on another line. The map compiler needs both on one line.");
            }
            if (token.has_comment) {
                for (const std::string& comment : collect_comments(token.trivia)) kv.comment += (kv.comment.empty() ? "" : " ") + comment;
            }
            if (!entity.primitives.empty()) kv.after = entity.primitives.back()->id;
            kv.value = token.text;
            kv.raw = {begin, static_cast<std::size_t>(token.raw.data() + token.raw.size() - begin)};
            entity.keys.push_back(std::move(kv));
        }
    }

    bool parse_block(Primitive& primitive, const Token& open) {
        const auto start = tokens_.position();
        const auto set_raw = [&] {
            const char* begin = open.raw.data();
            primitive.raw = {begin, static_cast<std::size_t>(tokens_.text().data() + tokens_.position().offset - begin)};
        };
        try {
            parse_block_contents(primitive);
            set_raw();
            return true;
        } catch (const BadBlock& bad) {
            tokens_.seek(start);
            Token token;
            for (int depth = 1; depth > 0;) {
                if (!next(token)) return false;
                if (at_end_) {
                    failure_ = error(open.line, "this block is never closed. A \"}\" is missing.");
                    return false;
                }
                if (token.is("{")) ++depth;
                else if (token.is("}")) --depth;
            }
            set_raw();
            primitive.data = RawBlock{primitive.raw, bad.reason};
            report(Severity::warning, bad.line, primitive.id, "This block is kept as it is and cannot be edited: " + bad.reason);
            return true;
        }
    }

    // The helpers below throw BadBlock, which parse_block turns into a RawBlock.
    void need(Token& token) {
        if (!next(token)) throw BadBlock{"a quote or comment is never closed.", tokens_.position().line};
        if (at_end_) throw BadBlock{"the file ends here.", token.line};
        if (token.has_comment) {
            for (std::string& comment : collect_comments(token.trivia)) comments_.push_back(std::move(comment));
        }
    }
    void expect(std::string_view symbol) {
        Token token;
        need(token);
        if (!token.is(symbol)) bad(token, "expected \"" + std::string(symbol) + "\"");
    }
    [[noreturn]] void bad(const Token& token, const std::string& message) {
        throw BadBlock{message + ", but found \"" + shorten(token.text) + "\".", token.line};
    }
    double number(Token& token) {
        double value = 0;
        need(token);
        if (!parse_number(token, value)) bad(token, "expected a number");
        return value;
    }
    double number() {
        Token token;
        return number(token);
    }
    ShaderId shader() {
        Token token;
        need(token);
        if (token.is("(") || token.is(")") || token.is("{") || token.is("}")) bad(token, "expected a texture name");
        return map_.shaders.intern(token.text);
    }
    void pair_from(const Token& key, std::vector<std::pair<std::string, std::string>>& out) {
        Token value;
        need(value);
        if (value.is("{") || value.is("}") || value.is("(") || value.new_line) bad(value, "expected a value for \"" + shorten(key.text) + "\"");
        out.emplace_back(std::string(key.text), std::string(value.text));
    }

    void parse_block_contents(Primitive& primitive) {
        comments_.clear();
        Token token;
        need(token);
        if (token.is("(")) {
            Brush brush;
            parse_faces(brush, token, false);
            primitive.data = std::move(brush);
        } else if (token.is("brushDef")) {
            expect("{");
            Brush brush;
            brush.format = FaceFormat::brush_primitives;
            need(token);
            while (!token.is("(") && !token.is("}")) {
                pair_from(token, brush.keys);
                need(token);
            }
            parse_faces(brush, token, true);
            expect("}");
            take_comments(brush, brush.faces.size());
            primitive.data = std::move(brush);
        } else if (token.is("patchDef2")) {
            primitive.data = parse_patch(primitive.id);
        } else if (token.is("}")) {
            throw BadBlock{"the block is empty.", token.line};
        } else {
            throw BadBlock{"\"" + shorten(token.text) + "\" is not a block type that ET maps use.", token.line};
        }
    }

    void take_comments(Brush& brush, std::size_t before_face) {
        for (std::string& comment : comments_) brush.comments.emplace_back(static_cast<std::uint32_t>(before_face), std::move(comment));
        comments_.clear();
    }

    // token is the first "(" and ends as the closing "}".
    void parse_faces(Brush& brush, Token& token, bool primitives) {
        bool detected = primitives;
        while (!token.is("}")) {
            if (!token.is("(")) bad(token, "expected \"(\"");
            Face face;
            for (std::size_t i = 0; i < 3; ++i) {
                if (i > 0) expect("(");
                face.points[i] = {number(), number(), number()};
                expect(")");
            }
            if (primitives) {
                expect("(");
                for (std::size_t row = 0; row < 2; ++row) {
                    expect("(");
                    for (std::size_t column = 0; column < 3; ++column) face.tex[row * 3 + column] = number();
                    expect(")");
                }
                expect(")");
            }
            face.shader = shader();
            if (!primitives) {
                need(token);
                const FaceFormat format = token.is("[") ? FaceFormat::valve220 : FaceFormat::quake;
                if (detected && format != brush.format) bad(token, "the sides use different texture formats");
                brush.format = format;
                detected = true;
                if (format == FaceFormat::valve220) {
                    for (std::size_t axis = 0; axis < 2; ++axis) {
                        if (axis > 0) expect("[");
                        for (std::size_t i = 0; i < 4; ++i) face.tex[axis * 4 + i] = number();
                        expect("]");
                    }
                    for (std::size_t i = 8; i < 11; ++i) face.tex[i] = number();
                } else {
                    if (!parse_number(token, face.tex[0])) bad(token, "expected a number");
                    for (std::size_t i = 1; i < 5; ++i) face.tex[i] = number();
                }
            }
            need(token);
            face.has_flags = !token.new_line && !token.is("}") && !token.is("(");
            if (face.has_flags) {
                for (std::size_t i = 0; i < 3; ++i) {
                    if (i > 0) need(token);
                    if (!parse_int(token.text, face.flags[i])) bad(token, "expected a whole number");
                }
                need(token);
            }
            brush.faces.push_back(face);
            // The last token read belongs to the next side, and so do the
            // comments right before it. Comments inside this side stay with it.
            std::vector<std::string> after;
            if (token.has_comment) {
                after = collect_comments(token.trivia);
                comments_.resize(comments_.size() - after.size());
            }
            take_comments(brush, brush.faces.size() - 1);
            comments_ = std::move(after);
        }
        take_comments(brush, brush.faces.size());
        if (brush.faces.empty()) throw BadBlock{"the brush has no sides.", token.line};
    }

    Patch parse_patch(ObjectId id) {
        Patch patch;
        Token token;
        expect("{");
        patch.shader = shader();
        expect("(");
        std::int32_t size[2] = {};
        for (std::int32_t& value : size) {
            need(token);
            if (!parse_int(token.text, value) || value < 1 || value > 1024) bad(token, "expected a patch size");
        }
        patch.width = size[0];
        patch.height = size[1];
        for (double& value : patch.extra) value = number();
        expect(")");
        const std::uint32_t line = token.line;
        expect("(");
        for (int x = 0; x < patch.width; ++x) {
            expect("(");
            for (int y = 0; y < patch.height; ++y) {
                expect("(");
                PatchPoint point;
                point.position = {number(), number(), number()};
                point.s = number();
                point.t = number();
                expect(")");
                patch.points.push_back(point);
            }
            expect(")");
        }
        expect(")");
        need(token);
        while (!token.is("}")) {
            pair_from(token, patch.keys);
            need(token);
        }
        expect("}");
        patch.comments = std::move(comments_);
        comments_.clear();
        const auto odd = [](int n) { return n >= 3 && n % 2 == 1 && n <= max_patch_size; };
        if (!odd(patch.width) || !odd(patch.height)) {
            report(Severity::error, line, id,
                   "This patch is " + std::to_string(patch.width) + " by " + std::to_string(patch.height) +
                       " points. The map compiler needs odd sizes from 3 to 31.");
        }
        return patch;
    }

    void check_whole_map() {
        // q3map2 takes the format of the first brush and reads all others the same way.
        const Primitive* first = nullptr;
        for (const Entity& entity : map_.entities) {
            for (const PrimitivePtr& p : entity.primitives) {
                const Brush* brush = p->brush();
                if (!brush) continue;
                if (!first) {
                    first = p.get();
                    map_.brush_format = brush->format;
                } else if (brush->format != map_.brush_format) {
                    report(Severity::error, 0, p->id, "This map mixes brush formats. The map compiler reads every brush in the format of the first one.");
                    return;
                }
            }
        }
    }

    std::string name_;
    MapContent map_;
    Tokenizer tokens_{std::string_view()};
    std::vector<Diagnostic> diagnostics_;
    std::vector<std::string> comments_; // found inside the current block
    Error failure_;
    int layer_ = 0;
    bool at_end_ = false;
    bool warned_token_ = false;
};

} // namespace

Result<ParsedMap> parse_map(std::string text, std::string_view file_name) {
    SPLINE_ZONE("parse_map");
    if (text.size() > max_map_file_size) {
        return Error{ErrorCode::too_large, "the map is larger than 512 MB.", std::string(file_name), ""};
    }
    return Parser(std::move(text), file_name).run();
}

} // namespace spline
