#include "vfs/map_sets.h"

#include "core/file_io.h"
#include "core/jobs.h"
#include "core/profile.h"
#include "vfs/model.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>

namespace spline {

std::string asset_stem(std::string_view name) {
    std::string out = normalize_asset_name(name);
    const std::size_t dot = out.rfind('.'), slash = out.rfind('/');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) out.resize(dot);
    return out;
}

std::vector<std::string> file_words(std::string_view text) {
    std::set<std::string> found;
    const auto ends_word = [](char c) { return static_cast<unsigned char>(c) <= ' ' || c == '"' || c == '{' || c == '}' || c == ';' || c == ','; };
    for (std::size_t at = 0; at < text.size() && found.size() < 20000;) {
        while (at < text.size() && ends_word(text[at])) ++at;
        std::size_t end = at;
        while (end < text.size() && !ends_word(text[end])) ++end;
        const std::string_view word = text.substr(at, end - at);
        // Files have a folder. Sound scripts have a name with an underscore.
        if (word.size() > 3 && word.size() < 128 && word.find_first_of("/\\_") != std::string_view::npos && !word.starts_with("//")) found.insert(asset_stem(word));
        at = end;
    }
    return {found.begin(), found.end()};
}

Result<std::vector<std::string>> read_bsp_names(std::string_view data) {
    // dheader_t and dshader_t in qfiles.h: "IBSP", the version, then an offset and
    // a length for each lump. Lump 0 is the entities, lump 1 the surfaces.
    const auto number = [&](std::size_t at) {
        std::int32_t v = 0;
        std::memcpy(&v, data.data() + at, 4);
        return v;
    };
    const auto damaged = [] { return Error{ErrorCode::corrupt, "the compiled map is damaged.", "", "Compile it again."}; };
    if (data.size() < 24 || data.substr(0, 4) != "IBSP") return damaged();
    const auto lump = [&](std::size_t index) -> std::optional<std::string_view> {
        const std::int64_t from = number(8 + index * 8), size = number(12 + index * 8);
        if (from < 0 || size < 0 || from + size > static_cast<std::int64_t>(data.size())) return std::nullopt;
        return data.substr(static_cast<std::size_t>(from), static_cast<std::size_t>(size));
    };
    const auto entities = lump(0), surfaces = lump(1);
    if (!entities || !surfaces) return damaged();
    std::vector<std::string> out = file_words(*entities);
    constexpr std::size_t record = 72, name_size = 64;
    for (std::size_t at = 0; at + record <= surfaces->size() && at < record * 65536; at += record) {
        std::string_view name = surfaces->substr(at, name_size);
        name = name.substr(0, name.find('\0'));
        if (!name.empty()) out.push_back(asset_stem(name));
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<MapSet> find_map_sets(const Vfs& vfs, const ShaderIndex& shaders, const std::filesystem::path& cache, Job* job) {
    SPLINE_ZONE("find_map_sets");
    using json = nlohmann::json;
    const auto stopped = [&] { return job && job->cancel_requested(); };
    std::vector<MapSet> out;
    const std::vector<std::string_view> maps = vfs.list("maps/", ".bsp");
    if (maps.empty()) return out;

    json known = json::object(), fresh = json::object();
    if (!cache.empty()) {
        if (const auto text = read_file(cache, 64u << 20)) known = json::parse(*text, nullptr, false);
        if (!known.is_object()) known = json::object();
    }
    std::vector<std::uint32_t> source_of; // the archive that each map comes from
    std::map<std::uint32_t, std::set<std::string>> maps_in;
    for (const std::string_view file : maps) {
        if (stopped()) return {};
        const auto refs = vfs.find_all(file);
        if (refs.empty()) continue;
        MapSet set{asset_stem(file).substr(5), {}};
        const std::string key = set.name + " " + std::to_string(vfs.stamp(refs[0]));
        std::vector<std::string> names;
        if (const auto it = known.find(key); it != known.end() && it->is_array()) {
            for (const json& name : *it) {
                if (name.is_string()) names.push_back(name.get<std::string>());
            }
        } else if (const auto data = vfs.read(refs[0])) {
            if (auto read = read_bsp_names(*data)) names = std::move(*read);
        }
        fresh[key] = names;
        set.names.insert(names.begin(), names.end());
        // The map script plays sounds and changes models.
        for (const std::string& script : {"maps/" + set.name + ".script", "sound/scripts/" + set.name + ".sounds"}) {
            if (const auto text = vfs.read(script)) {
                for (std::string& word : file_words(*text)) set.names.insert(std::move(word));
            }
        }
        source_of.push_back(refs[0].source);
        maps_in[refs[0].source].insert(set.name);
        out.push_back(std::move(set));
    }
    if (!cache.empty() && fresh != known) static_cast<void>(save_file(cache, fresh.dump(), {.backups = 0}));

    // Names of sound scripts lead to the sounds in them.
    std::unordered_map<std::string, std::vector<std::string>> sound_scripts;
    for (const std::string_view file : vfs.list("sound/scripts/", ".sounds")) {
        const auto text = vfs.read(file);
        if (!text) continue;
        std::string name, last;
        bool inside = false;
        for (std::size_t at = 0; at < text->size();) {
            const std::size_t from = text->find_first_not_of(" \t\r\n", at);
            if (from == std::string::npos) break;
            if (text->compare(from, 2, "//") == 0) {
                at = std::min(text->find('\n', from), text->size());
                continue;
            }
            const std::size_t end = std::min(text->find_first_of(" \t\r\n", from), text->size());
            const std::string word = text->substr(from, end - from);
            if (word == "{") inside = true, name = asset_stem(last);
            else if (word == "}") inside = false;
            else if (inside && word.find('/') != std::string::npos) sound_scripts[name].push_back(asset_stem(word));
            last = word;
            at = end;
        }
    }
    // What the skins of each model are called.
    std::vector<std::pair<std::string, std::vector<std::string>>> models;
    for (const std::string& name : vfs.names()) {
        if (stopped()) return {};
        if (!name.starts_with("models/") || !(name.ends_with(".md3") || name.ends_with(".mdc"))) continue;
        const auto data = vfs.read(name);
        const auto model = data ? parse_model(*data) : Result<Model>(data.error());
        if (!model) continue;
        std::vector<std::string> skins;
        for (const Model::Surface& surface : model->surfaces) {
            if (!surface.shader.empty()) skins.push_back(asset_stem(surface.shader));
        }
        if (!skins.empty()) models.emplace_back(asset_stem(name), std::move(skins));
    }
    for (std::size_t m = 0; m < out.size(); ++m) {
        MapSet& set = out[m];
        std::vector<std::string> more;
        for (const std::string& name : set.names) {
            if (const auto it = sound_scripts.find(name); it != sound_scripts.end()) more.insert(more.end(), it->second.begin(), it->second.end());
            // A shader shows a picture with another name.
            if (shaders.find(name)) more.push_back(asset_stem(shaders.picture(vfs, name)));
        }
        for (const auto& [name, skins] : models) {
            if (std::all_of(skins.begin(), skins.end(), [&](const std::string& skin) { return set.names.contains(skin); })) more.push_back(name);
        }
        const bool alone = maps_in[source_of[m]].size() == 1 && vfs.sources()[source_of[m]].type == AssetSource::Type::pk3;
        const std::string folder = "/" + set.name + "/";
        for (const std::string& name : vfs.names()) {
            if (name.find(folder) != std::string::npos) more.push_back(asset_stem(name));
            else if (alone && vfs.find_all(name).front().source == source_of[m]) more.push_back(asset_stem(name));
        }
        if (alone) {
            for (const auto& [name, entry] : shaders.entries()) {
                if (const auto refs = vfs.find_all(shaders.files()[entry.file]); !refs.empty() && refs.front().source == source_of[m]) more.push_back(name);
            }
        }
        set.names.insert(more.begin(), more.end());
    }
    return out;
}

} // namespace spline
