# Appendix: ET reference

Checked on 2026-12-23 against `etlegacy/etlegacy` (`5ad5dd2`), `id-Software/Enemy-Territory` (`40342a9`), `Garux/netradiant-custom` (`8216133`) and `jswigart/omni-bot` (`master` `c2f664a`, `stable` `b3f10f3`). Section G lists what the check changed, added or did not cover. The lists still have to be turned into `data/catalogue/`, which belongs to milestone 5.

## A. Script events

From `gScriptEvents[]` in `src/game/g_script.c`. All 18 exist in ET: Legacy. The original source has all of them except `exploded`.

| Event | Parameter | Fires when |
|---|---|---|
| `spawn` | none | the entity spawns |
| `trigger` | name, required | something triggers this script block by name |
| `pain` | health value | damage takes health down across this value |
| `death` | none | the entity dies, or a carried item is captured |
| `activate` | `axis` or `allies`, optional | a player touches a `trigger_multiple` or `trigger_once`, or uses a `func_invisible_user`. Nothing else sends it. The original game sends no team for triggers, so `activate allies` never runs there (`multi_trigger` in `g_trigger.c`) |
| `playerstart` | none | a player spawns |
| `built` | `stage1` `stage2` `stage3` `final` | construction of that stage finishes |
| `buildstart` | `stage1` `stage2` `stage3` `final` | construction of that stage begins |
| `decayed` | `stage1` `stage2` `stage3` `final` | an unfinished stage decays |
| `destroyed` | see note | a construction or target is destroyed |
| `rebirth` | none | a destroyed script mover comes back |
| `failed` | none | a construction attempt fails |
| `dynamited` | ignored by the matcher | dynamite is armed on it |
| `defused` | ignored by the matcher | dynamite on it is defused |
| `mg42` | `mount` or `unmount` | someone mounts or leaves the gun of a tank (`script_mover`). A `misc_mg42` does not send it |
| `exploded` | none | an explosive entity goes off. ET: Legacy only, in builds with Omni-bot support, and only when its construct XP bonus is 5 (`g_mover.c`) |
| `stopcam` | none | **no code in either source tree fires this** |
| `message` | name | **no code in either source tree fires this** |

- `destroyed` is sent to a `func_constructible` only when it has the key `desstages`. Without it, the thing gets `death` when a weapon destroys it (`G_Damage` in `g_combat.c`), and nothing at all when the action `kill` does (`func_constructible_explode` in `g_mover.c`).
- `destroyed` is sent with `stage2`, `stage3`, `final` or an empty parameter. The `stage1` call is commented out in ET: Legacy.
- `pain N` matches when `N` is greater than the new health and no greater than the old health.
- The two events that never fire should still import and export, with a warning.
- A handler with **no** parameter matches any parameter for that event.

The game itself also sends these `trigger` names, so offer them in the graph:

- To `game_manager`: `axis_object_stolen`, `allied_object_stolen`, `axis_object_returned`, `allied_object_returned`, `axis_object_dropped`, `allied_object_dropped`, `timelimit_hit`
- To the objective: `stolen`, `returned`, `dropped`, `captured`
- To capture flags and checkpoints: `axis_capture`, `allied_capture`

## B. Script actions

From `gScriptActions[]`. ET: Legacy has 86. Get exact arguments from each `G_ScriptAction_*` function in `g_script_actions.c`, because several have no written syntax.

- **Flow and variables:** `wait` `trigger` `alertentity` `accum` `globalaccum` `cvar` `resetscript` `abortifwarmup` `abortifnotsingleplayer`
- **Movement:** `gotomarker` `faceangles` `followspline` `followpath` `abortmove` `halt` `setspeed` `setrotation` `stoprotation` `setposition` `attachtotag` `attatchtotrain`
- **Animation and look:** `playanim` `startanimation` `freezeanimation` `unfreezeanimation` `changemodel` `setmodelfrombrushmodel` `remapshader` `remapshaderflush` `setglobalfog` `spawnrubble`
- **Sound and music:** `playsound` `stopsound` `fadeallsounds` `togglespeaker` `enablespeaker` `disablespeaker` `mu_start` `mu_play` `mu_stop` `mu_queue` `mu_fade`
- **Entities:** `setstate` `remove` `kill` `set` `create` `delete` `entityscriptname` `setautospawn` `setdamagable` `repairmg42` `setchargetimefactor` `sethqstatus`
- **Construction:** `construct` `constructible_class` `constructible_chargebarreq` `constructible_constructxpbonus` `constructible_destructxpbonus` `constructible_health` `constructible_weaponclass` `constructible_duration`
- **Tank:** `allowtankenter` `allowtankexit` `settankammo` `addtankammo`
- **Match:** `wm_axis_respawntime` `wm_allied_respawntime` `wm_number_of_objectives` `wm_set_main_objective` `wm_objective_status` `wm_setwinner` `wm_set_defending_team` `wm_endround` `wm_set_round_timelimit`
- **Announcements:** `wm_announce` `wm_announce_icon` `wm_voiceannounce` `wm_teamvoiceannounce` `wm_addteamvoiceannounce` `wm_removeteamvoiceannounce`
- **Debug and obsolete:** `print` `printaccum` `printglobalaccum` `setdebuglevel` `disablemessage`

**Differences between profiles**
- Only in ET: Legacy: `create`, `delete`.
- Only in the original source: `aiscriptname` `startcam` `SetInitialCamera` `stopcam` `removebot` `botgebugging` `spawnbot` `setbotgoalstate` `setbotgoalpriority` `setaasstate`. Keep these spellings and mark them as unsupported in ET: Legacy.

**Subcommands** of `accum`, `globalaccum` and `cvar`: `inc` `set` `random` `bitset` `bitreset` `abort_if_less_than` `abort_if_greater_than` `abort_if_equal` `abort_if_not_equal` (also `abort_if_not_equals`) `abort_if_bitset` `abort_if_not_bitset` `trigger_if_equal` `wait_while_equal`. Only `accum` has `set_to_dynamitecount`. Only `cvar` also accepts `abort_if_equals`.

**What stops the game while a map runs** (`g_script_actions.c`, `q_shared.c`)
- `setglobalfog 0` needs brackets around the colour: `setglobalfog 0 1000 ( 0.5 0.5 0.5 ) 4096`.
- An empty text in quotes ends the settings of an action, so the rest of the line is read as actions.
- `wait random` divides by zero when the two times are 50 ms or less apart.
- A respawn time of 0 or with a decimal point.
- `alertentity` has no player to give, so things like `target_kill`, `target_give` and `target_print` for one player crash, also behind a relay.

- `create` works only while the map is loaded, so in `spawn` before any wait (`G_SpawnStringExt` in `g_spawn.c`). Seen in 2.83.2.
- `wm_announce_icon 14` stops 2.83.2. The newest source has that picture.

**Other traps**
- `exploded` needs `constructible_constructxpbonus 5` in the script of the same `func_explosive`. A key does not set it.
- A `trigger_objective_info` gets `destroyed` without a stage, and only in ET: Legacy.
- `togglespeaker`, `enablespeaker` and `disablespeaker` know only the speakers in `sound/maps/<map>.sps`, not a `target_speaker`. Use `alertentity` for that.
- `wm_set_main_objective` does nothing in the original game.

**Special `trigger` targets:** `self`, `global`, `player`, `activator`.

## C. How scripts run

- Structure: `scriptname { event [params] { action args … } }`. The name matches the entity's `scriptname` key. The global block is usually `game_manager`, attached to a `script_multiplayer` entity, and a map can have only one of those.
- An action's arguments must be on the same line. `set`, `create` and `delete` take a `{ key value }` block instead.
- Every event and action name in a used block must be known, or the map fails to load.
- Limits: 196 events per block and 195 usable actions per event. `accum` has 10 buffers per entity. `globalaccum` has 8 in the original game and 10 in ET: Legacy.
- **Interruption** (`G_Script_ScriptChange`): when a new event arrives while another is running on the same entity, the new one runs at once. If it finishes without waiting, the old one resumes. Otherwise the old one is thrown away for good. This is the main source of ET scripting bugs. The checker must detect it and the simulator must reproduce it.
- When several handlers match, only the first runs.
- `abort_if_*` skips the rest of the event. Actions such as `wait`, or `followspline … wait`, pause it.
- For the Last Man Standing mode, the game looks for `maps/<map>_lms.script`. A server can also load scripts from the folder in `g_mapScriptDirectory`.

## D. Compiling

- `q3map2 -game et` uses the `etmain` folder and writes BSP version 47.
- Stages: `-meta` for BSP, then `-vis`, then `-light`. Pass `-fs_basepath`, `-fs_homepath` and `-fs_game` to match the profile. Confirm argument order against the compiler version you bundle.
- Useful options: `-leaktest`, `-onlyents`, `-vis -fast`, `-light -fast`, `-samples`, `-bounce`, `-dirty`, `-patchshadows`, `-minimap`, `-pk3`.
- `-connect <address>` streams progress and errors as XML, which is easier to parse than the console.
- Also ship or point to the compiler as a separate program, with its licence.

Limits to check in the editor, from `qfiles.h` and `q_shared.h`: 16,384 brushes, 2,048 brush models, 4,096 map entities, 1,024 shaders, 256 KB of entity text. The running game also allows 1,024 active entities, 256 models and 256 sounds. Treat these as profile data.

## E. Launching

| | ET: Legacy | Original ET |
|---|---|---|
| Program | `etl` / `etl.exe`, name may carry an architecture suffix | `ET.exe`, or the 32-bit `et.x86` on Linux |
| Mod folder | `legacy` | `etmain` or a mod |
| Default home folder | `~/.etlegacy`, or `Documents\ETLegacy` | `~/.etwolf` on Linux |

Arguments: `+set fs_basepath <path> +set fs_homepath <path> +set fs_game <mod> +set sv_pure 0 +devmap <map>`. For bots, add `+set omnibot_enable 1` and set `omnibot_path` if needed.

- Put `+set` before `+devmap`. `devmap` allows cheats, which testing needs.
- The game lowercases the map name, so use lowercase file names. This matters on Linux.
- `sv_pure 0` lets a loose, unpacked map load. In original ET, a pk3 in the same folder still beats the loose file, see section G.
- Original ET needs a mod with Omni-bot support to have bots. Tell the user if the chosen profile has none.

## F. Omni-bot files

Stored in the `nav` folder of the Omni-bot install:

| File | Holds |
|---|---|
| `<map>.way` | waypoints |
| `<map>_goals.gm` | goals, as a `global _MG = { … }` table |
| `<map>.gm` | map logic, routes and reactions to events |

**`.way` header**, 293 bytes, little-endian, no padding: version (1 byte), waypoint count (4), timestamp text (32), comment text (232), world bounds as six floats (24). All 414 `.way` files in the ET `nav` folder on `master` are version 8, which uses the version 7 reader (`PathPlannerWaypoint.cpp`). Other folders hold versions 1 to 9, see section G.

**Version 9 body**, for each waypoint: a mask byte, then only the fields the mask names (ID, position, facing, flags, radius, name, properties), then connections as signed offsets **relative to the current waypoint's index**. Default radius is 35. Position is always present. Take mask values from `WaypointSerializer_V9.h`.

**Packed integers:** seven bits per byte, lowest first, and the **last** byte has its high bit set. Signed values put the sign in the lowest bit.

**`.way.csv`** is tab-separated with eight columns: ID, position, radius, flags in hex, name, facing, properties (`key: value | key: value`), connected IDs.

**Flags.** Bits 0–30 are shared, and ET-specific ones start at bit 32.
- Movement: `CROUCH` `PRONE` `SPRINT` `SNEAK` `JUMP` `JUMPGAP` `JUMPLOW` `CLIMB` `STRAFE_L` `STRAFE_R` `ELEVATOR` `TELEPORT` `DOOR` `INWATER` `UNDERWATER`
- Access: `AXIS` `ALLIES` `TEAMONLY` `CLOSED` `INFILTRATOR` `DISGUISE` `DYNAMIC` `BLOCKWALL` `BLOCKBRIDGE` `BLOCKWATER` `USEPATH`
- Goal-type flags such as `MOBILEMG42`, `MOBILEMORTAR`, `PLANTMINE`, `CAPPOINT` and `ARTILLERY_S` are deprecated for ET. Import them, and offer to turn them into goals. The full list is `ET_Game::DeprecatedNavigationFlags`.

**Map script pattern.** In `OnMapLoad`, `OnTrigger( "announcement text", Map.Handler )` links the exact announcement string, colour codes included, to a function. Handlers call `SetAvailableMapGoals( TEAM.ALLIES, true, "PLANT_Wall.*" )` and `SetGoalPriority(…)`. `Util.Routes(…)` sets routes, and `OnBotJoin` handles new bots. For path-through actions on waypoints, read the `paththrough` property code.

**Player size**, for generating waypoints: a box from (-18, -18, -24) to (18, 18, 48), step height 18, steepest walkable normal 0.7, jump velocity 270. Get crouch and prone heights from the source.

## G. What the source check found

**Confirmed:** the 18 events and which of them fire, the 86 ET: Legacy actions, the ten actions only the original has, the accum subcommands, the special `trigger` targets, the interruption rule, the 196/195 limits, the BSP limits, `accum` and `globalaccum` sizes, the `.way` version 9 masks, packed integers and flags, the player box, the `q3map2` options and the home folders.

**Search order for game files differs between the games** (`FS_AddGameDirectory`, `files.c`):
- Both: mod folder before `etmain`, and home path before base path within each. Pk3 files are compared by name ignoring case, and later names win.
- ET: Legacy moves every plain folder ahead of every pk3 (`FS_ReorderLocalFoldersToTop`). It also mounts `*.pk3dir` folders, sorted together with the pk3 files.
- Original ET puts a folder's pk3 files ahead of its loose files. An old pk3 in the home folder therefore hides a freshly built loose map.
- When one pk3 holds the same name twice, the entry later in the archive wins.
- File names containing `..` or `::` are refused.

**ET: Legacy will not start its client when `fs_homepath` and `fs_basepath` are the same folder** (`FS_Startup`). Launch profiles must keep them different.

**`devmap` checks that the BSP exists before it lowercases the name** (`SV_Map_f`). On Linux a mixed-case file passes that check and then fails to load.

**Script details not in the brief** (`G_Script_ScriptParse`):
- The word `entity` before a block name is skipped.
- Repeated parameters are joined with one space before they are compared.
- `pain` compares with the first number in the handler's parameter.
- A `defused` or `dynamited` handler receives the team as its parameter, but the matcher ignores it.
- `destroyed` is sent with an empty parameter only by ET: Legacy (`g_missile.c`). The original source never sends it that way.
- `accum` checks only the upper bound of the buffer number in both games.

**`globalaccum` in the original source is checked against 10 but the array has 8** (`G_ScriptAction_GlobalAccum`, `g_script_actions.c`). Buffers 8 and 9 pass the check and write past the end of the array. Treat 8 as the limit for `et260b`.

**Player heights** (`bg_public.h`, `bg_misc.c`, ET: Legacy): the top of the box is 48 standing, 24 crouched and 16 prone (`PRONE_BODYHEIGHT_BBOX`). While prone, the legs use a second box from (-13.5, -13.5, -24) to (13.5, 13.5, -14.4).

**Correction:** the Omni-bot 0.92 that ET: Legacy 2.83.2 installs has 678 files of version 9 and one of version 8. It reads both, so version 8 stays the default here.

**`.way` files elsewhere:** the RTCW folders on `stable` hold 115 version 9 and 3 version 8 files. Other games on `master` go back to version 1. Reading version 7 or 8 clears bits 17 and 23.

**`q3map2` picks one brush format per file**, from the first brush it reads (`ParseRawBrush`, `map.cpp`). A file that mixes formats is read wrongly. It also accepts Valve 220 faces. Tokens over 1,023 characters stop it, and patches may be at most 31 points on a side.

**NetRadiant-custom stores layers in comments** (`plugins/mapq3/write.cpp`): `//@$& layerdef "name" parent r g b` at the top, and `//@$& layer N` before the first item of each run. An editor that treats these as ordinary comments moves objects to the wrong layer when it reorders them.

**Not checked:** the per-action argument lists (milestone 5), the Omni-bot script functions (milestone 6), and anything that needs the game to run.
