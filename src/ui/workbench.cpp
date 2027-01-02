#include "ui/workbench.h"

#include "core/build_info.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "script/manual.h"
#include "ui/theme.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace fs = std::filesystem;

namespace spline {
namespace {

std::string text_of(const LogItem& i) { return i.hint.empty() ? i.text : i.text + (i.text.ends_with('.') || i.text.ends_with(':') ? " " : ". ") + i.hint; }

ImVec4 color_of(Severity severity) { return severity == Severity::error ? colors::bad : severity == Severity::warning ? colors::warning : colors::quiet; }

} // namespace

Workbench::Workbench(Editor& editor, MapRenderer& renderer, Materials& materials, SDL_Window* window, const GpuInfo& gpu, const fs::path& program_folder)
    : editor_(editor), window_(window), gpu_(gpu), sounds_(editor.jobs), views_(editor, renderer, materials), browser_(editor, sounds_), setup_(editor, window), inspector_(editor, materials, browser_), outliner_(editor), play_(editor, program_folder), script_(editor), learn_(editor, script_), guide_(editor, play_, actions_), bots_(editor, views_.tools().bots), release_(editor, play_, views_, window), sky_(editor, views_), maker_(editor, views_, window), world_(editor, maker_.place) {
    manual_ = program_folder / "manual";
    release_.compile = [this] { start_play(Play::Mode::compile); };
    sky_.compile = [this] { start_play(Play::Mode::compile); };
    sky_.find_skies = [this] {
        show_assets_ = true;
        browser_.set_folder("textures/skies");
        ImGui::SetWindowFocus("Assets");
    };
    add_actions();
    if (editor_.settings.key_preset == "NetRadiant") actions_.use_preset(netradiant_keys());
    // The layout of an older version has no place for the tools.
    if (!editor_.settings.layout.empty() && editor_.settings.layout.find("[Window][Tools]") == std::string::npos) reset_layout_ = true;
    views_.on_menu = [this] { open_menu_ = true; };
    editor_.texture_size = [&materials](const std::string& name) {
        const Materials::Material& m = materials[materials.find("textures/" + name)];
        return TextureSize{static_cast<double>(m.width), static_cast<double>(m.height)};
    };
    browser_.on_import = [this] { actions_.run("file.import_assets"); };
    editor_.on_imported = [this](const std::string& name) {
        show_assets_ = true;
        browser_.show_imported(name);
        ImGui::SetWindowFocus("Assets");
    };
    inspector_.show_models = [this] {
        show_assets_ = true;
        browser_.set_kind(AssetKind::model);
        ImGui::SetWindowFocus("Assets");
    };
    inspector_.on_vehicle = [this](const Vehicle& vehicle) {
        views_.tools().change_vehicle(vehicle);
        focus_map_ = true;
    };
    inspector_.on_vehicle_add = [this](const Vehicle& vehicle, Tool tool) {
        views_.tools().choose(tool);
        views_.tools().vehicle_extra.mean(vehicle.base);
        focus_map_ = true;
    };
    inspector_.on_site = [this](const BuildingSite& site, Tools::Site step) {
        views_.tools().change_site(site, step);
        focus_map_ = true;
    };
    views_.tools().draw_texture = [this](const std::string& name, float side) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##texture", {side, side});
        ImDrawList* list = ImGui::GetWindowDrawList();
        const auto* picture = browser_.thumbnails().get(normalize_asset_name("textures/" + name));
        if (picture && picture->texture) list->AddImage(static_cast<ImTextureID>(picture->texture), at, {at.x + side, at.y + side});
        else list->AddRectFilled(at, {at.x + side, at.y + side}, ImGui::GetColorU32(ImGuiCol_FrameBg));
        list->AddRect(at, {at.x + side, at.y + side}, ImGui::GetColorU32(ImGui::IsItemHovered() ? colors::accent : colors::quiet));
    };
    maker_.draw_texture = views_.tools().draw_texture;
    maker_.name_for = [this](const Entity& e, const char* key) { return script_.new_entity_name(e, key); };
    maker_.on_place = [this] { focus_map_ = true; };
    maker_.place.on_world = [this](GeoPoint at) {
        const bool first = !show_world_;
        show_world();
        if (at.lon < 999) world_.go(at, 16, {});
        else if (first) world_.random_place();
    };
    world_.show_settings = [this] { maker_.open(Maker::Page::place), focus_map_ = true; };
    maker_.on_node = [this](NodeId id) { show_script(), script_.show_node(id); };
    script_.on_rename = [this](const std::string& name) { maker_.rename(name); };
    script_.on_recipes = [this] { maker_.open(Maker::Page::recipes); };
    views_.tools().draw_more = [this](const PaneInput& pane, ImDrawList* list) { maker_.draw_middle(pane, list); };
    views_.tools().on_make = [this](const char* id) { actions_.run(id); };
    views_.tools().terrain.on_landscape = [this] { maker_.open(Maker::Page::landscape); };
    views_.tools().terrain.draw_model = [this](const std::string& name, float side, bool on) {
        const ImVec2 at = ImGui::GetCursorScreenPos(), end{at.x + side, at.y + side};
        const bool pressed = ImGui::InvisibleButton(name.c_str(), {side, side});
        ImDrawList* list = ImGui::GetWindowDrawList();
        list->AddRectFilled(at, end, ImGui::GetColorU32(ImGuiCol_FrameBg), 3);
        if (const auto* picture = browser_.thumbnails().get(normalize_asset_name(name)); picture && picture->texture) list->AddImage(static_cast<ImTextureID>(picture->texture), at, end, {0, 0}, {1, 1}, on ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 130));
        list->AddRect(at, end, ImGui::GetColorU32(on ? colors::selected : ImGui::IsItemHovered() ? colors::accent : colors::quiet), 3, 0, on ? 2.0f : 1.0f);
        return pressed;
    };
    actions_.set_changed_keys(editor_.settings.shortcuts);
    script_.play = &play_;
    views_.leak_line = [this]() -> const std::vector<Vec3>& { return play_.leak_line(); };
    script_.on_open = [this] { show_script(); };
    script_.on_pick = [this] { focus_map_ = true; };
    script_.on_learn = [this] { learn_.list(), show_learn(); };
    script_.on_objective = [this] { actions_.run("script.objective"); };
    script_.on_lesson = [this](const GraphNode& node, bool only_ask) {
        const Lesson* lesson = editor_.lessons ? editor_.lessons->about(node, *editor_.script.catalogue) : nullptr;
        if (lesson && !only_ask) show_learn(), learn_.start(*lesson);
        return lesson != nullptr;
    };
    script_.on_manual = [this](const GraphNode& node) { open_manual(manual_page(manual_key(node, *editor_.script.catalogue))); };
    learn_.when_saved = [this](std::function<void()> then) { when_saved(std::move(then)); };
    learn_.on_script = [this] { show_script(); };
    learn_.on_play = [this] { actions_.run("play.play"); };
    bots_.on_open_tool = [this] { views_.tools().choose(Tool::bots), focus_map_ = true; };
    bots_.on_look = [this](Vec3 p) { views_.look_at(p); };
    bots_.camera = [this] { return std::pair(views_.camera().position, views_.camera().forward()); };
    editor_.on_show = [this](ObjectId id) { views_.show(id); };
    editor_.on_conflict = [this](fs::path path, std::function<void()> then) {
        conflict_path_ = std::move(path);
        conflict_then_ = std::move(then);
        ask_conflict_ = true;
    };
}

void Workbench::add_actions() {
    Settings& s = editor_.settings;
    const auto option = [&](const char* id, const char* name, const char* help, bool Settings::*member, ImGuiKeyChord keys) {
        actions_.add({id, name, help, keys, 0, [this, member] { editor_.settings.*member = !(editor_.settings.*member); editor_.save_settings_soon(); }, {}, [this, member] { return editor_.settings.*member; }});
    };
    const auto panel = [&](const char* id, const char* name, bool* shown) { actions_.add({id, name, "", 0, 0, [shown] { *shown = !*shown; }, {}, [shown] { return *shown; }}); };
    static_cast<void>(s);

    actions_.add({"file.new", "New map", "Starts an empty map.", ImGuiMod_Ctrl | ImGuiKey_N, 0, [this] { when_saved([this] { editor_.new_map(); }); }, {}, {}});
    actions_.add({"file.open", "Open map...", "", ImGuiMod_Ctrl | ImGuiKey_O, 0,
                  [this] { when_saved([this] { ask_map_to_open(window_, editor_.jobs, editor_.path().empty() ? fs::path() : editor_.path().parent_path(), [this](fs::path path) { editor_.open(path); }); }); }, {}, {}});
    actions_.add({"file.save", "Save map", "Older versions stay in the .spline-backup folder beside the map.", ImGuiMod_Ctrl | ImGuiKey_S, 0,
                  [this] { editor_.path().empty() ? save_as() : editor_.save(); }, [this] { return !editor_.saving() && (editor_.modified() || editor_.path().empty()); }, {}});
    actions_.add({"file.save_as", "Save map as...", "", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, 0, [this] { save_as(); }, [this] { return !editor_.saving(); }, {}});
    actions_.add({"file.games", "Game folders...", "Where the textures, models and sounds come from.", 0, 0, [this] { setup_.open(); }, {}, {}});
    actions_.add({"file.import_assets", "Import assets...", "Adds your own textures, shaders, models and sounds to Imported Assets. You can also drag the files into the window.", 0, 0, [this] { ask_assets_to_import(window_, editor_.jobs, {}, [this](std::vector<std::filesystem::path> files) { editor_.import_assets(std::move(files)); }); }, [this] { return !editor_.importing(); }, {}});
    actions_.add({"file.reload_assets", "Reload game files", "Reads all game folders again. Changes there are also noticed without this.", ImGuiKey_F5, 0, [this] { editor_.mount(); }, [this] { return !editor_.mounting() && editor_.settings.active(); }, {}});
    actions_.add({"file.quit", "Quit", "", ImGuiMod_Ctrl | ImGuiKey_Q, 0, [this] { request_quit(); }, {}, {}});

    actions_.add({"edit.undo", "Undo", "", ImGuiMod_Ctrl | ImGuiKey_Z, 0, [this] {
        if (views_.tools().tool() == Tool::vehicle && views_.tools().vehicle.step_back()) return; // a point of the way that is not made yet
        if (views_.tools().tool() == Tool::fence && views_.tools().quick.step_back()) return;
        editor_.undo();
    }, [this] { return editor_.document().history().can_undo() || views_.tools().tool() == Tool::vehicle || views_.tools().waiting(); }, {}});
    actions_.add({"edit.redo", "Redo", "", ImGuiMod_Ctrl | ImGuiKey_Y, 0, [this] { editor_.redo(); }, [this] { return editor_.document().history().can_redo(); }, {}});
    const auto some = [this] { return !editor_.selection().empty(); };
    const auto brushes = [this] { return editor_.has_brushes(); };
    const auto change = [&](const char* id, const char* name, const char* help, ImGuiKeyChord keys, std::function<void()> run, std::function<bool()> enabled, bool map_only = false) { actions_.add({id, name, help, keys, 0, std::move(run), std::move(enabled), {}, map_only}); };
    change("edit.deselect", "Cancel or deselect", "Stops the running drag, then the tool, then the selection.", ImGuiKey_Escape, [this] { views_.tools().cancel(); }, {});
    change("edit.confirm", "Finish the cut or path", "", ImGuiKey_Enter, [this] { views_.tools().confirm(); }, [this] { return views_.tools().waiting(); }, true);
    change("edit.cut", "Cut", "", ImGuiMod_Ctrl | ImGuiKey_X, [this] { ImGui::SetClipboardText(editor_.copy().c_str()); editor_.delete_selection(); }, some);
    change("edit.copy", "Copy", "As map text, which NetRadiant can paste too.", ImGuiMod_Ctrl | ImGuiKey_C, [this] { ImGui::SetClipboardText(editor_.copy().c_str()); }, some);
    change("edit.paste", "Paste", "At the mouse after a right click, or else in the same place.", ImGuiMod_Ctrl | ImGuiKey_V, [this] {
        const char* text = ImGui::GetClipboardText();
        editor_.paste(text ? text : "", {});
    }, {});
    change("edit.duplicate", "Duplicate", "Shift+drag in the map does the same.", ImGuiMod_Ctrl | ImGuiKey_D, [this] { editor_.duplicate({editor_.settings.grid_size, editor_.settings.grid_size, 0}); }, some);
    change("edit.delete", "Delete", "", ImGuiKey_Delete, [this] { editor_.delete_selection(); }, some);
    change("edit.select_all", "Select all", "", ImGuiMod_Ctrl | ImGuiKey_A, [this] { editor_.select_all(); }, {});
    change("edit.invert", "Invert selection", "", ImGuiMod_Ctrl | ImGuiKey_I, [this] { editor_.select_inverse(); }, {});
    change("edit.same_texture", "Select everything with the same texture", "", 0, [this] { editor_.select_same_texture(); }, [this] { return !editor_.selection().empty() || !editor_.faces().empty(); });
    const std::tuple<const char*, const char*, ImGuiKey, Vec3> steps[] = {{"edit.left", "Move left", ImGuiKey_LeftArrow, {-1, 0, 0}}, {"edit.right", "Move right", ImGuiKey_RightArrow, {1, 0, 0}}, {"edit.up", "Move away", ImGuiKey_UpArrow, {0, 1, 0}},
                                                                          {"edit.down", "Move closer", ImGuiKey_DownArrow, {0, -1, 0}}, {"edit.raise", "Move up", ImGuiKey_PageUp, {0, 0, 1}}, {"edit.lower", "Move down", ImGuiKey_PageDown, {0, 0, -1}}};
    for (const auto& [id, name, k, way] : steps) change(id, name, "One step of the grid, as seen from above and from where you look.", k, [this, way] { editor_.nudge(views_.seen_from_camera(way) * editor_.settings.grid_size); }, some, true);
    change("edit.turn_left", "Turn left", "A quarter turn, seen from above.", 0, [this] { editor_.turn({0, 0, 1}, 90); }, some);
    change("edit.turn_right", "Turn right", "A quarter turn, seen from above.", 0, [this] { editor_.turn({0, 0, 1}, -90); }, some);
    change("edit.mirror_x", "Mirror X", "", 0, [this] { editor_.flip(0); }, some);
    change("edit.mirror_y", "Mirror Y", "", 0, [this] { editor_.flip(1); }, some);
    change("edit.mirror_z", "Mirror Z", "", 0, [this] { editor_.flip(2); }, some);
    change("edit.snap", "Put on grid", "Moves all corners to the nearest grid points.", 0, [this] { editor_.snap_to_grid(); }, brushes);
    change("edit.hollow", "Hollow", "Turns a solid brush into a room with walls.", 0, [this] { editor_.hollow(); }, brushes);
    change("edit.carve", "Cut out", "Removes the shape of the selected brushes from everything that they touch.", 0, [this] { editor_.carve(); }, brushes);
    change("edit.join", "Join", "Makes one brush of several, if the result has no dents.", 0, [this] { editor_.join(); }, brushes);
    change("edit.drop", "Drop to the ground", "Everything selected falls down until it stands on something.", ImGuiKey_End, [this] { editor_.drop_to_ground(); }, some, true);
    change("edit.repeat", "Repeat...", "Many copies in a row, as stairs, or in a circle, such as fence posts or columns.", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_D, [this] { show_repeat_ = true; }, some);
    change("edit.scale", "Scale...", "Larger or smaller, by a factor or to an exact size.", 0, [this] { maker_.open(Maker::Page::scale); }, some);
    change("build.symmetry", "Mirror the map...", "Build one half, and get the other one as its mirror image or turned around, with the other team. Shows it before you keep it.", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_M, [this] { maker_.open(Maker::Page::symmetry); }, {});
    actions_.add({"edit.replace", "Find and replace...", "Finds a texture, a name or any other value in the whole map, and puts another one there.", ImGuiMod_Ctrl | ImGuiKey_F, 0, [this] { maker_.open(Maker::Page::replace); }, {}, {}});
    change("edit.alike", "Select all of this kind", "All doors, all lights, or all blocks with the same texture, like the selected one.", 0, [this] { editor_.select_alike(); }, some);
    change("edit.inside", "Select what is inside", "Everything inside the box around the selection.", 0, [this] { editor_.select_in_box(false); }, some);
    change("edit.touching", "Select what touches it", "Also everything that touches the box around the selection.", 0, [this] { editor_.select_in_box(true); }, some);
    change("edit.hide_unseen", "Hide unseen sides", "Sides that other solid blocks cover completely are not drawn in the game any more. Works on the selection, or on the whole map when nothing is selected.", 0, [this] { editor_.hide_covered(); }, {});
    change("build.break", "Make it break...", "A window, a crate or a wall that explodes, also with a ragged hole while the rest of the wall stays.", ImGuiMod_Ctrl | ImGuiKey_B, [this] { maker_.open(Maker::Page::breaking); }, some);
    change("build.behaviour", "Give it a behaviour...", "Lift, door, fan, flickering light, teleporter, or an area that hurts or heals. Works without a script.", 0, [this] { maker_.open(Maker::Page::behaviour); }, some);
    change("build.landscape", "Whole landscape...", "Hills, a path, water, plants and mountains around it in one step.", 0, [this] { maker_.open(Maker::Page::landscape); }, {});
    change("build.place", "Real place...", "Opens the map of the Earth in the tab World. Go anywhere, put the frame there, and get its hills, houses and streets in their true size. Also from files of QGIS.", 0, [this] { show_world(); }, {});
    change("build.fit_ground", "Fit the ground to it", "Makes the ground level below the selected building, with soft slopes around it.", 0, [this] { maker_.fit_ground_to_selection(); }, some);
    change("build.height_picture", "Save heights as a picture...", "The heights of the ground in grey, to change them in a paint program and use them again.", 0, [this] { maker_.save_height_picture(); }, {});
    change("edit.group", "Group", "Ties everything that is selected together. One click then selects all of it, and a second click one part.", ImGuiMod_Ctrl | ImGuiKey_G, [this] { editor_.group(); }, some);
    change("edit.ungroup", "Ungroup", "Takes the group apart. Everything in it stays where it is.", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_G, [this] { editor_.ungroup(); }, some);
    change("edit.detail", "Make detail", "For small things that do not close a room.", 0, [this] { editor_.set_detail(true); }, brushes);
    change("edit.structural", "Make structural", "For the walls that close the map.", 0, [this] { editor_.set_detail(false); }, brushes);
    change("edit.connect", "Connect", "The first of two selected entities will trigger the second.", ImGuiMod_Ctrl | ImGuiKey_K, [this] { editor_.connect_selection(); }, some);
    change("edit.fit", "Fit texture", "Once on every selected side.", 0, [this] {
        editor_.edit_faces("Fit texture", [](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize size) { fit_texture(f, format, p, size, 1, 1); }, [](Patch& p, TextureSize) { fit_texture(p, 1, 1); });
    }, [this] { return !editor_.selection().empty() || !editor_.faces().empty(); });
    change("edit.apply_texture", "Use current texture on selection", "", 0, [this] { editor_.apply_texture(editor_.settings.texture); }, [this] { return !editor_.selection().empty() || !editor_.faces().empty(); });
    change("edit.hide", "Hide", "Only in the editor. The game still has it.", ImGuiMod_Ctrl | ImGuiKey_H, [this] { editor_.hide_selection(); }, some);
    change("build.block_selection", "Invisible block around it", "One block that nobody sees, as large as everything selected. It stops what the tool Invisible block is set to.", 0, [this] { views_.tools().block_selection(); }, some);
    change("edit.hide_others", "Hide everything else", "", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_H, [this] { editor_.hide_others(); }, some);
    change("edit.show_all", "Show everything", "", ImGuiMod_Shift | ImGuiKey_H, [this] { editor_.show_all(); }, [this] { return editor_.anything_hidden(); });
    change("build.ready_room", "Ready room", "A closed room with light and a spawn point for each team.", 0, [this] { editor_.ready_room(); views_.frame_all(); }, {});
    for (const ToolInfo& t : all_tools()) actions_.add({t.id, t.name, t.help, t.keys, 0, [this, tool = t.tool] { views_.tools().choose(tool); }, {}, [this, tool = t.tool] { return views_.tools().tool() == tool; }, true});
    const auto idle = [this] { return !play_.busy(); };
    actions_.add({"play.play", "Play", "Compiles what changed, and starts the game in your map.", ImGuiKey_F9, 0, [this] { start_play(Play::Mode::play); }, idle, {}});
    actions_.add({"play.here", "Play here", "The same, but you start where the camera is. Your map stays as it is.", ImGuiMod_Ctrl | ImGuiKey_F9, 0, [this] { start_play(Play::Mode::here); }, idle, {}});
    actions_.add({"play.compile", "Compile only", "Makes the map for the game without starting it.", ImGuiMod_Shift | ImGuiKey_F9, 0, [this] { start_play(Play::Mode::compile); }, idle, {}});
    actions_.add({"play.rebuild", "Compile everything again", "Also what did not change.", 0, 0, [this] { start_play(Play::Mode::compile, true); }, idle, {}});
    actions_.add({"play.cancel", "Stop compiling", "", 0, 0, [this] { play_.cancel(); }, [this] { return play_.busy(); }, {}});
    actions_.add({"play.stop_game", "Stop the game", "", 0, 0, [this] { play_.stop_game(); }, [this] { return play_.game_running(); }, {}});
    const auto leak = [this] { return play_.result() && !play_.result()->leak_line.empty(); };
    actions_.add({"play.leak", "Show the leak line", "The red line leads from a thing in the map through the hole to the outside.", 0, 0, [this] { play_.show_leak = !play_.show_leak; }, leak, [this] { return play_.show_leak; }});
    actions_.add({"play.leak_next", "Follow the leak line", "Moves the camera one step along the red line, towards the hole.", ImGuiKey_L, 0, [this] { follow_leak(1); }, leak, {}});
    actions_.add({"play.leak_back", "Go back on the leak line", "", ImGuiMod_Shift | ImGuiKey_L, 0, [this] { follow_leak(-1); }, leak, {}});
    const auto compiled = [this] { return views_.compiled.loaded(); };
    actions_.add({"play.portals", "Show portals", "The openings through which the game looks from one part of the compiled map into the next. Many small ones slow the compiler and the game down.", 0, 0, [this] { views_.compiled.portals = !views_.compiled.portals, ++views_.compiled.version; }, compiled, [this] { return views_.compiled.portals; }});
    actions_.add({"play.visible", "Only what the game draws from here", "Hides all that the game would leave out, seen from where the camera is.", 0, 0, [this] {
        views_.compiled.only_visible = !views_.compiled.only_visible, ++views_.compiled.version;
        if (views_.compiled.only_visible) editor_.settings.view_mode = draw_mode_id(DrawMode::lightmap), editor_.save_settings_soon();
    }, compiled, [this] { return views_.compiled.only_visible; }});
    change("place.allies", "Allied spawn", "Where Allied players start.", 0, [this] { place_entity("team_CTF_bluespawn"); }, {});
    change("place.axis", "Axis spawn", "Where Axis players start.", 0, [this] { place_entity("team_CTF_redspawn"); }, {});
    change("place.light", "Light", "", 0, [this] { place_entity("light"); }, {});
    change("place.model", "Model", "Furniture, trees, vehicles and more, from Assets.", 0, [this] { place_entity("misc_model"); }, {});
    change("place.sound", "Sound", "", 0, [this] { place_entity("target_speaker"); }, {});
    actions_.add({"edit.preferences", "Preferences...", "", ImGuiMod_Ctrl | ImGuiKey_Comma, 0, [this] { show_preferences_ = true; }, {}, {}});
    actions_.add({"edit.shortcuts", "Keyboard shortcuts...", "", 0, 0, [this] { show_shortcuts_ = true; }, {}, {}});
    actions_.add({"edit.palette", "Command palette...", "Finds every command by its name.", ImGuiMod_Ctrl | ImGuiKey_P, 0, [this] { actions_.open_palette(); }, {}, {}});

    const std::pair<DrawMode, const char*> modes[] = {{DrawMode::textured, "As the game shows the surfaces, with an even light."}, {DrawMode::lit, "Textures with the light of the 32 nearest light entities. Compiled lighting will differ."},
                                                      {DrawMode::wireframe, "Edges only."}, {DrawMode::flat, "One colour for each texture."}, {DrawMode::overdraw, "Brighter where more surfaces lie behind each other."},
                                                      {DrawMode::lightmap, "The real light of the compiled map, without textures. Changes show after the next compile."},
                                                      {DrawMode::game, "Textures with the light of the compiled map, and only what a player sees. Changes show after the next compile."}};
    const auto prefab = [this] { return editor_.selected_prefab().has_value(); };
    change("prefab.make", "Make prefab...", "Keeps the selection in a file, to place it many times. When you change one copy, you can update all.", 0, [this] { ask_prefab_ = true; }, some);
    change("prefab.update", "Update prefab", "The file and all other copies become like the selected one.", 0, [this] { editor_.update_prefab(); }, prefab);
    change("prefab.unlink", "Unlink prefab", "The selected copy becomes ordinary things, and does not follow the file any more.", 0, [this] { editor_.unlink_selected_prefab(); }, prefab);
    change("prefab.refresh", "Refresh prefabs", "Brings in what changed in the files of the prefabs.", 0, [this] { editor_.refresh_prefabs(); }, {});
    browser_.on_place = [this](const std::string& name, AssetKind kind) {
        const Camera& camera = views_.camera();
        if (kind != AssetKind::prefab) return editor_.drop_asset({name, {}, kind}, {camera.position, camera.forward()}, false);
        const auto hits = editor_.visible_hits({camera.position, camera.forward()});
        Vec3 place = camera.position + camera.forward() * (hits.empty() ? 512 : hits.front().distance);
        for (int i = 0; i < 3; ++i) place[i] = std::round(place[i] / editor_.settings.grid_size) * editor_.settings.grid_size;
        editor_.place_prefab(name, place);
    };
    editor_.on_prefabs = [this] { browser_.assets_changed(); };
    editor_.on_prefab_saved = [this](const std::string& name) { prefab_picture_ = name; }; // pictures can only be made while a frame is drawn
    actions_.add({"window.sky", "Sky and sun...", "The light that comes from the sky: how bright, which colour, and where the sun stands.", 0, 0, [this] { sky_.shown = !sky_.shown; }, {}, [this] { return sky_.shown; }});
    actions_.add({"file.release", "Release...", "Makes one pk3 for players: names, objectives, pictures, and only the files that the map needs.", 0, 0, [this] { release_.open(); }, {}, {}});
    ImGuiKey key = ImGuiKey_1;
    for (const auto& [mode, help] : modes) {
        const std::string id = draw_mode_id(mode);
        actions_.add({"view." + id, to_string(mode), help, key, 0, [this, id] { editor_.settings.view_mode = id; editor_.save_settings_soon(); }, {}, [this, id] { return editor_.settings.view_mode == id; }});
        key = static_cast<ImGuiKey>(key + 1);
    }
    option("view.four", "Four views", "3D, top, front and side together.", &Settings::four_views, ImGuiKey_V);
    option("view.grid", "Grid", "", &Settings::grid, ImGuiKey_G);
    option("view.edges", "Edges on surfaces", "", &Settings::edges, 0);
    option("view.tools", "Tool surfaces", "Caulk, clip and other surfaces that the game does not draw.", &Settings::tool_surfaces, ImGuiKey_T);
    option("view.inside", "Look into rooms", "Caulk shows only as lines, so that you see into rooms from outside.", &Settings::look_inside, ImGuiKey_I);
    option("view.entities", "Models and entity boxes", "", &Settings::entities, 0);
    option("view.animate", "Moving textures", "Shows textures that scroll or turn. The window then draws all the time.", &Settings::animate, 0);
    actions_.add({"view.frame", "Look at selection", "Without a selection it shows the whole map.", ImGuiKey_F, 0, [this] { views_.frame_selection(); }, {}, {}});
    actions_.add({"view.frame_all", "Look at whole map", "", ImGuiKey_Home, 0, [this] { views_.frame_all(); }, {}, {}});
    actions_.add({"view.grid_smaller", "Smaller grid", "", ImGuiKey_LeftBracket, 0, [this] { editor_.settings.grid_size = std::max(editor_.settings.grid_size / 2, 0.125); editor_.save_settings_soon(); }, {}, {}});
    actions_.add({"view.grid_larger", "Larger grid", "", ImGuiKey_RightBracket, 0, [this] { editor_.settings.grid_size = std::min(editor_.settings.grid_size * 2, 1024.0); editor_.save_settings_soon(); }, {}, {}});

    for (const int size : {1, 2, 4, 8, 16, 32, 64, 128, 256}) {
        const std::string text = std::to_string(size);
        actions_.add({"view.grid_" + text, "Grid " + text, "", 0, 0, [this, size] { editor_.settings.grid_size = size; editor_.save_settings_soon(); }, {}, [this, size] { return editor_.settings.grid_size == size; }});
    }

    panel("window.tools", "Tools", &show_tools_);
    panel("window.outliner", "Outliner", &show_outliner_);
    panel("window.history", "History", &show_history_);
    panel("window.inspector", "Inspector", &show_inspector_);
    panel("window.assets", "Assets", &show_assets_);
    panel("window.problems", "Problems", &show_problems_);
    panel("window.compile", "Compile", &show_compile_);
    actions_.add({"window.bots", "Bots", "Where bots walk, what they want, and what they do when something happens.", ImGuiMod_Shift | ImGuiKey_F4, 0, [this] { show_bots(); }, {}, {}});
    actions_.add({"bots.generate", "Generate waypoints", "Looks where players can go in this map. Waypoints that you made stay.", 0, 0, [this] { show_bots(); editor_.bots.generate({}); }, [this] { return !editor_.bots.generating(); }, {}});
    actions_.add({"help.first_map", "Your first map", "A list of steps from an empty map to playing it with bots. It notices what you have done.", 0, 0, [this] { guide_.open = !guide_.open; }, {}, [this] { return guide_.open; }});
    actions_.add({"help.learn", "Learn scripting", "Guided lessons for every script node, on a small practice map. They show you where to click.", 0, 0, [this] { learn_.list(), show_learn(); }, {}, {}});
    actions_.add({"help.pages", "All pages of the manual", "Its first page, with the list and the search.", 0, 0, [this] { open_manual("index"); }, {}, {}});
    actions_.add({"help.manual", "Manual", "Every node and every feature with pictures and examples. Opens the page about the node or the tool that is chosen.", ImGuiKey_F1, 0, [this] { open_manual(); }, {}, {}});
    actions_.add({"window.script", "Script", "What happens in the map: events, doors, objectives, winning.", ImGuiKey_F4, 0, [this] { show_script(); }, {}, {}});
    actions_.add({"window.world", "World", "The map of the whole Earth, to choose a real place for your map.", ImGuiMod_Ctrl | ImGuiKey_F4, 0, [this] { show_world(); }, {}, {}});
    actions_.add({"script.recipes", "Ready-made scripts...", "An alarm, a lift with two buttons, an ambush and more. You only say which things they are for.", ImGuiMod_Ctrl | ImGuiKey_F6, 0, [this] { maker_.open(Maker::Page::recipes); }, {}, {}});
    actions_.add({"edit.rename", "Rename everywhere...", "Gives something another name, in the map and in the script at once.", ImGuiMod_Shift | ImGuiKey_F2, 0, [this] { maker_.open(Maker::Page::rename); }, {}, {}});
    actions_.add({"script.text", "Write the script as text", "An editor for the script itself, with colours, suggestions and help. The nodes follow what you write.", 0, 0, [this] { show_script(), script_.set_view(ScriptPanel::View::text), script_.text_view().take_keys(); }, {}, {}});
    actions_.add({"script.plan", "Plan the match...", "Several objectives in an order, where each one opens the next, with spawn points that move along and the whole script.", ImGuiMod_Shift | ImGuiKey_F6, 0, [this] { maker_.open(Maker::Page::plan); }, {}, {}});
    actions_.add({"file.import", "Add a map to this one...", "Puts everything of another map file into the open one.", 0, 0, [this] { ask_map_to_open(window_, editor_.jobs, editor_.path().parent_path(), [this](fs::path path) { editor_.import_map(path); }); }, {}, {}});
    actions_.add({"view.kinds", "Show and hide...", "Hides all lights, areas, models or other kinds of things while you work.", 0, 0, [this] { maker_.open(Maker::Page::kinds); }, {}, {}});
    actions_.add({"view.numbers", "What the map holds...", "How many blocks, things and textures there are, and how many the game allows.", 0, 0, [this] { maker_.open(Maker::Page::numbers); }, {}, {}});
    actions_.add({"view.balance", "Balance check...", "How long each team needs to each objective, and which spawn points the enemy can see.", 0, 0, [this] { maker_.open(Maker::Page::balance); }, {}, {}});
    actions_.add({"script.objective", "Add objective...", "Ready-made: blow up a wall, steal documents, build a bridge, capture a flag and more, with the script that belongs to it.", ImGuiKey_F6, 0, [this] { ask_objective_ = true; }, {}, {}});
    actions_.add({"script.add", "Add script", "Decides what happens when somebody uses, builds or destroys it.", 0, 0, [this] { script_.add_script(editor_.selection()[0]); }, [this] { return !editor_.selection().empty(); }, {}});
    // While the Script window has the focus, these work on its nodes.
    for (const char* id : {"edit.undo", "edit.redo", "edit.cut", "edit.copy", "edit.paste", "edit.duplicate", "edit.delete", "edit.select_all", "edit.deselect", "edit.replace", "edit.group", "edit.ungroup", "view.frame", "view.frame_all"}) {
        Action* action = actions_.find(id);
        action->run = [this, id, old = action->run] {
            if (script_.focused()) static_cast<void>(script_.command(id, false));
            else if (bots_in_hand() && bots_.command(id, true)) static_cast<void>(bots_.command(id, false));
            else old();
        };
        action->enabled = [this, id, old = action->enabled] { return script_.focused() ? script_.command(id, true) : (bots_in_hand() && bots_.command(id, true)) || !old || old(); };
    }
    panel("window.messages", "Messages", &show_messages_);
    actions_.add({"window.reset", "Reset layout", "Puts all panels back where they were at the first start.", 0, 0, [this] { reset_layout_ = true; }, {}, {}});
    actions_.add({"file.format", "Map format...", "How the file stores the textures of blocks: classic or Valve 220.", 0, 0, [this] { show_format_ = true; }, {}, {}});
    actions_.add({"help.about", "About Radiation", "", 0, 0, [this] { show_about_ = true; }, {}, {}});
}

std::string Workbench::manual_page_in_hand() const {
    if (script_.focused()) {
        const GraphNode* node = script_.selected_node();
        return node ? manual_page(manual_key(*node, *editor_.script.catalogue)) : "script-window";
    }
    if (bots_.focused()) return "bots";
    if (show_world_ && world_.focused()) return "world";
    static const std::map<std::string, std::string> windows{{"Inspector", "inspector"}, {"Outliner", "outliner"}, {"History", "undo"}, {"Assets", "assets"}, {"Problems", "problems"}, {"Compile", "compile"}, {"Messages", "problems"}, {"Learn", "lessons"}, {"Release", "release"}, {"Sky and sun", "sky"}, {"Repeat", "repeat"}, {"Preferences", "preferences"}, {"Map format", "map-format"}, {"Keyboard shortcuts", "shortcuts"}, {"Game folders", "setup"}, {"Your first map", "first-map"}, {"Add objective", "objectives"}, {"Make it break", "breaking"}, {"Landscape", "landscape"}, {"Real place", "real-place"}, {"Plan the match", "plan"}, {"Behaviour", "behaviours"}, {"Mirror the map", "symmetry"}, {"Scale", "scale"}, {"Find and replace", "replace"}, {"Rename everywhere", "names"}, {"Ready-made scripts", "recipes"}, {"What the map holds", "numbers"}, {"Balance check", "balance"}, {"Show and hide", "kinds"}};
    if (const ImGuiWindow* window = ImGui::GetCurrentContext()->NavWindow) {
        const std::string name = window->RootWindow->Name;
        for (const auto& [begin, page] : windows) if (name.starts_with(begin)) return page;
    }
    const Tools& tools = const_cast<Viewports&>(views_).tools();
    switch (tools.tool()) {
    case Tool::select: return "select";
    case Tool::rotate: return "rotate";
    case Tool::faces: return "faces";
    case Tool::points: return "corners";
    case Tool::cut: return "cut";
    case Tool::paint: return "texture";
    case Tool::opening: return "door";
    case Tool::room: return "room";
    case Tool::block: return "block";
    case Tool::blocker: return "invisible";
    case Tool::ramp:
    case Tool::stairs: return "stairs";
    case Tool::spiral: return "spiral-stairs";
    case Tool::cylinder:
    case Tool::cone:
    case Tool::arch:
    case Tool::ball:
    case Tool::curve: return "round-shapes";
    case Tool::entity: return "things";
    case Tool::path: return "path";
    case Tool::terrain: return "ground";
    case Tool::vehicle: return "objective-vehicle";
    case Tool::roadblock: return "roadblock";
    case Tool::cargo: return "gold";
    case Tool::base: return "team-base";
    case Tool::supplies: return "cabinets";
    case Tool::post: return "objective-post";
    case Tool::nest: return "mg42-nest";
    case Tool::fence: return "fence";
    case Tool::site: return "buildable";
    case Tool::bots: return "waypoints";
    }
    return "index";
}

void Workbench::open_manual(std::string page) {
    if (page.empty()) page = manual_page_in_hand();
    std::error_code ec;
    fs::path file = manual_ / path_from_utf8(page + ".html");
    if (!fs::exists(file, ec)) file = manual_ / "index.html";
    if (!fs::exists(file, ec)) return editor_.report({ErrorCode::not_found, "The manual is missing.", path_to_utf8(manual_), "Install Radiation again, or build the target spline_manual_pages."});
    if (open_page) open_page(file);
}

void Workbench::when_saved(std::function<void()> then) {
    if (!editor_.modified()) return then();
    after_save_ = std::move(then);
    ask_unsaved_ = true;
}

void Workbench::save_as(std::function<void()> then) {
    ask_map_to_save(window_, editor_.jobs, editor_.path(), [this, then](fs::path path) { editor_.save(path, true, then); });
}

void Workbench::open_map(const fs::path& path) {
    when_saved([this, path] { editor_.open(path); });
}

void Workbench::request_quit() {
    when_saved([this] { quit_ = true; });
}

void Workbench::draw_menus() {
    if (!ImGui::BeginMainMenuBar()) return;
    const auto items = [&](std::initializer_list<const char*> ids) {
        for (const char* id : ids) id[0] ? actions_.menu_item(id) : ImGui::Separator();
    };
    if (ImGui::BeginMenu("File")) {
        items({"file.new", "file.open"});
        if (ImGui::BeginMenu("Recent maps", !editor_.settings.recent.empty())) {
            const std::vector<std::string> recent = editor_.settings.recent;
            for (const std::string& path : recent) {
                if (ImGui::MenuItem(path.c_str())) open_map(path_from_utf8(path));
            }
            ImGui::EndMenu();
        }
        items({"file.save", "file.save_as", "file.release", "file.import", "file.import_assets", "file.format", "", "file.games", "file.reload_assets", "", "file.quit"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        items({"edit.undo", "edit.redo", "", "edit.cut", "edit.copy", "edit.paste", "edit.duplicate", "edit.delete", "", "edit.select_all", "edit.invert", "edit.same_texture", "edit.alike", "edit.inside", "edit.touching", "edit.deselect", "", "edit.replace", "edit.rename", "", "edit.hide", "edit.hide_others", "edit.show_all", "", "edit.palette", "edit.shortcuts", "edit.preferences"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Build")) {
        for (const ToolInfo& t : all_tools()) {
            if (t.tool == Tool::room || t.tool == Tool::entity) ImGui::Separator();
            actions_.menu_item(t.id);
        }
        items({"build.ready_room", "", "place.allies", "place.axis", "place.light", "place.model", "place.sound", "", "build.symmetry", "build.landscape", "build.place", "build.fit_ground", "build.height_picture", "", "script.text", "script.objective", "script.plan", "script.recipes", "bots.generate"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Change")) {
        items({"edit.turn_left", "edit.turn_right", "edit.mirror_x", "edit.mirror_y", "edit.mirror_z", "edit.snap", "edit.drop", "edit.repeat", "edit.scale", "", "build.break", "build.behaviour", "build.block_selection", "", "edit.hollow", "edit.carve", "edit.join", "", "edit.group", "edit.ungroup", "edit.connect", "edit.detail", "edit.structural", "edit.hide_unseen", "",
               "edit.apply_texture", "edit.fit", "", "prefab.make", "prefab.update", "prefab.unlink", "prefab.refresh", "", "window.sky"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        items({"view.textured", "view.lit", "view.lightmap", "view.game", "view.wireframe", "view.flat", "view.overdraw", "", "view.four", "view.grid", "view.grid_smaller", "view.grid_larger", "", "view.inside", "view.edges", "view.tools", "view.entities", "view.animate", "",
               "view.frame", "view.frame_all", "", "view.kinds", "view.numbers"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Play")) {
        items({"play.play", "play.here", "play.compile", "play.rebuild", "", "play.cancel", "play.stop_game", "", "play.leak", "play.leak_next", "play.leak_back", "", "play.portals", "play.visible"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        items({"window.script", "window.world", "window.bots", "", "window.tools", "window.inspector", "window.outliner", "window.history", "window.assets", "window.problems", "window.compile", "window.messages", "", "window.reset"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        items({"help.manual", "help.pages", "", "help.first_map", "help.learn", "", "help.about"});
        ImGui::EndMenu();
    }
    const std::string title = editor_.title() + (editor_.modified() ? " *" : "");
    const float width = ImGui::CalcTextSize(title.c_str()).x;
    ImGui::SameLine(ImGui::GetWindowWidth() - width - ImGui::GetFontSize());
    ImGui::TextDisabled("%s", title.c_str());
    ImGui::EndMainMenuBar();
}

void Workbench::release_button() {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.66f, 0.34f, 0.06f, 1});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.76f, 0.41f, 0.10f, 1});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.84f, 0.47f, 0.14f, 1});
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1, 1, 1, 1});
    actions_.button("file.release", "Release...");
    ImGui::PopStyleColor(4);
}

void Workbench::draw_toolbar() {
    const float unit = ImGui::GetFontSize();
    ImGui::SetCursorPos({ImGui::GetCursorPosX() + unit * 0.3f, ImGui::GetCursorPosY() + unit * 0.2f});
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.16f, 0.42f, 0.24f, 1});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.20f, 0.52f, 0.30f, 1});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.24f, 0.60f, 0.35f, 1});
    if (play_.busy()) actions_.button("play.cancel", "Stop");
    else actions_.button("play.play", "Play");
    ImGui::PopStyleColor(3);
    ImGui::SameLine();
    release_button();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(unit * 9);
    const DrawMode mode = draw_mode_from(editor_.settings.view_mode);
    if (ImGui::BeginCombo("##mode", to_string(mode))) {
        for (const DrawMode m : {DrawMode::textured, DrawMode::lit, DrawMode::lightmap, DrawMode::game, DrawMode::wireframe, DrawMode::flat, DrawMode::overdraw}) {
            if (ImGui::Selectable(to_string(m), m == mode)) actions_.run(std::string("view.") + draw_mode_id(m));
            tooltip(actions_.find(std::string("view.") + draw_mode_id(m))->help.c_str());
        }
        ImGui::EndCombo();
    }
    for (const auto& [id, label] : {std::pair("view.four", "Four views"), std::pair("view.grid", "Grid"), std::pair("view.edges", "Edges"), std::pair("view.inside", "Look into rooms"), std::pair("view.tools", "Tool surfaces"), std::pair("view.entities", "Models"), std::pair("view.frame", "Look at")}) {
        ImGui::SameLine();
        actions_.button(id, label);
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Grid");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(unit * 4.5f);
    char size[32];
    std::snprintf(size, sizeof size, "%g", editor_.settings.grid_size);
    if (ImGui::BeginCombo("##grid", size)) {
        for (const int g : {1, 2, 4, 8, 16, 32, 64, 128, 256}) {
            if (ImGui::Selectable(std::to_string(g).c_str(), editor_.settings.grid_size == g)) actions_.run("view.grid_" + std::to_string(g));
        }
        ImGui::EndCombo();
    }
    tooltip("How far apart the points are that everything snaps to. [ and ] change it too.");
    for (const auto& [id, label] : {std::pair("edit.undo", "Undo"), std::pair("edit.redo", "Redo")}) {
        ImGui::SameLine();
        actions_.button(id, label);
    }
    views_.tools().draw_options();
}

void Workbench::drop_files(const std::vector<std::filesystem::path>& files) {
    show_drop(false);
    std::vector<std::filesystem::path> assets;
    for (const auto& file : files) {
        const std::string end = ascii_lower(path_to_utf8(file.extension()));
        if (end == ".map" && files.size() == 1) return open_map(file);
        if (end == ".map") editor_.report(Severity::warning, "Drop " + path_to_utf8(file.filename()) + " alone to open it.");
        else assets.push_back(file);
    }
    editor_.import_assets(std::move(assets));
}

void Workbench::show_drop(bool on) {
    browser_.dropping = on;
    if (on) show_assets_ = true;
}

void Workbench::place_entity(const char* classname) {
    const std::string_view name = classname;
    const bool model = name == "misc_model", sound = name == "target_speaker";
    const AssetKind kind = model ? AssetKind::model : AssetKind::sound;
    std::string chosen;
    if (model || sound) {
        show_assets_ = true;
        if (browser_.chosen_kind() == kind) chosen = browser_.chosen();
        browser_.set_kind(kind);
        ImGui::SetWindowFocus("Assets");
    }
    views_.tools().place(classname, model ? "model" : sound ? "noise" : "", chosen);
}

void Workbench::draw_tools() {
    const float unit = ImGui::GetFontSize(), gap = ImGui::GetStyle().ItemSpacing.x * 0.6f;
    const float room = ImGui::GetContentRegionAvail().x;
    const int columns = std::max(1, static_cast<int>((room + gap) / (unit * 3.9f + gap)));
    const ImVec2 size{std::floor((room - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns)),
                      // Lower buttons in a low window, so that all of them can be seen without scrolling.
                      std::floor(std::clamp(tools_rows_ > 0 ? (ImGui::GetWindowHeight() - tools_rest_) / static_cast<float>(tools_rows_) : unit * 3.3f, unit * 2.4f, unit * 3.3f))};
    const float low = (unit * 3.3f - size.y) / (unit * 0.9f); // from 0 to 1
    int column = 0, rows = 0;
    const auto heading = [&](const char* text) {
        column = 0;
        ImGui::SeparatorText(text);
    };
    const auto button = [&](const char* id, const char* text, const char* icon, bool on) {
        Action* action = actions_.find(id);
        if (!action) return;
        if (column > 0) ImGui::SameLine(0, gap);
        else ++rows;
        column = (column + 1) % columns;
        const bool enabled = !action->enabled || action->enabled();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::BeginDisabled(!enabled);
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        ImGui::PushID(id);
        const bool pressed = ImGui::Button("##tool", size);
        ImGui::PopID();
        if (on) ImGui::PopStyleColor();
        ImDrawList* list = ImGui::GetWindowDrawList();
        const float side = unit * (1.7f - 0.6f * low);
        draw_icon(list, icon, {at.x + (size.x - side) / 2, at.y + unit * (0.25f - 0.1f * low)}, side, ImGui::GetColorU32(on ? colors::selected : colors::accent));
        const float width = ImGui::CalcTextSize(text).x;
        list->AddText({at.x + std::max((size.x - width) / 2, 1.0f), at.y + size.y - unit * (1.25f - 0.15f * low)}, ImGui::GetColorU32(ImGuiCol_Text), text);
        ImGui::EndDisabled();
        const std::string keys = key_text(action->keys);
        tooltip((action->name + (keys.empty() ? "" : "  (" + keys + ")") + (action->help.empty() ? "" : "\n" + action->help)).c_str());
        if (pressed) {
            action->run();
            focus_map_ = true; // so that keys go to the map
        }
    };
    const auto tool = [&](Tool t, const char* text) {
        const auto all = all_tools();
        const ToolInfo& info = *std::find_if(all.begin(), all.end(), [&](const ToolInfo& i) { return i.tool == t; });
        button(info.id, text, info.icon, views_.tools().tool() == t);
    };
    const auto place = [&](const char* id, const char* text, const char* icon, std::string_view classname) { button(id, text, icon, views_.tools().tool() == Tool::entity && views_.tools().entity() == classname); };
    tool(Tool::select, "Select");
    tool(Tool::rotate, "Rotate");
    tool(Tool::faces, "Faces");
    if (!guide_.open && editor_.path().empty()) {
        if (ImGui::Button("Your first map", {room, 0})) actions_.run("help.first_map");
        tooltip("Shows the steps from an empty map to playing it, one after the other.");
        if (ImGui::Button("Learn scripting", {room, 0})) actions_.run("help.learn");
        tooltip("Guided lessons that show how to use each script node.");
    }
    heading("Build");
    tool(Tool::room, "Room");
    tool(Tool::block, "Block");
    tool(Tool::opening, "Door");
    tool(Tool::stairs, "Stairs");
    tool(Tool::spiral, "Spiral");
    tool(Tool::ramp, "Ramp");
    tool(Tool::cylinder, "Cylinder");
    tool(Tool::cone, "Cone");
    tool(Tool::arch, "Arch");
    tool(Tool::ball, "Ball");
    tool(Tool::curve, "Curve");
    tool(Tool::terrain, "Ground");
    tool(Tool::site, "Buildable");
    tool(Tool::blocker, "Invisible");
    tool(Tool::fence, "Fence");
    heading("Change");
    tool(Tool::paint, "Paint");
    tool(Tool::points, "Corners");
    tool(Tool::cut, "Cut");
    button("edit.hollow", "Hollow", "1 1 9 1 9 9 1 9 1 1,3 3 7 3 7 7 3 7 3 3", false);
    button("edit.carve", "Cut out", "1 3 1 9 7 9 7 7 3 7 3 3 1 3,4 1 9 1 9 6 4 6 4 1", false);
    button("edit.join", "Join", "1 3 5 3 5 1 9 1 9 7 5 7 5 9 1 9 1 3", false);
    button("edit.repeat", "Repeat", "0 6 2 6 2 9 0 9 0 6,4 5 6 5 6 8 4 8 4 5,8 4 10 4 10 7 8 7 8 4", false);
    button("edit.drop", "Drop", "3 0 7 0 7 4 3 4 3 0,5 4 5 8,3.5 6.5 5 8 6.5 6.5,1 9.5 9 9.5", false);
    heading("Place");
    tool(Tool::base, "Team base");
    tool(Tool::supplies, "Supplies");
    tool(Tool::post, "Cmd post");
    tool(Tool::nest, "MG42");
    place("place.allies", "Allies", "5 1 6 2 6 3 5 4 4 3 4 2 5 1,2 9 3 5 7 5 8 9 2 9", "team_CTF_bluespawn");
    place("place.axis", "Axis", "5 1 6 2 6 3 5 4 4 3 4 2 5 1,3 9 2 5 8 5 7 9 3 9", "team_CTF_redspawn");
    place("place.light", "Light", "5 2 7 4 6 6 4 6 3 4 5 2,4 7 6 7,4 8 6 8,5 0 5 1,1 4 2 4,8 4 9 4", "light");
    place("place.model", "Model", "5 1 9 3 9 7 5 9 1 7 1 3 5 1,1 3 5 5 9 3,5 5 5 9", "misc_model");
    place("place.sound", "Sound", "1 4 3 4 6 1 6 9 3 6 1 6 1 4,7 3 8 5 7 7,8 2 9 5 8 8", "target_speaker");
    tool(Tool::vehicle, "Truck");
    tool(Tool::roadblock, "Roadblock");
    tool(Tool::cargo, "Gold");
    tool(Tool::path, "Path");
    tool(Tool::bots, "Waypoints");
    button("window.sky", "Sky", "5 3 7 5 5 7 3 5 5 3,5 0 5 2,5 8 5 10,0 5 2 5,8 5 10 5,2 2 3 3,7 7 8 8,8 2 7 3,3 7 2 8", sky_.shown);
    if (ImGui::Button("Objective...", {room, 0})) actions_.run("script.objective");
    tooltip("Blow up a wall, steal documents, build a bridge, capture a flag and more. The script comes with it.");
    if (ImGui::Button("Plan the match...", {room, 0})) actions_.run("script.plan");
    tooltip("Several objectives in an order, with spawn points that move along and the whole script.");
    if (ImGui::Button("Balance check...", {room, 0})) actions_.run("view.balance");
    tooltip("How long each team needs to each objective, and which spawn points the enemy can see.");
    if (ImGui::Button("Mirror the map...", {room, 0})) actions_.run("build.symmetry");
    tooltip("Build one half, and get the other one as its mirror image or turned around, with the other team.");
    if (ImGui::Button("Landscape...", {room, 0})) actions_.run("build.landscape");
    tooltip("Hills, a path, water, plants and mountains around it in one step.");
    if (ImGui::Button("Real place...", {room, 0})) actions_.run("build.place");
    tooltip("Opens the map of the Earth. Choose any place, and get its houses, streets and hills.");
    if (ImGui::Button("More things...", {room, 0})) ImGui::OpenPopup("##more");
    tooltip("All entities of the game.");
    if (ImGui::BeginPopup("##more")) {
        std::string chosen;
        if (inspector_.class_list(false, chosen)) {
            views_.tools().place(chosen);
            focus_map_ = true;
        }
        ImGui::EndPopup();
    }
    tools_rows_ = rows;
    tools_rest_ = ImGui::GetCursorPosY() + ImGui::GetStyle().WindowPadding.y - size.y * static_cast<float>(rows);
}

void Workbench::draw_start(ImVec2 low, ImVec2 high) {
    const MapContent& map = editor_.document().content();
    if (editor_.loading() || map.entities.size() > 1 || (!map.entities.empty() && !map.entities[0].primitives.empty()) || views_.tools().tool() != Tool::select || views_.flying() || maker_.page() != Maker::Page::none) return;
    const float unit = ImGui::GetFontSize();
    const ImVec2 size{unit * 27, unit * 13};
    if (high.x - low.x < size.x || high.y - low.y < size.y) return;
    ImGui::SetCursorScreenPos({(low.x + high.x - size.x) / 2, (low.y + high.y - size.y) / 2});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
    if (ImGui::BeginChild("##start", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding)) {
        const auto centered = [&](const char* text, bool quiet) {
            ImGui::SetCursorPosX((size.x - ImGui::CalcTextSize(text).x) / 2);
            if (quiet) ImGui::TextDisabled("%s", text);
            else ImGui::TextUnformatted(text);
        };
        centered("Your map is empty. How do you want to start?", false);
        ImGui::Spacing();
        const float gap = ImGui::GetStyle().ItemSpacing.x, width = (ImGui::GetContentRegionAvail().x - gap * 2) / 3;
        const auto start = [&](const char* id, const char* text, const char* help, const char* icon) {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::PushID(id);
            const bool pressed = ImGui::Button("##start", {width, unit * 6.4f});
            ImGui::PopID();
            tooltip(help);
            const float side = unit * 3.4f;
            draw_icon(ImGui::GetWindowDrawList(), icon, {at.x + (width - side) / 2, at.y + unit * 0.7f}, side, ImGui::GetColorU32(colors::accent));
            ImGui::GetWindowDrawList()->AddText({at.x + (width - ImGui::CalcTextSize(text).x) / 2, at.y + unit * 4.7f}, ImGui::GetColorU32(ImGuiCol_Text), text);
            if (pressed) {
                actions_.run(id);
                focus_map_ = true;
            }
        };
        const auto icon = [](Tool t) {
            const auto all = all_tools();
            return std::find_if(all.begin(), all.end(), [&](const ToolInfo& i) { return i.tool == t; })->icon;
        };
        start("build.ready_room", "Start with a room", "A closed room with light and spawn points for both teams, to build on.", "0 4 5 0 10 4,1 4 1 9 9 9 9 4,4 9 4 6 6 6 6 9");
        ImGui::SameLine();
        start("tool.room", "Draw a room", "Then drag on the ground. The walls, floor and ceiling come with it.", icon(Tool::room));
        ImGui::SameLine();
        start("tool.block", "Draw a block", "Then drag on the ground for its base.", icon(Tool::block));
        ImGui::Spacing();
        centered("All tools are on the left. Undo is Ctrl+Z.", true);
        centered("Hold the right mouse button and use W A S D to fly.", true);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void Workbench::draw_objective() {
    const std::vector<TemplateInfo>& all = script_templates();
    if (ask_objective_) {
        ask_objective_ = false;
        objective_shapes_ = 0; // what was drawn last is still selected, and it is often not meant
        if (objective_.id.empty()) objective_.id = all[1].id, objective_.name = all[1].subject;
        ImGui::OpenPopup("Add objective");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (!ImGui::BeginPopupModal("Add objective", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const float unit = ImGui::GetFontSize();
    const TemplateInfo* chosen = &all[0];
    for (const TemplateInfo& t : all) {
        if (ImGui::RadioButton(t.title.c_str(), t.id == objective_.id) && t.id != objective_.id) objective_.id = t.id, objective_.name = t.subject;
        if (t.id == objective_.id) chosen = &t;
    }
    ImGui::Separator();
    ImGui::PushTextWrapPos(unit * 28);
    ImGui::TextUnformatted(chosen->text.c_str());
    const bool can_use = chosen->brushes && editor_.has_brushes();
    if (chosen->brushes && !can_use) ImGui::TextDisabled(chosen->id == "vehicle" ? "It is a truck or a tank of the game. To use shapes of your own, select them first." : "It gets a simple block, which you can change afterwards. To use shapes of your own, select them first.");
    ImGui::PopTextWrapPos();
    if (can_use) {
        ImGui::RadioButton("Make a new block for it", &objective_shapes_, 0);
        ImGui::RadioButton("Use the shapes that are selected now", &objective_shapes_, 1);
        tooltip("They become this objective, so they go away when it is destroyed.");
    }
    const bool brushes = can_use && objective_shapes_ == 1;
    if (!chosen->subject.empty()) {
        ImGui::SetNextItemWidth(unit * 18);
        ImGui::InputText("Name for players", &objective_.name);
    }
    if (chosen->id == "command_post") {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Built by");
        ImGui::SameLine();
        draw_builders(objective_.builders, true);
    }
    if (chosen->teams) {

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Who attacks?");
        ImGui::SameLine();
        if (ImGui::RadioButton("Allies", objective_.allies_attack)) objective_.allies_attack = true;
        ImGui::SameLine();
        if (ImGui::RadioButton("Axis", !objective_.allies_attack)) objective_.allies_attack = false;
    }
    ImGui::Spacing();
    const bool draws = objective_.id == "vehicle" && !brushes;
    if (draws && ImGui::Button("Draw its way", {unit * 8, 0})) {
        ImGui::CloseCurrentPopup();
        TemplateOptions& o = views_.tools().vehicle.options;
        o.name = objective_.name, o.allies_attack = objective_.allies_attack, o.listed = true;
        views_.tools().choose(Tool::vehicle);
        focus_map_ = true;
    }
    if (draws) tooltip("Click in the map where it starts, then along the way that it drives.");
    if (!draws && ImGui::Button("Add", {unit * 6, 0})) {
        // On the floor in front of the camera, or where the brushes are.
        const Camera& camera = views_.camera();
        const Vec3 forward = camera.forward();
        const std::vector<Hit> hits = editor_.scene().pick({camera.position, forward});
        const double away = hits.empty() ? 320 : std::clamp(hits[0].distance, 64.0, 1024.0);
        Vec3 place = camera.position + forward * away;
        if (const std::vector<Hit> floor = editor_.scene().pick({place - forward * 8 + Vec3{0, 0, 8}, {0, 0, -1}}); !floor.empty() && floor[0].distance < 512) place.z += 8 - forward.z * 8 - floor[0].distance;
        for (int i = 0; i < 3; ++i) place[i] = std::round(place[i] / 8) * 8;
        objective_.place = place;
        objective_.heading = std::abs(forward.x) >= std::abs(forward.y) ? (forward.x >= 0 ? Heading::east : Heading::west) : forward.y >= 0 ? Heading::north : Heading::south;
        objective_.texture = editor_.solid_texture();
        TemplateOptions options = objective_;
        if (brushes) options.brushes = editor_.selection();
        if (editor_.add_objective(options)) {
            ImGui::CloseCurrentPopup();
            focus_map_ = true;
            if (!editor_.selection().empty()) views_.show(editor_.selection()[0]);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {unit * 6, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void Workbench::draw_repeat() {
    if (!show_repeat_) return;
    const float unit = ImGui::GetFontSize();
    if (repeat_from_.empty()) {
        repeat_from_ = editor_.selection();
        const Aabb box = editor_.selection_bounds();
        if (repeat_from_.empty() || box.empty()) return void(show_repeat_ = false);
        const Vec3 size = box.size();
        repeat_.offset = size.x >= size.y ? Vec3{0, std::max(size.y * 2, 64.0), 0} : Vec3{std::max(size.x * 2, 64.0), 0, 0};
        repeat_.radius = std::max({size.x, size.y, 64.0}) * 2;
        repeat_changed_ = true;
        ImGui::SetNextWindowFocus();
    }
    const ImGuiWindow* map = ImGui::FindWindowByName("Map");
    if (map) ImGui::SetNextWindowPos({map->Pos.x + unit, map->Pos.y + unit * 6}, ImGuiCond_FirstUseEver);
    bool open = true, done = false;
    if (ImGui::Begin("Repeat", &open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking)) {
        int circle = repeat_.circle;
        repeat_changed_ |= ImGui::RadioButton("In a row", &circle, 0);
        ImGui::SameLine();
        repeat_changed_ |= ImGui::RadioButton("In a circle", &circle, 1);
        repeat_.circle = circle == 1;
        const auto drag = [&](const char* name, double& value, double low, double high, const char* help) {
            auto v = static_cast<float>(value);
            ImGui::SetNextItemWidth(unit * 8);
            if (ImGui::DragFloat(name, &v, 1, static_cast<float>(low), static_cast<float>(high), "%.6g", ImGuiSliderFlags_AlwaysClamp)) value = v, repeat_changed_ = true;
            tooltip(help);
        };
        ImGui::SetNextItemWidth(unit * 8);
        repeat_changed_ |= ImGui::SliderInt("How many", &repeat_.count, 2, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
        if (repeat_.circle) {
            drag("Radius", repeat_.radius, 8, 8192, "From the middle of the circle to the first one, which stays where it is.");
            drag("Degrees", repeat_.degrees, 10, 360, "360 is the whole circle.");
            repeat_changed_ |= ImGui::Checkbox("Turn them along", &repeat_.turn);
        } else {
            drag("Along X", repeat_.offset.x, -8192, 8192, "From one to the next.");
            drag("Along Y", repeat_.offset.y, -8192, 8192, "From one to the next.");
            drag("Up", repeat_.offset.z, -8192, 8192, "From one to the next. With a number here they become stairs.");
        }
        if (repeat_changed_) {
            repeat_changed_ = false;
            editor_.live("Repeat", [&](MapEdit& e) { return repeat_objects(editor_.document(), e, repeat_from_, repeat_, editor_.settings.texture_lock); });
        }
        if (!editor_.live_error().empty()) ImGui::TextWrapped("%s", editor_.live_error().c_str());
        if (ImGui::Button("Keep them", {unit * 6, 0})) done = true;
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {unit * 6, 0}) || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape))) open = false;
    }
    ImGui::End();
    // Another change of the map ends the preview, and choosing something else ends it too.
    if (done && editor_.live_active()) editor_.finish_live();
    if (done || !open || !editor_.live_active()) {
        editor_.cancel_live();
        show_repeat_ = false;
        repeat_from_.clear();
    }
}

void Workbench::draw_context_menu() {
    if (open_menu_) {
        open_menu_ = false;
        ImGui::OpenPopup("##context");
    }
    if (!ImGui::BeginPopup("##context")) return;
    const auto items = [&](std::initializer_list<const char*> ids) {
        for (const char* id : ids) id[0] ? actions_.menu_item(id) : ImGui::Separator();
    };
    if (!editor_.selection().empty()) {
        const auto chosen_prefab = editor_.selected_prefab();
        const bool prefab_selected = chosen_prefab.has_value();
        if (prefab_selected) ImGui::TextDisabled("Prefab %s", chosen_prefab->name.c_str());
        else if (editor_.selection().size() == 1) ImGui::TextDisabled("%s", to_text(editor_.selection()[0], editor_.document()).c_str());
        else ImGui::TextDisabled("%zu objects", editor_.selection().size());
        items({"edit.duplicate", "edit.delete", "view.frame", ""});
        items({"build.break", "build.behaviour", "build.block_selection", "edit.alike", ""});
        if (editor_.has_brushes()) {
            if (ImGui::BeginMenu("Make it a...")) {
                // The usual ones first, the rest behind a search.
                for (const auto& [text, classname] : {std::pair("Door that slides", "func_door"), std::pair("Door that turns", "func_door_rotating"), std::pair("Thing that a script moves", "script_mover"), std::pair("Wall that explodes", "func_explosive"),
                                                      std::pair("Area that starts something", "trigger_multiple"), std::pair("Area that hurts", "trigger_hurt")}) {
                    if (!editor_.catalogue->find(classname)) continue;
                    if (ImGui::MenuItem(text, classname)) editor_.make_entity(classname);
                }
                if (ImGui::BeginMenu("All...")) {
                    std::string chosen;
                    if (inspector_.class_list(true, chosen)) editor_.make_entity(chosen);
                    ImGui::EndMenu();
                }
                ImGui::EndMenu();
            }
            items({"edit.apply_texture", "edit.hollow", "edit.carve", "edit.join", "edit.detail", "edit.structural", ""});
        }
        items({prefab_selected ? "prefab.update" : "prefab.make"});
        if (prefab_selected) items({"prefab.unlink"});
        if (std::any_of(editor_.selection().begin(), editor_.selection().end(), [&](ObjectId id) { return can_be_built(editor_.document(), id); }) && ImGui::MenuItem("Let engineers build it...")) views_.tools().choose(Tool::site);
        items({"edit.drop", "build.fit_ground", "edit.repeat", "edit.scale", "script.add", "edit.rename", "edit.group", "edit.ungroup", "edit.connect", "edit.hide", "edit.hide_others", ""});
    } else {
        items({"tool.room", "tool.block", "tool.opening", "tool.blocker", "", "place.allies", "place.axis", "place.light", "place.model", ""});
    }
    if (ImGui::MenuItem("Paste here", nullptr, false, views_.menu_place().has_value())) {
        const char* text = ImGui::GetClipboardText();
        editor_.paste(text ? text : "", views_.menu_place());
    }
    actions_.menu_item("play.here");
    actions_.menu_item("edit.show_all");
    ImGui::EndPopup();
}

void Workbench::draw_prefab_question() {
    if (ask_prefab_) {
        ask_prefab_ = false;
        prefab_text_.clear();
        ImGui::OpenPopup("Make prefab");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (!ImGui::BeginPopupModal("Make prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("What is it called?");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##name", &prefab_text_, ImGuiInputTextFlags_EnterReturnsTrue);
    const std::string name = prefab_name(prefab_text_);
    ImGui::TextDisabled("%s", name.empty() ? "Such as watch tower" : ("Its file will be " + name + ".map").c_str());
    ImGui::BeginDisabled(name.empty());
    if (ImGui::Button("Make it") || (enter && !name.empty())) {
        editor_.save_prefab(name);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// A small picture for the asset browser, taken of the selected copy.
void Workbench::picture_of_prefab(const std::string& name) {
    const Aabb box = editor_.selection_bounds();
    if (box.empty()) return;
    Camera camera;
    camera.yaw = 45, camera.pitch = -25;
    camera.frame(box, 1);
    editor_.jobs.submit("Save picture", [this, image = views_.picture(camera.view(256, 256), views_.options(0)), file = editor_.prefab_folder() / (name + ".png"), &back = editor_.jobs](Job&) {
        if (save_file(file, encode_png(image), {.backups = 0})) back.post_to_main([this] { browser_.assets_changed(); });
    });
}

void Workbench::draw_recovery() {
    if (!offered_recovery_ && !editor_.recovered.empty() && !setup_.is_open()) {
        offered_recovery_ = true;
        ImGui::OpenPopup("Recover your work?");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (!ImGui::BeginPopupModal("Recover your work?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Radiation did not close normally. It kept a copy of:");
    ImGui::Spacing();
    const std::vector<Editor::Recovered> items = editor_.recovered;
    for (std::size_t i = 0; i < items.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Button("Open")) {
            when_saved([this, item = items[i]] { editor_.open_recovered(item); });
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(items[i].original.empty() ? "a map that was never saved" : path_to_utf8(items[i].original).c_str());
        ImGui::PopID();
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Your own file stays as it is until you save.");
    if (ImGui::Button("Ask again next time")) ImGui::CloseCurrentPopup();
    ImGui::SameLine();
    if (ImGui::Button("Delete these copies")) {
        editor_.forget_recovered();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Workbench::draw_status_bar() {
    const float height = ImGui::GetFrameHeight();
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
    if (ImGui::BeginViewportSideBar("##status", ImGui::GetMainViewport(), ImGuiDir_Down, height, flags)) {
        if (ImGui::BeginMenuBar()) {
            const std::string activity = play_.busy() ? play_.step() + "  " + std::to_string(static_cast<int>(play_.progress() * 100)) + "%" : editor_.activity();
            if (!activity.empty()) ImGui::TextColored(colors::accent, "%s", activity.c_str());
            else if (!views_.hint().empty()) ImGui::TextDisabled("%s", views_.hint().c_str());
            else if (!editor_.notes().empty()) ImGui::TextColored(color_of(editor_.notes().back().severity), "%s", editor_.notes().back().text.c_str());
            std::string right = views_.place();
            if (views_.flying()) right = "Speed " + std::to_string(static_cast<int>(editor_.settings.fly_speed)) + "    " + right;
            if (!editor_.selection().empty()) right = std::to_string(editor_.selection().size()) + " selected    " + right;
            const float width = ImGui::CalcTextSize(right.c_str()).x + ImGui::GetFontSize();
            ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - width));
            ImGui::TextUnformatted(right.c_str());
            ImGui::EndMenuBar();
        }
    }
    ImGui::End();
}

void Workbench::draw_problems() {
    const auto line = [&](int number, Severity severity, const std::string& text, ObjectId object) {
        ImGui::PushID(number);
        ImGui::PushStyleColor(ImGuiCol_Text, color_of(severity));
        if (ImGui::Selectable(text.c_str()) && object != 0) editor_.on_show(object);
        ImGui::PopStyleColor();
        if (object != 0) tooltip(("Click to go to " + to_text(object, editor_.document()) + ".").c_str());
        ImGui::PopID();
    };
    int number = 0;
    const std::vector<Problem> problems = editor_.problems(); // a fix changes the list
    if (std::any_of(problems.begin(), problems.end(), [](const Problem& p) { return p.fix != Fix::none; }) && ImGui::Button("Fix all that is safe")) editor_.fix_all();
    if (editor_.problems().empty() && editor_.missing().empty()) ImGui::TextDisabled(editor_.assets ? "No problems found." : "No problems found. Missing textures and models show up here once a game folder is set.");
    for (const Problem& p : problems) {
        if (p.fix != Fix::none) {
            ImGui::PushID(number);
            if (ImGui::SmallButton("Fix")) editor_.fix(p);
            ImGui::PopID();
            tooltip(p.fix == Fix::add_spawn_area || p.fix == Fix::add_view ? "Adds one at this spawn point. Undo takes it away." : p.fix == Fix::make_visible ? "Puts a texture on it that can be seen. Undo takes it back." : p.fix == Fix::fit_area ? "Puts the area around the crates and around what they build. Undo takes it back." : p.fix == Fix::free_ground ? "Makes the ground normal again, and puts a new block on it for this. Undo takes it back." : p.fix == Fix::make_solid ? "Adds invisible shapes when the map is compiled, so that players and bullets stop at it. Undo takes it back." : p.fix == Fix::remove_object ? "Removes it. Undo brings it back." : p.fix == Fix::remove_target ? "Removes the target. Undo brings it back." : "Removes the sides that do nothing. Undo brings them back.");
            ImGui::SameLine();
        }
        line(number++, p.severity, p.text, p.object);
    }
    if (const CompileResult* r = play_.result(); r && !r->items.empty()) {
        ImGui::SeparatorText("From the last compile");
        for (const LogItem& i : r->items) line(number++, i.severity, text_of(i), i.object);
    }
    if (!editor_.missing().empty()) {
        ImGui::SeparatorText(("Missing files: " + std::to_string(editor_.missing().size())).c_str());
        for (const MissingAsset& m : editor_.missing()) {
            line(number++, Severity::warning, (m.model ? "Model " : m.has_shader ? "Pictures of shader " : "Texture ") + m.name + ", used " + (m.uses == 1 ? "once" : std::to_string(m.uses) + " times"), m.object);
        }
    }
}

void Workbench::start_play(Play::Mode mode, bool from_scratch) {
    if (!editor_.settings.active()) {
        setup_.open();
        return;
    }
    const Camera& camera = views_.camera();
    const auto go = [this, mode, from_scratch, eye = camera.position, yaw = camera.yaw] { play_.start(mode, eye, yaw, from_scratch); };
    // A map without a file can be played too. It is called "untitled" then.
    if (editor_.modified() && !editor_.path().empty() && !editor_.saving()) editor_.save({}, false, go);
    else go();
}

void Workbench::follow_leak(int step) {
    if (!play_.result() || play_.result()->leak_line.empty()) return;
    const std::vector<Vec3>& line = play_.result()->leak_line; // from the outside to the thing
    play_.show_leak = true;
    const std::size_t last = line.size() - 1;
    leak_place_ = step > 0 ? std::min(leak_place_ + 1, last) : leak_place_ - std::min<std::size_t>(leak_place_, 1);
    const Vec3 at = line[last - leak_place_];
    Camera& camera = views_.camera();
    if (leak_place_ < last) {
        const Vec3 way = line[last - leak_place_ - 1] - at;
        camera.yaw = std::atan2(way.y, way.x) * 57.29577951308232;
        camera.pitch = std::clamp(std::atan2(way.z, std::hypot(way.x, way.y)) * 57.29577951308232, -80.0, 80.0);
    }
    camera.position = at;
}

void Workbench::draw_play_options() {
    Settings& s = editor_.settings;
    const float unit = ImGui::GetFontSize();
    bool changed = false;
    const auto label = [&](const char* text, const char* help = "") {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text);
        if (help[0]) tooltip(help);
        ImGui::SameLine(unit * 8);
    };
    label("Quality", "How long the compiler may take for the light and the visibility.");
    ImGui::SetNextItemWidth(unit * 12);
    const CompilePreset now = play_.preset();
    if (ImGui::BeginCombo("##preset", now.name.c_str())) {
        for (const CompilePreset& p : play_.presets()) {
            if (ImGui::Selectable(p.name.c_str(), p.name == now.name)) s.preset = p.name, changed = true;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const auto mine = std::find_if(s.presets.begin(), s.presets.end(), [&](const CompilePreset& p) { return p.name == now.name; });
    if (ImGui::Button("Copy and change")) {
        CompilePreset copy = now;
        const auto all = play_.presets();
        for (int i = 1; std::any_of(all.begin(), all.end(), [&](const CompilePreset& p) { return p.name == copy.name; }); ++i) copy.name = "My settings " + std::to_string(i);
        s.preset = copy.name;
        s.presets.push_back(copy);
        changed = true;
    } else if (mine != s.presets.end()) {
        ImGui::SameLine();
        if (ImGui::Button("Delete")) {
            s.presets.erase(mine);
            s.preset = standard_presets()[0].name;
            changed = true;
        } else {
            for (const auto& [name, help, text] : {std::tuple("Shapes", "Options of the first stage. -meta belongs here.", &mine->bsp), std::tuple("Visibility", "Options of -vis. Empty leaves the stage out.", &mine->vis), std::tuple("Light", "Options of -light. Empty leaves the stage out.", &mine->light)}) {
                label(name, help);
                ImGui::SetNextItemWidth(unit * 26);
                ImGui::InputText((std::string("##") + name).c_str(), text);
                changed |= ImGui::IsItemDeactivatedAfterEdit();
            }
        }
    }
    label("Small blocks", "Crates, pillars, beams and the like hide nothing. As detail they do not divide the map into more parts.");
    changed |= ImGui::Checkbox("Count as detail##small", &s.small_detail);
    tooltip("Makes compiling and the game faster. Only blocks inside of the map, never one that closes it. Your map file stays as it is.");
    label("Start as", "ET: Legacy joins a team by itself. In the original game you choose there.");
    ImGui::BeginDisabled(editor_.game() != GameKind::etlegacy);
    ImGui::SetNextItemWidth(unit * 9);
    changed |= ImGui::Combo("##team", &s.play.team, "I choose there\0Axis\0Allies\0");
    ImGui::SameLine();
    ImGui::BeginDisabled(s.play.team == 0);
    ImGui::SetNextItemWidth(unit * 9);
    changed |= ImGui::Combo("##class", &s.play.player_class, "Soldier\0Medic\0Engineer\0Field ops\0Covert ops\0");
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    label("Bots", "Omni-bot plays along. It needs waypoints for the map. When there are none, Play makes temporary ones.");
    ImGui::SetNextItemWidth(unit * 9);
    ImGui::SliderInt("##bots", &s.play.bots, 0, 20);
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    label("Screen", "The game remembers a window or full screen from here on, also when you start it yourself.");
    int screen = static_cast<int>(s.play.screen);
    ImGui::SetNextItemWidth(unit * 9);
    if (ImGui::Combo("##screen", &screen, "As in my game\0Window\0Full screen\0")) s.play.screen = static_cast<LaunchOptions::Screen>(screen), changed = true;
    if (s.play.screen == LaunchOptions::Screen::window) {
        int size[2] = {s.play.width, s.play.height};
        ImGui::SameLine();
        ImGui::SetNextItemWidth(unit * 10);
        if (ImGui::InputInt2("##size", size)) s.play.width = std::clamp(size[0], 320, 16384), s.play.height = std::clamp(size[1], 240, 16384);
        changed |= ImGui::IsItemDeactivatedAfterEdit();
    }
    label("More options", "For the game, such as +set g_gravity 400.");
    ImGui::SetNextItemWidth(unit * 26);
    ImGui::InputText("##arguments", &s.play.arguments);
    changed |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::TreeNode("The exact commands")) {
        ImGui::PushTextWrapPos(0);
        for (const std::string& command : play_.commands()) ImGui::TextUnformatted(command.c_str());
        ImGui::PopTextWrapPos();
        ImGui::TreePop();
    }
    ImGui::TextDisabled("Finished maps go to %s", path_to_utf8(play_.output() / "etmain" / "maps").c_str());
    if (changed) editor_.save_settings_soon();
}

void Workbench::draw_compile() {
    const float unit = ImGui::GetFontSize();
    for (const auto& [id, name] : {std::pair("play.play", "Play"), std::pair("play.here", "Play here"), std::pair("play.compile", "Compile only")}) {
        actions_.button(id, name);
        ImGui::SameLine();
    }
    release_button();
    ImGui::SameLine();
    if (play_.busy()) {
        actions_.button("play.cancel", "Stop");
        ImGui::SameLine();
        ImGui::ProgressBar(play_.progress(), {std::max(ImGui::GetContentRegionAvail().x, unit), 0}, play_.step().c_str());
    } else {
        if (play_.game_running()) {
            actions_.button("play.stop_game", "Stop the game");
            ImGui::SameLine();
        }
        if (play_.result() && !play_.result()->leak_line.empty()) {
            actions_.button("play.leak_next", "Follow the red line");
            ImGui::SameLine();
            actions_.button("play.leak", "Leak line");
            ImGui::SameLine();
        }
        ImGui::TextColored(play_.verdict().empty() ? colors::quiet : play_.good() ? colors::good : colors::warning, "%s", play_.verdict().empty() ? (play_.compiler().empty() ? "There is no map compiler yet. Choose q3map2 in File, Game folders." : "Play compiles your map and starts the game in it.") : play_.verdict().c_str());
    }
    if (ImGui::CollapsingHeader("Options", play_.log().empty() ? ImGuiTreeNodeFlags_DefaultOpen : 0)) draw_play_options();
    if (const CompileResult* r = play_.result()) {
        int number = 0;
        for (const LogItem& item : r->items) {
            ImGui::PushID(number++);
            ImGui::PushStyleColor(ImGuiCol_Text, color_of(item.severity));
            const std::string text = text_of(item);
            if (ImGui::Selectable(text.c_str())) {
                if (item.object != 0) editor_.on_show(item.object);
                else if (item.point) views_.camera().position = *item.point - views_.camera().forward() * 128;
            }
            ImGui::PopStyleColor();
            if (item.object != 0) tooltip(("Click to go to " + to_text(item.object, editor_.document()) + ".").c_str());
            ImGui::PopID();
        }
    }
    if (play_.log().empty()) return;
    if (ImGui::BeginChild("##log", {0, 0}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
        const bool at_end = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - unit;
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(play_.log().size()));
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const std::string& text = play_.log()[static_cast<std::size_t>(i)];
                const bool bad = text.find("ERROR") != std::string::npos || text.find("leaked") != std::string::npos;
                ImGui::PushStyleColor(ImGuiCol_Text, bad ? colors::bad : text.starts_with("WARNING") ? colors::warning : text.starts_with("> ") ? colors::accent : colors::quiet);
                ImGui::TextUnformatted(text.c_str(), text.c_str() + text.size());
                ImGui::PopStyleColor();
            }
        }
        if (seen_log_ != play_.version && at_end) ImGui::SetScrollHereY(1);
        seen_log_ = play_.version;
    }
    ImGui::EndChild();
}

void Workbench::draw_messages() {
    ImGui::PushTextWrapPos(0);
    for (const Editor::Note& note : editor_.notes()) ImGui::TextColored(note.severity == Severity::info ? colors::text : color_of(note.severity), "%s", note.text.c_str());
    ImGui::PopTextWrapPos();
    if (seen_notes_ != editor_.notes_version) ImGui::SetScrollHereY(1);
}

void Workbench::draw_dialogs() {
    if (ask_unsaved_) {
        ask_unsaved_ = false;
        ImGui::OpenPopup("Save your changes?");
    }
    if (ask_conflict_) {
        ask_conflict_ = false;
        ImGui::OpenPopup("The file changed on disk");
    }
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal("Save your changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s has changes that are not saved.", editor_.title().c_str());
        ImGui::Spacing();
        const auto then = after_save_;
        if (ImGui::Button("Save")) {
            ImGui::CloseCurrentPopup();
            if (editor_.path().empty()) save_as(then);
            else editor_.save({}, false, then);
        }
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (ImGui::Button("Throw away")) {
            ImGui::CloseCurrentPopup();
            then();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal("The file changed on disk", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Another program changed %s since you opened it.", path_to_utf8(conflict_path_.filename()).c_str());
        ImGui::TextDisabled("If you replace it, the version on disk goes to the .spline-backup folder.");
        ImGui::Spacing();
        if (ImGui::Button("Save as another file...")) {
            ImGui::CloseCurrentPopup();
            save_as(conflict_then_);
        }
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (ImGui::Button("Replace it")) {
            ImGui::CloseCurrentPopup();
            editor_.save(conflict_path_, true, conflict_then_);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void Workbench::draw_preferences() {
    if (!show_preferences_) return;
    if (ImGui::Begin("Preferences", &show_preferences_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize)) {
        Settings& s = editor_.settings;
        bool done = false;
        const auto slider = [&](const char* name, double& value, float low, float high, const char* format, ImGuiSliderFlags flags = 0) {
            auto v = static_cast<float>(value);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
            if (ImGui::SliderFloat(name, &v, low, high, format, flags | ImGuiSliderFlags_AlwaysClamp)) value = v;
            done |= ImGui::IsItemDeactivatedAfterEdit();
        };
        slider("Mouse speed", s.mouse_speed, 0.1f, 5, "%.2f", ImGuiSliderFlags_Logarithmic);
        slider("Fly speed", s.fly_speed, 50, 10000, "%.0f units per second", ImGuiSliderFlags_Logarithmic);
        slider("Brightness", s.brightness, 0.5f, 3, "%.1f");
        tooltip("ET textures are dark, because the game multiplies them with bright light.");
        slider("Text size", s.text_size, 10, 36, "%.0f");
        if (done) {
            ImGui::GetStyle().FontSizeBase = static_cast<float>(s.text_size);
            editor_.save_settings_soon();
        }
        for (const auto& [name, value, help] : {std::tuple("High contrast", &s.high_contrast, "White on black, with a line around everything you can press."), std::tuple("Colours for colour-blind people", &s.safe_colors, "Good, warnings and errors become blue, yellow and pink."), std::tuple("Less movement", &s.calm, "Textures stand still, and the text cursor does not blink.")}) {
            if (ImGui::Checkbox(name, value)) look_changed_ = true, editor_.save_settings_soon();
            tooltip(help);
        }
        auto minutes = static_cast<float>(s.autosave_minutes);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
        if (ImGui::SliderFloat("Keep a copy", &minutes, 0, 15, minutes < 0.5f ? "never" : "%.0f minutes after a change", ImGuiSliderFlags_AlwaysClamp)) s.autosave_minutes = minutes < 0.5f ? 0 : std::round(minutes);
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.save_settings_soon();
        tooltip("For the case that the editor or the computer stops. Your own file changes only when you save.");
        if (ImGui::Checkbox("Textures move along with brushes", &s.texture_lock)) editor_.save_settings_soon();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
        if (ImGui::BeginCombo("Keyboard", s.key_preset.c_str())) {
            for (const char* name : {"Radiation", "NetRadiant"}) {
                if (ImGui::Selectable(name, s.key_preset == name)) {
                    s.key_preset = name;
                    s.shortcuts.clear();
                    actions_.use_preset(s.key_preset == "NetRadiant" ? netradiant_keys() : std::map<std::string, std::string>());
                    actions_.set_changed_keys({});
                    editor_.save_settings_soon();
                }
            }
            ImGui::EndCombo();
        }
        tooltip("Choosing one forgets the shortcuts that you changed yourself.");
        if (ImGui::Checkbox("AI assistants may connect to this window", &s.allow_tools)) editor_.save_settings_soon();
        tooltip("For programs that use spline-mcp --attach. They can look at the open map and change it, and you can undo everything they do. Only programs that you run yourself can connect.");
        ImGui::BeginDisabled(!s.allow_tools);
        if (ImGui::Checkbox("and may start the game", &s.tools_launch)) editor_.save_settings_soon();
        ImGui::EndDisabled();
        if (!tools_note.empty()) ImGui::TextColored(tools_good ? colors::good : colors::warning, "%s", tools_note.c_str());
        actions_.button("edit.shortcuts", "Keyboard shortcuts...");
    }
    ImGui::End();
}

void Workbench::draw_about() {
    if (!show_about_) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::Begin("About Radiation", &show_about_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize)) {
        const BuildInfo& build = build_info();
        ImGui::Text("Radiation %s, %s build, commit %s", build.version, build.type, build.commit);
        ImGui::Text("Graphics: %s", gpu_.renderer.c_str());
        ImGui::Text("Driver: OpenGL %s", gpu_.version.c_str());
        ImGui::TextDisabled("Free software under the GPL, version 3 or later. THIRD_PARTY.md lists the work of others.");
        if (ImGui::Button("Copy")) ImGui::SetClipboardText((std::string("Radiation ") + build.version + " " + build.commit + ", " + gpu_.renderer + ", " + gpu_.version).c_str());
        tooltip("Copies this text for a bug report.");
    }
    ImGui::End();
}

void Workbench::draw_format() {
    if (!show_format_) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::Begin("Map format", &show_format_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize)) {
        const auto name_of = [](FaceFormat f) { return f == FaceFormat::quake ? "Classic Quake 3" : f == FaceFormat::valve220 ? "Valve 220" : "Brush primitives"; };
        const FaceFormat now = editor_.document().content().brush_format;
        ImGui::TextUnformatted("Both are .map files that NetRadiant-custom and q3map2 read.");
        ImGui::SeparatorText("This map");
        ImGui::Text("Format: %s", name_of(now));
        ImGui::BeginDisabled(now != FaceFormat::quake || editor_.loading());
        if (ImGui::Button("Convert to Valve 220")) {
            if (editor_.edit("Convert to Valve 220", [](MapEdit& e) { return e.set_brush_format(FaceFormat::valve220); })) editor_.report(Severity::info, "The map is in the format Valve 220 now. Undo brings the old one back. The file changes when you save.");
        }
        ImGui::EndDisabled();
        if (now == FaceFormat::quake) tooltip("Every texture stays where it is. Undo takes it back.");
        if (now == FaceFormat::brush_primitives) ImGui::TextDisabled("Maps with brush primitives stay as they are.");
        ImGui::SeparatorText("New maps");
        for (const auto& [value, format, help] : {std::tuple("classic", FaceFormat::quake, "Shift, turn and scale. Every Radiant reads it."), std::tuple("valve220", FaceFormat::valve220, "Two directions for each side, so textures also stay exact on slopes after turning. NetRadiant-custom reads it, older programs may not.")}) {
            if (ImGui::RadioButton(name_of(format), editor_.new_format() == format)) {
                editor_.settings.map_format = value;
                editor_.save_settings_soon();
                // The empty map that is open is a new one too.
                if (editor_.path().empty() && now != format && count_objects(editor_.document().content()).brushes == 0) editor_.edit("Map format", [f = format](MapEdit& e) { return e.set_brush_format(f); });
            }
            tooltip(help);
        }
    }
    ImGui::End();
}

void Workbench::draw_error_toast() {
    if (seen_notes_ != editor_.notes_version) {
        const std::size_t fresh = std::min<std::size_t>(editor_.notes().size(), editor_.notes_version - seen_notes_);
        for (std::size_t i = editor_.notes().size() - fresh; i < editor_.notes().size(); ++i) {
            if (editor_.notes()[i].severity == Severity::error) toast_ = editor_.notes()[i].text;
        }
        seen_notes_ = editor_.notes_version;
    }
    if (toast_.empty()) return;
    const ImGuiViewport* screen = ImGui::GetMainViewport();
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowPos({screen->WorkPos.x + screen->WorkSize.x - unit, screen->WorkPos.y + unit}, ImGuiCond_Always, {1, 0});
    ImGui::SetNextWindowSizeConstraints({unit * 16, 0}, {unit * 34, FLT_MAX});
    if (ImGui::Begin("##error", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImGui::PushTextWrapPos(unit * 32);
        ImGui::TextColored(colors::bad, "%s", toast_.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Close")) toast_.clear();
    }
    ImGui::End();
}

void Workbench::default_layout(ImGuiID dock) {
    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, ImGui::GetMainViewport()->WorkSize);
    ImGuiID center = dock;
    const float wide = ImGui::GetFontSize() * 11.4f / std::max(ImGui::GetMainViewport()->WorkSize.x, 1.0f);
    const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, std::clamp(wide, 0.05f, 0.3f), nullptr, &center);
    ImGui::DockBuilderDockWindow("Tools", left);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.30f, nullptr, &center);
    ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.24f, nullptr, &center);
    const ImGuiID below = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.36f, nullptr, &right);
    for (const char* name : {"Outliner", "History"}) ImGui::DockBuilderDockWindow(name, below);
    ImGui::DockBuilderDockWindow("Map", center);
    ImGui::DockBuilderDockWindow("Script###Script", center);
    ImGui::DockBuilderDockWindow("World###World", center);
    ImGui::DockBuilderDockWindow("Bots###Bots", right);
    ImGui::DockBuilderDockWindow("Inspector", right);
    for (const char* name : {"Assets", "Problems###Problems", "Compile", "Messages"}) ImGui::DockBuilderDockWindow(name, bottom);
    ImGui::DockBuilderFinish(dock);
    show_inspector_ = show_assets_ = show_problems_ = show_messages_ = show_compile_ = show_tools_ = show_outliner_ = show_history_ = show_script_ = show_bots_ = true;
    focus_map_ = true;
}

void Workbench::show_world() {
    if (!std::exchange(show_world_, true)) world_.opened();
    focus_world_ = true;
}

void Workbench::draw(double seconds, float seconds_passed) {
    browser_.next_frame();
    draw_menus();
    draw_status_bar();
    const ImGuiID dock = ImGui::GetID("dock");
    if (reset_layout_ || !ImGui::DockBuilderGetNode(dock)) {
        reset_layout_ = false;
        default_layout(dock);
    }
    ImGui::DockSpaceOverViewport(dock);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (focus_map_) {
        focus_map_ = false;
        ImGui::SetNextWindowFocus();
    }
    const bool map_shown = ImGui::Begin("Map", nullptr, ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    map_focused_ = map_shown && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    // A thing from Assets is placed by choosing it there and clicking here.
    if (Tools& tools = views_.tools(); tools.tool() == Tool::entity && !browser_.chosen().empty()) {
        if (tools.entity() == "misc_model" && browser_.chosen_kind() == AssetKind::model) tools.set_entity_value(browser_.chosen());
        if (tools.entity() == "target_speaker" && browser_.chosen_kind() == AssetKind::sound) tools.set_entity_value(browser_.chosen());
    }
    if (map_shown) {
        draw_toolbar();
        const ImVec2 low = ImGui::GetCursorScreenPos(), space = ImGui::GetContentRegionAvail();
        views_.draw(seconds, seconds_passed);
        draw_context_menu();
        draw_start(low, {low.x + space.x, low.y + space.y});
        if (framed_document_ != editor_.document_version) {
            framed_document_ = editor_.document_version;
            views_.frame_all();
        }
    }
    const ImVec2 map_corner = ImGui::GetWindowPos();
    ImGui::End();
    if (map_shown && views_.tools().tool() == Tool::terrain) {
        TerrainTool& ground = views_.tools().terrain;
        if (browser_.chosen_kind() == AssetKind::model && !browser_.chosen().empty()) ground.use_model(browser_.chosen());
        const float unit = ImGui::GetFontSize();
        ImGui::SetNextWindowPos({map_corner.x + unit * 0.7f, map_corner.y + unit * 6}, ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Ground", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing)) ground.draw_window(views_.tools().draw_texture);
        ImGui::End();
    }
    const std::size_t problems = editor_.problems().size() + editor_.missing().size() + (play_.result() ? play_.result()->items.size() : 0);
    const std::string problems_title = "Problems" + (problems ? " (" + std::to_string(problems) + ")" : std::string()) + "###Problems";
    const auto panel = [&](const char* name, bool& shown, auto draw_it) {
        if (!shown) return;
        if (ImGui::Begin(name, &shown)) draw_it();
        ImGui::End();
    };
    script_.update();
    if (show_script_) {
        // Beside the map when the layout is older than this window.
        if (!ImGui::FindWindowSettingsByID(ImHashStr("###Script"))) {
            if (const ImGuiWindow* map = ImGui::FindWindowByName("Map"); map && map->DockId) ImGui::SetNextWindowDockID(map->DockId, ImGuiCond_FirstUseEver);
        }
        // Two windows cannot come forward in one frame.
        if (focus_script_ && !focus_learn_) ImGui::SetNextWindowFocus(), focus_script_ = false;
        std::size_t wrong = 0;
        for (const GraphProblem& p : editor_.script.checked().problems) wrong += p.severity == Severity::error;
        if (ImGui::Begin(("Script" + (wrong ? " (" + std::to_string(wrong) + ")" : std::string()) + "###Script").c_str(), &show_script_)) script_.draw();
        else script_.hidden();
        ImGui::End();
    } else script_.hidden();
    if (show_world_) {
        // Beside the map, like the Script window.
        if (!ImGui::FindWindowSettingsByID(ImHashStr("###World"))) {
            if (const ImGuiWindow* map = ImGui::FindWindowByName("Map"); map && map->DockId) ImGui::SetNextWindowDockID(map->DockId, ImGuiCond_FirstUseEver);
        }
        if (focus_world_) ImGui::SetNextWindowFocus();
        focus_world_ = false;
        if (ImGui::Begin("World###World", &show_world_, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) world_.draw();
        ImGui::End();
    }
    learn_.update();
    if (show_learn_) {
        // Beside the Script window, where both can be seen.
        if (!ImGui::FindWindowSettingsByID(ImHashStr("###Learn"))) {
            if (const ImGuiWindow* beside = ImGui::FindWindowByName("Inspector"); beside && beside->DockId) ImGui::SetNextWindowDockID(beside->DockId, ImGuiCond_FirstUseEver);
            else ImGui::SetNextWindowSize({ImGui::GetFontSize() * 26, ImGui::GetFontSize() * 36}, ImGuiCond_FirstUseEver);
        }
        if (focus_learn_) ImGui::SetNextWindowFocus();
        focus_learn_ = false;
        if (ImGui::Begin("Learn###Learn", &show_learn_)) learn_.draw();
        ImGui::End();
        // Without the window nobody could follow the frames.
        if (!show_learn_ && learn_.lesson()) script_.set_hint(std::nullopt);
    }
    panel("Tools", show_tools_, [&] { draw_tools(); });
    if (show_bots_) {
        if (!ImGui::FindWindowSettingsByID(ImHashStr("###Bots"))) {
            if (const ImGuiWindow* beside = ImGui::FindWindowByName("Inspector"); beside && beside->DockId) ImGui::SetNextWindowDockID(beside->DockId, ImGuiCond_FirstUseEver);
        }
        if (focus_bots_) ImGui::SetNextWindowFocus();
        focus_bots_ = false;
        if (ImGui::Begin("Bots###Bots", &show_bots_)) bots_.draw();
        else bots_.hidden();
        ImGui::End();
    } else bots_.hidden();
    panel("Inspector", show_inspector_, [&] { inspector_.draw(); });
    panel("Outliner", show_outliner_, [&] { outliner_.draw(); });
    panel("History", show_history_, [&] { outliner_.draw_history(); });
    panel(problems_title.c_str(), show_problems_, [&] { draw_problems(); });
    if (play_.busy() != was_playing_) {
        was_playing_ = play_.busy();
        if (was_playing_) show_compile_ = true, ImGui::SetWindowFocus("Compile");
        leak_place_ = 0;
    }
    // A run makes a new one. Before that, the one of an earlier day will do.
    // Only asked after a change, because the answer looks at the disk.
    if (!play_.busy() && (editor_.path() != compiled_for_ || play_.runs != compiled_runs_)) {
        compiled_for_ = editor_.path(), compiled_runs_ = play_.runs;
        views_.compiled.load(play_.compiled_file());
    }
    panel("Compile", show_compile_, [&] { draw_compile(); });
    panel("Messages", show_messages_, [&] { draw_messages(); });
    panel("Assets", show_assets_, [&] { browser_.draw(); });

    draw_objective();
    draw_repeat();
    draw_prefab_question();
    if (!prefab_picture_.empty()) picture_of_prefab(std::exchange(prefab_picture_, {}));
    release_.update();
    release_.draw();
    sky_.draw();
    maker_.draw();
    setup_.draw();
    guide_.draw();
    if (std::exchange(look_changed_, false)) {
        const Settings& s = editor_.settings;
        apply_theme(static_cast<float>(s.text_size), std::max(ImGui::GetStyle().FontScaleDpi, 1.0f), {s.high_contrast, s.safe_colors, s.calm});
    }
    draw_preferences();
    draw_about();
    draw_format();
    if (show_shortcuts_) {
        bool changed = false;
        actions_.draw_shortcut_editor(&show_shortcuts_, changed);
        if (changed) {
            editor_.settings.shortcuts = actions_.changed_keys();
            editor_.save_settings_soon();
        }
    }
    draw_error_toast();
    draw_dialogs();
    draw_recovery();
    if (views_.tools().dragging()) {
        // Keys type numbers now. Only this one does something else.
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) views_.tools().cancel();
    } else if (!views_.flying()) {
        actions_.run_shortcuts(map_focused_);
    }
    actions_.draw_palette();
}

} // namespace spline
