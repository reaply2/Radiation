#include "core/profile.h"
#include "map/io.h"
#include "map/tokenizer.h"

#include <algorithm>
#include <charconv>
#include <unordered_set>

namespace spline {
namespace {

class Writer {
public:
    explicit Writer(const MapContent& map) : map_(map) { out_.reserve(map.text->file.size() + 4096); }

    std::string run() {
        if (map_.layers_changed || map_.entities.empty() || !map_.entities[0].lead) {
            for (const Layer& layer : map_.layers) write_layer(layer);
        }
        for (std::size_t i = 0; i < map_.entities.size(); ++i) write_entity(map_.entities[i], i);
        lead(map_.tail, 0);
        if (out_.empty() || out_.back() != '\n') {
            // Keep a missing last line break when the file had none.
            if (map_.renumber) nl();
        }
        return std::move(out_);
    }

private:
    void nl() { out_.append(map_.newline); }
    void line_start() {
        if (!out_.empty() && out_.back() != '\n') nl();
    }

    void number(double value) {
        // Fixed notation, because some tools do not read exponents. The digits
        // are the fewest that give exactly the same number again.
        char buffer[400];
        const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed);
        out_.append(buffer, ec == std::errc() ? end : buffer);
        out_.push_back(' ');
    }
    void point(Vec3 p) {
        out_.append("( ");
        number(p.x);
        number(p.y);
        number(p.z);
        out_.append(") ");
    }
    void shader(ShaderId id) {
        const std::string& name = map_.shaders.name(id);
        bool quote = name.empty() || name[0] == '#' || name.starts_with("//") || name.starts_with("/*") || name == "{" ||
                     name == "}" || name == "(" || name == ")";
        for (const char c : name) quote = quote || static_cast<unsigned char>(c) <= 32 || c == ';';
        if (quote) out_.push_back('"');
        out_.append(name);
        if (quote) out_.push_back('"');
    }
    void word(std::string_view text) {
        // A bare word may hold a quote mark in the middle, and then it cannot be quoted.
        const bool quote = text.find('"') == std::string_view::npos;
        if (quote) out_.push_back('"');
        out_.append(text);
        if (quote) out_.push_back('"');
    }
    void pair(std::string_view key, std::string_view value) {
        word(key);
        out_.push_back(' ');
        word(value);
    }

    // The text before an object. "// brush 12" gets the new number when objects
    // were added or removed. Layer lines stay when they still end up at the
    // wanted layer, and otherwise make room for a new one.
    void lead(const std::optional<std::string_view>& text, std::size_t index, int wanted = -1) {
        if (!text) return;
        const bool numbers = map_.renumber && text->find("// ") != std::string_view::npos;
        const bool layers = text->find("//@$&") != std::string_view::npos;
        if (!numbers && !layers) {
            out_.append(*text);
            return;
        }
        int last = layer_;
        if (layers) {
            each_line(*text, [&](std::string_view, std::string_view body) {
                if (const int n = layer_number(body); n >= 0) last = n;
            });
        }
        const bool strip = wanted >= 0 && last != wanted;
        const auto definition = [&](std::string_view body) { return map_.layers_changed && index == 0 && body.starts_with("//@$&") && layer_number(body) < 0; };
        each_line(*text, [&](std::string_view line, std::string_view body) {
            const std::size_t indent = static_cast<std::size_t>(body.data() - line.data());
            if ((strip && layer_number(body) >= 0) || definition(body)) return;
            if (numbers && is_number_comment(body)) {
                out_.append(line.substr(0, indent)).append(body.substr(0, body.rfind(' ') + 1));
                out_.append(std::to_string(index)).append(line.substr(indent + body.size()));
            } else {
                out_.append(line);
            }
        });
        if (!strip) layer_ = last;
    }

    template <class Body>
    static void each_line(std::string_view text, const Body& run) {
        for (std::size_t at = 0; at < text.size();) {
            std::size_t end = text.find('\n', at);
            end = end == std::string_view::npos ? text.size() : end + 1;
            const std::string_view line = text.substr(at, end - at);
            std::string_view body = line;
            while (!body.empty() && static_cast<unsigned char>(body.front()) <= 32) body.remove_prefix(1);
            while (!body.empty() && static_cast<unsigned char>(body.back()) <= 32) body.remove_suffix(1);
            run(line, body);
            at = end;
        }
    }

    // The opening of an object must not touch the token before it.
    void separate() {
        if (!out_.empty() && static_cast<unsigned char>(out_.back()) > 32 && (out_.back() != '"' || map_.renumber) &&
            !out_.ends_with("*/")) nl();
    }

    void set_layer(int layer) {
        if (layer == layer_) return;
        layer_ = layer;
        line_start();
        out_.append("//@$& layer ").append(std::to_string(layer));
        nl();
    }

    void write_layer(const Layer& layer) {
        out_.append("//@$& layerdef \"").append(layer.name).append("\" ").append(std::to_string(layer.parent));
        for (const int c : layer.color) out_.append(" ").append(std::to_string(c));
        nl();
    }

    void write_entity(const Entity& entity, std::size_t index) {
        if (entity.lead) {
            lead(entity.lead, index, entity.layer);
        } else {
            line_start();
            out_.append("// entity ").append(std::to_string(index));
            nl();
        }
        set_layer(entity.layer);
        separate();
        out_.push_back('{');
        // Keys normally come first, but a file may have some between or after blocks.
        std::unordered_set<ObjectId> waiting;
        if (std::any_of(entity.keys.begin(), entity.keys.end(), [](const KeyValue& kv) { return kv.after != 0; })) {
            for (const PrimitivePtr& p : entity.primitives) waiting.insert(p->id);
        }
        std::size_t key = 0;
        const auto write_keys = [&] {
            while (key < entity.keys.size() && !waiting.contains(entity.keys[key].after)) write_key(entity.keys[key++], index);
        };
        write_keys();
        for (std::size_t i = 0; i < entity.primitives.size(); ++i) {
            write_primitive(*entity.primitives[i], i);
            if (key < entity.keys.size()) {
                waiting.erase(entity.primitives[i]->id);
                write_keys();
            }
        }
        if (entity.tail) lead(entity.tail, index);
        else line_start();
        separate();
        out_.push_back('}');
    }

    void write_key(const KeyValue& kv, std::size_t index) {
        if (kv.lead) lead(kv.lead, index);
        else line_start();
        separate();
        if (kv.raw.empty()) pair(kv.key, kv.value);
        else out_.append(kv.raw);
    }

    void write_primitive(const Primitive& primitive, std::size_t index) {
        if (primitive.lead) {
            lead(primitive.lead, index, primitive.layer);
        } else {
            line_start();
            out_.append("// brush ").append(std::to_string(index));
            nl();
        }
        set_layer(primitive.layer);
        separate();
        if (!primitive.raw.empty()) {
            out_.append(primitive.raw);
        } else if (const Brush* brush = primitive.brush()) {
            write_brush(*brush);
        } else if (const Patch* patch = primitive.patch()) {
            write_patch(*patch);
        } else {
            out_.append(std::get<RawBlock>(primitive.data).text);
        }
    }

    void write_brush(const Brush& brush) {
        const bool primitives = brush.format == FaceFormat::brush_primitives;
        out_.push_back('{');
        nl();
        if (primitives) {
            out_.append("brushDef");
            nl();
            out_.push_back('{');
            nl();
        }
        for (const auto& [key, value] : brush.keys) {
            pair(key, value);
            nl();
        }
        std::size_t comment = 0;
        const auto comments_before = [&](std::size_t face) {
            for (; comment < brush.comments.size() && brush.comments[comment].first <= face; ++comment) {
                out_.append(brush.comments[comment].second);
                nl();
            }
        };
        for (std::size_t i = 0; i < brush.faces.size(); ++i) {
            comments_before(i);
            const Face& face = brush.faces[i];
            for (const Vec3& p : face.points) point(p);
            if (primitives) {
                out_.append("( ( ");
                for (std::size_t n = 0; n < 3; ++n) number(face.tex[n]);
                out_.append(") ( ");
                for (std::size_t n = 3; n < 6; ++n) number(face.tex[n]);
                out_.append(") ) ");
            }
            shader(face.shader);
            out_.push_back(' ');
            if (brush.format == FaceFormat::quake) {
                for (std::size_t n = 0; n < 5; ++n) number(face.tex[n]);
            } else if (brush.format == FaceFormat::valve220) {
                for (std::size_t axis = 0; axis < 2; ++axis) {
                    out_.append("[ ");
                    for (std::size_t n = 0; n < 4; ++n) number(face.tex[axis * 4 + n]);
                    out_.append("] ");
                }
                for (std::size_t n = 8; n < 11; ++n) number(face.tex[n]);
            }
            if (face.has_flags) {
                for (std::size_t n = 0; n < 3; ++n) out_.append(n ? " " : "").append(std::to_string(face.flags[n]));
            } else {
                out_.pop_back();
            }
            nl();
        }
        comments_before(brush.faces.size());
        out_.push_back('}');
        if (primitives) {
            nl();
            out_.push_back('}');
        }
    }

    void write_patch(const Patch& patch) {
        out_.push_back('{');
        nl();
        for (const std::string& comment : patch.comments) {
            out_.append(comment);
            nl();
        }
        out_.append("patchDef2");
        nl();
        out_.push_back('{');
        nl();
        shader(patch.shader);
        nl();
        out_.append("( ").append(std::to_string(patch.width)).append(" ").append(std::to_string(patch.height)).append(" ");
        for (const double value : patch.extra) number(value);
        out_.push_back(')');
        nl();
        out_.push_back('(');
        nl();
        for (int x = 0; x < patch.width; ++x) {
            out_.append("( ");
            for (int y = 0; y < patch.height; ++y) {
                const PatchPoint& p = patch.at(x, y);
                out_.append("( ");
                number(p.position.x);
                number(p.position.y);
                number(p.position.z);
                number(p.s);
                number(p.t);
                out_.append(") ");
            }
            out_.push_back(')');
            nl();
        }
        out_.push_back(')');
        nl();
        for (const auto& [key, value] : patch.keys) {
            pair(key, value);
            nl();
        }
        out_.push_back('}');
        nl();
        out_.push_back('}');
    }

    const MapContent& map_;
    std::string out_;
    int layer_ = 0;
};

} // namespace

std::string write_map(const MapContent& map) {
    SPLINE_ZONE("write_map");
    return Writer(map).run();
}

} // namespace spline
