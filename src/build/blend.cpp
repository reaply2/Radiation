#include "build/blend.h"

#include "core/platform.h"
#include "map/sky.h"
#include "map/solid.h"
#include "map/tokenizer.h"
#include "vfs/image.h"
#include "vfs/map_sets.h"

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

std::string prepare_models(MapContent& map, const Vfs& vfs, const ShaderIndex& shaders) {
    constexpr std::string_view moving = "lightingdiffuse";
    std::string out;
    std::set<std::string> written;
    std::map<std::string, std::vector<std::string>> remaps; // by model
    for (Entity& entity : map.entities) {
        const std::string* name = entity.find("model");
        if (!name || !iequals(entity.classname(), "misc_model")) continue;
        const auto [it, first] = remaps.try_emplace(ascii_lower(*name));
        if (first) {
            const std::string file = model_file(vfs, *name);
            const auto bytes = file.empty() ? Result<std::string>(Error{ErrorCode::not_found, "", "", ""}) : vfs.read(file);
            const auto model = bytes ? parse_model(*bytes) : Result<Model>(bytes.error());
            std::set<std::string> seen;
            for (const Model::Surface& s : model ? model->surfaces : std::vector<Model::Surface>{}) {
                const std::string shader = asset_stem(s.shader);
                const ShaderIndex::Entry* entry = shaders.find(shader);
                if (!entry || !seen.insert(shader).second) continue;
                std::string body(entry->def.text);
                const std::string low = ascii_lower(body);
                std::string changed;
                std::size_t from = 0;
                for (std::size_t at = low.find(moving); at != std::string::npos; at = low.find(moving, from)) {
                    changed += body.substr(from, at - from) + "exactVertex";
                    from = at + moving.size();
                }
                if (from == 0) continue;
                changed += body.substr(from);
                char mark[20];
                std::snprintf(mark, sizeof mark, "%08x", static_cast<unsigned>(hash64(changed)));
                const std::string copy = std::string("textures/spline/model_") + mark;
                if (written.insert(copy).second) out += std::string(copy_mark) + shader + "\n" + copy + "\n" + changed + "\n";
                it->second.push_back(shader + ";" + copy);
                if (!iequals(s.shader, shader)) it->second.push_back(s.shader + ";" + copy);
            }
        }
        // What the user remapped stays.
        if (it->second.empty() || std::any_of(entity.keys.begin(), entity.keys.end(), [](const KeyValue& kv) { return ascii_lower(kv.key).starts_with("_remap"); })) continue;
        for (std::size_t i = 0; i < it->second.size(); ++i) entity.keys.push_back({"_remap" + std::to_string(i + 1), it->second[i]});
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
            // The textures by number. Paint with the texture of the patch itself is no paint.
            std::vector<std::string> names{std::string(map.shaders.name(patch ? patch->shader : 0))};
            std::vector<std::uint8_t> on;
            std::set<std::uint8_t> seen;
            if (blend) {
                names.insert(names.end(), blend->textures.begin(), blend->textures.end());
                for (std::uint8_t k : blend->on) {
                    for (std::uint8_t first = 0; first < k; ++first) if (iequals(names[first], names[k])) k = first;
                    on.push_back(k);
                    seen.insert(k);
                }
            }
            if (!blend && !ground) continue;
            auto changed = std::make_shared<Primitive>(*primitive);
            changed->raw = {};
            Patch& fresh = std::get<Patch>(changed->data);
            fresh.comments.clear();
            if (seen.size() < 2) {
                const std::string texture = names[seen.empty() ? 0 : *seen.begin()];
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
            const std::size_t layers = names.size();
            for (std::size_t i = 0; i < patch->points.size(); ++i) {
                const Vec3& p = patch->points[i].position;
                const std::size_t x = nearest(xs, p.x), y = ys.size() - 1 - nearest(ys, p.y); // the first row is the largest y
                // It reads the number as pixel * layers / 256, see LoadEntityIndexMap in map.cpp.
                for (std::size_t c = 0; c < 4; ++c) where.rgba[(y * xs.size() + x) * 4 + c] = static_cast<std::uint8_t>(c == 3 ? 255 : (on[i] * 256u + 128) / layers);
            }
            const std::string picture = encode_tga(where);
            std::string all;
            for (const std::string& n : names) all += (all.empty() ? "" : "|") + ascii_lower(n);
            // Names come from the contents, so a change of the paint is a change of the map.
            const std::string file = "spline/" + hex(hash64(picture)) + ".tga", name = "spline/" + hex(hash64(all));
            out.pictures[file] = picture;
            // A patch gets one shader for the lowest and the highest number in it
            // (GetIndexedShader), so three textures need smaller patches.
            std::vector<PrimitivePtr> parts;
            const auto pair_of = [&](const std::set<std::uint8_t>& numbers) {
                const std::string full = "textures/" + name;
                if (written.insert(name).second) out.shader += full + "\n{\n" + head_of(look_up(names[0])) + "\tq3map_indexed\n" + base(look_up(names[0]).image) + light + "}\n";
                const auto low = *numbers.begin(), high = *numbers.rbegin();
                const std::string own = name + "_" + std::to_string(low) + (low == high ? "" : "to" + std::to_string(high));
                if (!written.insert(own).second) return;
                const BlendSource a = look_up(names[low]);
                out.shader += "textures/" + own + "\n{\n" + head_of(a) + base(a.image);
                if (low != high) out.shader += "\t{\n\t\tmap " + look_up(names[high]).image + "\n\t\tblendFunc blend\n\t\talphaGen vertex\n\t}\n";
                out.shader += light + "}\n";
            };
            fresh.shader = map.shaders.intern(name);
            if (seen.size() == 2) {
                pair_of(seen);
                parts.push_back(std::move(changed));
            } else {
                const Patch whole = fresh;
                for (int x = 0; x + 2 < whole.width; x += 2) {
                    for (int y = 0; y + 2 < whole.height; y += 2) {
                        auto small = std::make_shared<Primitive>(*changed);
                        small->id = map.next_id++;
                        Patch& part = std::get<Patch>(small->data);
                        part.width = part.height = 3;
                        part.points.clear();
                        std::set<std::uint8_t> here;
                        for (int i = 0; i < 3; ++i) {
                            for (int j = 0; j < 3; ++j) {
                                part.points.push_back(whole.at(x + i, y + j));
                                here.insert(on[static_cast<std::size_t>((x + i) * whole.height + y + j)]);
                            }
                        }
                        pair_of(here);
                        parts.push_back(std::move(small));
                    }
                }
            }
            Entity own;
            own.id = map.next_id++;
            for (const auto& [key, value] : {std::pair<const char*, std::string>{"classname", "func_group"}, {"_indexmap", file}, {"_layers", std::to_string(layers)}, {"_shader", name}}) own.keys.push_back({key, value, {}, {}, {}});
            own.primitives = std::move(parts);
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
