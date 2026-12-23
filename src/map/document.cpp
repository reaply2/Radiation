#include "map/document.h"

#include "map/tokenizer.h"

#include <algorithm>
#include <charconv>

namespace spline {

const std::string* Entity::find(std::string_view key) const {
    const auto it = std::find_if(keys.rbegin(), keys.rend(), [&](const KeyValue& kv) { return kv.key == key; });
    return it == keys.rend() ? nullptr : &it->value;
}

std::string_view Entity::classname() const {
    const std::string* value = find("classname");
    return value ? std::string_view(*value) : std::string_view();
}

ShaderId ShaderTable::intern(std::string_view name) {
    if (const auto it = ids_.find(name); it != ids_.end()) return it->second;
    const auto id = static_cast<ShaderId>(names_.size());
    names_.emplace_back(name);
    ids_.emplace(names_.back(), id);
    return id;
}

MapStats count_objects(const MapContent& map) {
    MapStats stats;
    stats.entities = map.entities.size();
    for (const Entity& entity : map.entities) {
        for (const PrimitivePtr& p : entity.primitives) {
            if (const Brush* brush = p->brush()) {
                ++stats.brushes;
                stats.faces += brush->faces.size();
                stats.detail_brushes += std::any_of(brush->faces.begin(), brush->faces.end(), [](const Face& f) {
                    return f.has_flags && (f.flags[0] & contents_detail) != 0;
                });
            } else if (p->patch()) {
                ++stats.patches;
            } else {
                ++stats.raw_blocks;
            }
        }
        // q3map2 merges func_group into the world, so it is not a model. The
        // world itself is model 0.
        const std::string_view name = entity.classname();
        if (name == "worldspawn" || (!entity.primitives.empty() && name != "func_group")) ++stats.brush_models;
    }
    return stats;
}

const char* to_string(Severity severity) {
    return severity == Severity::info ? "info" : severity == Severity::warning ? "warning" : "error";
}

bool is_number_comment(std::string_view comment) {
    for (const std::string_view prefix : {std::string_view("// entity "), std::string_view("// brush ")}) {
        if (comment.starts_with(prefix) && comment.size() > prefix.size()) {
            const std::string_view rest = comment.substr(prefix.size());
            return std::all_of(rest.begin(), rest.end(), [](char c) { return c >= '0' && c <= '9'; });
        }
    }
    return false;
}

int layer_number(std::string_view comment) {
    constexpr std::string_view mark = "//@$&";
    if (!comment.starts_with(mark)) return -1;
    Tokenizer tokens(comment.substr(mark.size()));
    Token word, value, extra;
    if (tokens.next(word) != Tokenizer::Status::token || !word.is("layer") || tokens.next(value) != Tokenizer::Status::token ||
        tokens.next(extra) != Tokenizer::Status::end) return -1;
    int number = -1;
    const auto [end, ec] = std::from_chars(value.text.data(), value.text.data() + value.text.size(), number);
    return ec == std::errc() && end == value.text.data() + value.text.size() ? number : -1;
}

namespace {

// Layer definitions at the top are compared as layers, not as comments.
std::vector<std::string> own_comments(const std::optional<std::string_view>& trivia, bool top = false) {
    std::vector<std::string> out;
    if (trivia) {
        out = collect_comments(*trivia);
        std::erase_if(out, [top](const std::string& c) { return is_number_comment(c) || layer_number(c) >= 0 || (top && c.starts_with("//@$& layerdef")); });
    }
    return out;
}

bool same_face(const Face& a, const ShaderTable& ta, const Face& b, const ShaderTable& tb) {
    return a.points == b.points && a.tex == b.tex && a.flags == b.flags && a.has_flags == b.has_flags &&
           ta.name(a.shader) == tb.name(b.shader);
}

bool same_primitive(const Primitive& a, const MapContent& ma, const Primitive& b, const MapContent& mb) {
    if (a.layer != b.layer || a.data.index() != b.data.index() || own_comments(a.lead) != own_comments(b.lead)) return false;
    if (const Brush* x = a.brush()) {
        const Brush* y = b.brush();
        return x->format == y->format && x->keys == y->keys && x->comments == y->comments &&
               std::equal(x->faces.begin(), x->faces.end(), y->faces.begin(), y->faces.end(),
                          [&](const Face& f, const Face& g) { return same_face(f, ma.shaders, g, mb.shaders); });
    }
    if (const Patch* x = a.patch()) {
        const Patch* y = b.patch();
        return ma.shaders.name(x->shader) == mb.shaders.name(y->shader) && x->width == y->width &&
               x->height == y->height && x->extra == y->extra && x->points == y->points && x->keys == y->keys &&
               x->comments == y->comments;
    }
    return std::get<RawBlock>(a.data).text == std::get<RawBlock>(b.data).text;
}

} // namespace

bool same_meaning(const MapContent& a, const MapContent& b, std::string* reason) {
    const auto differ = [&](std::string text) {
        if (reason) *reason = std::move(text);
        return false;
    };
    if (a.layers.size() != b.layers.size()) return differ("the number of layers");
    for (std::size_t i = 0; i < a.layers.size(); ++i) {
        const Layer &x = a.layers[i], &y = b.layers[i];
        if (x.name != y.name || x.parent != y.parent || x.color != y.color) return differ("layer " + std::to_string(i));
    }
    if (a.entities.size() != b.entities.size()) return differ("the number of entities");
    for (std::size_t i = 0; i < a.entities.size(); ++i) {
        const Entity &x = a.entities[i], &y = b.entities[i];
        const std::string name = "entity " + std::to_string(i);
        if (x.layer != y.layer) return differ("the layer of " + name);
        if (own_comments(x.lead, i == 0) != own_comments(y.lead, i == 0) || own_comments(x.tail) != own_comments(y.tail)) {
            return differ("the comments of " + name);
        }
        if (!std::equal(x.keys.begin(), x.keys.end(), y.keys.begin(), y.keys.end(), [](const KeyValue& p, const KeyValue& q) {
                return p.key == q.key && p.value == q.value && p.comment == q.comment &&
                       own_comments(p.lead) == own_comments(q.lead);
            })) {
            return differ("the keys of " + name);
        }
        if (x.primitives.size() != y.primitives.size()) return differ("the number of brushes in " + name);
        for (std::size_t j = 0; j < x.primitives.size(); ++j) {
            if (x.primitives[j] != y.primitives[j] && !same_primitive(*x.primitives[j], a, *y.primitives[j], b)) {
                return differ("brush " + std::to_string(j) + " of " + name);
            }
        }
    }
    if (own_comments(a.tail) != own_comments(b.tail)) return differ("the comments at the end");
    return true;
}

} // namespace spline
