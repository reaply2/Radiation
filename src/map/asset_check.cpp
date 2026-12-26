#include "map/asset_check.h"

#include "core/platform.h"
#include "map/building.h"

#include <algorithm>
#include <map>
#include <optional>

namespace spline {

std::vector<MissingAsset> find_missing_assets(const MapContent& map, const Vfs& vfs, const ShaderIndex& shaders) {
    std::vector<MissingAsset> textures(map.shaders.size());
    std::map<std::string, MissingAsset> models;
    const auto use = [](MissingAsset& asset, ObjectId object) {
        if (asset.uses++ == 0) asset.object = object;
    };
    for (const Entity& entity : map.entities) {
        for (const char* key : {"model", "model2"}) {
            const std::string* name = entity.find(key);
            if (name && !name->empty() && name->front() != '*') use(models[*name], entity.id);
        }
        for (const PrimitivePtr& p : entity.primitives) {
            if (const Brush* brush = p->brush()) {
                for (const Face& face : brush->faces) use(textures[face.shader], p->id);
            } else if (const Patch* patch = p->patch()) {
                use(textures[patch->shader], p->id);
            }
        }
    }
    std::vector<MissingAsset> missing;
    for (ShaderId id = 0; id < textures.size(); ++id) {
        // The map leaves out "textures/", which q3map2 puts in front.
        const std::string name = "textures/" + map.shaders.name(id);
        if (textures[id].uses == 0) continue;
        const auto* entry = shaders.find(name);
        // Surfaces that the game does not draw need no picture.
        if (entry && (entry->def.nodraw || entry->def.sky || entry->def.fog || entry->def.stages.empty())) continue;
        if (!shaders.picture(vfs, name).empty()) continue;
        textures[id].has_shader = entry != nullptr;
        textures[id].name = map.shaders.name(id);
        missing.push_back(std::move(textures[id]));
    }
    for (auto& [name, asset] : models) {
        if (vfs.contains(name)) continue;
        // The game tries .mdc before .md3 whatever the name says (R_RegisterModel in tr_model.c).
        const std::string base = name.substr(0, name.rfind('.'));
        if (vfs.contains(base + ".mdc") || vfs.contains(base + ".md3")) continue;
        asset.name = name;
        asset.model = true;
        missing.push_back(std::move(asset));
    }
    return missing;
}

std::vector<MapProblem> find_unseen(const MapContent& map, const ShaderIndex& shaders) {
    enum class Look { drawn, sky, hidden, tool };
    std::vector<std::optional<Look>> looks(map.shaders.size());
    const auto look = [&](ShaderId id) {
        if (looks[id]) return *looks[id];
        const std::string& name = map.shaders.name(id);
        const auto* entry = shaders.find("textures/" + name);
        Look l = Look::drawn;
        if (is_hidden_surface(name)) l = Look::hidden;
        else if (ascii_lower(name).starts_with("common/")) l = Look::tool;
        else if (entry && entry->def.sky) l = Look::sky;
        else if (entry && entry->def.nodraw) l = Look::tool;
        looks[id] = l;
        return l;
    };
    std::vector<MapProblem> out;
    for (std::size_t e = 1; e < map.entities.size(); ++e) {
        const Entity& entity = map.entities[e];
        const std::string name = ascii_lower(entity.classname());
        // The model stands in for the brushes when there is one.
        if (!(name.starts_with("func_") || name == "script_mover") || name == "func_group" || name == "func_invisible_user" || name == "func_areaportal" || entity.find("model2")) continue;
        bool drawn = false, sky = false, hidden = false;
        for (const PrimitivePtr& p : entity.primitives) {
            const auto add = [&](ShaderId id) {
                const Look l = look(id);
                drawn |= l == Look::drawn, sky |= l == Look::sky, hidden |= l == Look::hidden;
            };
            if (p->patch()) add(p->patch()->shader);
            else if (p->brush()) for (const Face& face : p->brush()->faces) add(face.shader);
            else drawn = true; // unknown, so nothing is said about it
        }
        if (drawn || !(sky || hidden)) continue;
        const std::string* called = entity.find("targetname");
        const std::string who = called ? *called : "This " + std::string(entity.classname());
        out.push_back({{Severity::warning, who + (sky ? " has a sky as its texture. In the game nobody can see it." : " has only hidden sides (common/caulk). In the game nobody can see it."), 0, entity.id}, Fix::make_visible});
    }
    return out;
}

std::vector<MapProblem> find_heavy_shaders(const MapContent& map, const ShaderIndex& shaders) {
    // MAX_SHADER_STAGES in tr_local.h. ParseShader in tr_shader.c of the original
    // game does not look at it, and ET: Legacy leaves the shader out.
    constexpr std::size_t most = 8;
    std::vector<ObjectId> first(map.shaders.size());
    const auto see = [&](ShaderId id, ObjectId object) { if (!first[id]) first[id] = object; };
    for (const Entity& e : map.entities) for (const PrimitivePtr& p : e.primitives) {
        if (p->patch()) see(p->patch()->shader, p->id);
        else if (p->brush()) for (const Face& face : p->brush()->faces) see(face.shader, p->id);
    }
    std::vector<MapProblem> out;
    for (ShaderId id = 0; id < first.size(); ++id) {
        if (!first[id]) continue;
        const auto* entry = shaders.find("textures/" + map.shaders.name(id));
        if (!entry || entry->def.stages.size() <= most) continue;
        out.push_back({{Severity::error, "The texture " + map.shaders.name(id) + " has " + std::to_string(entry->def.stages.size()) + " layers in its shader, and the games have room for " + std::to_string(most) + ". The original game can crash. Remove layers from the shader, or choose another texture.", 0, first[id]}, Fix::none});
    }
    return out;
}

} // namespace spline
