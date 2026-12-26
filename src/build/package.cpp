#include "build/package.h"

#include "bots/bot_files.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/tokenizer.h"
#include "vfs/map_sets.h"
#include "vfs/model.h"
#include "vfs/pk3_writer.h"
#include "vfs/shader_index.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

namespace fs = std::filesystem;

namespace spline {

std::string ArenaInfo::get(std::string_view key) const {
    for (const auto& [k, v] : keys) {
        if (iequals(k, key)) return v;
    }
    return {};
}

void ArenaInfo::set(std::string_view key, std::string value) {
    std::replace_if(value.begin(), value.end(), [](char c) { return c == '"' || c == '\n' || c == '\r'; }, ' '); // there is no way to write these
    for (auto& [k, v] : keys) {
        if (iequals(k, key)) {
            v = std::move(value);
            return;
        }
    }
    keys.emplace_back(key, std::move(value));
}

ArenaInfo new_arena(const std::string& map) {
    return {{{"map", map}, {"longname", map}, {"type", "wolfmp wolfsw wolflms"}, {"timelimit", "20"}, {"axisRespawnTime", "30"}, {"alliedRespawnTime", "20"}, {"briefing", ""}, {"lmsbriefing", ""}, {"axiswintext", ""}, {"alliedwintext", ""}}};
}

Result<ArenaInfo> parse_arena(std::string_view text) {
    Tokenizer words(text);
    Token t;
    const auto damaged = [&] { return Error{ErrorCode::corrupt, "the arena file is damaged near line " + std::to_string(t.line) + ".", "", "It is { \"key\" \"value\" } with quotes around each text."}; };
    if (words.next(t) != Tokenizer::Status::token || !t.is("{")) return damaged();
    ArenaInfo out;
    while (words.next(t) == Tokenizer::Status::token) {
        if (t.is("}")) return out;
        const std::string key(t.text);
        if (words.next(t) != Tokenizer::Status::token || t.is("}") || out.keys.size() > 200) return damaged();
        out.keys.emplace_back(key, std::string(t.text));
    }
    return damaged();
}

std::string write_arena(const ArenaInfo& arena) {
    std::string out = "{\n";
    for (const auto& [k, v] : arena.keys) out += "\t" + k + " \"" + v + "\"\n";
    return playable_arena(out + "}\n");
}

// PC_Int_Parse (bg_misc.c, and ui_shared.c in the original game) takes only a
// number without quotes. After any other word UI_LoadArenasFromFile
// (ui_gameinfo.c) gives up before it counts the map, so the next arena file
// takes its place in the list.
std::string playable_arena(std::string_view text) {
    std::string out, key;
    std::size_t key_at = 0; // where the last key begins in the new text
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t begin = i;
        const char c = text[i];
        if (static_cast<unsigned char>(c) <= ' ') {
            out += c, ++i;
            continue;
        }
        if (text.substr(i, 2) == "//" || text.substr(i, 2) == "/*") {
            const std::size_t end = c == '/' && text[i + 1] == '*' ? text.find("*/", i + 2) : text.find('\n', i);
            i = end == std::string_view::npos ? text.size() : text[i + 1] == '*' ? end + 2 : end;
            out += text.substr(begin, i - begin);
            continue;
        }
        const bool quoted = c == '"';
        if (quoted) {
            const std::size_t end = text.find('"', i + 1);
            i = end == std::string_view::npos ? text.size() : end + 1;
        } else {
            while (i < text.size() && static_cast<unsigned char>(text[i]) > ' ' && text[i] != '"' && text[i] != '{' && text[i] != '}') ++i;
            if (i == begin) ++i;
        }
        const std::string_view word = text.substr(begin, i - begin);
        if (key.empty()) {
            key_at = out.size();
            if (word != "{" && word != "}") key = word;
            out += word;
            continue;
        }
        const bool whole = iequals(key, "timelimit") || iequals(key, "axisrespawntime") || iequals(key, "alliedrespawntime");
        const bool place = iequals(key, "mapposition_x") || iequals(key, "mapposition_y");
        key.clear();
        if (!quoted || !(whole || place)) {
            out += word;
            continue;
        }
        const std::string_view inside = word.substr(1);
        const std::size_t first = inside.find_first_not_of(" \t");
        std::size_t last = first == std::string_view::npos ? inside.size() : first;
        const std::size_t digits = last < inside.size() && inside[last] == '-' ? ++last : last;
        bool point = false;
        for (; last < inside.size() && ((inside[last] >= '0' && inside[last] <= '9') || (place && !point && last > digits && inside[last] == '.')); ++last) point |= inside[last] == '.';
        if (last > digits) out += inside.substr(first, last - first);
        else out.resize(key_at); // no number, and the game does without
    }
    return out;
}

std::string command_map_shader(const std::string& map) {
    const std::string picture = "levelshots/" + map + "_cc";
    const auto shader = [&](const char* ending, const char* stage) {
        return picture + ending + "\n{\n\tnocompress\n\tnopicmip\n\tnomipmaps\n\t{\n\t\tclampmap " + picture + ".tga\n" + stage + "\t}\n}\n";
    };
    return shader("_automap", "\t\tdepthFunc equal\n\t\trgbGen identity\n") + shader("_trans", "\t\tblendFunc blend\n\t\trgbGen identity\n\t\talphaGen vertex\n");
}

bool is_stock_archive(const fs::path& pk3) {
    const std::string name = ascii_lower(path_to_utf8(pk3.filename())), folder = ascii_lower(path_to_utf8(pk3.parent_path().filename()));
    if (folder == "etmain") return name == "pak0.pk3" || name == "pak1.pk3" || name == "pak2.pk3" || name == "mp_bin.pk3";
    return folder == "legacy" && name.starts_with("legacy");
}

namespace {

class Collector {
public:
    Collector(const Vfs& vfs, const ShaderIndex& shaders, GameKind kind, PackageResult& result) : vfs_(vfs), shaders_(shaders), kind_(kind), result_(result) {
        for (const AssetSource& s : vfs.sources()) stock_.push_back(s.type == AssetSource::Type::pk3 && is_stock_archive(s.path));
        for (const std::string& name : vfs.names()) stems_[asset_stem(name)].push_back(&name);
    }

    std::map<std::string, std::string> files; // by name in the archive

    // A file that must be there under this name. False when nobody has it.
    bool file(const std::string& name) {
        if (files.contains(name) || seen_.contains(name)) return true;
        const auto refs = vfs_.find_all(name);
        if (refs.empty()) return false;
        seen_.insert(name);
        const auto stock = std::find_if(refs.begin(), refs.end(), [&](const AssetRef& r) { return stock_[r.source]; });
        if (stock != refs.end()) {
            const AssetSource& first = vfs_.sources()[refs[0].source];
            if (!stock_[refs[0].source]) result_.notes.push_back("Your game has a changed copy of " + name + " in " + path_to_utf8(first.path) + ". Players will see the one of the game, so it stays out.");
            else if (kind_ == GameKind::etlegacy && ascii_lower(path_to_utf8(vfs_.sources()[stock->source].path.parent_path().filename())) == "legacy") result_.notes.push_back("Only ET: Legacy has " + name + ". Players of the original game will miss it.");
            return true;
        }
        auto data = vfs_.read(refs[0]);
        if (!data) {
            result_.notes.push_back(data.error().text());
            return true;
        }
        const AssetSource& from = vfs_.sources()[refs[0].source];
        if (from.type == AssetSource::Type::pk3) borrowed_[path_to_utf8(from.path.filename())]++;
        const std::string& text = files.emplace(name, std::move(*data)).first->second;
        if (name.ends_with(".md3") || name.ends_with(".mdc") || name.ends_with(".mds")) {
            if (const auto model = parse_model(text)) {
                for (const Model::Surface& s : model->surfaces) {
                    if (!s.shader.empty()) surface(s.shader, name);
                }
            }
        } else if (name.ends_with(".skin")) words(text, name);
        return true;
    }

    // Every file with this name and any ending.
    bool any(const std::string& stem) {
        const auto it = stems_.find(stem);
        if (it == stems_.end()) return false;
        bool found = false;
        for (const std::string* name : it->second) {
            if (name->ends_with(".shader") || name->ends_with(".bsp") || name->ends_with(".map")) continue;
            found |= file(*name);
        }
        return found;
    }

    void surface(const std::string& name, const std::string& user) {
        const std::string stem = asset_stem(name);
        if (!surfaces_.insert(stem).second) return;
        const ShaderIndex::Entry* entry = shaders_.find(stem);
        if (!entry) {
            if (!any(stem)) miss(stem, user);
            return;
        }
        if (const std::string& script = shaders_.files()[entry->file]; !files.contains(script)) file(script);
        // Lines of the shader that name pictures the game loads (ParseShader and ParseStage in tr_shader.c).
        Tokenizer tokens(entry->def.text);
        Token t;
        std::string command;
        int argument = 0;
        while (tokens.next(t) == Tokenizer::Status::token) {
            if (t.new_line || t.is("{") || t.is("}")) command = ascii_lower(t.text), argument = 0;
            else if (++argument; t.text != "-" && !t.text.starts_with("$")) {
                const std::string word = asset_stem(t.text);
                if ((command == "map" || command == "clampmap" || command == "lightmap") && argument == 1) picture(word, stem);
                else if (command == "animmap" && argument > 1) picture(word, stem);
                else if (command == "implicitmap" || command == "implicitmask" || command == "implicitblend") picture(word, stem);
                else if (command == "skyparms" && argument != 2) {
                    for (const char* side : {"_rt", "_lf", "_bk", "_ft", "_up", "_dn"}) picture(word + side, stem);
                }
            } else if ((command == "implicitmap" || command == "implicitmask" || command == "implicitblend") && t.text == "-") picture(stem, stem);
        }
    }

    // Text that may name files, shaders and sounds, such as a script.
    void words(std::string_view text, const std::string& user) {
        for (const std::string& word : file_words(text)) {
            if (word.starts_with("maps/")) continue;
            if (shaders_.find(word)) surface(word, user);
            else if (!any(word) && (word.starts_with("sound/") || word.starts_with("models/") || word.starts_with("textures/"))) miss(word, user);
        }
    }

    void finish() {
        for (const auto& [pk3, count] : borrowed_) result_.notes.push_back(std::to_string(count) + (count == 1 ? " file comes" : " files come") + " from " + pk3 + ". Ask its author, and name them in your readme.");
    }

private:
    void picture(const std::string& stem, const std::string& user) {
        if (!any(stem)) miss(stem, user);
    }
    void miss(const std::string& name, const std::string& user) {
        if (missed_.insert(name).second) result_.missing.push_back(name + ", used by " + user);
    }

    const Vfs& vfs_;
    const ShaderIndex& shaders_;
    GameKind kind_;
    PackageResult& result_;
    std::vector<bool> stock_;
    std::unordered_map<std::string, std::vector<const std::string*>> stems_;
    std::set<std::string> seen_, surfaces_, missed_;
    std::map<std::string, int> borrowed_;
};

} // namespace

Result<PackageResult> make_package(const PackageRequest& r, Job* job) {
    const auto step = [&](float part, const char* text) {
        if (job) job->report(part, text);
        return !(job && job->cancel_requested());
    };
    const auto stopped = [] { return Error{ErrorCode::cancelled, "stopped.", "", ""}; };
    if (!step(0, "Reading the game files")) return stopped();
    const fs::path maps = r.home / "etmain" / "maps";
    auto bsp = read_file(maps / (r.name + ".bsp"), 512ull << 20);
    if (!bsp) return Error{ErrorCode::not_found, "the map is not compiled yet.", path_to_utf8(maps / (r.name + ".bsp")), "Press Compile only first, with the quality \"Final\"."};
    const auto names = read_bsp_names(*bsp);
    if (!names) return names.error();
    GameProfile profile = r.profile;
    profile.home_path = r.home;
    const auto vfs = Vfs::mount(profile, job);
    if (!vfs) return vfs.error();
    const ShaderIndex shaders = ShaderIndex::build(**vfs, profile.kind, job);
    if (!step(0.4f, "Collecting what the map uses")) return stopped();

    PackageResult out;
    Collector c(**vfs, shaders, profile.kind, out);
    const std::string base = "maps/" + r.name;
    // The finished map, also when an archive hides it.
    const auto own = [&](const fs::path& from, const std::string& name) {
        auto data = read_file(from, 512ull << 20);
        if (!data) return false;
        c.files[name] = std::move(*data);
        return true;
    };
    std::error_code ec;
    for (fs::directory_iterator at(maps / r.name, ec), end; !ec && at != end; at.increment(ec)) {
        const std::string name = ascii_lower(path_to_utf8(at->path().filename()));
        if (name.starts_with("lm_")) own(at->path(), base + "/" + name);
    }
    own(r.home / "etmain" / "scripts" / ("q3map2_" + r.name + ".shader"), "scripts/q3map2_" + r.name + ".shader");
    for (const char* ending : {".script", "_lms.script", ".objdata", "_lms.objdata", ".stats", "_tracemap.tga"}) own(maps / (r.name + ending), base + ending);
    if (own(r.home / "etmain" / "scripts" / (r.name + ".arena"), "scripts/" + r.name + ".arena")) c.files["scripts/" + r.name + ".arena"] = playable_arena(c.files["scripts/" + r.name + ".arena"]);
    else out.missing.push_back("scripts/" + r.name + ".arena. Without it the map is in no menu. Fill in the texts in the Release window");
    if (const auto it = c.files.find(base + ".script"); it != c.files.end()) c.words(it->second, base + ".script");
    else out.notes.push_back("The map has no script, so no team can win. Add an objective.");
    for (const std::string& file : {"sound/scripts/" + r.name + ".sounds", "sound/maps/" + r.name + ".sps"}) {
        if (!c.file(file)) continue;
        if (const auto it = c.files.find(file); it != c.files.end()) c.words(std::string(it->second), file);
    }
    if (!c.files.contains(base + ".objdata")) out.notes.push_back("The limbo screen says nothing about the objectives. Write the texts in the Release window, below \"Objectives in the limbo screen\".");
    c.files[base + ".bsp"] = std::move(*bsp);
    // The names in the map are surfaces, and words from its entities.
    for (const std::string& name : *names) {
        if (job && job->cancel_requested()) return stopped();
        if (name.starts_with("maps/") || name == "noshader" || name.starts_with("*")) continue;
        const ShaderIndex::Entry* entry = shaders.find(name);
        const bool file_like = name.starts_with("textures/") || name.starts_with("models/") || name.starts_with("sound/");
        if (entry) c.surface(name, "the map");
        else if (!c.any(name) && file_like) out.missing.push_back(name + ", used by the map");
    }
    // Pictures (cg_loadpanel.c and cg_main.c).
    if (!c.any("levelshots/" + r.name)) out.missing.push_back("levelshots/" + r.name + ".tga, the picture of the loading screen. Make it in the Release window");
    if (!c.any("levelshots/" + r.name + "_cc")) out.missing.push_back("levelshots/" + r.name + "_cc.tga, the command map. Make it in the Release window");
    else {
        for (const char* ending : {"_cc_automap", "_cc_trans"}) c.surface("levelshots/" + r.name + ending, "the command map");
    }
    // Omni-bot reads its own folder, so whoever runs a server unpacks these.
    if (!r.source_map.empty()) {
        const BotPaths bots = bot_files_of(r.source_map);
        const std::string nav = "omni-bot/et/nav/" + r.name;
        const bool way = own(bots.way, nav + ".way");
        own(bots.goals, nav + "_goals.gm");
        own(bots.script, nav + ".gm");
        out.notes.push_back(way ? "Omni-bot does not read pk3 files. For bots, a server needs the folder omni-bot from this pk3 beside its own." : "There are no waypoints beside the map, so bots cannot play it.");
        for (const char* ending : {"_readme.txt", ".txt"}) own(r.source_map.parent_path() / (path_to_utf8(r.source_map.stem()) + ending), r.name + ending);
    }
    c.finish();

    if (!step(0.7f, "Writing the pk3")) return stopped();
    Pk3Writer writer;
    std::uint64_t total = 0;
    for (const auto& [name, data] : c.files) total += data.size();
    if (total > (std::uint64_t{2000} << 20)) return Error{ErrorCode::too_large, "the package would be larger than 2 GB.", r.name, "Leave out some sounds or pictures."};
    for (const auto& [name, data] : c.files) {
        if (job && job->cancel_requested()) return stopped();
        if (auto s = writer.add(name, data); !s) return s.error();
        out.files.push_back(name);
    }
    const std::string archive = writer.finish();
    out.size = archive.size();
    fs::create_directories(r.to.parent_path(), ec);
    if (auto s = save_file(r.to, archive, {.backups = 1}); !s) return s.error();
    // A pk3 that cannot be opened again must not go out.
    if (const auto again = Pk3::open(r.to); !again || (*again)->entries().size() != out.files.size()) return Error{ErrorCode::corrupt, "the new pk3 cannot be read again.", path_to_utf8(r.to), "Try another folder."};
    return out;
}

} // namespace spline
