#include "map/asset_check.h"

#include <algorithm>
#include <map>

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

} // namespace spline
