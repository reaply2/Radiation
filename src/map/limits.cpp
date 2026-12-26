#include "map/limits.h"

#include "core/platform.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace spline {
namespace {

// Of both games, if nothing else is said.
constexpr std::size_t max_brushes = 16384;       // MAX_MAP_BRUSHES in qfiles.h. Older compilers stop there
constexpr std::size_t max_sides = 0x100000;      // MAX_MAP_BRUSHSIDES in qfiles.h
constexpr std::size_t max_shaders = 0x400;       // MAX_MAP_SHADERS in qfiles.h
constexpr std::size_t max_entity_text = 0x40000; // MAX_MAP_ENTSTRING in qfiles.h
constexpr std::size_t max_shapes = 511;          // MAX_SUBMODELS is 512 with the world, see CMod_LoadSubmodels in cm_load.c
// G_Spawn in g_utils.c ends at ENTITYNUM_MAX_NORMAL, 1022. The first 64 are for
// players (MAX_CLIENTS), and InitBodyQue in g_client.c takes 8.
constexpr std::size_t max_live = 1022 - 64 - 8;
// G_FindConfigstringIndex in g_utils.c never uses the first place of a list.
constexpr std::size_t max_models = 255;          // MAX_MODELS in q_shared.h
constexpr std::size_t max_sounds = 255;          // MAX_SOUNDS in q_shared.h
constexpr std::size_t max_pictures = 31;         // MAX_CS_SHADERS in q_shared.h
constexpr std::size_t max_moving_lights = 15;    // MAX_DLIGHT_CONFIGSTRINGS in q_shared.h
constexpr std::size_t max_objectives = 18;       // MAX_OID_TRIGGERS in bg_public.h
constexpr std::size_t max_spawn_areas = 16;      // MAX_MULTI_SPAWNTARGETS in q_shared.h
constexpr std::size_t max_paths = 512;           // MAX_SPLINE_PATHS in bg_public.h
constexpr std::size_t max_cameras = 32;          // MAX_LIMBO_CAMS in g_local.h
constexpr std::size_t max_still_models = 1024;   // MAX_STATIC_GAMEMODELS in cg_local.h
constexpr std::size_t max_sent = 16000;          // MAX_GAMESTATE_CHARS in q_shared.h
constexpr std::size_t max_keys = 64;             // MAX_SPAWN_VARS in g_local.h
constexpr std::size_t max_key_text = 2048;       // MAX_SPAWN_VARS_CHARS in g_local.h
constexpr std::size_t max_value = 1023;          // MAX_TOKEN_CHARS in q_shared.h, with its end
constexpr std::size_t max_light_pictures = 256;  // MAX_LIGHTMAPS in tr_local.h

const std::string& text_of(const Entity& e, std::string_view key) {
    static const std::string none;
    const std::string* v = e.find(key);
    return v ? *v : none;
}

bool one_of(std::string_view name, std::initializer_list<std::string_view> list) {
    return std::any_of(list.begin(), list.end(), [&](std::string_view n) { return iequals(name, n); });
}

} // namespace

bool stays_in_game(const Entity& e) {
    const std::string_view name = e.classname();
    // Built into the map or thrown away by q3map2.
    if (name.empty() || one_of(name, {"worldspawn", "func_group", "_decal", "misc_skybox", "misc_model"})) return false;
    // Freed at once, see SP_light and SP_info_null in g_misc.c and SP_path_corner_2 and SP_info_train_spline_main in g_mover.c.
    if (one_of(name, {"light", "lightjunior", "info_null", "path_corner_2", "info_train_spline_main", "info_train_spline_control"})) return false;
    // SP_misc_gamemodel in g_misc.c leaves those that nobody talks to to the players' computers.
    if (iequals(name, "misc_gamemodel")) return !text_of(e, "scriptname").empty() || !text_of(e, "targetname").empty() || std::atoi(text_of(e, "spawnflags").c_str()) != 0;
    return true;
}

std::vector<MapNumber> map_numbers(const MapContent& map, const ScriptLoad& script) {
    const auto number = [](const char* name, const char* help, std::size_t limit, bool stops = false, const char* over = "", const char* todo = "") {
        MapNumber n;
        n.name = name, n.help = help, n.limit = limit, n.stops = stops, n.over = over, n.todo = todo;
        return n;
    };
    MapNumber brushes = number("Blocks", "Solid blocks, those of trees and other models not counted.", max_brushes, false, "Older compilers stop there, and nobody promises that the game works with more.", "Remove blocks that nobody sees, or make trees and small things models.");
    MapNumber sides = number("Sides of blocks", "All blocks together.", max_sides, false, "Nobody promises that the game works with more.", "Remove small blocks.");
    MapNumber curves = number("Curves and pieces of ground", "Each is made of many triangles.", 0);
    MapNumber textures = number("Textures", "Different ones, with their shaders.", max_shaders, false, "Nobody promises that the game works with more.", "Make one of two textures that look alike, with Find and replace.");
    MapNumber live = number("Things in the running game", "Doors, areas, items, spawn points, moving models and so on. Players, bullets and dropped weapons need places too. Large servers run well with about 300, and get slow from 480 on.", max_live, true, "The game stops when it finds no free place for the next thing.", "Remove items and models that nobody needs, or build models in as misc_model.");
    live.advice = 400;
    MapNumber moving = number("Shapes that belong to entities", "Doors, areas and everything else made of blocks that is not a part of the world.", max_shapes, true, "The game does not load the map.", "Select small shapes that never move and make them a part of the world, or join two of them in one entity.");
    MapNumber models = number("Different models in the running game", "Of doors, moving things, items and guns, and those in the script. Models that are built in do not count.", max_models, true, "The game stops with \"G_FindConfigstringIndex: overflow\".", "Use the same models more often, or build them in as misc_model.");
    MapNumber sounds = number("Different sounds", "Of speakers, doors and the script. One kind of door alone has 11. The game adds some of its own, so stay well below.", max_sounds, true, "The game stops with \"G_FindConfigstringIndex: overflow\".", "Use the same sounds more often.");
    sounds.advice = 200;
    MapNumber pictures = number("Pictures that the game exchanges", "Own signs of objectives, and two for each remapshader in the script.", max_pictures, true, "The game stops with \"G_FindConfigstringIndex: overflow\".", "Use fewer own signs or remapshader actions.");
    MapNumber flicker = number("Lights that move or flicker", "Of the kind dlight.", max_moving_lights, true, "The game does not load the map.", "Remove some of them, or use usual lights.");
    MapNumber areas = number("Objective areas", "Of the kind trigger_objective_info. Objectives, things to build and signs of cabinets each have one.", max_objectives, true, "The game does not load the map.", "Delete the signs of some cabinets first.");
    MapNumber spawns = number("Places in the spawn list", "Of the kind team_WOLF_objective.", max_spawn_areas, true, "The game does not load the map.", "Delete some of them.");
    MapNumber paths = number("Pieces of curved paths", "Of the kind info_train_spline_main.", max_paths, true, "The game does not load the map.", "Use fewer points for the path.");
    MapNumber cameras = number("Cameras of the spawn list", "Of the kind info_limbo_camera.", max_cameras, true, "The game does not load the map.", "Delete some of them.");
    MapNumber still = number("Models that only players see", "Of the kind misc_gamemodel, without a name or a script. They cost the server nothing.", max_still_models, true, "The game stops for every player.", "Build some of them in as misc_model.");
    MapNumber sent = number("Text for joining players", "About how many characters of names the map sends: sounds, models, objectives and spawn areas. The settings of the server and about 140 for each player need the same space of 16000.", max_sent, true, "Nobody can join. The game says \"MAX_GAMESTATE_CHARS exceeded\".", "Use shorter names for own sounds, models and objectives.");
    sent.advice = 8000;
    MapNumber lights = number("Lights", "They are gone after compiling, and only make it slower.", 0);
    MapNumber built_in = number("Models that are built in", "Trees, furniture and so on. They become a part of the map.", 0);
    MapNumber text = number("Text of all things", "Characters of their keys and values.", max_entity_text, false, "Nobody promises that the game works with more.", "Remove things that nobody needs.");

    const auto add = [](MapNumber& n, const Entity& e) {
        if (++n.count == n.limit + 1) n.object = e.id;
    };
    std::vector<bool> used(map.shaders.size());
    std::set<std::string> model_names = script.models, sound_names = script.sounds, picture_names = script.shaders;
    // InitGame in g_main.c
    for (const char* own : {"sound/misc/referee.wav", "sound/misc/vote.wav", "sound/player/gurp1.wav", "sound/player/gurp2.wav"}) sound_names.insert(own);
    const auto put = [](std::set<std::string>& names, MapNumber& n, const Entity& e, const std::string& name) {
        if (!name.empty() && name[0] != '*' && names.insert(name).second && names.size() == n.limit + 1) n.object = e.id;
    };
    for (const Entity& e : map.entities) {
        const std::string_view name = e.classname();
        bool brush = false;
        for (const PrimitivePtr& p : e.primitives) {
            if (const Brush* b = p->brush()) {
                ++brushes.count, sides.count += b->faces.size(), brush = true;
                for (const Face& f : b->faces) used[f.shader] = true;
            } else if (const Patch* q = p->patch()) ++curves.count, used[q->shader] = true, brush = true;
        }
        lights.count += one_of(name, {"light", "lightjunior"});
        built_in.count += iequals(name, "misc_model");
        if (iequals(name, "info_train_spline_main")) add(paths, e);
        if (iequals(name, "misc_gamemodel") && !stays_in_game(e)) add(still, e);
        if (iequals(name, "worldspawn")) sent.count += text_of(e, "message").size() + 1;
        if (!stays_in_game(e)) continue;
        add(live, e);
        if (brush) add(moving, e);
        for (const KeyValue& k : e.keys) text.count += k.key.size() + k.value.size() + 6;
        if (iequals(name, "dlight")) add(flicker, e), sent.count += 40;
        if (iequals(name, "info_limbo_camera")) add(cameras, e);
        if (iequals(name, "team_WOLF_objective")) add(spawns, e), sent.count += 45 + text_of(e, "description").size();
        if (iequals(name, "trigger_objective_info")) {
            // SP_trigger_objective_info in g_trigger.c
            add(areas, e), sent.count += 65 + text_of(e, "track").size() + text_of(e, "shortname").size();
            for (const char* key : {"customimage", "customaxisimage", "customalliesimage", "customalliedimage"}) put(picture_names, pictures, e, text_of(e, key));
        }
        // CS_SCRIPT_MOVER_NAMES and CS_CONSTRUCTION_NAMES
        if (one_of(name, {"script_mover", "misc_constructiblemarker"})) sent.count += 6 + text_of(e, "description").size();
        for (const char* key : {"model", "model2"}) put(model_names, models, e, text_of(e, key));
        if (one_of(name, {"misc_mg42", "misc_aagun"})) put(model_names, models, e, "models/mapobjects/weapons/mg42b.md3"), put(model_names, models, e, "models/multiplayer/mg42/mg42.md3");
        for (const char* key : {"noise", "sound", "startsound", "endsound", "soundpos1"}) put(sound_names, sounds, e, text_of(e, key));
        // DoorSetSounds in g_mover.c
        if (const int type = std::atoi(text_of(e, "type").c_str()); type && one_of(name, {"func_door", "func_door_rotating"}))
            for (const char* part : {"open", "endo", "close", "endc", "loopo", "loopc", "locked", "openq", "endoq", "closeq", "endcq"}) put(sound_names, sounds, e, "sound/movers/doors/door" + std::to_string(type) + "_" + part + ".wav");
    }
    textures.count = static_cast<std::size_t>(std::count(used.begin(), used.end(), true));
    models.count = model_names.size(), sounds.count = sound_names.size(), pictures.count = picture_names.size();
    for (const auto* names : {&model_names, &sound_names, &picture_names}) for (const std::string& n : *names) sent.count += n.size() + 1;
    return {brushes, sides, curves, textures, live, moving, models, sounds, pictures, flicker, areas, spawns, paths, cameras, still, sent, lights, built_in, text};
}

std::vector<Diagnostic> check_numbers(const std::vector<MapNumber>& numbers) {
    std::vector<Diagnostic> out;
    for (const MapNumber& n : numbers) {
        const std::string has = n.name + ": the map has " + std::to_string(n.count);
        if (n.limit && n.count > n.limit) out.push_back({n.stops ? Severity::error : Severity::warning, has + ", and the limit is " + std::to_string(n.limit) + ". " + n.over + " " + n.todo, 0, n.object});
        else if (n.advice && n.count > n.advice) out.push_back({Severity::info, has + ". That works, but stay below " + std::to_string(n.advice) + " for servers with many players. " + n.todo, 0, 0});
    }
    return out;
}

std::vector<Diagnostic> check_keys(const MapContent& map) {
    std::vector<Diagnostic> out;
    for (const Entity& e : map.entities) {
        const bool world = iequals(e.classname(), "worldspawn");
        if (!world && !stays_in_game(e)) {
            // The game still reads those that it frees.
            if (one_of(e.classname(), {"", "func_group", "_decal", "misc_skybox", "misc_model", "light", "lightjunior"})) continue;
        }
        // The compiler adds the number of the model, or to the world its own name and options.
        std::size_t keys = e.keys.size() + (world ? 2 : 1), text = world ? 150 : 12;
        for (const KeyValue& k : e.keys) {
            text += k.key.size() + k.value.size() + 2;
            if (k.value.size() > max_value) out.push_back({Severity::error, "The setting \"" + k.key.substr(0, 40) + "\" has " + std::to_string(k.value.size()) + " characters. The game reads at most " + std::to_string(max_value) + ". Make it shorter.", 0, e.id});
        }
        // G_ParseSpawnVars and G_AddSpawnVarToken in g_spawn.c
        if (keys > max_keys) out.push_back({Severity::error, "This has " + std::to_string(e.keys.size()) + " settings. The game does not load a map with more than " + std::to_string(max_keys - (world ? 2 : 1)) + " at one thing. Remove some in the Inspector.", 0, e.id});
        if (text > max_key_text) out.push_back({Severity::error, "All settings of this together have about " + std::to_string(text) + " characters. The game does not load a map with more than " + std::to_string(max_key_text) + " at one thing. Make them shorter in the Inspector.", 0, e.id});
    }
    return out;
}

std::vector<Diagnostic> check_compiled(std::string_view bsp) {
    std::vector<Diagnostic> out;
    // Numbers of the lumps in qfiles.h.
    constexpr std::size_t models = 7, lightmaps = 14, header = 8 + 17 * 8;
    if (bsp.size() < header || bsp.substr(0, 4) != "IBSP") return out;
    const auto length = [&](std::size_t lump) {
        std::int32_t n = 0;
        std::memcpy(&n, bsp.data() + 8 + lump * 8 + 4, 4);
        return n < 0 || static_cast<std::size_t>(n) > bsp.size() ? std::size_t{0} : static_cast<std::size_t>(n);
    };
    if (const std::size_t n = length(models) / 40; n > max_shapes + 1) out.push_back({Severity::error, "The compiled map has " + std::to_string(n - 1) + " shapes that belong to entities, and the game loads at most " + std::to_string(max_shapes) + ". Make some of them a part of the world.", 0, 0});
    // R_LoadLightmaps in tr_bsp.c writes them into a list without looking at its end.
    if (const std::size_t n = length(lightmaps) / (128 * 128 * 3); n > max_light_pictures) out.push_back({Severity::error, "The light of the compiled map needs " + std::to_string(n) + " pictures, and the game has room for " + std::to_string(max_light_pictures) + ". It can crash. Give large surfaces a higher _lightmapscale.", 0, 0});
    return out;
}

} // namespace spline
