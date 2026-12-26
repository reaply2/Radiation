#pragma once
// Blocks that nobody sees and that stop players, bullets or grenades. What they
// stop is their texture, one of those that the game itself has:
//   common/clip         players
//   common/clipmissile  players and grenades
//   common/clipweap     players, bullets and grenades
//   common/clipshot     bullets and grenades, but not players
// Bullets stop at what is solid (MASK_SHOT in bg_public.h), and players stop there
// too (MASK_PLAYERSOLID). So no texture stops bullets alone: nothing in either game
// asks for the flag of clipshot. ET: Legacy has an entity that can
// (SP_func_fakebrush in g_spawn.c), and add_bullet_walls makes one of each such
// block in the copy of the map that is compiled.
#include "map/edit.h"
#include "vfs/vfs.h"

#include <optional>

namespace spline {

struct Blocks {
    bool players = true, bullets = false, grenades = false;
    friend bool operator==(const Blocks&, const Blocks&) = default;
};
// The nearest thing that this game can do. Whatever stops bullets stops grenades,
// something has to be stopped, and only ET: Legacy stops bullets without players.
Blocks possible(Blocks wanted, GameKind game);
const char* blocker_surface(Blocks blocks);
// By the name of the texture, with or without "textures/". Nothing for all others.
std::optional<Blocks> blocks_of(std::string_view shader);
// Nothing unless all sides of the brush do the same.
std::optional<Blocks> blocks_of(const MapContent& map, const Primitive& primitive);

Result<ObjectId> add_blocker(MapDocument& document, MapEdit& edit, const Aabb& box, Blocks blocks);
// Only invisible blocks among these change.
Status set_blocks(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, Blocks blocks);

// What keeps a block that is to stop only bullets from working, or an empty text.
std::string bullet_wall_problem(const Entity& owner, const Brush& brush, GameKind game);
// For the copy of a map that goes to the compiler. Gives how many it made.
std::size_t add_bullet_walls(MapContent& map, GameKind game, std::vector<std::string>* notes = nullptr);

} // namespace spline
