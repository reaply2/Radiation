#include "build/compile.h"

#include "build/blend.h"

#include "core/file_io.h"
#include "core/log.h"
#include "core/platform.h"
#include "core/profile.h"
#include "map/io.h"
#include "map/limits.h"
#include "map/sky.h"
#include "map/sky_flight.h"
#include "map/blocker.h"
#include "map/small_detail.h"
#include "map/solid.h"
#include "vfs/plants.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <optional>
#include <thread>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace spline {
namespace {

constexpr std::uint64_t max_bsp = 512ull << 20;

std::string hex(std::uint64_t value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(value));
    return text;
}

// Entities that q3map2 itself uses, for light, models, decals and targets of
// lights. All others only pass through it.
bool compiled_class(std::string_view classname) {
    for (const std::string_view start : {"worldspawn", "light", "misc_model", "_", "info_null", "info_notnull", "func_group", "target_position", "advertisement"}) {
        if (classname.starts_with(start)) return true;
    }
    return classname.empty();
}

// Keys of brush entities that only the game reads.
bool game_key(std::string_view key) {
    for (const std::string_view name : {"scriptname", "speed", "wait", "delay", "random", "health", "dmg", "message", "track", "noise", "score", "allowteams", "shortname", "customimage", "customalliesimage", "customaxisimage", "constructible_class"}) {
        if (iequals(key, name)) return true;
    }
    return false;
}

fs::path maps_folder(const CompileRequest& r) { return r.work_folder / "etmain" / "maps"; }

} // namespace

const std::vector<CompilePreset>& standard_presets() {
    // -fast and -faster leave out light that hardly shows. -samples only looks
    // twice where shadows end, and so costs little.
    static const std::vector<CompilePreset> presets = {
        {"Quick look", "-meta", "-fast", "-faster -cheapgrid"},
        {"Normal", "-meta", "-saveprt", "-fast -samples 2 -patchshadows"},
        {"Final", "-meta", "-saveprt", "-fast -samples 4 -bounce 2 -bouncegrid -patchshadows"},
    };
    return presets;
}

std::vector<std::string> split_options(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    bool quoted = false, any = false;
    for (const char c : text) {
        if (c == '"') quoted = !quoted, any = true;
        else if (!quoted && static_cast<unsigned char>(c) <= ' ') {
            if (any) out.push_back(std::move(word));
            word.clear();
            any = false;
        } else word += c, any = true;
    }
    if (any) out.push_back(std::move(word));
    return out;
}

std::string map_name(const fs::path& file) {
    std::string name = ascii_lower(path_to_utf8(file.stem()));
    for (char& c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) c = '_';
    }
    name.resize(std::min<std::size_t>(name.size(), 48)); // MAX_QPATH is 64, with maps/ and .bsp
    return name.empty() ? "untitled" : name;
}

fs::path find_compiler(const GameProfile& profile, const fs::path& program_folder) {
    if (!profile.compiler.empty()) return profile.compiler;
#if defined(_WIN32)
    const char* const name = "q3map2.exe";
#else
    const char* const name = "q3map2";
#endif
    std::error_code ec;
    // The last one is where tools/q3map2 builds it.
    for (const fs::path& folder : {program_folder, program_folder / "q3map2", program_folder.parent_path().parent_path() / "q3map2"}) {
        if (fs::is_regular_file(folder / name, ec)) return folder / name;
    }
    return {};
}

std::vector<ProcessOptions> compile_commands(const CompileRequest& r) {
    std::vector<std::string> common = {"-game", "et"};
    const auto add = [&](const char* option, const fs::path& path) {
        if (!path.empty()) common.insert(common.end(), {option, path_to_utf8(path)});
    };
    // The home folder comes before the game folder, as in the game.
    add("-fs_basepath", r.work_folder);
    add("-fs_basepath", r.profile.home_path);
    add("-fs_basepath", r.profile.base_path);
    if (!r.profile.mod.empty() && !iequals(r.profile.mod, "etmain")) common.insert(common.end(), {"-fs_game", r.profile.mod});
    for (const fs::path& folder : r.profile.extra_folders) add("-fs_pakpath", folder);
    add("-fs_pakpath", r.profile.imported);
    common.insert(common.end(), {"-threads", std::to_string(std::clamp(std::thread::hardware_concurrency(), 2u, 65u) - 1)});

    const std::string file = path_to_utf8(maps_folder(r) / (r.name + ".map"));
    std::vector<ProcessOptions> out;
    const auto stage = [&](const char* name, const std::string& options) {
        ProcessOptions command{r.compiler, common, r.work_folder, true, true};
        if (*name) command.arguments.push_back(name);
        for (std::string& option : split_options(options)) command.arguments.push_back(std::move(option));
        command.arguments.push_back(file);
        out.push_back(std::move(command));
    };
    stage("", r.preset.bsp.empty() ? "-meta" : r.preset.bsp);
    if (!r.preset.vis.empty()) stage("-vis", "-saveprt " + r.preset.vis); // keeps the portals for the view
    if (!r.preset.light.empty()) stage("-light", (r.smooth ? "-shade " : "") + r.preset.light);
    return out;
}

CompileState describe(const CompileRequest& r) {
    CompileState state;
    std::string structure, entities;
    // Two different lists must not give the same text.
    const auto put = [](std::string& out, std::string_view text) { out += std::to_string(text.size()) + ":" + std::string(text); };
    MapContent shapes; // the primitives, in the order of the file
    shapes.text = r.map.text;
    shapes.shaders = r.map.shaders;
    shapes.brush_format = r.map.brush_format;
    for (const Entity& entity : r.map.entities) {
        const std::string_view classname = entity.classname();
        const bool solid = !entity.primitives.empty(), compiled = compiled_class(classname);
        if (solid || compiled) {
            Entity shape;
            shape.primitives = entity.primitives;
            shapes.entities.push_back(std::move(shape));
        } else {
            const std::string* origin = entity.find("origin");
            state.spots.push_back(origin ? *origin : "");
        }
        put(entities, "{");
        for (const KeyValue& kv : entity.keys) {
            put(entities, kv.key);
            put(entities, kv.value);
            if (compiled || (solid && !game_key(kv.key))) {
                put(structure, kv.key);
                put(structure, kv.value);
            }
        }
        if (solid || compiled) put(structure, "}");
    }
    structure += write_map(shapes);
    state.structure = hex(hash64(structure));
    state.entities = hex(hash64(entities));
    std::string options;
    for (const ProcessOptions& command : compile_commands(r)) put(options, shown_command(command));
    // Shaders decide what a surface does, so a changed one counts. Textures do not.
    std::error_code ec;
    for (const fs::path& base : {r.profile.home_path, r.profile.base_path}) {
        for (const std::string& mod : {std::string("etmain"), r.profile.mod}) {
            if (base.empty() || mod.empty()) continue;
            for (fs::directory_iterator at(base / mod / "scripts", ec), end; !ec && at != end; at.increment(ec)) {
                std::error_code own;
                const std::string own_name = path_to_utf8(at->path().filename());
                // The editor writes these itself, and what they say follows from the map.
                if (own_name.starts_with("spline_") || own_name.starts_with("q3map2_") || own_name.starts_with("levelshots_")) continue;
                if (iequals(path_to_utf8(at->path().extension()), ".shader")) put(options, path_to_utf8(at->path()) + std::to_string(at->file_size(own)) + std::to_string(at->last_write_time(own).time_since_epoch().count()));
            }
        }
    }
    if (!r.profile.imported.empty()) {
        for (fs::directory_iterator at(r.profile.imported / "scripts", ec), end; !ec && at != end; at.increment(ec)) {
            std::error_code own;
            put(options, path_to_utf8(at->path()) + std::to_string(at->file_size(own)) + std::to_string(at->last_write_time(own).time_since_epoch().count()));
        }
    }
    const auto written = fs::last_write_time(r.compiler, ec);
    if (!ec) put(options, std::to_string(written.time_since_epoch().count()));
    state.options = hex(hash64(options));
    return state;
}

CompilePlan plan_compile(const CompileState& now, const CompileState* before, const std::function<bool(Vec3)>& inside) {
    if (!before) return {CompileNeed::everything, "It was not compiled before."};
    if (now.options != before->options) return {CompileNeed::everything, "The settings or the shaders changed."};
    if (now.structure != before->structure) return {CompileNeed::everything, "The shapes or the light changed."};
    if (now.entities == before->entities) return {CompileNeed::nothing, "Nothing changed."};
    // A new place outside the walls would be a leak that only a full run finds.
    if (before->leaked) return {CompileNeed::everything, "The map had a hole."};
    std::vector<std::string> old = before->spots;
    std::sort(old.begin(), old.end());
    for (const std::string& spot : now.spots) {
        if (std::binary_search(old.begin(), old.end(), spot)) continue;
        Vec3 place{};
        if (std::sscanf(spot.c_str(), "%lf %lf %lf", &place.x, &place.y, &place.z) != 3 || !inside(place)) return {CompileNeed::everything, "Something was placed near a wall or outside."};
    }
    return {CompileNeed::entities, "Only things for the game changed."};
}

bool open_place(std::string_view bsp, Vec3 place) {
    // qfiles.h: dheader_t, dplane_t, dnode_t and dleaf_t. A leaf with cluster -1 is solid or outside.
    const auto number = [&](std::size_t at) {
        std::int32_t v = 0;
        if (at + 4 <= bsp.size()) std::memcpy(&v, bsp.data() + at, 4);
        return v;
    };
    if (bsp.size() < 144 || bsp.substr(0, 4) != "IBSP") return false;
    struct Lump {
        std::size_t from = 0, count = 0, record = 0;
    };
    const auto lump = [&](std::size_t index, std::size_t record) -> Lump {
        const std::int64_t from = number(8 + index * 8), size = number(12 + index * 8);
        if (from < 0 || size < 0 || from + size > static_cast<std::int64_t>(bsp.size())) return {0, 0, record};
        return {static_cast<std::size_t>(from), static_cast<std::size_t>(size) / record, record};
    };
    const Lump planes = lump(2, 16), nodes = lump(3, 36), leafs = lump(4, 48);
    if (nodes.count == 0) return false;
    std::int32_t at = 0;
    for (std::size_t steps = 0; at >= 0; ++steps) {
        if (static_cast<std::size_t>(at) >= nodes.count || steps > nodes.count) return false;
        const std::size_t node = nodes.from + static_cast<std::size_t>(at) * nodes.record;
        const std::int32_t plane = number(node);
        if (plane < 0 || static_cast<std::size_t>(plane) >= planes.count) return false;
        std::array<float, 4> p;
        std::memcpy(p.data(), bsp.data() + planes.from + static_cast<std::size_t>(plane) * planes.record, 16);
        const double side = p[0] * place.x + p[1] * place.y + p[2] * place.z - p[3];
        at = number(node + (side >= 0 ? 4 : 8));
    }
    const std::size_t leaf = static_cast<std::size_t>(-(static_cast<std::int64_t>(at) + 1));
    return leaf < leafs.count && number(leafs.from + leaf * leafs.record) >= 0;
}

std::vector<std::string> add_index_maps(CompileRequest& r, const Vfs* vfs) {
    std::vector<std::string> notes;
    std::vector<fs::path> beside; // the files in the folder of the map, read once
    bool listed = false;
    for (Entity& e : r.map.entities) {
        if (e.primitives.empty()) continue;
        const auto is_picture = [](const KeyValue& kv) { return iequals(kv.key, "_indexmap") || iequals(kv.key, "alphamap"); };
        for (KeyValue& kv : e.keys) {
            if (!is_picture(kv) || kv.value.empty()) continue;
            std::string wanted = kv.value;
            std::replace(wanted.begin(), wanted.end(), '\\', '/');
            const std::string name = wanted.substr(wanted.rfind('/') + 1);
            if (!listed) {
                listed = true;
                std::error_code ec;
                if (!r.source_folder.empty()) for (fs::directory_iterator at(r.source_folder, ec), end; !ec && at != end; at.increment(ec)) {
                    std::error_code own;
                    if (at->is_regular_file(own)) beside.push_back(at->path());
                }
            }
            // Only the name counts, so that a map cannot ask for files elsewhere. Windows does not tell capitals apart, and Linux does.
            const auto found = std::find_if(beside.begin(), beside.end(), [&](const fs::path& p) { return iequals(path_to_utf8(p.filename()), name); });
            if (found != beside.end()) {
                const auto data = read_file(*found, 16u << 20);
                if (data) {
                    // A changed picture has another name, so the map is compiled again.
                    const std::string copy = "spline/index_" + hex(hash64(*data)) + ascii_lower(path_to_utf8(found->extension()));
                    std::error_code ec;
                    fs::create_directories(r.work_folder / "etmain" / "spline", ec);
                    if (const Status s = save_file(r.work_folder / "etmain" / copy, *data, {.backups = 0}); s) {
                        kv.value = copy, kv.raw = {};
                        continue;
                    } else notes.push_back(s.error().text());
                } else notes.push_back(data.error().text());
            } else if (vfs && !vfs->find_all(wanted).empty()) continue;
            notes.push_back("The ground needs the picture " + name + ", which says where each of its textures goes, and it was not found. The ground keeps the textures of its blocks. Copy " + name + " into the folder of the map.");
            kv.key.clear();
        }
        std::erase_if(e.keys, [](const KeyValue& kv) { return kv.key.empty(); });
    }
    return notes;
}

std::vector<std::string> add_blends(CompileRequest& r, std::shared_ptr<const Vfs> vfs, const ShaderIndex* shaders) {
    // Only maps that need it wait for the list of the game files.
    const auto uses_pak = [&](ShaderId id) { return ascii_lower(r.map.shaders.name(id)).starts_with(pak_folder.substr(9)); };
    const auto needs = [&](const PrimitivePtr& p) {
        if (const Brush* b = p->brush()) return std::any_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return uses_pak(f.shader); });
        return p->patch() && (uses_pak(p->patch()->shader) || blend_of(*p->patch()));
    };
    const bool skies = !sky_lights(r.map).empty();
    const bool models = has_solids(r.map);
    const bool still = std::any_of(r.map.entities.begin(), r.map.entities.end(), [](const Entity& e) { return iequals(e.classname(), "misc_model"); });
    const bool any = skies || models || still || std::any_of(r.map.entities.begin(), r.map.entities.end(), [&](const Entity& e) { return is_terrain(e) || std::any_of(e.primitives.begin(), e.primitives.end(), needs); });
    std::optional<ShaderIndex> own;
    if (any && (!vfs || !shaders)) {
        if (auto mounted = Vfs::mount(r.profile)) {
            vfs = *mounted;
            own = ShaderIndex::build(*vfs, r.profile.kind);
            shaders = &*own;
        }
    }
    std::vector<std::string> model_notes;
    const bool pictures = std::any_of(r.map.entities.begin(), r.map.entities.end(), [](const Entity& e) { return !e.primitives.empty() && (e.find("_indexmap") || e.find("alphamap")); });
    if (pictures) {
        if (!vfs) if (auto mounted = Vfs::mount(r.profile)) vfs = *mounted;
        model_notes = add_index_maps(r, vfs.get());
    }
    add_map_area(r.map); // or shells of a mortar are lost above the sky
    add_bullet_walls(r.map, r.profile.kind, &model_notes);
    if (models && vfs && shaders) add_solids(r.map, *vfs, *shaders, &model_notes);
    BlendFiles files = any ? prepare_blends(r.map, look_up_in(vfs, shaders)) : BlendFiles{};
    if (r.small_detail) make_small_detail(r.map, &r.news, &r.made_detail);
    files.notes.insert(files.notes.end(), model_notes.begin(), model_notes.end());
    // Our own plants are in no folder where the compiler could find them.
    for (const Entity& e : r.map.entities) {
        const std::string* name = e.find("model");
        const Plant* plant = name && iequals(e.classname(), "misc_model") ? find_plant(normalize_asset_name(*name)) : nullptr;
        if (plant) files.pictures.try_emplace(normalize_asset_name(*name), write_model(make_plant(*plant)));
    }
    if (still && vfs && shaders) files.shader += prepare_models(r.map, *vfs, *shaders);
    if (skies) files.shader += prepare_skies(r.map, shaders, files.notes);
    const fs::path game = r.work_folder / "etmain", script = game / "scripts" / ("spline_" + r.name + ".shader");
    // The compiler reads only the shader files that some shaderlist.txt names, or
    // all when there is none (LoadShaderInfo in shaders.cpp). Ours adds to the
    // others, and names all files, so that nothing is lost where ours is the only one.
    const fs::path list = game / "scripts" / "shaderlist.txt";
    std::error_code ec;
    // The scripts of imported assets are in no list of the game.
    const auto own_scripts = [&] {
        for (const std::string_view name : vfs ? vfs->list("scripts/", ".shader") : std::vector<std::string_view>{}) for (const AssetRef& ref : vfs->find_all(name)) if (!r.profile.imported.empty() && vfs->sources()[ref.source].path == r.profile.imported) return true;
        return false;
    };
    if (files.shader.empty() && files.pictures.empty()) fs::remove(script, ec);
    if (files.shader.empty() && files.pictures.empty() && !own_scripts()) {
        fs::remove(list, ec);
        return std::move(files.notes);
    }
    fs::create_directories(game / "scripts", ec);
    fs::create_directories(game / "spline", ec);
    fs::create_directories(game / "models" / "spline", ec);
    const bool ours = !files.shader.empty() || !files.pictures.empty();
    std::string names = ours ? "spline_" + r.name + "\n" : "";
    if (vfs) {
        for (const std::string_view name : vfs->list("scripts/", ".shader")) {
            const std::string file(name.substr(name.rfind('/') + 1));
            if (file.find_first_of(" \t") == std::string::npos) names += file.substr(0, file.size() - 7) + "\n";
        }
    }
    r.smooth = files.smooth;
    Status s;
    if (ours) s = save_file(script, files.shader, {.backups = 0});
    if (s) s = save_file(list, names, {.backups = 0});
    for (const auto& [name, data] : files.pictures) {
        if (s) s = save_file(game / name, data, {.backups = 0});
    }
    if (!s) files.notes.push_back(s.error().text());
    return std::move(files.notes);
}

Result<CompileResult> compile_map(const CompileRequest& r, Job& job, const std::function<void(std::string_view)>& output) {
    SPLINE_ZONE("compile_map");
    const auto start = std::chrono::steady_clock::now();
    if (r.compiler.empty()) {
        return Error{ErrorCode::not_found, "there is no map compiler.", "", "Choose q3map2 in the game settings. It comes with NetRadiant-custom, and docs/editor.md tells how to build it."};
    }
    const fs::path maps = maps_folder(r);
    const fs::path base = maps / r.name, state_file = r.work_folder / (r.name + ".json");
    const auto file = [&](const char* ending) { return fs::path(base) += ending; };
    std::error_code ec;
    fs::create_directories(maps, ec);
    if (ec) return Error{ErrorCode::io, "the work folder cannot be made: " + ec.message(), path_to_utf8(maps), "Check that the disk is not full."};

    if (output) for (const std::string& line : r.news) output(line + "\n");
    job.report(0, "Looking at what changed");
    CompileResult result;
    result.bsp = file(".bsp");
    const CompileState now = describe(r);
    std::optional<CompileState> before;
    if (!r.from_scratch && fs::exists(result.bsp, ec)) {
        if (const auto text = read_file(state_file, 16u << 20)) {
            const json saved = json::parse(*text, nullptr, false);
            try {
                if (saved.is_object() && saved.at("bsp_size") == fs::file_size(result.bsp)) {
                    before = CompileState{saved.at("structure"), saved.at("entities"), saved.at("options"), saved.at("spots"), saved.at("leaked")};
                    for (const json& p : saved.at("leak_line")) result.leak_line.push_back({p.at(0), p.at(1), p.at(2)});
                }
            } catch (const std::exception&) {
                before.reset(); // an old or damaged note only costs time
            }
        }
    }
    std::optional<std::string> bsp;
    result.plan = plan_compile(now, before ? &*before : nullptr, [&](Vec3 place) {
        if (!bsp) {
            auto data = read_file(result.bsp, max_bsp);
            bsp = data ? std::move(*data) : std::string();
        }
        return open_place(*bsp, place);
    });
    bsp.reset();
    output("Map: " + r.name + "\n" + result.plan.reason + "\n");
    result.leaked = before && before->leaked;
    // What only the finished file shows.
    const auto look_at_result = [&] {
        if (const auto data = read_file(result.bsp, max_bsp)) for (Diagnostic& d : check_compiled(*data)) {
            if (result.too_much.empty()) result.too_much = d.message;
            result.items.push_back({d.severity, std::move(d.message), "", -1, -1, std::nullopt, 0});
        }
    };
    if (result.plan.need == CompileNeed::nothing) {
        look_at_result();
        return result;
    }
    result.leaked = false;
    result.leak_line.clear();

    // The note goes first: a stopped run must not count as finished.
    fs::remove(state_file, ec);
    if (auto saved = save_file(file(".map"), write_map(r.map), {.backups = 0}); !saved) return saved.error();
    std::vector<ProcessOptions> commands = compile_commands(r);
    if (result.plan.need == CompileNeed::entities) {
        commands.resize(1);
        auto& arguments = commands[0].arguments;
        arguments.insert(arguments.end() - 1, "-onlyents");
    } else {
        for (const char* ending : {".bsp", ".lin", ".prt", ".srf"}) fs::remove(file(ending), ec);
        fs::remove_all(base, ec); // light pictures of the last run, in the work folder
    }

    CompileLog log;
    std::string everything;
    const auto print = [&](std::string_view text) {
        if (everything.size() < (32u << 20)) everything += text;
        output(text);
    };
    constexpr std::array<const char*, 3> names = {"Shapes", "Visibility", "Light"};
    constexpr std::array<float, 4> parts = {0, 0.2f, 0.45f, 1};
    bool took_back = r.made_detail.empty() || result.plan.need != CompileNeed::everything;
    for (std::size_t next = 0; next < commands.size(); ++next) {
        const ProcessOptions& command = commands[next];
        const auto& a = command.arguments;
        const std::size_t stage = std::find(a.begin(), a.end(), "-light") != a.end() ? 2 : std::find(a.begin(), a.end(), "-vis") != a.end() ? 1 : 0;
        // Without a closed map there are no portals, and vis would only fail.
        if (stage == 1 && log.leaked()) {
            print("\nVisibility is left out, because the map has a hole.\n");
            continue;
        }
        const std::string line = shown_command(command);
        result.commands.push_back(line);
        print("\n> " + line + "\n");
        log.begin_stage();
        const auto show = [&] { job.report(parts[stage] + (parts[stage + 1] - parts[stage]) * log.progress(), std::string(names[stage]) + (log.step().empty() ? "" : ": " + log.step())); };
        show();
        const auto code = run_process(command, [&](std::string_view text) {
            log.add(text);
            print(text);
            show();
        }, [&] { return job.cancel_requested(); });
        log.finish();
        static_cast<void>(save_file(file(".log"), everything, {.backups = 0}));
        if (!code) return code.error();
        if (*code != 0 || log.failed()) {
            std::vector<LogItem> items = log.items();
            const auto problem = std::find_if(items.begin(), items.end(), [](const LogItem& i) { return i.severity == Severity::error; });
            if (problem == items.end()) items.push_back({Severity::error, "the compiler stopped with code " + std::to_string(*code) + ".", "Look at the compile log for the last lines.", -1, -1, std::nullopt, 0});
            result.items = std::move(items);
            locate(result.items, r.map);
            result.bsp.clear();
            result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            return result;
        }
        // Blocks that we called detail may have closed the map after all. Then once more as the map says.
        if (stage == 0 && log.leaked() && !took_back) {
            took_back = true;
            MapContent as_it_was = r.map;
            undo_small_detail(as_it_was, r.made_detail);
            if (auto saved = save_file(file(".map"), write_map(as_it_was), {.backups = 0}); !saved) return saved.error();
            for (const char* ending : {".bsp", ".lin", ".prt", ".srf"}) fs::remove(file(ending), ec);
            log = CompileLog{};
            print("\nThere is a hole when small blocks count as detail, so this is done again with the blocks as they are in your map.\n");
            --next;
        }
    }
    result.items = log.items();
    result.leaked = log.leaked();
    locate(result.items, r.map);
    if (result.leaked) {
        if (const auto text = read_file(file(".lin"), 16u << 20)) result.leak_line = read_leak_line(*text);
    }
    if (!fs::exists(result.bsp, ec)) return Error{ErrorCode::internal, "the compiler ended without making a map.", path_to_utf8(result.bsp), "Look at the compile log for the reason."};
    look_at_result();
    json line = json::array();
    for (const Vec3& p : result.leak_line) line.push_back({p.x, p.y, p.z});
    const json note{{"structure", now.structure}, {"entities", now.entities}, {"options", now.options}, {"spots", now.spots}, {"leaked", result.leaked}, {"leak_line", line}, {"bsp_size", fs::file_size(result.bsp, ec)}};
    static_cast<void>(save_file(state_file, note.dump(-1, ' ', false, json::error_handler_t::replace), {.backups = 0}));
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return result;
}

} // namespace spline
