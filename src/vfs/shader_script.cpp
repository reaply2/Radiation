#include "vfs/shader_script.h"

#include "core/platform.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace spline {
namespace {

// The rules of COM_ParseExt (q_shared.c in both games): words end at white
// space, quotes group, and comments are // and /* */.
class Words {
public:
    explicit Words(std::string_view text) : text_(text) {}

    // False at the end. With same_line it also stops before a line break.
    bool next(std::string_view& word, bool same_line = false) {
        for (;;) {
            if (at_ >= text_.size()) return false;
            const char c = text_[at_];
            const std::string_view rest = text_.substr(at_);
            if (static_cast<unsigned char>(c) <= 32) {
                if (c == '\n') {
                    if (same_line) return false;
                    ++line_;
                }
                ++at_;
            } else if (rest.starts_with("//")) {
                at_ = std::min(text_.find('\n', at_), text_.size());
            } else if (rest.starts_with("/*")) {
                const std::size_t end = text_.find("*/", at_ + 2);
                const std::size_t stop = end == std::string_view::npos ? text_.size() : end + 2;
                line_ += static_cast<std::uint32_t>(std::count(text_.begin() + static_cast<std::ptrdiff_t>(at_), text_.begin() + static_cast<std::ptrdiff_t>(stop), '\n'));
                at_ = stop;
            } else {
                break;
            }
        }
        start_ = at_;
        quoted_ = text_[at_] == '"';
        if (quoted_) {
            const std::size_t end = std::min(text_.find('"', at_ + 1), text_.size());
            word = text_.substr(at_ + 1, end - at_ - 1);
            line_ += static_cast<std::uint32_t>(std::count(word.begin(), word.end(), '\n'));
            at_ = std::min(end + 1, text_.size());
        } else {
            while (at_ < text_.size() && static_cast<unsigned char>(text_[at_]) > 32) ++at_;
            word = text_.substr(start_, at_ - start_);
            // Braces keep their meaning at the end of a line, because the game finds
            // the end of a shader by counting them (SkipBracedSection).
            if (same_line && (word == "{" || word == "}")) {
                at_ = start_;
                return false;
            }
        }
        return true;
    }
    void skip_line() {
        std::string_view word;
        while (next(word, true)) {}
    }
    std::size_t start() const { return start_; }
    std::size_t end() const { return at_; }
    std::uint32_t line() const { return line_; }
    bool quoted() const { return quoted_; }

private:
    std::string_view text_;
    std::size_t at_ = 0, start_ = 0;
    std::uint32_t line_ = 1;
    bool quoted_ = false;
};

double to_number(std::string_view word) {
    if (word.starts_with('+')) word.remove_prefix(1);
    double value = 0;
    std::from_chars(word.data(), word.data() + word.size(), value);
    return std::isfinite(value) ? value : 0;
}

BlendMode blend_mode(std::string_view source, std::string_view target) {
    if (iequals(source, "GL_ONE") && iequals(target, "GL_ZERO")) return BlendMode::none;
    if (iequals(source, "GL_ONE") && iequals(target, "GL_ONE")) return BlendMode::add;
    if (iequals(source, "GL_SRC_ALPHA") && iequals(target, "GL_ONE_MINUS_SRC_ALPHA")) return BlendMode::alpha;
    if (iequals(source, "GL_SRC_ALPHA") && iequals(target, "GL_ONE")) return BlendMode::add;
    if ((iequals(source, "GL_DST_COLOR") && iequals(target, "GL_ZERO")) || (iequals(source, "GL_ZERO") && iequals(target, "GL_SRC_COLOR"))) return BlendMode::filter;
    return BlendMode::other;
}

// Reads one stage. The opening brace is already read. False at the end of the text.
bool read_stage(Words& words, ShaderStage& stage) {
    std::string_view word, value, second;
    while (words.next(word)) {
        if (word == "}") return true;
        const auto argument = [&](std::string_view& out) { return words.next(out, true); };
        if (iequals(word, "map") || iequals(word, "clampmap")) {
            if (argument(value)) stage.map = value;
            stage.clamp = iequals(word, "clampmap");
        } else if (iequals(word, "animmap")) {
            if (argument(value) && argument(value)) stage.map = value; // the speed, then the first picture
        } else if (iequals(word, "blendfunc")) {
            if (argument(value)) {
                if (iequals(value, "add")) stage.blend = BlendMode::add;
                else if (iequals(value, "filter")) stage.blend = BlendMode::filter;
                else if (iequals(value, "blend")) stage.blend = BlendMode::alpha;
                else if (argument(second)) stage.blend = blend_mode(value, second);
            }
        } else if (iequals(word, "alphafunc")) {
            if (argument(value)) { // NameToAFunc in tr_shader.c
                if (iequals(value, "GT0")) stage.alpha_above = 0;
                else if (iequals(value, "LT128")) stage.alpha_above = 0.5, stage.alpha_below = true;
                else if (iequals(value, "GE128")) stage.alpha_above = 0.5;
            }
        } else if (iequals(word, "rgbgen")) {
            if (argument(value)) stage.vertex_light = iequals(value, "vertex") || iequals(value, "exactvertex") || iequals(value, "lightingdiffuse") || iequals(value, "oneminusvertex");
            std::string_view c[4];
            if (iequals(value, "const") && argument(c[0]) && c[0] == "(" && argument(c[1]) && argument(c[2]) && argument(c[3])) for (std::size_t i = 0; i < 3; ++i) stage.color[i] = std::clamp(to_number(c[i + 1]), 0.0, 1.0);
        } else if (iequals(word, "tcgen")) {
            if (argument(value)) stage.environment = iequals(value, "environment");
        } else if (iequals(word, "tcmod")) {
            if (argument(value)) {
                std::string_view a, b;
                if (iequals(value, "scale") && argument(a) && argument(b)) {
                    stage.motion.scale[0] *= to_number(a);
                    stage.motion.scale[1] *= to_number(b);
                } else if (iequals(value, "scroll") && argument(a) && argument(b)) {
                    stage.motion.scroll[0] += to_number(a);
                    stage.motion.scroll[1] += to_number(b);
                } else if (iequals(value, "rotate") && argument(a)) {
                    stage.motion.rotate += to_number(a);
                }
            }
        }
        words.skip_line();
    }
    return false;
}

} // namespace

const ShaderStage* ShaderDef::main_stage() const {
    const auto usable = [](const ShaderStage& s) { return !s.map.empty() && (s.map == "-" || (s.map[0] != '$' && s.map[0] != '*')) && !s.environment; };
    const auto it = std::find_if(stages.begin(), stages.end(), usable);
    return it == stages.end() ? nullptr : &*it;
}

std::array<double, 3> ShaderDef::tint() const {
    std::array<double, 3> out{1, 1, 1};
    for (const ShaderStage& s : stages) {
        if (s.blend != BlendMode::filter || !iequals(s.map, "$whiteimage")) continue;
        // Both sides of the thing are drawn over each other when neither is left out.
        for (std::size_t i = 0; i < 3; ++i) out[i] *= two_sided ? s.color[i] * s.color[i] : s.color[i];
    }
    return out;
}

bool ShaderDef::self_lit() const {
    return !stages.empty() && std::none_of(stages.begin(), stages.end(), [](const ShaderStage& s) { return s.vertex_light || iequals(s.map, "$lightmap"); });
}

Result<ShaderScript> parse_shader_script(std::string contents) {
    ShaderScript script;
    script.text = std::make_shared<const std::string>(std::move(contents));
    const std::string_view text = *script.text;
    Words words(text);
    const auto error = [&](const char* message) { return Error{ErrorCode::corrupt, message, "line " + std::to_string(words.line()), "Correct the shader script."}; };
    std::string_view word, value;
    while (words.next(word)) {
        if (word == "}" && !words.quoted()) return error("there is a \"}\" too many.");
        if (word == "{" && !words.quoted()) return error("a shader has no name.");
        ShaderDef def;
        def.name = word;
        def.line = words.line();
        std::string_view open;
        if (!words.next(open) || open != "{") return error("\"{\" is missing after the shader name.");
        const std::size_t start = words.start();
        bool closed = false;
        while (!closed) {
            if (!words.next(word)) return error("a \"{\" is never closed.");
            if (word == "}") {
                closed = true;
            } else if (word == "{") {
                ShaderStage stage;
                if (!read_stage(words, stage)) return error("a \"{\" is never closed.");
                def.stages.push_back(std::move(stage));
            } else {
                if (iequals(word, "qer_editorimage")) {
                    if (words.next(value, true)) def.editor_image = value;
                } else if (iequals(word, "qer_trans")) {
                    if (words.next(value, true)) def.opacity = std::clamp(to_number(value), 0.0, 1.0);
                } else if (iequals(word, "cull")) {
                    if (words.next(value, true)) def.two_sided = iequals(value, "none") || iequals(value, "twosided") || iequals(value, "disable");
                } else if (iequals(word, "surfaceparm")) {
                    if (words.next(value, true)) {
                        def.nodraw = def.nodraw || iequals(value, "nodraw");
                        def.sky = def.sky || iequals(value, "sky");
                        def.fog = def.fog || iequals(value, "fog");
                    }
                } else if (iequals(word, "skyparms")) {
                    // The outer box, the height of the clouds, the inner box.
                    def.sky = true;
                    if (words.next(value, true) && value != "-") def.sky_box = value;
                    if (const double height = words.next(value, true) ? to_number(value) : 0; height > 0) def.cloud_height = std::min(height, 1e5);
                } else if (iequals(word, "fogparms")) {
                    // "( r g b ) distance", also without spaces at the brackets
                    def.fog = true;
                    for (std::size_t i = 0; i < 3 && words.next(value, true);) {
                        while (value.starts_with('(')) value.remove_prefix(1);
                        if (!value.empty()) def.fog_color[i++] = std::clamp(to_number(value), 0.0, 1.0);
                    }
                } else if (iequals(word, "implicitmap") || iequals(word, "implicitmask") || iequals(word, "implicitblend")) {
                    // ParseShader in tr_shader.c. "-" means the name of the shader.
                    ShaderStage stage;
                    stage.map = words.next(value, true) ? std::string(value) : "-";
                    stage.vertex_light = true; // the game adds the light itself
                    if (iequals(word, "implicitmask")) stage.alpha_above = 0.5;
                    if (iequals(word, "implicitblend")) stage.blend = BlendMode::alpha;
                    if (!iequals(word, "implicitmap")) def.two_sided = true;
                    def.stages.push_back(std::move(stage));
                }
                words.skip_line();
            }
        }
        def.text = text.substr(start, words.end() - start);
        script.shaders.push_back(std::move(def));
    }
    return script;
}

} // namespace spline
