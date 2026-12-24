#include "build/blend.h"

#include "core/platform.h"
#include "map/sky.h"
#include "map/tokenizer.h"
#include "vfs/image.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace spline {

std::function<BlendSource(const std::string&)> look_up_in(std::shared_ptr<const Vfs> vfs, const ShaderIndex* shaders) {
    return [vfs, shaders](const std::string& texture) {
        const std::string name = "textures/" + texture;
        BlendSource out{name + ".tga", {}, true, false};
        if (!vfs || !shaders) return out;
        if (name.starts_with(pak_folder)) {
            out.image = shaders->picture(*vfs, name);
            if (const auto data = out.image.empty() ? Result<std::string>(std::string()) : vfs->read(out.image); data && !data->empty()) {
                if (const auto image = decode_image(*data)) out.holes = cut_out(*image);
            }
            out.plain = !out.holes;
            return out;
        }
        if (const auto* entry = shaders->find(name)) {
            if (const ShaderStage* stage = entry->def.main_stage(); stage && !stage->map.empty() && stage->map[0] != '$') out.image = stage->map == "-" ? name + ".tga" : stage->map;
            Tokenizer words(entry->def.text);
            Token t;
            while (words.next(t) == Tokenizer::Status::token) {
                for (const char* special : {"animmap", "deformvertexes", "skyparms", "alphafunc", "cull"}) out.plain = out.plain && !iequals(t.text, special);
                if (!iequals(t.text, "surfaceparm") || words.next(t) != Tokenizer::Status::token) continue;
                // Only what a player notices. The rest is about how the first shader is drawn.
                const std::string what = ascii_lower(t.text);
                for (const char* special : {"trans", "nonsolid", "water", "slime", "lava", "sky", "fog", "nodraw", "origin", "playerclip"}) out.plain = out.plain && what != special;
                if (what.ends_with("steps") || what == "slick" || what == "landmine" || what == "nodamage" || what == "noimpact" || what == "nomarks") out.parameters.push_back(what);
            }
        }
        return out;
    };
}

std::string prepare_skies(MapContent& map, const ShaderIndex* shaders, std::vector<std::string>& notes) {
    std::string out;
    std::map<ShaderId, ShaderId> copies;
    for (const SkyLight& light : sky_lights(map)) {
        const std::string name = "textures/" + light.texture;
        std::vector<ShaderId> used;
        for (ShaderId i = 0; i < map.shaders.size(); ++i) {
            if (iequals(map.shaders.name(i), light.texture)) used.push_back(i);
        }
        if (used.empty()) continue;
        const ShaderIndex::Entry* entry = shaders ? shaders->find(name) : nullptr;
        if (!entry) {
            notes.push_back("The shader of the sky " + light.texture + " was not found, so its light stays as it is.");
            continue;
        }
        const std::string body = change_sky(entry->def.text, light);
        char mark[20];
        std::snprintf(mark, sizeof mark, "%08x", static_cast<unsigned>(hash64(body)));
        const std::string copy = std::string("spline/sky_") + mark;
        out += std::string(copy_mark) + name + "\ntextures/" + copy + "\n" + body;
        for (const ShaderId i : used) copies[i] = map.shaders.intern(copy);
    }
    if (copies.empty()) return out;
    for (Entity& entity : map.entities) {
        for (PrimitivePtr& p : entity.primitives) {
            const auto wanted = [&](ShaderId id) { return copies.contains(id); };
            const Brush* brush = p ? p->brush() : nullptr;
            const Patch* patch = p ? p->patch() : nullptr;
            if (!(brush && std::any_of(brush->faces.begin(), brush->faces.end(), [&](const Face& f) { return wanted(f.shader); })) && !(patch && wanted(patch->shader))) continue;
            auto changed = std::make_shared<Primitive>(*p);
            changed->raw = {};
            if (auto* b = std::get_if<Brush>(&changed->data)) {
                for (Face& f : b->faces) {
                    if (wanted(f.shader)) f.shader = copies[f.shader];
                }
            } else if (auto* q = std::get_if<Patch>(&changed->data)) q->shader = copies[q->shader];
            p = std::move(changed);
        }
    }
    return out;
}

BlendFiles prepare_blends(MapContent& map, const std::function<BlendSource(const std::string&)>& look_up) {
    BlendFiles out;
    std::set<std::string> written;
    std::vector<Entity> added;
    const std::string light = "\t{\n\t\tmap $lightmap\n\t\tblendFunc filter\n\t}\n";
    const auto base = [](const std::string& image) { return "\t{\n\t\tmap " + image + "\n\t}\n"; };
    const auto head_of = [&out](const BlendSource& a) {
        out.smooth = true;
        std::string head = "\tq3map_nonplanar\n\tq3map_shadeAngle 120\n\tqer_editorimage " + a.image + "\n";
        for (const std::string& p : a.parameters) head += "\tsurfaceparm " + p + "\n";
        return head;
    };
    const auto hex = [](std::uint64_t v) {
        char text[20];
        std::snprintf(text, sizeof text, "%08x", static_cast<unsigned>(v ^ v >> 32));
        return std::string(text);
    };
    // The same texture with a shader that keeps the light smooth from patch to patch.
    const auto smooth = [&](const std::string& texture) -> std::string {
        if (texture.starts_with("common/")) return texture;
        const std::string name = "spline/" + hex(hash64("smooth|" + ascii_lower(texture)));
        if (written.contains(name)) return name;
        const BlendSource a = look_up(texture);
        if (!a.plain) return texture;
        written.insert(name);
        out.shader += "textures/" + name + "\n{\n" + head_of(a) + base(a.image) + light + "}\n";
        return name;
    };
    // Pictures from outside of textures/ get a shader, because the game has none for them.
    std::set<std::string> pictures;
    const auto add_picture = [&](ShaderId shader) {
        const std::string name = ascii_lower(map.shaders.name(shader));
        if (!("textures/" + name).starts_with(pak_folder) || !pictures.insert(name).second) return;
        const BlendSource a = look_up(name);
        if (a.image.empty()) {
            out.notes.push_back("The game files do not have the picture for " + name + ".");
            return;
        }
        out.shader += "textures/" + name + "\n{\n\tqer_editorimage " + a.image + "\n";
        if (a.holes) out.shader += "\tsurfaceparm trans\n\tcull none\n\t{\n\t\tmap " + a.image + "\n\t\talphaFunc GE128\n\t\tdepthWrite\n\t}\n\t{\n\t\tmap $lightmap\n\t\tblendFunc filter\n\t\tdepthFunc equal\n\t}\n}\n";
        else out.shader += base(a.image) + light + "}\n";
    };
    for (const Entity& entity : map.entities) {
        for (const PrimitivePtr& p : entity.primitives) {
            if (!p) continue;
            if (const Brush* brush = p->brush()) {
                for (const Face& face : brush->faces) add_picture(face.shader);
            } else if (const Patch* patch = p->patch()) add_picture(patch->shader);
        }
    }
    for (std::size_t e = 0; e < map.entities.size(); ++e) {
        Entity& entity = map.entities[e];
        const bool world = e == 0 || entity.classname() == "func_group";
        for (PrimitivePtr& primitive : entity.primitives) {
            const Patch* patch = primitive ? primitive->patch() : nullptr;
            const auto blend = patch ? blend_of(*patch) : std::nullopt;
            const bool ground = is_terrain(entity) && patch;
            const bool two = blend && !iequals(blend->texture, map.shaders.name(patch->shader));
            if (!two && !ground) continue;
            auto changed = std::make_shared<Primitive>(*primitive);
            changed->raw = {};
            Patch& fresh = std::get<Patch>(changed->data);
            fresh.comments.clear();
            if (!two || std::find(blend->on.begin(), blend->on.end(), 0) == blend->on.end()) {
                const std::string texture = two ? blend->texture : std::string(map.shaders.name(patch->shader));
                fresh.shader = map.shaders.intern(ground ? smooth(texture) : texture);
                primitive = std::move(changed);
                continue;
            }
            // The compiler finds the pixel of a point by its place in the box around
            // the entity (GetShaderIndexForPoint in surface.cpp), so the points must
            // lie on a grid when seen from above.
            const auto lines = [&](int axis) {
                std::vector<double> all;
                for (const PatchPoint& p : patch->points) all.push_back(p.position[axis]);
                std::sort(all.begin(), all.end());
                all.erase(std::unique(all.begin(), all.end(), [](double a, double b) { return b - a < 0.5; }), all.end());
                return all;
            };
            const std::vector<double> xs = lines(0), ys = lines(1);
            const auto even = [](const std::vector<double>& v) {
                for (std::size_t i = 2; i < v.size(); ++i) {
                    if (std::abs((v[i] - v[i - 1]) - (v[1] - v[0])) > 1) return false;
                }
                return v.size() >= 2;
            };
            if (!world || !even(xs) || !even(ys) || xs.size() * ys.size() != patch->points.size()) {
                out.notes.push_back("A patch with two textures is not a grid seen from above, or belongs to something that moves. It shows only the first one.");
                continue;
            }
            Image where;
            where.width = static_cast<int>(xs.size()), where.height = static_cast<int>(ys.size());
            where.rgba.assign(xs.size() * ys.size() * 4, 0);
            const auto nearest = [](const std::vector<double>& v, double at) { return static_cast<std::size_t>(std::min_element(v.begin(), v.end(), [&](double a, double b) { return std::abs(a - at) < std::abs(b - at); }) - v.begin()); };
            for (std::size_t i = 0; i < patch->points.size(); ++i) {
                const Vec3& p = patch->points[i].position;
                const std::size_t x = nearest(xs, p.x), y = ys.size() - 1 - nearest(ys, p.y); // the first row is the largest y
                for (std::size_t c = 0; c < 4; ++c) where.rgba[(y * xs.size() + x) * 4 + c] = blend->on[i] || c == 3 ? 255 : 0;
            }
            const std::string picture = encode_tga(where), first = map.shaders.name(patch->shader);
            // Names come from the contents, so a change of the paint is a change of the map.
            const std::string file = "spline/" + hex(hash64(picture)) + ".tga", name = "spline/" + hex(hash64(ascii_lower(first) + "|" + ascii_lower(blend->texture)));
            out.pictures[file] = picture;
            if (written.insert(name).second) {
                const BlendSource a = look_up(first), b = look_up(blend->texture);
                const std::string head = head_of(a);
                const std::string full = "textures/" + name;
                out.shader += full + "\n{\n" + head + "\tq3map_indexed\n" + base(a.image) + light + "}\n";
                out.shader += full + "_0\n{\n" + head + base(a.image) + light + "}\n";
                out.shader += full + "_1\n{\n" + head + base(b.image) + light + "}\n";
                out.shader += full + "_0to1\n{\n" + head + base(a.image) + "\t{\n\t\tmap " + b.image + "\n\t\tblendFunc blend\n\t\talphaGen vertex\n\t}\n" + light + "}\n";
            }
            fresh.shader = map.shaders.intern(name);
            Entity own;
            own.id = map.next_id++;
            for (const auto& [key, value] : {std::pair<const char*, std::string>{"classname", "func_group"}, {"_indexmap", file}, {"_layers", "2"}, {"_shader", name}}) own.keys.push_back({key, value, {}, {}, {}});
            own.primitives.push_back(std::move(changed));
            added.push_back(std::move(own));
            primitive.reset();
        }
        std::erase(entity.primitives, nullptr);
    }
    if (added.empty() && out.shader.empty()) return out;
    // A group without anything in it would be an entity of the game.
    for (std::size_t e = map.entities.size(); e-- > 1;) {
        if (map.entities[e].classname() == "func_group" && map.entities[e].primitives.empty()) map.entities.erase(map.entities.begin() + static_cast<std::ptrdiff_t>(e));
    }
    for (Entity& e : added) map.entities.push_back(std::move(e));
    map.renumber = true;
    return out;
}

} // namespace spline
