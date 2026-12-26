#include "vfs/asset_groups.h"

#include "core/platform.h"
#include "vfs/shader_index.h"

#include <algorithm>

namespace spline {
namespace {

using Words = std::initializer_list<std::string_view>;

bool any(std::string_view text, const Words& words) {
    return std::any_of(words.begin(), words.end(), [&](std::string_view w) { return text.find(w) != std::string_view::npos; });
}

// One rule after the other. The first that fits decides.
struct Rule {
    std::uint8_t group;
    Words words;
};

enum Look : std::uint8_t { walls, brick_stone, wood, metal, floors, roofs, doors, windows, ground, snow, plants, water, lights, signs, fences, props, sky, invisible, effects, borrowed, other_look };
constexpr AssetGroup looks[] = {
    {"Walls", "Plaster, concrete and other walls"},
    {"Brick and stone", "Bricks, rocks and rubble"},
    {"Wood", "Planks, beams and crates"},
    {"Metal", "Plates, pipes and rust"},
    {"Floors", "Tiles, streets and carpets"},
    {"Roofs", ""},
    {"Doors", ""},
    {"Windows and glass", ""},
    {"Ground", "Grass, sand, earth and gravel"},
    {"Snow and ice", ""},
    {"Plants", "Leaves, branches and bark"},
    {"Water", "Water and other liquids"},
    {"Lights", "Lamps that shine, and their glow"},
    {"Signs and pictures", "Posters, paintings, flags and marks"},
    {"Fences and grates", "One can see through the holes"},
    {"Furniture and things", "Sides of radios, shelves, machines and so on"},
    {"Skies", ""},
    {"Invisible", "Nobody sees them in the game: caulk, clip, triggers and other tools"},
    {"Effects", "Fire, smoke and sparks"},
    {"Pictures of models", "What is on models, and in menus and icons. The editor makes it work on walls too"},
    {"Other", ""},
};
static_assert(std::size(looks) == other_look + 1);

enum Thing : std::uint8_t { trees, crates, furniture, vehicles, machines, lamps, flags, rubble, guns, people, pieces, other_thing };
constexpr AssetGroup things[] = {
    {"Trees and plants", ""},
    {"Crates and supplies", "Boxes, barrels, sandbags, barbed wire and gold"},
    {"Furniture", "Chairs, tables, shelves and what stands on them"},
    {"Vehicles", "Tanks, trucks, planes and their parts"},
    {"Machines and radios", "Radios, radar, pumps and guns that stand"},
    {"Lamps", ""},
    {"Flags and signs", ""},
    {"Rocks and rubble", "Broken walls and splinters too"},
    {"Weapons", "What players carry"},
    {"People", "Bodies, heads and helmets"},
    {"Pieces of the game", "Arms in the first person, smoke and marks. Rarely useful in a map"},
    {"Other", ""},
};
static_assert(std::size(things) == other_thing + 1);

enum Noise : std::uint8_t { places, voices, shots, engines, moving, steps, music, other_noise };
constexpr AssetGroup noises[] = {
    {"Places", "Wind, water, fire, birds and machines, for speakers in the map"},
    {"Voices", "Announcements and what players call"},
    {"Weapons", "Shots, explosions and hits"},
    {"Vehicles", ""},
    {"Doors and lifts", "And other things that move"},
    {"Players", "Steps, falls and pain"},
    {"Music", ""},
    {"Other", ""},
};
static_assert(std::size(noises) == other_noise + 1);

std::string_view file_of(std::string_view name) { return name.substr(name.rfind('/') + 1); }

} // namespace

std::span<const AssetGroup> texture_groups() { return looks; }
std::span<const AssetGroup> model_groups() { return things; }
std::span<const AssetGroup> sound_groups() { return noises; }

std::uint8_t texture_group(std::string_view name, const ShaderDef* shader) {
    if (shader && shader->sky) return sky;
    if (shader && shader->nodraw && !shader->fog && !any(shader->text, {"surfaceparm water", "surfaceparm slime", "surfaceparm lava"})) return invisible;
    if (name.starts_with(pak_folder) || !name.starts_with("textures/")) return borrowed;
    name.remove_prefix(9);
    if (name.starts_with("common/") && !any(name, {"mirror", "glass"})) return invisible;
    const std::string_view file = file_of(name), folder = name.substr(0, name.size() - file.size());
    // Rules for the whole name come before those for the file alone: a window
    // of wood is a window.
    static const Rule by_name[] = {
        {sky, {"skies"}},
        {water, {"liquid", "water", "ocean", "lava", "slime"}},
        {effects, {"sfx/", "effects/", "mapfx/", "/fog", "flame", "smoke", "fire", "explo", "spark", "blood"}},
        {lights, {"lights", "light_", "_light", "lamp", "bulb", "lantern", "_glow", "/glow"}},
        {signs, {"decal", "sign", "poster", "painting", "flag", "banner", "_map", "picture", "stamp", "mural", "tapestry", "letter", "logo", "label", "skull"}},
        {doors, {"door", "gate_", "_gate"}},
        {windows, {"window", "glass", "shutter"}},
        {plants, {"tree", "leaf", "leaves", "ivy", "bush", "branch", "bark", "plant", "vine", "hedge", "foliage", "palm", "reed", "flower"}},
        {fences, {"alpha/", "fence", "grate", "grill", "barbed", "barb_", "wire", "mesh", "railing", "net_", "_net", "ladder"}},
    };
    for (const Rule& r : by_name) if (any(name, r.words)) return r.group;
    static const Rule by_file[] = {
        {snow, {"snow", "ice_", "_ice", "icicle", "frost"}},
        {roofs, {"roof", "shingle", "ceiling"}},
        {props, {"book", "shelf", "cabinet", "radio", "chair", "table", "crate", "box", "barrel", "machine", "console", "gauge", "dial", "panel", "button", "switch", "drawer", "desk", "bed", "rug", "curtain", "cloth", "canvas", "rope", "sandbag", "tarp"}},
        {floors, {"floor", "tile", "carpet", "street", "cobble", "road", "pave", "asphalt"}},
        {ground, {"grass", "sand", "dirt", "mud", "gravel", "terrain", "earth", "ground", "soil", "field"}},
        {brick_stone, {"brick", "rock", "stone", "rubble", "block", "cliff", "cave", "menhir", "debri"}},
        {wood, {"wood", "plank", "beam", "timber", "log_"}},
        {metal, {"metal", "steel", "iron", "rust", "copper", "pipe", "rivet", "tin_", "brass"}},
        {walls, {"wall", "concrete", "stucco", "plaster", "trim", "cement"}},
    };
    for (const Rule& r : by_file) if (any(file, r.words)) return r.group;
    if (shader && any(shader->text, {"snowsteps"})) return snow;
    if (shader && any(shader->text, {"grasssteps", "gravelsteps"})) return ground;
    if (shader && any(shader->text, {"roofsteps"})) return roofs;
    if (shader && any(shader->text, {"carpetsteps"})) return floors;
    static const Rule by_folder[] = {
        {snow, {"snow"}}, {roofs, {"roof"}}, {props, {"props"}}, {floors, {"floor"}}, {ground, {"terrain", "temperate", "desert"}}, {wood, {"wood"}},
        {metal, {"metal"}}, {brick_stone, {"stone", "rock", "rubble"}}, {walls, {"wall", "bunker", "castle", "chateau", "trim", "town", "village"}},
    };
    for (const Rule& r : by_folder) if (any(folder, r.words)) return r.group;
    if (shader && any(shader->text, {"woodsteps"})) return wood;
    if (shader && any(shader->text, {"metalsteps"})) return metal;
    return other_look;
}

std::uint8_t model_group(std::string_view name) {
    if (name.starts_with("models/")) name.remove_prefix(7);
    if (name.starts_with("spline/")) return any(name, {"rock"}) ? rubble : trees; // those that the editor brings along, see plants.h
    if (any(name, {"weapons2/", "multiplayer/"})) {
        // Beside the weapons there are things that stand in maps.
        if (any(name, {"flagpole", "marker"})) return flags;
        if (any(name, {"supplies", "ammopack", "medpack", "secretdocs", "treasure"})) return crates;
        if (any(name, {"v_", "hand"})) return pieces;
        return guns;
    }
    if (any(name, {"players/", "/body", "/head", "helmet"})) return any(name, {"hud"}) ? pieces : people;
    if (any(name, {"gibs/", "shards/", "weaphits/", "ammo/", "flags2", "misc/", "hud"})) return pieces;
    static const Rule rules[] = {
        {trees, {"tree", "plant", "bush", "grass", "palm", "leaf", "flower", "branch", "log_"}},
        {rubble, {"debris", "rubble", "broken", "wreck"}},
        {lamps, {"light", "lamp", "lantern", "candle", "torch", "chandelier"}},
        {vehicles, {"tank", "truck", "blitz", "jeep", "plane", "vehicle", "train", "tug", "wagon", "boat", "churchill", "jagd", "wheel", "car_"}},
        {machines, {"radio", "radar", "pump", "generator", "pak75", "flak", "machine", "antenna", "motor", "crane", "toolshed", "mg42", "mortar", "cannon", "spool", "engine"}},
        {crates, {"barbwire", "dragon_teeth", "crate", "box", "barrel", "suppl", "ammo", "sandbag", "gold", "bag", "powerups", "case", "can_", "bucket", "sack"}},
        {flags, {"flag", "sign", "marker", "poster", "banner"}},
        {furniture, {"furniture", "chair", "table", "shelf", "bench", "bed", "desk", "book", "cabinet", "bottle", "plate", "phone", "props", "vase", "sink", "toilet", "stove", "dinnerware"}},
        {guns, {"weapon"}},
    };
    for (const Rule& r : rules) if (any(name, r.words)) return r.group;
    return other_thing;
}

std::uint8_t sound_group(std::string_view name) {
    if (name.starts_with("sound/")) name.remove_prefix(6);
    static const Rule rules[] = {
        {voices, {"vo/", "chat/", "speech"}}, {music, {"music", "fanfare"}}, {shots, {"weapons/", "explo"}}, {engines, {"vehicles/", "tank", "truck"}},
        {moving, {"movers/"}}, {steps, {"player/", "footstep"}}, {places, {"world/", "maps/", "ambien", "wind", "water", "fire"}},
    };
    for (const Rule& r : rules) if (any(name, r.words)) return r.group;
    return other_noise;
}

std::string folder_title(std::string_view folder) {
    std::string out(folder);
    // Endings that only told the makers which version it was.
    for (const char* ending : {"_sd", "_xp"}) if (out.size() > 3 && out.ends_with(ending)) out.resize(out.size() - 3);
    std::replace(out.begin(), out.end(), '_', ' ');
    const auto replace = [&](std::string_view from, std::string_view to) {
        if (const std::size_t at = out.find(from); at != std::string::npos) out.replace(at, from.size(), to);
    };
    replace("miltary", "military"); // as the game spells it
    replace("mapobjects", "map objects");
    replace("weapons2", "weapons");
    replace("xlab", "laboratory");
    if (out == "sfx") out = "effects (sfx)";
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return out;
}

} // namespace spline
