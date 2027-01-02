// The real window, but hidden. Skipped where OpenGL 4.5 is missing.
#include "app/window_place.h"
#include "build/bot_install.h"
#include "build/package.h"
#include "vfs/pk3.h"
#include "app/app.h"
#include "core/crash.h"
#include "core/local_socket.h"
#include "core/platform.h"
#include "mcp/transport.h"
#include "map/solid.h"
#include "map/terrain.h"
#include "script/vehicle.h"
#include "core/file_io.h"
#include "place_data.h"
#include "temp_dir.h"
#include "own_assets.h"
#include "window.h"
#include "ui/theme.h"
#include "vfs/plants.h"
#include "vfs/thumbnail.h"

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <imgui.h>
#include <imgui_internal.h>

using namespace spline;

int main(int argc, char** argv) {
    report_crashes_to_stderr();
    SDL_SetMainReady();
    return Catch::Session().run(argc, argv);
}

TEST_CASE("The 3D view shows textures, transparency and tool surfaces", "[window]") {
    Window w;
    CHECK(w.pixel().red());
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.keep((std::string(folder) + "/window_test.png").c_str());
    Editor& editor = w.app->editor();
    const auto paint = [&](const char* texture) {
        const ObjectId front = editor.document().content().entities[0].primitives[0]->id;
        REQUIRE(editor.edit("Paint", [&](MapEdit& e) { return e.set_shader(std::vector<ObjectId>{front}, texture); }));
        w.app->settle(10);
    };
    paint("test/hole");
    CHECK(w.pixel().green()); // through the hole
    editor.undo();
    paint("test/water");
    CHECK(w.pixel().b > 25); // thin, but it is there
    CHECK_FALSE(w.pixel().green());
    editor.undo();
    paint("test/hole");
    paint("test/tool");
    CHECK_FALSE(w.pixel().green());
    editor.settings.tool_surfaces = false;
    CHECK(w.pixel().green());
    editor.undo();
    editor.undo();
    CHECK(w.pixel().red());
    editor.settings.view_mode = "lit"; // no light in this map
    CHECK_FALSE(w.pixel().red());
    editor.settings.view_mode = "wireframe";
    CHECK_FALSE(w.pixel(9, 7).red());
    CHECK(gl::GetError() == 0u);
}

TEST_CASE("Clicks select, a second click goes deeper, and keys run commands", "[window]") {
    Window w;
    Editor& editor = w.app->editor();
    const auto& primitives = editor.document().content().entities[0].primitives;
    const ObjectId front = primitives[0]->id, back = primitives[1]->id;
    w.click(w.middle());
    REQUIRE(editor.selection().size() == 1);
    CHECK(editor.selection()[0] == front);
    w.click(w.middle());
    CHECK(editor.selection()[0] == back);
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    CHECK(editor.selection().empty());
    CHECK(editor.settings.edges == false);
    w.key(SDLK_3, SDL_SCANCODE_3);
    CHECK(editor.settings.view_mode == "wireframe");
    REQUIRE(editor.edit("Move", [&](MapEdit& e) { return e.translate(std::vector<ObjectId>{front}, {500, 0, 0}); }));
    w.key(SDLK_Z, SDL_SCANCODE_Z, SDL_KMOD_LCTRL);
    CHECK_FALSE(editor.modified());
}

TEST_CASE("Every view mode and window draws without OpenGL errors", "[window]") {
    Window w;
    Editor& editor = w.app->editor();
    editor.settings.four_views = editor.settings.edges = editor.settings.grid = true;
    editor.select({editor.document().content().entities[0].primitives[0]->id});
    for (const char* mode : {"textured", "lit", "wireframe", "flat", "overdraw"}) {
        editor.settings.view_mode = mode;
        w.pixel();
        CHECK(gl::GetError() == 0u);
    }
    w.app->workbench().setup().open();
    for (const char* id : {"edit.preferences", "edit.shortcuts", "help.about", "edit.palette", "window.reset"}) {
        w.app->workbench().actions().run(id);
        w.pixel();
        CHECK(gl::GetError() == 0u);
    }
    // Another map takes the place of this one.
    editor.new_map();
    w.app->settle(5);
    CHECK_FALSE(w.pixel().red());
    CHECK(gl::GetError() == 0u);
}

namespace {

bool solid(const MapContent& map, Vec3 p) {
    for (const Entity& e : map.entities) {
        for (const PrimitivePtr& part : e.primitives) {
            bool in = part->brush() != nullptr;
            for (std::size_t i = 0; in && i < part->brush()->faces.size(); ++i) in = part->brush()->faces[i].plane().distance_to(p) < 0;
            if (in) return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("A room with a door is drawn with the mouse", "[window][build]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    w.look({-300, -300, 500}, 45, -45);
    w.run("tool.room");
    CHECK(w.tools().tool() == Tool::room);
    w.drag(w.at({0, 0, 0}), w.at({256, 192, 0}));
    const MapContent& map = editor.document().content();
    REQUIRE(map.entities.size() == 2);
    CHECK(map.entities[1].classname() == "func_group");
    CHECK(map.entities[1].primitives.size() == 6);
    CHECK(editor.document().history().size() == 1);
    CHECK(editor.selected(map.entities[1].id));
    CHECK(w.tools().tool() == Tool::select); // the tool is done after one use
    const double wall = editor.settings.wall, top = editor.settings.room_height;
    CHECK(solid(map, {-wall / 2, 96, 64}));
    CHECK(solid(map, {256 + wall / 2, 96, 64}));
    CHECK(solid(map, {128, 96, -wall / 2}));
    CHECK(solid(map, {128, 96, top + wall / 2}));
    CHECK_FALSE(solid(map, {128, 96, 64}));
    CHECK_FALSE(solid(map, {2, 2, 2}));
    CHECK_FALSE(solid(map, {254, 190, top - 2}));

    // One looks into the room from outside, and one click on a wall makes a door.
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    w.run("tool.opening");
    w.look({128, -200, 100}, 90, 0);
    w.click(w.at({128, 192, 60}));
    CHECK_FALSE(solid(map, {128, 192 + wall / 2, 30}));
    CHECK_FALSE(solid(map, {128, 192 + wall / 2, 2})); // it stands on the floor
    CHECK(solid(map, {128, 192 + wall / 2, 120}));
    CHECK(solid(map, {200, 192 + wall / 2, 30}));
    CHECK(editor.document().history().size() == 2);

    // Undo takes back one step each.
    w.key(SDLK_Z, SDL_SCANCODE_Z, SDL_KMOD_LCTRL);
    CHECK(solid(map, {128, 192 + wall / 2, 30}));
    w.key(SDLK_Z, SDL_SCANCODE_Z, SDL_KMOD_LCTRL);
    CHECK(map.entities.size() == 1);
    CHECK(gl::GetError() == 0u);
}

TEST_CASE("Blocks are drawn, moved, resized, copied and deleted with the mouse", "[window][build]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.block_height = 64;
    const MapContent& map = editor.document().content();
    w.look({64, -150, 230}, 90, -45);
    w.run("tool.block");
    w.drag(w.at({0, 0, 0}), w.at({128, 64, 0}));
    REQUIRE(map.entities[0].primitives.size() == 1);
    const ObjectId block = map.entities[0].primitives[0]->id;
    const auto bounds = [&] { return bounds_of(editor.document(), std::vector<ObjectId>{block}); };
    CHECK(bounds().min == Vec3{0, 0, 0});
    CHECK(bounds().max == Vec3{128, 64, 64});

    SECTION("a drag moves it on the ground") {
        if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.mouse(w.at({30, 12, 64})), w.keep((std::string(folder) + "/block.png").c_str());
        w.drag(w.at({30, 12, 64}), w.at({62, 44, 64}));
        CAPTURE(bounds().min.x, bounds().min.y, bounds().min.z);
        CHECK(bounds().min == Vec3{32, 32, 0});
        CHECK(editor.document().history().size() == 2);
    }
    SECTION("the dot on a side resizes it, and typed numbers win") {
        w.drag(w.at({128, 32, 32}), w.at({160, 32, 32}));
        CHECK(bounds().max.x == 160);
        CHECK(bounds().min.x == 0);
        w.start_drag(w.at({160, 32, 32}), w.at({190, 32, 32}));
        for (const auto& [code, scan] : {std::pair(SDLK_2, SDL_SCANCODE_2), std::pair(SDLK_0, SDL_SCANCODE_0), std::pair(SDLK_0, SDL_SCANCODE_0)}) w.key(code, scan);
        w.mouse(w.at({190, 32, 32}), SDL_BUTTON_LEFT, false);
        CHECK(bounds().max.x == 200);
        CHECK(editor.settings.view_mode == "textured"); // the digits did not change the view
    }
    SECTION("Shift and a drag make a copy") {
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.windowID = w.app->window_id();
        e.key.key = SDLK_LSHIFT;
        e.key.scancode = SDL_SCANCODE_LSHIFT;
        e.key.mod = SDL_KMOD_LSHIFT;
        e.key.down = true;
        SDL_PushEvent(&e);
        w.drag(w.at({30, 12, 64}), w.at({30, 140, 64}));
        CHECK(map.entities[0].primitives.size() == 2);
        CHECK(bounds().min == Vec3{0, 0, 0});
        CHECK_FALSE(editor.selected(block)); // the copy is
    }
    SECTION("Escape gives a drag up") {
        w.start_drag(w.at({30, 12, 64}), w.at({62, 44, 64}));
        CHECK(bounds().min.x == 32);
        w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
        CHECK(bounds().min.x == 0);
        w.mouse(w.at({62, 44, 64}), SDL_BUTTON_LEFT, false);
        CHECK(bounds().min.x == 0);
        CHECK(editor.document().history().size() == 1);
    }
    SECTION("arrow keys move it, Delete removes it") {
        w.key(SDLK_RIGHT, SDL_SCANCODE_RIGHT);
        CHECK(bounds().min.x == editor.settings.grid_size);
        w.key(SDLK_PAGEUP, SDL_SCANCODE_PAGEUP);
        CHECK(bounds().min.z == editor.settings.grid_size);
        w.key(SDLK_DELETE, SDL_SCANCODE_DELETE);
        CHECK(map.entities[0].primitives.empty());
    }
    SECTION("a line cuts it in two") {
        w.run("tool.cut");
        w.drag(w.at({64, 0, 64}), w.at({64, 64, 64}));
        CHECK(w.tools().waiting());
        w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
        CHECK(map.entities[0].primitives.size() == 2);
        CHECK(bounds().size().x == 64);
    }
    SECTION("a corner can be pulled") {
        w.run("tool.points");
        w.drag(w.at({128, 0, 64}), w.at({128, -32, 64}));
        CHECK(bounds().min.y == Catch::Approx(-32));
        CHECK(bounds().max.y == 64);
    }
    SECTION("a ring turns it") {
        w.run("tool.rotate");
        const Vec3 middle = bounds().center();
        // Far out on the X axis lies the ring around Z.
        const View view = w.app->workbench().views().camera().view(static_cast<int>(w.app->workbench().views().size().x), static_cast<int>(w.app->workbench().views().size().y));
        const double radius = dot(middle - view.eye, view.forward) * 2 * view.scale / view.height * ImGui::GetFontSize() * 7;
        w.drag(w.at(middle + Vec3{radius, 0, 0}), w.at(middle + Vec3{0, radius, 0}));
        CHECK(bounds().size().x == Catch::Approx(64));
        CHECK(bounds().size().y == Catch::Approx(128));
    }
    SECTION("a click paints one side") {
        editor.use_texture("test/red");
        w.run("tool.paint");
        w.click(w.at({30, 30, 64}));
        int red = 0;
        for (const Face& f : map.entities[0].primitives[0]->brush()->faces) red += map.shaders.name(f.shader) == "test/red";
        CHECK(red == 1);
        REQUIRE(editor.faces().size() == 1);
    }
    CHECK(gl::GetError() == 0u);
}

TEST_CASE("Entities and paths are placed by clicking", "[window][build]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    const MapContent& map = editor.document().content();
    w.look({0, -400, 400}, 90, -45);
    w.run("place.allies");
    w.click(w.at({0, 0, 0}));
    REQUIRE(map.entities.size() == 4); // with the spawn area and the view that the game needs
    CHECK(map.entities[1].classname() == "team_CTF_bluespawn");
    CHECK(map.entities[2].classname() == "team_WOLF_objective");
    CHECK(has_view(map));
    REQUIRE(map.entities[1].find("spawnflags"));
    CHECK(*map.entities[1].find("spawnflags") == "2");
    CHECK(*map.entities[1].find("angle") == "90");
    CHECK(editor.selection_bounds().min.z == Catch::Approx(0)); // it stands on the ground
    w.run("tool.path");
    for (const Vec3 p : {Vec3{-100, 100, 0}, Vec3{0, 200, 0}, Vec3{100, 100, 0}}) w.click(w.at(p));
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    CHECK(w.tools().tool() == Tool::select);
    int curves = 0;
    for (const EntityLink& link : find_links(map)) curves += link.kind == EntityLink::Kind::path && link.controls.size() == 1;
    CHECK(curves == 2);
    CHECK(gl::GetError() == 0u);
}

TEST_CASE("Every button on the left can be reached with the mouse", "[window][build]") {
    Window w;
    w.empty_map();
    std::set<Tool> found;
    std::set<std::string> placed;
    ImGuiWindow* panel = ImGui::FindWindowByName("Tools");
    REQUIRE(panel);
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.keep((std::string(folder) + "/tools.png").c_str());
    const auto click_all = [&] {
        for (float y = panel->InnerRect.Min.y + 10; y < panel->InnerRect.Max.y - 40; y += 24) {
            for (float x = panel->InnerRect.Min.x + 25; x < panel->InnerRect.Max.x - 10; x += 50) {
                w.click({x, y});
                found.insert(w.tools().tool());
                if (w.tools().tool() == Tool::entity) placed.insert(w.tools().entity());
            }
        }
    };
    click_all();
    // What is below comes up with the wheel of the mouse.
    w.mouse({panel->InnerRect.Min.x + 25, panel->InnerRect.Min.y + 100});
    for (int i = 0; i < 4; ++i) {
        ImGui::GetIO().AddMouseWheelEvent(0, -1);
        for (int k = 0; k < 3; ++k) w.app->draw_frame(1, 0.016f);
    }
    CHECK(panel->Scroll.y > 0);
    click_all();
    CHECK(found.size() == all_tools().size());
    CHECK(placed.contains("team_CTF_redspawn"));
    CHECK(placed.contains("light"));
}

TEST_CASE("The right mouse button opens a menu, and every panel shows every kind of object", "[window][build]") {
    Window w;
    Editor& editor = w.app->editor();
    w.mouse(w.middle());
    w.mouse(w.middle(), SDL_BUTTON_RIGHT, true);
    w.mouse(w.middle(), SDL_BUTTON_RIGHT, false);
    CHECK(editor.selection().size() == 1);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel));
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    w.empty_map();
    editor.ready_room();
    const MapContent& map = editor.document().content();
    REQUIRE(editor.edit("Curve", [&](MapEdit& e) -> Status {
        const auto made = add_curve(editor.document(), e, CurveKind::pipe, {{0, 0, 0}, {64, 64, 64}}, Heading::north, "test/red", true);
        return made ? Status() : Status(made.error());
    }));
    std::vector<ObjectId> all;
    for (std::size_t i = 1; i < map.entities.size(); ++i) all.push_back(map.entities[i].id);
    for (const PrimitivePtr& p : map.entities[0].primitives) all.push_back(p->id);
    for (const ObjectId id : all) {
        editor.select({id});
        w.app->settle(0.05);
    }
    editor.select(all);
    w.app->settle(0.05);
    editor.select_face({map.entities[1].primitives[0]->id, 0}, false);
    w.app->settle(0.05);
    CHECK(editor.chosen_faces().size() == 1);
    CHECK(gl::GetError() == 0u);
}

// Builds a small level by hand with the real game files and keeps pictures:
// SPLINE_GAME=<folder> SPLINE_KEEP_PICTURES=<folder> window_tests "[tour]"
TEST_CASE("A tour of the building tools", "[.][tour]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.brightness = 1.4;
    editor.settings.grid = true;
    int number = 0;
    const auto keep = [&](const char* name) {
        w.app->settle(20);
        w.keep((std::string(folder) + "/tour" + std::to_string(++number) + "_" + name + ".png").c_str());
    };
    const auto key = [&](SDL_Keycode code, SDL_Scancode scan) { w.key(code, scan); };
    w.look({-420, -420, 520}, 45, -42);
    w.run("tool.room");
    w.start_drag(w.at({0, 0, 0}), w.at({384, 256, 0}));
    keep("room_drag");
    w.mouse(w.at({384, 256, 0}), SDL_BUTTON_LEFT, false);
    keep("room");
    w.run("tool.room");
    w.drag(w.at({408, 0, 0}), w.at({640, 256, 0}));
    key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    keep("two_rooms");
    w.run("tool.opening");
    w.look({100, 128, 100}, 0, -8);
    w.mouse(w.at({384, 128, 50}));
    keep("door_preview");
    w.click(w.at({384, 128, 50}));
    keep("door");
    w.look({200, 20, 150}, 110, -30);
    w.run("tool.stairs");
    w.drag(w.at({100, 160, 0}), w.at({250, 240, 0}));
    keep("stairs");
    w.look({-300, -300, 520}, 45, -42);
    w.run("place.allies");
    w.click(w.at({60, 60, 0}));
    w.run("place.light");
    w.click(w.at({200, 100, 0}));
    w.key(SDLK_PAGEUP, SDL_SCANCODE_PAGEUP);
    keep("entities");
    editor.settings.view_mode = "lit";
    editor.select({});
    keep("lit");
    editor.settings.view_mode = "textured";
    editor.settings.four_views = true;
    editor.select({editor.document().content().entities[1].id});
    keep("four");
    editor.settings.four_views = false;
    editor.settings.look_inside = false;
    keep("outside");
}

TEST_CASE("Flat views that open later show the map", "[window]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.four_views = false;
    w.app->settle(5);
    w.app->workbench().views().frame_all();
    editor.settings.four_views = true;
    w.app->settle(5);
    for (std::size_t i = 1; i < 4; ++i) {
        CHECK(w.app->workbench().views().flat(i).units_per_pixel < 8);
        CHECK(w.app->workbench().views().flat(i).units_per_pixel > 0.5);
    }
}

TEST_CASE("The arrows move things along each axis, also up and down", "[window][build]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.grid_size = 8;
    const double unit = ImGui::GetFontSize();
    const auto screen_unit = [&](Vec3 at) {
        const Viewports& views = w.app->workbench().views();
        const View view = const_cast<Viewports&>(views).camera().view(static_cast<int>(views.size().x), static_cast<int>(views.size().y));
        return dot(at - view.eye, view.forward) * 2 * view.scale / view.height * unit;
    };
    int tried[3] = {};
    struct Look { Vec3 from; double yaw, pitch; };
    for (const char* what : {"block", "room", "light"}) {
        for (const Look& look : {Look{{-420, -420, 380}, 45, -30}, Look{{64, -500, 400}, 90, -35}, Look{{64, -300, 700}, 90, -65}, Look{{64, -500, 40}, 90, 5}, Look{{-200, 60, 60}, 0, 0}}) {
            for (int axis = 0; axis < 3; ++axis) {
                for (const double by : {48.0, -48.0}) {
                    editor.new_map();
                    w.app->settle(5);
                    REQUIRE(editor.edit("Add", [&](MapEdit& e) -> Status {
                        if (std::string(what) == "light") {
                            const auto light = add_point_entity(e, *editor.catalogue, "light", {64, 64, 64}, 0);
                            return light ? Status() : Status(light.error());
                        }
                        const auto made = add_shape(editor.document(), e, {.kind = std::string(what) == "room" ? ShapeKind::room : ShapeKind::block, .box = {{0, 0, 0}, {128, 128, 128}}}, {"test/red", "", ""});
                        return made ? Status() : Status(made.error());
                    }));
                    editor.select_all();
                    w.look(look.from, look.yaw, look.pitch);
                    const Aabb before = editor.selection_bounds();
                    Vec3 grab = before.center();
                    // The place on the axis that is drawn at the tip, or a little past it on the head.
                    const auto arrows = w.tools().shown_arrows();
                    const auto arrow = std::find_if(arrows.begin(), arrows.end(), [&](const auto& x) { return x.axis == axis; });
                    if (arrow == arrows.end()) continue; // the axis points at the camera
                    const Viewports& views = w.app->workbench().views();
                    const ImVec2 tip{views.middle().x - views.size().x / 2 + arrow->to.x, views.middle().y - views.size().y / 2 + arrow->to.y};
                    const double size = screen_unit(grab);
                    double best = 1e9, end = 0;
                    for (double t = 0; t < size * 20; t += size / 50) {
                        Vec3 p = grab;
                        p[axis] += t;
                        const ImVec2 q = w.at(p);
                        if (const double d = std::hypot(q.x - tip.x, q.y - tip.y); d < best) best = d, end = t;
                    }
                    REQUIRE(best < 2);
                    grab[axis] += end + size * (by > 0 ? 0.5 : 0.0);
                    Vec3 to = grab;
                    to[axis] += by;
                    const ImVec2 a = w.at(grab), b = w.at(to);
                    if (std::hypot(a.x - b.x, a.y - b.y) < 12) continue; // the axis points at the camera
                    w.drag(a, b);
                    ++tried[axis];
                    const Aabb after = editor.selection_bounds();
                    INFO(what << " axis " << axis << " by " << by << " from " << look.from.x << " " << look.from.y << " " << look.from.z << " screen " << a.x << "," << a.y << " to " << b.x << "," << b.y);
                    CHECK(after.min[axis] - before.min[axis] == by);
                    CHECK(after.max[axis] - before.max[axis] == by);
                }
            }
        }
    }
    for (const int n : tried) CHECK(n >= 12);
}

TEST_CASE("Faces are selected, swept, and pushed with the mouse", "[window][build]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.grid_size = 8;
    REQUIRE(editor.edit("Add", [&](MapEdit& e) -> Status {
        const auto made = add_shape(editor.document(), e, {.kind = ShapeKind::block, .box = {{0, 0, 0}, {128, 128, 128}}}, {"test/red", "", ""});
        return made ? Status() : Status(made.error());
    }));
    editor.select_all();
    w.look({-250, -250, 300}, 45, -32);
    w.app->workbench().actions().run("tool.faces");
    w.app->draw_frame(1, 0.016f);
    CHECK(editor.selection().empty());
    const auto bounds = [&] {
        Aabb all;
        for (const SceneObject& o : editor.scene().objects()) if (o.primitive) all.add(o.bounds.min), all.add(o.bounds.max);
        return all;
    };
    w.click(w.at({64, 64, 128}));
    REQUIRE(editor.faces().size() == 1);
    // A click on another one replaces it, Ctrl adds.
    const FaceRef top = editor.faces()[0];
    w.click(w.at({64, 0, 40}));
    REQUIRE(editor.faces().size() == 1);
    CHECK(!(editor.faces()[0] == top));
    // Across two sides. The arrow of the last one would be in the way.
    editor.select_faces({});
    w.drag(w.at({100, 0, 40}), w.at({0, 100, 40}));
    CHECK(editor.faces().size() == 2);
    CHECK(bounds().size() == Vec3{128, 128, 128});
    // The arrow on the top moves only the top.
    w.click(w.at({64, 64, 128}));
    REQUIRE(editor.faces().size() == 1);
    const ImVec2 a = w.at({64, 64, 150}), b = w.at({64, 64, 150 + 48});
    w.drag(a, b);
    CHECK(bounds().min == Vec3{0, 0, 0});
    CHECK(bounds().max == Vec3{128, 128, 176});
    REQUIRE(editor.faces().size() == 1);
    CHECK(editor.faces()[0] == top);
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.app->draw_frame(1, 0.016f), w.keep((std::string(folder) + "/faces.png").c_str());
    editor.undo();
    CHECK(bounds().max == Vec3{128, 128, 128});
    // Texture for one side only.
    editor.apply_texture("test/green");
    int green = 0;
    const MapContent& map = editor.document().content();
    for (const Face& f : map.entities[0].primitives[0]->brush()->faces) green += map.shaders.name(f.shader) == "test/green";
    CHECK(green == 1);
    // Beside everything: nothing is selected.
    w.click(w.at({-200, 200, 0}));
    CHECK(editor.faces().empty());
}

TEST_CASE("The arrows can be grabbed anywhere on them and from any distance", "[window][build]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.grid_size = 1;
    Viewports& views = w.app->workbench().views();
    int tried = 0;
    for (const double size : {32.0, 128.0, 768.0}) {
        editor.new_map();
        w.app->settle(5);
        REQUIRE(editor.edit("Add", [&](MapEdit& e) -> Status {
            const auto made = add_shape(editor.document(), e, {.kind = ShapeKind::block, .box = {{0, 0, 0}, {size, size, size}}}, {"test/red", "", ""});
            return made ? Status() : Status(made.error());
        }));
        editor.select_all();
        const Aabb before = editor.selection_bounds();
        for (const double distance : {1.5, 3.0, 5.0, 8.0, 12.0, 20.0, 40.0, 100.0}) {
            Camera camera;
            camera.yaw = 50, camera.pitch = -30;
            w.look(before.center() - camera.forward() * (size * distance), camera.yaw, camera.pitch);
            w.app->draw_frame(1, 0.016f);
            const auto arrows = views.tools().shown_arrows();
            REQUIRE(arrows.size() == 3);
            const ImVec2 corner{views.middle().x - views.size().x / 2, views.middle().y - views.size().y / 2};
            for (const auto& arrow : arrows) {
                for (const float part : {0.1f, 0.3f, 0.5f, 0.7f, 0.9f, 1.0f}) {
                    const float x = arrow.to.x - arrow.from.x, y = arrow.to.y - arrow.from.y, length = std::hypot(x, y);
                    const ImVec2 a{corner.x + arrow.from.x + x * part, corner.y + arrow.from.y + y * part};
                    w.drag(a, {a.x + x / length * 40, a.y + y / length * 40});
                    ++tried;
                    REQUIRE(editor.selection().size() == 1);
                    const Aabb after = editor.selection_bounds();
                    INFO("size " << size << " distance " << distance << " axis " << arrow.axis << " part " << part);
                    CHECK(after.min[arrow.axis] > before.min[arrow.axis]);
                    CHECK(after.max[arrow.axis] - before.max[arrow.axis] == after.min[arrow.axis] - before.min[arrow.axis]);
                    if (!(after.min == before.min) || !(after.max == before.max)) editor.undo();
                    REQUIRE(editor.selection().size() == 1);
                }
            }
        }
    }
    CHECK(tried == 3 * 8 * 3 * 6);
}

// Also only with the files of a real game, like the tour.
TEST_CASE("Pictures of the asset browser", "[.][assets]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    AssetBrowser& browser = w.app->workbench().browser();
    REQUIRE(w.app->settle(120));
    for (const MapSet& set : *w.app->editor().map_sets) {
        browser.set_map(set.name);
        std::size_t counts[3];
        for (int k = 0; const AssetKind kind : {AssetKind::texture, AssetKind::model, AssetKind::sound}) {
            browser.set_kind(kind);
            REQUIRE(w.app->settle(120));
            counts[k++] = browser.shown();
        }
        std::printf("%s: %zu textures, %zu models, %zu sounds\n", set.name.c_str(), counts[0], counts[1], counts[2]);
        CHECK(counts[0] > 20);
        CHECK(counts[2] > 5);
    }
    // Which groups the names of this game fall in, to see whether the words are right.
    browser.set_map("");
    std::string sorted;
    for (const AssetKind kind : {AssetKind::texture, AssetKind::shader, AssetKind::model, AssetKind::sound}) {
        browser.set_kind(kind);
        REQUIRE(w.app->settle(60));
        std::size_t all = 0;
        for (const auto& s : browser.sections()) all += s.count, std::printf("%-22s %u\n", s.title.c_str(), s.count);
        CHECK(all == browser.shown());
    }
    for (const AssetItem& item : *w.app->editor().asset_list) sorted += std::to_string(static_cast<int>(item.kind)) + " " + std::to_string(item.group) + " " + item.name + "\n";
    static_cast<void>(save_file(path_from_utf8(folder) / "groups.txt", sorted, {.backups = 0}));
    browser.set_kind(AssetKind::texture);
    w.app->settle(60);
    w.keep((std::string(folder) + "/assets_all.png").c_str());
    browser.set_kind(AssetKind::sound);
    browser.choose("sound/world/alarm_01.wav", AssetKind::sound);
    w.app->settle(60);
    w.keep((std::string(folder) + "/assets_sounds.png").c_str());
    browser.set_kind(AssetKind::shader);
    browser.set_kind(AssetKind::texture), browser.set_group(17);
    browser.choose("textures/common/clipweap", AssetKind::texture);
    w.app->settle(60);
    w.keep((std::string(folder) + "/assets_invisible.png").c_str());
    browser.set_kind(AssetKind::shader);
    browser.set_group(0);
    w.app->settle(60);
    w.keep((std::string(folder) + "/assets_shaders.png").c_str());
    browser.set_map("goldrush");
    browser.set_kind(AssetKind::texture);
    w.app->settle(60);
    w.keep((std::string(folder) + "/assets_goldrush.png").c_str());
    browser.set_kind(AssetKind::model);
    browser.set_map("oasis");
    if (browser.shown() > 0) browser.choose("models/mapobjects/tree_desert_sd/floorpalmleaf.md3", AssetKind::model);
    w.app->settle(60);
    w.keep((std::string(folder) + "/assets_models.png").c_str());
}

TEST_CASE("An invisible block is drawn, changed with its check marks, and put around things", "[window][build][blocker]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    const MapContent& map = editor.document().content();
    editor.settings.tool_surfaces = false;
    w.look({64, -150, 230}, 90, -45);
    w.run("tool.blocker");
    CHECK(editor.settings.tool_surfaces);
    editor.settings.block_players = true, editor.settings.block_bullets = editor.settings.block_grenades = false;
    w.drag(w.at({0, 0, 0}), w.at({128, 64, 0}));
    REQUIRE(map.entities[0].primitives.size() == 1);
    const auto stops = [&](std::size_t i) { return blocks_of(map, *map.entities[0].primitives[i]); };
    CHECK(stops(0) == Blocks{true, false, false});
    CHECK(editor.selection_bounds().max == Vec3{128, 64, editor.settings.blocker_height});
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.app->settle(5), w.keep((std::string(folder) + "/invisible.png").c_str());

    // The check marks on the right.
    ImGui::SetWindowFocus("Inspector");
    w.app->settle(0.1);
    const auto press = [&](const char* name) {
        ImGuiWindow* inspector = ImGui::FindWindowByName("Inspector");
        REQUIRE(inspector);
        ImGui::ActivateItemByID(ImHashStr(name, 0, inspector->GetID("blocks")));
        w.app->draw_frame(1, 0.016f);
        w.app->draw_frame(1, 0.016f);
        w.app->settle(0.05);
    };
    const std::size_t steps = editor.document().history().size();
    press("Players"); // it has to stop something
    CHECK(stops(0) == Blocks{true, false, false});
    press("Bullets");
    CHECK(stops(0) == Blocks{true, true, true});
    CHECK(editor.document().history().size() == steps + 1);
    if (editor.game() == GameKind::etlegacy) {
        press("Players");
        CHECK(stops(0) == Blocks{false, true, true});
        editor.undo();
    }
    CHECK(stops(0) == Blocks{true, true, true});
    editor.undo();
    CHECK(stops(0) == Blocks{true, false, false});
    press("Grenades");
    CHECK(stops(0) == Blocks{true, false, true});

    // Around what is selected.
    editor.select_all();
    w.run("build.block_selection");
    REQUIRE(map.entities[0].primitives.size() == 2);
    CHECK(editor.selection().size() == 1);
    CHECK(editor.selection_bounds().max == Vec3{128, 64, editor.settings.blocker_height});
    editor.undo();
    CHECK(map.entities[0].primitives.size() == 1);
}

// Asks the real server what stops at each kind of invisible block, with the masks that players, bullets and grenades use.
TEST_CASE("The real game stops what an invisible block says", "[.][realblock]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "realblock";
    GameProfile& profile = editor.settings.profiles[0];
    REQUIRE(profile.kind == GameKind::etlegacy);
    profile.home_path = home;
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    const Blocks kinds[] = {{true, false, false}, {true, false, true}, {true, true, true}, {false, true, true}};
    REQUIRE(editor.edit("Blocks", [&](MapEdit& e) -> Status {
        for (int i = 0; i < 4; ++i) {
            const double x = -150 + i * 100;
            const auto id = add_blocker(editor.document(), e, {{x, 20, 8}, {x + 64, 36, 104}}, kinds[i]);
            if (!id) return id.error();
        }
        return {};
    }));
    w.look({30, -110, 90}, 90, -12), w.app->settle(10);
    w.keep((std::string(folder) + "/realblock.png").c_str());
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && play.busy(); ++i) w.app->settle(10);
    REQUIRE(play.good());
    // MASK_PLAYERSOLID, MASK_SHOT and MASK_MISSILESHOT of bg_public.h. A player is 36 units wide and is moved, the others are lines.
    std::error_code ec;
    std::filesystem::create_directories(home / "legacy", ec);
    REQUIRE(save_file(home / "legacy" / "blocks.lua", R"(function et_InitGame(time, seed, restart) done = false end
function et_RunFrame(time)
  if done or time < 3000 then return end
  done = true
  local masks = { players = 0x02010001, bullets = 0x06000001, grenades = 0x06000081 }
  for i = 0, 3 do
    local x = -150 + i * 100 + 32
    for name, mask in pairs(masks) do
      local w = name == "players" and 18 or 0
      local tr = et.trap_Trace({x, -60, 60}, {-w, -w, -w}, {w, w, w}, {x, 90, 60}, 1023, mask)
      et.G_Print(string.format("BLOCK %d %s %s\n", i, name, tr.fraction < 1 and "stops" or "passes"))
    end
  end
  et.G_Print("BLOCK DONE\n")
end
)", {.backups = 0}));
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "developer", "1", "+set", "lua_modules", "blocks.lua", "+set", "logfile", "2"});
    std::string output;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(40);
    // Without a window the server often crashes at the start, also with maps of the game. See docs/STATUS.md.
    while (output.find("BLOCK DONE") == std::string::npos && std::chrono::steady_clock::now() < end) {
        output.clear();
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end || output.find("BLOCK DONE") != std::string::npos; }));
    }
    INFO(output);
    for (int i = 0; i < 4; ++i) {
        for (const auto& [name, stopped] : {std::pair("players", kinds[i].players), std::pair("bullets", kinds[i].bullets), std::pair("grenades", kinds[i].grenades)}) {
            CHECK(output.find("BLOCK " + std::to_string(i) + " " + name + (stopped ? " stops" : " passes")) != std::string::npos);
        }
    }
    std::printf("%s\n", output.substr(std::min(output.find("BLOCK 0"), output.size())).c_str());
}

TEST_CASE("Compiling from the editor shows holes and copies the map to the game") {
    Window w;
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    if (play.compiler().empty()) SKIP("q3map2 was not built. See docs/editor.md.");
    editor.settings.profiles[0].home_path = w.dir / "home";
    editor.settings.profiles[0].executable.clear();
    Actions& actions = w.app->workbench().actions();
    const auto run = [&](const char* action) {
        actions.run(action);
        REQUIRE(w.app->settle(120));
        INFO(play.verdict());
        std::string log;
        for (const std::string& line : play.log()) log += line + "\n";
        INFO(log);
        REQUIRE(play.result());
    };
    editor.new_map();
    editor.ready_room();
    w.app->workbench().views().frame_all();
    run("play.compile");
    CHECK(play.good());
    CHECK(std::filesystem::exists(w.dir / "home/etmain/maps/untitled.bsp"));
    CHECK(play.leak_line().empty());
    // Nothing changed, so there is nothing to do.
    run("play.compile");
    CHECK(play.result()->plan.need == CompileNeed::nothing);

    // Without a roof the light shows the way out.
    ObjectId roof = 0;
    double highest = -1e9;
    for (const Entity& e : editor.document().content().entities) for (const PrimitivePtr& p : e.primitives) {
        const ObjectId id = p->id;
        const Aabb box = bounds_of(editor.document(), std::vector<ObjectId>{id});
        if (box.min.z > highest) highest = box.min.z, roof = id;
    }
    editor.select({roof});
    editor.delete_selection();
    run("play.compile");
    CHECK_FALSE(play.good());
    CHECK(play.leak_line().size() >= 2);
    w.app->workbench().views().camera().position = {-500, -500, 500};
    w.app->settle(1);
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.keep((std::string(folder) + "/leak.png").c_str());
    const Vec3 before = w.app->workbench().views().camera().position;
    actions.run("play.leak_next");
    CHECK_FALSE(w.app->workbench().views().camera().position == before);

    // Without a game to start, the message says where to choose it.
    editor.undo();
    run("play.play");
    CHECK_FALSE(play.game_running());
    CHECK(play.verdict().find("Choose it in the game settings") != std::string::npos);

    // From outside, the map is not to blame. A program that ends at once stands in for the game.
    editor.settings.profiles[0].executable = executable_path().parent_path() / ("spline-mcp" + executable_path().extension().string());
    REQUIRE(std::filesystem::exists(editor.settings.profiles[0].executable));
    w.app->workbench().views().camera().position = {-500, -500, 500};
    run("play.here");
    CHECK(play.verdict().find("The camera was outside your rooms") != std::string::npos);
    w.app->workbench().views().camera().position = {0, 0, 100};
    run("play.here");
    CHECK(play.good());
    CHECK(play.leak_line().empty());
}

// Starts the server of the real game, which has no window. It only listens on
// this computer.
TEST_CASE("A tour of the ground, the compiled light and the guide", "[.][tour7]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.brightness = 1.4;
    editor.settings.grid = true;
    editor.settings.profiles[0].home_path = path_from_utf8(folder) / "tour7_home";
    const auto keep = [&](const char* name) {
        w.app->settle(30);
        w.keep((std::string(folder) + "/tour7_" + name + ".png").c_str());
    };
    editor.settings.texture = "temperate_sd/grass_dense1";
    w.look({-1100, -1100, 1000}, 45, -35);
    w.run("tool.terrain");
    TerrainTool& tool = w.app->workbench().views().tools().terrain;
    w.click(w.at({0, 0, 0}));
    CHECK(tool.mode == GroundMode::raise);
    REQUIRE(editor.document().content().entities.size() == 3);
    const auto stroke = [&](Vec3 at, int frames) {
        w.mouse(w.at(at));
        w.mouse(w.at(at), SDL_BUTTON_LEFT, true);
        for (int i = 0; i < frames; ++i) w.app->draw_frame(1, 0.05f), SDL_Delay(15);
        w.mouse(w.at(at), SDL_BUTTON_LEFT, false);
    };
    tool.radius = 400, tool.strength = 400;
    const std::size_t before = editor.document().history().position();
    stroke({300, 300, 0}, 40);
    CHECK(editor.document().history().position() == before + 1);
    stroke({-300, 500, 0}, 30);
    keep("raised");
    editor.settings.texture = "temperate_sd/rock_ugly_brown";
    tool.mode = GroundMode::paint;
    tool.radius = 260;
    stroke({-200, -200, 0}, 3);
    keep("painted");
    REQUIRE(std::any_of(editor.document().content().entities[1].primitives.begin(), editor.document().content().entities[1].primitives.end(), [](const PrimitivePtr& p) { return p->patch() && blend_of(*p->patch()); }));
    w.run("place.allies");
    w.click(w.at({-500, -100, 0}));
    w.app->workbench().actions().run("play.compile");
    REQUIRE(w.app->settle(180));
    for (const std::string& line : w.app->workbench().play().log()) std::printf("%s\n", line.c_str());
    INFO(w.app->workbench().play().verdict());
    CHECK(w.app->workbench().play().good());
    editor.settings.view_mode = "lightmap";
    w.look({-500, -900, 200}, 60, 0);
    keep("light");
    w.app->workbench().actions().run("play.portals");
    w.app->workbench().actions().run("play.visible");
    keep("portals");
    editor.settings.view_mode = "textured";
    w.app->workbench().actions().run("play.portals");
    editor.settings.high_contrast = true;
    apply_theme(18, 1, {true, true, true});
    w.app->workbench().actions().run("help.first_map");
    w.run("file.release");
    keep("guide");
}

TEST_CASE("Things fall to the ground, and are repeated, with one step of undo", "[window][building]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    const auto block = [&](Aabb box) {
        ObjectId id = 0;
        REQUIRE(editor.edit("Block", [&](MapEdit& e) -> Status {
            ShapeSpec spec;
            spec.box = box;
            const auto made = add_shape(editor.document(), e, spec, {"test/a", "test/a", "test/a"});
            if (!made) return made.error();
            id = (*made)[0];
            return {};
        }));
        return id;
    };
    block({{-512, -512, -16}, {512, 512, 0}});
    block({{0, 0, 0}, {64, 64, 40}});
    const ObjectId high = block({{16, 16, 200}, {48, 48, 232}}), other = block({{200, 200, 100}, {232, 232, 132}});
    w.app->settle(2);
    editor.select({high, other});
    const auto low = [&](ObjectId id) {
        const std::vector one{id};
        return bounds_of(editor.document(), one).min.z;
    };
    const std::size_t before = editor.document().history().position();
    w.run("edit.drop");
    CHECK(low(high) == 40);
    CHECK(low(other) == 0);
    CHECK(editor.document().history().position() == before + 1);
    w.run("edit.drop"); // nothing left to do
    CHECK(editor.document().history().position() == before + 1);
    w.run("edit.undo");
    CHECK(low(high) == 200);
    const auto parts = [&] { return editor.document().content().entities[0].primitives.size(); };
    const std::size_t had = parts();
    editor.select({high});
    w.run("edit.repeat");
    w.app->settle(1);
    CHECK(editor.live_active());
    CHECK(parts() == had + 4);
    editor.select({});
    editor.cancel_live();
    w.app->settle(1);
    CHECK(parts() == had);
}

TEST_CASE("A tour of roads, tunnels, holes and things to build", "[.][tourland]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.brightness = 1.4;
    editor.settings.profiles[0].home_path = path_from_utf8(folder) / "home";
    const auto keep = [&](const char* name) {
        w.app->settle(30);
        w.keep((std::string(folder) + "/" + name + ".png").c_str());
    };
    const auto position = [&] { return editor.document().history().position(); };
    w.look({1536, -1300, 1900}, 90, -40);
    w.run("tool.terrain");
    TerrainTool& tool = w.app->workbench().views().tools().terrain;
    editor.settings.texture = "temperate_sd/grass_dense1";
    REQUIRE(editor.edit("Ground", [&](MapEdit& e) -> Status {
        TerrainSpec spec;
        spec.x1 = spec.y1 = 3072, spec.texture = editor.settings.texture, spec.sky = "skies/sd_goldrush", spec.sky_height = 1600;
        const auto made = add_terrain(editor.document(), e, spec);
        return made ? Status() : Status(made.error());
    }));
    w.app->settle(5);
    tool.mode = GroundMode::shape, tool.shape = GroundShape::hill;
    tool.settings().width = 1900, tool.settings().height = 420;
    std::size_t before = position();
    w.click(w.at({1536, 1700, 0}));
    CHECK(position() == before + 1);
    CHECK(tool.placed());
    tool.settings().height = 460, tool.change_placed(); // as the slider does
    CHECK(position() == before + 1);
    tool.cancel();
    const auto ground = [&](double x, double y) { return Vec3{x, y, GroundHeight(editor.document().content()).at(x, y).value_or(0)}; };
    // A tunnel through the hill, seen from above so that both ends can be clicked.
    w.look({1536, 1536, 2900}, 90, -89);
    
    tool.shape = GroundShape::tunnel;
    tool.settings().paint = "temperate_sd/rock_ugly_brown";
    tool.settings().wall = "egypt_walls_sd/bigblock02", tool.settings().floor = "temperate_sd/dirt3";
    before = position();
    w.click(w.at(ground(400, 1700)));
    CHECK(tool.waiting());
    w.click(w.at(ground(2700, 1800)));
    keep("way");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    CHECK(tool.placed());
    CHECK(position() == before + 1);
    keep("tunnel_above");
    w.start_drag(w.at(ground(2700, 1800)), w.at(ground(2700, 1600))); // its end moves, and the tunnel follows
    w.mouse(w.at(ground(2700, 1600)), SDL_BUTTON_LEFT, false);
    CHECK(position() == before + 1);
    CHECK(tool.placed());
    tool.cancel();
    // A road across, and a round hole.
    tool.shape = GroundShape::road;
    tool.settings().paint = "temperate_sd/dirt3";
    for (const auto& [x, y] : {std::pair(300, 300), std::pair(1500, 500), std::pair(2700, 300)}) w.click(w.at(ground(x, y)));
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    CHECK(tool.placed());
    tool.cancel();
    tool.shape = GroundShape::hole;
    tool.settings().wall = tool.settings().floor = "egypt_walls_sd/bigblock02";
    w.click(w.at(ground(900, 800)));
    CHECK(tool.placed());
    tool.cancel();
    REQUIRE(editor.edit("Steep", [&](MapEdit& e) -> Status {
        const auto n = paint_steep(editor.document(), e, 32, "temperate_sd/rock_ugly_brown");
        return n ? Status() : Status(n.error());
    }));
    // Trees
    tool.mode = GroundMode::scatter, tool.radius = 500, tool.apart = 0.8;
    for (const char* name : {"oak_1", "beech_1", "ash_1", "bush_1", "rock_2", "grass_1"}) tool.models.push_back("models/spline/" + std::string(name) + ".md3");
    for (const std::string& name : tool.models) REQUIRE(editor.assets->vfs->contains(name));
    const ImVec2 there = w.at(ground(2300, 2600));
    w.mouse(there);
    w.mouse(there, SDL_BUTTON_LEFT, true);
    w.mouse(there, SDL_BUTTON_LEFT, false);
    CHECK(std::count_if(editor.document().content().entities.begin(), editor.document().content().entities.end(), [](const Entity& e) { return e.classname() == "misc_model"; }) > 3);
    keep("above");
    // A plank over the hole that engineers build.
    editor.settings.texture = "egypt_walls_sd/roughbrick01";
    ObjectId plank = 0;
    REQUIRE(editor.edit("Plank", [&](MapEdit& e) -> Status {
        ShapeSpec spec;
        spec.box = {{740, 760, 8}, {1060, 840, 20}};
        const auto made = add_shape(editor.document(), e, spec, {editor.settings.texture, editor.settings.texture, editor.settings.texture});
        if (!made) return made.error();
        plank = (*made)[0];
        return {};
    }));
    editor.select({});
    w.run("tool.site");
    Tools& tools = w.app->workbench().views().tools();
    CHECK(tools.site_step() == Tools::Site::thing);
    w.click(w.at({900, 800, 20}));
    CHECK(tools.site_step() == Tools::Site::crates);
    before = position();
    w.look({900, 200, 500}, 90, -40);
    w.mouse(w.at({700, 620, 0}));
    keep("site");
    w.click(w.at({700, 620, 0}));
    CHECK(position() == before + 1);
    const auto site = building_site(editor.document(), plank);
    REQUIRE(site);
    CHECK(site->crates.size() == 2);
    editor.select({site->built});
    ImGui::SetWindowFocus("Inspector");
    keep("site_done");
    w.look({100, 1500, 260}, 20, -12);
    keep("mouth");
    w.look({700, 1720, 80}, 2, 0);
    keep("inside");
    w.run("tool.terrain");
    tool.mode = GroundMode::shape, tool.shape = GroundShape::tunnel;
    keep("window");
    w.run("tool.select");
    editor.select({plank = site->built});
    w.look({900, 100, 500}, 90, -35);
    w.run("edit.repeat");
    keep("repeat");
    w.run("edit.deselect");
    editor.cancel_live();
    w.look({1536, -200, 200}, 90, -89);
    REQUIRE(editor.edit("Spawns", [&](MapEdit& e) -> Status {
        for (const auto& [name, x] : {std::pair("team_CTF_bluespawn", 1500.0), std::pair("team_CTF_redspawn", 2000.0)}) {
            const auto id = add_point_entity(e, *editor.catalogue, name, {x, 900, ground(x, 900).z + 60});
            if (!id) return id.error();
            if (x < 1600) {
                if (auto s = apply_fix(e, *id, Fix::add_spawn_area); !s) return s;
                if (auto s = apply_fix(e, *id, Fix::add_view); !s) return s;
            }
        }
        return {};
    }));
    // A model that engineers build, which stands there from the start for the picture.
    ObjectId car = 0;
    REQUIRE(editor.edit("Car", [&](MapEdit& e) -> Status {
        car = *e.add_entity("misc_model");
        if (auto s = e.set_key(car, "origin", "1500 1050 40"); !s) return s;
        return e.set_key(car, "model", "models/mapobjects/tanks_sd/churchhill.md3");
    }));
    REQUIRE(editor.edit("Lamp", [&](MapEdit& e) -> Status {
        const auto id = e.add_entity("light");
        if (auto s = e.set_key(*id, "origin", "1450 800 260"); !s) return s;
        return e.set_key(*id, "light", "900");
    }));
    w.app->settle(30);
    TemplateOptions build;
    build.id = "bridge", build.name = "Car", build.brushes = {car}, build.crates = Vec3{1300, 950, 8}, build.listed = false;
    REQUIRE(editor.add_objective(build));
    const auto made = building_site(editor.document(), car);
    REQUIRE(made);
    const std::vector around{made->area};
    CHECK(bounds_of(editor.document(), around).max.x > 1644);
    REQUIRE(editor.edit("Built", [&](MapEdit& e) { return e.set_key(made->built, "spawnflags", "9"); }));
    editor.save(path_from_utf8(folder) / "landscape.map", true);
    w.app->settle(20);
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && w.app->workbench().play().busy(); ++i) w.app->settle(20);
    for (const std::string& line : w.app->workbench().play().log()) std::printf("%s\n", line.c_str());
    INFO(w.app->workbench().play().verdict());
    CHECK(w.app->workbench().play().good());
}

TEST_CASE("A tour of spawn arrows and pictures from the pak files", "[.][tour8]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    editor.settings.profiles[0].home_path = path_from_utf8(folder) / "tour8_home";
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    const auto keep = [&](const char* name) {
        w.app->settle(60);
        w.keep((std::string(folder) + "/tour8_" + name + ".png").c_str());
    };
    w.app->workbench().views().frame_all();
    keep("arrows");
    editor.settings.four_views = true;
    keep("four");
    editor.settings.four_views = false;
    std::map<std::string, std::array<int, 3>> count;
    for (const AssetItem& item : *editor.asset_list) ++count[item.kind == AssetKind::texture ? item.name.starts_with(pak_folder) ? "pak" : "texture" : item.kind == AssetKind::shader ? "shader" : "other"][static_cast<std::size_t>(item.picture)];
    for (const auto& [name, n] : count) std::printf("%s: %d with a picture, %d tools, %d lost\n", name.c_str(), n[0], n[1], n[2]);
    for (const Error& e : editor.assets->shaders.problems()) std::printf("problem: %s\n", e.text().c_str());
    int broken = 0;
    for (const AssetItem& item : *editor.asset_list) {
        if (item.kind != AssetKind::texture || item.picture != AssetItem::Picture::found) continue;
        if (const auto made = make_thumbnail(*editor.assets->vfs, editor.assets->shaders, item.name, {}); !made && ++broken < 20) std::printf("cannot read: %s %s\n", item.name.c_str(), made.error().text().c_str());
    }
    std::printf("%d pictures cannot be read\n", broken);
    AssetBrowser& browser = w.app->workbench().browser();
    browser.set_folder("textures/pak/models/mapobjects");
    keep("pictures");
    const auto item = std::find_if(editor.asset_list->begin(), editor.asset_list->end(), [](const AssetItem& i) { return i.name.starts_with("textures/pak/models/mapobjects/"); });
    REQUIRE(item != editor.asset_list->end());
    std::vector<ObjectId> brushes;
    for (const PrimitivePtr& p : editor.document().content().entities[0].primitives) brushes.push_back(p->id);
    if (brushes.empty()) for (const Entity& e : editor.document().content().entities) for (const PrimitivePtr& p : e.primitives) brushes.push_back(p->id);
    editor.select({brushes.front()});
    editor.apply_texture(editor.brush_name(item->name));
    w.app->workbench().actions().run("play.compile");
    REQUIRE(w.app->settle(180));
    for (const std::string& line : w.app->workbench().play().log()) if (line.find("Couldn't") != std::string::npos) std::printf("%s\n", line.c_str());
    INFO(w.app->workbench().play().verdict());
    CHECK(w.app->workbench().play().good());
    keep("wall");
}

TEST_CASE("A tour of the game view, the pictures, groups and the sky", "[.][tour9]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Workbench& bench = w.app->workbench();
    const std::filesystem::path place = path_from_utf8(folder) / "tour9";
    editor.settings.profiles[0].home_path = place / "home";
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    const auto keep = [&](const char* name) {
        w.app->settle(60);
        w.keep((std::string(folder) + "/tour9_" + name + ".png").c_str());
    };
    // A sky instead of the ceiling.
    REQUIRE(editor.edit("Sky", [&](MapEdit& e) -> Status {
        for (const Entity& entity : std::vector<Entity>(editor.document().content().entities)) {
            for (const PrimitivePtr& p : entity.primitives) {
                if (!p->brush()) continue;
                const Aabb box = editor.scene().objects()[*editor.scene().find(p->id)].bounds;
                if (box.min.z < 100) continue;
                for (std::uint32_t f = 0; f < p->brush()->faces.size(); ++f) {
                    if (auto s = e.set_face_shader(p->id, f, "skies/sd_batterysky"); !s) return s;
                }
            }
        }
        return {};
    }));
    std::filesystem::create_directories(place);
    editor.save(place / "tour9.map", true);
    REQUIRE(w.app->settle(60));
    Camera& camera = bench.views().camera();
    bench.views().frame_all();
    camera.position = {-150, -150, 90};
    camera.yaw = 40, camera.pitch = 5;
    bench.sky().shown = true;
    keep("sky_window");
    REQUIRE(bench.sky().skies().size() == 1);
    bench.release().make_loading_picture();
    REQUIRE(w.app->settle(200));
    for (const std::string& line : bench.play().log()) if (line.find("Couldn't") != std::string::npos) std::printf("%s\n", line.c_str());
    editor.settings.view_mode = "game";
    keep("game");
    SkyLight light = read_sky("skies/sd_batterysky", editor.assets->shaders.find("textures/skies/sd_batterysky")->def.text).light;
    std::printf("sun %d %g at %g %g, sky %g, glow %g\n", light.sun, light.sun_amount, light.direction, light.height, light.sky, light.glow);
    light.sun = true, light.sun_color = {1, 0.45, 0.2}, light.sun_amount = 200, light.direction = 210, light.height = 35, light.sky = 40, light.glow = 0, light.own_color = true, light.sky_color = {0.3, 0.4, 1};
    REQUIRE(editor.edit("Sun", [&](MapEdit& e) { return set_sky_light(e, light); }));
    bench.release().make_loading_picture();
    REQUIRE(w.app->settle(200));
    const auto photo = [&](const char* from, const char* to) {
        const auto data = read_file(place / "home/etmain/levelshots" / from, 1 << 26);
        REQUIRE(data);
        const auto image = decode_image(*data);
        REQUIRE(image);
        static_cast<void>(save_file(path_from_utf8(std::string(folder) + "/tour9_" + to + ".png"), encode_png(*image), {.backups = 0}));
    };
    photo("tour9.tga", "loading");
    keep("evening");
    bench.release().make_command_map();
    REQUIRE(w.app->settle(200));
    photo("tour9_cc.tga", "map");
    CHECK(bench.play().good());
    bench.sky().shown = false;
    editor.settings.view_mode = "textured";
    std::vector<ObjectId> some;
    for (std::size_t i = 1; i < editor.document().content().entities.size() && some.size() < 3; ++i) some.push_back(editor.document().content().entities[i].id);
    editor.select(some);
    editor.group();
    CHECK(find_groups(editor.document().content()).size() == 1);
    keep("group");
    if (const char* map = std::getenv("SPLINE_MAP")) {
        std::filesystem::copy_file(path_from_utf8(map), place / "real.map", std::filesystem::copy_options::overwrite_existing);
        editor.open(place / "real.map");
        REQUIRE(w.app->settle(60));
        bench.views().frame_all();
        bench.release().make_loading_picture();
        const bool ready = w.app->settle(60);
        std::printf("ready %d, %s, %s, view %d\n", ready, bench.play().verdict().c_str(), bench.views().compiled.text().c_str(), bench.views().pictures_ready());
        REQUIRE(ready);
        photo("real.tga", "real");
        editor.settings.view_mode = "game";
        keep("real_view");
    }
}

namespace {
// Brushes of a compiled map that no player gets into, as CM_LoadMap in cm_load.c reads them.
struct SolidPlaces {
    std::string data;
    std::uint32_t number(std::size_t at) const {
        std::uint32_t v = 0;
        if (at + 4 <= data.size()) std::memcpy(&v, data.data() + at, 4);
        return v;
    }
    std::size_t lump(std::size_t i) const { return number(8 + i * 8); }
    float real(std::size_t at) const { return std::bit_cast<float>(number(at)); }
    int brushes = 0, sides = 0;
    bool at(Vec3 p, std::string_view shader) {
        bool found = false;
        brushes = sides = 0;
        const std::size_t shaders = lump(1), planes = lump(2), list = lump(8), side = lump(9);
        for (std::size_t b = 0; b < number(8 + 8 * 8 + 4) / 12; ++b) {
            const std::uint32_t first = number(list + b * 12), count = number(list + b * 12 + 4);
            if (std::string_view(data).substr(shaders + number(list + b * 12 + 8) * 72, 64).find(shader) == std::string_view::npos) continue;
            ++brushes, sides += static_cast<int>(count);
            bool in = true;
            for (std::uint32_t s = first; s < first + count; ++s) {
                const std::size_t plane = planes + number(side + s * 8) * 16;
                in = in && static_cast<double>(real(plane)) * p.x + static_cast<double>(real(plane + 4)) * p.y + static_cast<double>(real(plane + 8)) * p.z <= static_cast<double>(real(plane + 12));
            }
            found |= in;
        }
        return found;
    }
};
} // namespace

TEST_CASE("A tour of solid models and the smarter script window", "[.][tour10]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Workbench& bench = w.app->workbench();
    const std::filesystem::path place = path_from_utf8(folder) / "tour10";
    editor.settings.profiles[0].home_path = place / "home";
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    const auto keep = [&](const char* name) {
        w.app->settle(60);
        for (int i = 0; i < 3; ++i) w.app->draw_frame(1, 0.016f);
        SDL_Delay(200); // settle does not wait for the outline of the shapes, which comes from a job
        w.app->settle(60);
        w.app->draw_frame(1, 0.016f);
        w.keep((std::string(folder) + "/tour10_" + name + ".png").c_str());
    };
    const char* chairs[] = {"models/furniture/chair/chair_office3.md3", "models/furniture/chair/hiback5.md3", "models/furniture/chair/sidechair3.md3", "models/furniture/barrel/barrel_a.md3"};
    std::vector<ObjectId> ids;
    for (int i = 0; i < 4; ++i) {
        editor.drop_asset({chairs[i], chairs[i], AssetKind::model}, {{i * 56.0 - 84, 0, 60}, {0, 0, -1}}, false);
        REQUIRE(editor.selection().size() == 1);
        ids.push_back(editor.selection()[0]);
    }
    // One from before this feature.
    REQUIRE(editor.edit("Old", [&](MapEdit& e) { return e.set_key(ids[2], "_solid", ""); }));
    std::filesystem::create_directories(place);
    editor.save(place / "tour10.map", true);
    editor.select(ids);
    REQUIRE(w.app->settle(60));
    Camera& camera = bench.views().camera();
    camera.position = {0, -120, 90};
    camera.yaw = 90, camera.pitch = -32;
    keep("chairs");
    editor.select({ids[0]});
    camera.position = {-88, -72, 56}, camera.pitch = -28;
    ImGui::SetWindowFocus("Inspector");
    keep("one");
    const auto soft = [&] { return std::count_if(editor.problems().begin(), editor.problems().end(), [](const auto& p) { return p.fix == Fix::make_solid; }); };
    SDL_Delay(300);
    w.app->settle(10);
    CHECK(soft() == 1);
    bench.actions().run("play.compile");
    REQUIRE(w.app->settle(200));
    for (const std::string& line : bench.play().log()) if (line.find("brushes") != std::string::npos || line.find("WARN") != std::string::npos) std::printf("%s\n", line.c_str());
    CHECK(bench.play().good());
    SolidPlaces solid;
    for (const auto& file : std::filesystem::recursive_directory_iterator(place)) {
        if (file.path().extension() == ".bsp") solid.data = *read_file(file.path(), 1 << 28);
    }
    REQUIRE_FALSE(solid.data.empty());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const Aabb box = editor.scene().objects()[*editor.scene().find(ids[i])].bounds;
        int hits = 0;
        for (int x = 0; x < 12; ++x) for (int y = 0; y < 12; ++y) for (int z = 0; z < 12; ++z) {
            const Vec3 s = box.size();
            hits += solid.at({box.min.x + s.x * (x + 0.5) / 12, box.min.y + s.y * (y + 0.5) / 12, box.min.z + s.z * (z + 0.5) / 12}, "clipweap");
        }
        std::printf("%s: %.0f%% of its box is solid\n", chairs[i], hits / 17.28);
        CHECK((hits > 0) == (i != 2));
    }
    std::printf("%d brushes with %d sides\n", solid.brushes, solid.sides);

    // The script window.
    w.dir.write("a.script", "game_manager\n{\n\tspawn\n\t{\n\t\twait 500\n\t\tglobalaccum 0 set 0\n\t}\n\ttrigger power_off\n\t{\n\t\twm_announce \"The power is off!\"\n\t\ttrigger gate open_pu\n\t}\n}\ngate\n{\n\ttrigger open_up\n\t{\n\t\tplaysound sound/movers/doors/door1_open.wav\n\t\tgotomarker gate_top 100 wait\n\t}\n}\nswitch\n{\n\tactivate\n\t{\n\t\twait 200\n\t\ttrigger game_manager power_off\n\t}\n}\n");
    editor.open(w.dir / "a.map");
    bench.show_script();
    script_settle(w);
    ScriptPanel& panel = bench.script();
    ScriptSession& script = editor.script;
    keep("script");
    NodeId tell = 0, event = 0;
    for (const auto& n : script.graph().nodes) {
        if (n->kind == NodeKind::action && n->args.size() > 1 && n->args[1] == "open_pu") tell = n->id;
        if (n->kind == NodeKind::event && !n->args.empty() && n->args[0] == "power_off") event = n->id;
    }
    panel.show_node(tell);
    panel.show_tab(3);
    keep("fix");
    REQUIRE(script.edit("Number", [&](Graph& g) {
        g.variables.push_back({"hits", "", 0, ""}), g.variables.push_back({"stage", "", 0, ""});
        GraphNode n;
        n.kind = NodeKind::flow, n.name = "check", n.args = {"all", "$hits", ">=", "2", "$stage", "==", "1"}, n.x = 1300;
        const NodeId check = g.add(n);
        n.name = "switch", n.args = {"$stage", "1 2 3"}, n.y = 140;
        const NodeId choose = g.add(n);
        n.name = "all", n.args = {"3", "no"}, n.y = 280;
        g.add(n);
        return g.connect({check, choose, 0, 0});
    }));
    script_settle(w);
    panel.show_node(script.graph().nodes[script.graph().nodes.size() - 3]->id);
    keep("logic");
    panel.show_node(event);
    keep("event");
    panel.open_search("wait 2 s, then announce The gate opens, then trigger gate open_up");
    keep("sentence");
    panel.open_search("");
    keep("suggest");
}

TEST_CASE("The real game loads a room from the editor", "[.][realgame]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "realgame";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    editor.ready_room();
    editor.settings.play.team = 2;
    Camera& camera = w.app->workbench().views().camera();
    w.app->workbench().views().frame_all();
    REQUIRE(w.app->settle(60));
    camera.position = {0, 0, 100};
    camera.yaw = 0, camera.pitch = -10;
    w.app->settle(5);
    w.keep((std::string(folder) + "/room_inside.png").c_str());
    w.app->workbench().actions().run("play.compile");
    REQUIRE(w.app->settle(120));
    for (const std::string& line : play.log()) std::printf("%s\n", line.c_str());
    for (const std::string& line : play.commands()) std::printf("COMMAND %s\n", line.c_str());
    INFO(play.verdict());
    REQUIRE(play.good());
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0"});
    std::string output;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
    std::printf("---- the game\n%s\n", output.c_str());
}

TEST_CASE("AI assistants work in the open window") {
    const std::string name = "Radiation-test-" + std::to_string(process_id());
    Window w(nullptr, name);
    Editor& editor = w.app->editor();
    // The client runs on its own thread, as another program would.
    std::string failure;
    std::atomic<bool> done{false};
    const auto client = [&] {
        auto connected = connect_locally(name);
        if (!connected) throw std::runtime_error(connected.error().text());
        LocalConnection& pipe = **connected;
        mcp::WorkspaceConfig config;
        config.roots = {w.dir / "."};
        pipe.write(mcp::make_hello(config).dump() + "\n");
        std::string rest;
        int id = 0;
        const auto call = [&](const std::string& tool, mcp::json arguments = mcp::json::object()) {
            const mcp::json meta{{"io.modelcontextprotocol/protocolVersion", mcp::protocol_version}, {"io.modelcontextprotocol/clientCapabilities", mcp::json::object()}};
            pipe.write(mcp::json{{"jsonrpc", "2.0"}, {"id", ++id}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", std::move(arguments)}, {"_meta", meta}}}}.dump() + "\n");
            std::vector<char> buffer(1 << 16);
            while (rest.find('\n') == std::string::npos) {
                const long count = pipe.read(buffer.data(), static_cast<unsigned>(buffer.size()));
                if (count <= 0) throw std::runtime_error("the editor hung up during " + tool);
                rest.append(buffer.data(), static_cast<std::size_t>(count));
            }
            const mcp::json answer = mcp::json::parse(rest.substr(0, rest.find('\n')));
            rest.erase(0, rest.find('\n') + 1);
            if (!answer.contains("result")) throw std::runtime_error(answer.dump());
            return answer["result"];
        };
        const auto good = [&](const std::string& tool, mcp::json arguments = mcp::json::object()) {
            const mcp::json result = call(tool, std::move(arguments));
            if (result["isError"] == true) throw std::runtime_error(tool + ": " + result["content"][0]["text"].get<std::string>());
            return result;
        };
        const auto check = [](bool ok, const char* what) {
            if (!ok) throw std::runtime_error(what);
        };
        check(good("get_status")["structuredContent"]["editor"]["modified"] == false, "the map counts as modified");
        good("take_screenshot", {{"save_as", "before.png"}});
        const mcp::json place = good("get_status")["structuredContent"]["editor"]["camera"]["place"];
        good("apply_edits", {{"document_id", "editor"}, {"edits", {{{"op", "add_box"}, {"min", {-32, -200, -32}}, {"max", {32, -190, 32}}, {"texture", "test/green"}}}}});
        good("take_screenshot", {{"save_as", "after.png"}});
        const mcp::json changed = good("compare_screenshot", {{"before", "before.png"}, {"after", "after.png"}})["structuredContent"];
        check(changed["same"] == false && changed["different"] < 0.9, "the new box is not in the picture");
        good("invoke_editor_action", {{"id", "edit.undo"}});
        good("take_screenshot", {{"save_as", "undone.png"}});
        check(good("compare_screenshot", {{"before", "before.png"}, {"after", "undone.png"}})["structuredContent"]["same"] == true, "undo did not bring the picture back");
        good("take_screenshot", {{"save_as", "aside.png"}, {"from", {-400, 60, 0}}, {"yaw", 0}});
        check(good("compare_screenshot", {{"before", "before.png"}, {"after", "aside.png"}})["structuredContent"]["same"] == false, "the camera did not move");
        check(good("get_status")["structuredContent"]["editor"]["camera"]["place"] == place, "the camera of the user moved");
        check(good("take_screenshot", {{"area", "window"}})["content"][1]["type"] == "image", "there is no picture of the window");
        check(good("list_editor_actions")["structuredContent"]["actions"].size() > 60, "commands are missing");
        check(call("invoke_editor_action", {{"id", "play.play"}})["isError"] == true, "the game starts without permission");
        check(call("invoke_editor_action", {{"id", "edit.paste"}})["isError"] == true, "the clipboard can be used");
        check(good("capture_frame_stats", {{"frames", 20}})["structuredContent"]["frames"] == 20, "frames are missing");
        good("apply_edits", {{"document_id", "editor"}, {"edits", {{{"op", "add_entity"}, {"classname", "light"}}}}});
        good("save_map", {{"document_id", "editor"}});
        check(good("get_status")["structuredContent"]["editor"]["modified"] == false, "the map was not saved");
        // The script of the open map, with its own undo steps, saved with the map.
        const std::string script = "game_manager\n{\n\tspawn\n\t{\n\t\twait 500\n\t\tglobalaccum 2 inc 1\n\t}\n}\n";
        good("compile_graph", {{"document_id", "editor"}, {"text", script}, {"in_editor", true}});
        check(good("simulate_event", {{"document_id", "editor"}, {"seconds", 2}})["structuredContent"]["shared_numbers"][2] == 1, "the script of the editor did not run");
        check(good("undo", {{"document_id", "editor"}, {"script", true}})["structuredContent"]["labels"][0] == "Script from MCP", "the script was not one undo step");
        check(good("import_script", {{"document_id", "editor"}})["structuredContent"]["node_count"] == 0, "undo did not reach the script");
        good("redo", {{"document_id", "editor"}, {"script", true}});
        check(good("get_status")["structuredContent"]["editor"]["modified"] == true, "the new script does not count as a change");
        check(!good("save_map", {{"document_id", "editor"}})["structuredContent"].contains("script_problem"), "the script was not saved");
        check(good("get_status")["structuredContent"]["editor"]["modified"] == false, "the script still counts as changed");
        check(call("save_map", {{"document_id", "editor"}, {"path", "../../outside.map"}})["isError"] == true, "it saves outside of the project");
        // The last byte ends the connection. The editor answers and hangs up.
        pipe.write({&mcp::end_of_input, 1});
        char c;
        while (pipe.read(&c, 1) > 0) {}
    };
    std::thread thread([&] {
        try {
            client();
        } catch (const std::exception& e) {
            failure = e.what();
        }
        done = true;
    });
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!done && std::chrono::steady_clock::now() < end) w.app->settle(0.02);
    const bool finished = done;
    if (!finished) w.app.reset(); // hangs up, so that the thread ends
    thread.join();
    CHECK(finished);
    CHECK(failure == "");
    if (!finished) return;
    CHECK(editor.document().content().entities.size() == 2);
    CHECK_FALSE(editor.modified());
    const auto saved = read_file(script_file_of(editor.path()), 10000);
    CHECK((saved && saved->find("globalaccum 2 inc 1") != std::string::npos));
    // Nobody else can listen under the same name.
    const auto second = listen_locally(name);
    REQUIRE_FALSE(second);
    CHECK(second.error().code == ErrorCode::conflict);
}

namespace {
// Types into the field that has the keyboard.
void type(Window& w, const std::string& text) {
    SDL_Event e{};
    e.type = SDL_EVENT_TEXT_INPUT;
    e.text.windowID = w.app->window_id();
    e.text.text = text.c_str();
    SDL_PushEvent(&e);
    w.app->settle(0.1);
}
} // namespace

namespace {
// Until the text and the nodes are in step, or the text waits for something.
void text_settle(Window& w) {
    ScriptSession& script = w.app->editor().script;
    for (int i = 0; i < 100; ++i) {
        w.app->settle(0.05);
        if (script.text.state() != ScriptText::State::waiting && !script.checking() && script.text.base_version() == script.document().version()) break;
        SDL_Delay(10);
    }
    w.app->settle(0.05);
}
void letters(Window& w, std::string_view text) {
    for (const char c : text) {
        if (c == '\n') w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
        else type(w, std::string(1, c));
    }
}
} // namespace

TEST_CASE("A script is written as text, and the nodes follow", "[window][script][text]") {
    Window w;
    Editor& editor = w.app->editor();
    ScriptPanel& panel = w.app->workbench().script();
    ScriptSession& script = editor.script;
    ScriptText& text = script.text;
    TextView& view = panel.text_view();
    REQUIRE(editor.edit("Gate", [](MapEdit& e) -> Status {
        const auto id = e.add_entity("script_mover");
        if (!id) return id.error();
        if (auto s = e.set_key(*id, "origin", "0 0 100"); !s) return s;
        if (auto s = e.set_key(*id, "targetname", "gate"); !s) return s;
        return e.set_key(*id, "scriptname", "gate");
    }));
    script_settle(w);
    w.app->workbench().actions().run("script.text");
    script_settle(w);
    text_settle(w);
    CHECK(editor.settings.script_view == "text");
    CHECK(view.active());
    CHECK(panel.focused());

    // Suggestions while typing: the name of the thing in the map, and what it can wait for.
    letters(w, "gat");
    REQUIRE(view.offers_open());
    CHECK(view.offers()[0].word == "gate");
    w.key(SDLK_TAB, SDL_SCANCODE_TAB);
    w.keep("out/text_name.png");
    CHECK(text.buffer.text().starts_with("gate"));
    if (text.buffer.text().find('{') == std::string::npos) letters(w, "\n{\n");
    letters(w, "spa");
    REQUIRE(view.offers_open());
    CHECK(view.offers()[0].word == "spawn");
    w.key(SDLK_TAB, SDL_SCANCODE_TAB);
    w.keep("out/text_event.png");
    if (text.buffer.line(text.buffer.line_of(text.caret.at)).find("spawn") != std::string_view::npos) letters(w, "\n{\n");
    letters(w, "wm_an");
    w.keep("out/text_offers.png");
    REQUIRE(view.offers_open());
    CHECK(view.offers()[0].word.starts_with("wm_announce"));
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    CHECK_FALSE(view.offers_open());
    CHECK(view.active());
    letters(w, "nounce \"The gate^1 opens");
    w.keep("out/text_args.png");
    CHECK(view.shown_args());
    w.key(SDLK_END, SDL_SCANCODE_END);
    letters(w, "\nwait 500");
    text_settle(w);
    INFO(text.buffer.text());
    CHECK(text.state() == ScriptText::State::in_step);
    REQUIRE(script.graph().nodes.size() == 3);
    CHECK(script.graph().nodes[1]->name == "wm_announce");
    CHECK(script.graph().nodes[2]->args == std::vector<std::string>{"500"});
    CHECK(panel.selection() == std::vector<NodeId>{script.graph().nodes[2]->id});

    // Undo takes the text and the nodes back together, and redo brings them again.
    const std::string written = text.buffer.text();
    const NodeId wait = script.graph().nodes[2]->id;
    const std::size_t map_steps = editor.document().history().position();
    for (int i = 0; i < 40 && script.graph().nodes.size() == 3; ++i) w.key(SDLK_Z, SDL_SCANCODE_Z, SDL_KMOD_LCTRL), text_settle(w);
    CHECK(script.graph().nodes.size() < 3);
    CHECK(editor.document().history().position() == map_steps);
    for (int i = 0; i < 40 && text.buffer.position() < text.buffer.steps(); ++i) w.key(SDLK_Y, SDL_SCANCODE_Y, SDL_KMOD_LCTRL), text_settle(w);
    CHECK(text.buffer.text() == written);
    REQUIRE(script.graph().find(wait));

    // Both, side by side: the node changes, and the text with it.
    panel.set_view(ScriptPanel::View::both);
    script_settle(w);
    text_settle(w);
    REQUIRE(script.edit("Wait longer", [&](Graph& g) { g.change(wait)->args = {"750"}; return Status{}; }));
    script_settle(w);
    text_settle(w);
    CHECK(text.buffer.text().find("wait 750") != std::string::npos);
    CHECK(text.buffer.text().find("wait 500") == std::string::npos);
    w.keep("out/text_both.png");
    // A click on a node shows its line, and one on a line its node.
    const NodeId say = script.graph().nodes[1]->id;
    w.click(panel.node_place(say));
    script_settle(w);
    CHECK(text.line_info(text.buffer.line_of(text.caret.at)).node == say);
    w.click(view.place_of(text.buffer.text().find("wait 750") + 2));
    CHECK(panel.selection() == std::vector<NodeId>{wait});
    CHECK(view.active());

    // Broken text waits, says why, and is not lost when the map is saved.
    w.key(SDLK_END, SDL_SCANCODE_END, SDL_KMOD_LCTRL);
    letters(w, "\ndoor");
    text_settle(w);
    CHECK(text.state() == ScriptText::State::broken);
    CHECK_FALSE(text.why().empty());
    CHECK(editor.modified());
    editor.save();
    script_settle(w);
    text_settle(w);
    CHECK(editor.modified());
    CHECK(text.buffer.text().find("door") != std::string::npos);
    w.keep("out/text_broken.png");
    // The nodes can change elsewhere meanwhile.
    REQUIRE(script.edit("Wait less", [&](Graph& g) { g.change(wait)->args = {"300"}; return Status{}; }));
    script_settle(w);
    text_settle(w);
    CHECK(text.buffer.text().find("wait 300") != std::string::npos);
    CHECK(text.buffer.text().find("door") != std::string::npos);
    letters(w, "\n"); // the brackets come by themselves
    text_settle(w);
    INFO(text.buffer.text());
    CHECK(text.state() == ScriptText::State::in_step);
    CHECK(script.graph().blocks.size() + script.graph().nodes.size() >= 3);

    // What was typed a moment ago is in the saved file.
    letters(w, "spawn\nwait 1234");
    editor.save();
    script_settle(w);
    text_settle(w);
    const auto file = read_file(script_file_of(editor.path()), 1 << 20);
    REQUIRE(file);
    CHECK(file->find("wait 1234") != std::string::npos);
    CHECK(file->find("wait 300") != std::string::npos);
    CHECK_FALSE(editor.modified());

    // A mistake is marked and repaired with one key.
    panel.set_view(ScriptPanel::View::text);
    w.app->settle(0.1);
    view.go_to_line(text.buffer.line_of(text.buffer.text().find("wait 1234")));
    view.take_keys();
    w.app->settle(0.1);
    w.key(SDLK_END, SDL_SCANCODE_END);
    letters(w, "\nwm_anounce \"Hello\"");
    text_settle(w);
    script_settle(w);
    w.keep("out/text_mistake.png");
    w.key(SDLK_PERIOD, SDL_SCANCODE_PERIOD, SDL_KMOD_LCTRL);
    script_settle(w);
    text_settle(w);
    CHECK(text.buffer.text().find("wm_announce Hello") != std::string::npos); // one word needs no quotes

    // Find.
    w.key(SDLK_H, SDL_SCANCODE_H, SDL_KMOD_LCTRL);
    w.app->settle(0.1);
    type(w, "wait");
    w.keep("out/text_find.png");
    CHECK(text.caret.any());
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    w.app->settle(0.1);
    // Lines move, are copied, commented and removed.
    view.take_keys();
    view.go_to_line(text.buffer.line_of(text.buffer.text().find("wait 1234")));
    w.app->settle(0.1);
    REQUIRE(view.active());
    const std::string before = text.buffer.text();
    w.key(SDLK_DOWN, SDL_SCANCODE_DOWN, SDL_KMOD_LALT);
    CHECK(text.buffer.text().find("wait 1234") > text.buffer.text().find("Hello"));
    w.key(SDLK_UP, SDL_SCANCODE_UP, SDL_KMOD_LALT);
    CHECK(text.buffer.text() == before);
    w.key(SDLK_SLASH, SDL_SCANCODE_SLASH, SDL_KMOD_LCTRL);
    CHECK(text.buffer.text().find("//") != std::string::npos);
    w.key(SDLK_SLASH, SDL_SCANCODE_SLASH, SDL_KMOD_LCTRL);
    CHECK(text.buffer.text() == before);
    w.key(SDLK_D, SDL_SCANCODE_D, SDL_KMOD_LCTRL);
    CHECK(text.buffer.text().size() > before.size());
    w.key(SDLK_K, SDL_SCANCODE_K, static_cast<SDL_Keymod>(SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT));
    CHECK(text.buffer.text() == before);
    text_settle(w);
    // The mouse selects, and the wheel of keys goes with Shift.
    const std::size_t word = text.buffer.text().find("1234");
    w.click(view.place_of(word));
    w.key(SDLK_END, SDL_SCANCODE_END, SDL_KMOD_LSHIFT);
    CHECK(text.caret.high() - text.caret.low() == 4);
    letters(w, "2000");
    text_settle(w);
    CHECK(text.buffer.text().find("wait 2000") != std::string::npos);
    // To the meaning of a name.
    letters(w, "\ntrigger gate open");
    text_settle(w);
    view.go_to_meaning(text.buffer.text().find("trigger gate") + 9);
    CHECK(text.buffer.line_of(text.caret.at) == 0);
    w.app->settle(0.1);

    // An If writes lines by itself. Changing them asks first.
    REQUIRE(script.edit("Number", [&](Graph& g) -> Status {
        g.variables.push_back({"count", "", 0, ""});
        GraphNode n;
        n.kind = NodeKind::flow, n.name = "branch", n.args = {"$count", "==", "2"}, n.x = 0, n.y = 900;
        const NodeId made = g.add(std::move(n));
        const NodeId first = [&] { for (const auto& e : g.nodes) if (e->kind == NodeKind::event) return e->id; return NodeId{0}; }();
        const auto next = g.next(first);
        g.disconnect(first, 0);
        if (auto s = g.connect({first, made, 0, 0}); !s) return s;
        return g.connect({made, next, 0, 0});
    }));
    script_settle(w);
    text_settle(w);
    const std::size_t made = text.buffer.text().find("abort_if");
    INFO(text.buffer.text());
    REQUIRE(made != std::string::npos);
    CHECK(text.line_info(text.buffer.line_of(made)).made);
    view.go_to_line(text.buffer.line_of(made));
    view.take_keys();
    w.app->settle(0.1);
    w.key(SDLK_END, SDL_SCANCODE_END);
    w.key(SDLK_BACKSPACE, SDL_SCANCODE_BACKSPACE);
    letters(w, "5");
    text_settle(w);
    CHECK(text.state() == ScriptText::State::owned);
    w.keep("out/text_owned.png");
    text.use_nodes();
    text_settle(w);
    CHECK(text.state() == ScriptText::State::in_step);
    CHECK(text.buffer.text().find("abort_if") == made);
}

TEST_CASE("A script is made with the mouse, tested, undone and saved", "[window][script]") {
    Window w;
    Editor& editor = w.app->editor();
    ScriptPanel& panel = w.app->workbench().script();
    ScriptSession& script = editor.script;
    REQUIRE(editor.edit("Lift", [](MapEdit& e) -> Status {
        const auto id = e.add_entity("script_mover");
        if (!id) return id.error();
        if (auto s = e.set_key(*id, "origin", "0 0 100"); !s) return s;
        return e.set_key(*id, "targetname", "lift");
    }));
    const ObjectId lift = editor.document().content().entities.back().id;
    editor.select({lift});

    // Right-click, Add script: it gets a name, and we choose what it waits for.
    w.app->workbench().actions().run("script.add");
    script_settle(w);
    CHECK(*editor.document().content().entities.back().find("scriptname") == "lift");
    type(w, "somebody uses");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    REQUIRE(script.graph().nodes.size() == 1);
    const NodeId event = script.graph().nodes[0]->id;
    CHECK(script.graph().nodes[0]->name == "activate");
    CHECK(script.graph().nodes[0]->block == "lift");
    CHECK(panel.focused());

    // Drag from the event into empty space, and search in plain words.
    const auto drag = [&](ImVec2 from, ImVec2 to) {
        w.mouse(from);
        w.mouse(from, SDL_BUTTON_LEFT, true);
        w.mouse({(from.x + to.x) / 2, (from.y + to.y) / 2});
        w.mouse(to);
        w.mouse(to, SDL_BUTTON_LEFT, false);
        script_settle(w);
    };
    const ImVec2 dot = panel.pin_place(event, 0, true);
    drag(dot, {dot.x, dot.y + 60});
    type(w, "tell everyone");
    w.keep("out/script_search.png");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    REQUIRE(script.graph().nodes.size() == 2);
    const NodeId say = script.graph().nodes[1]->id;
    CHECK(script.graph().nodes[1]->name == "wm_announce");
    CHECK(script.graph().next(event) == say);

    // Clicking the dot adds one in between.
    w.click(panel.pin_place(event, 0, true));
    script_settle(w);
    type(w, "wait");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    REQUIRE(script.graph().nodes.size() == 3);
    const NodeId wait = script.graph().nodes[2]->id;
    CHECK(script.graph().next(event) == wait);
    CHECK(script.graph().next(wait) == say);

    // A node is moved with the mouse, as one step.
    const float x = script.graph().find(say)->x;
    const std::size_t steps = script.document().history().position();
    const ImVec2 title = panel.node_place(say);
    drag(title, {title.x + 80, title.y});
    CHECK(script.graph().find(say)->x > x + 40);
    CHECK(script.document().history().position() == steps + 1);
    CHECK(script.checked().compiled.text.find("wait") != std::string::npos);
    // Ctrl+Z works on the script here, and not on the map.
    const std::size_t map_steps = editor.document().history().position();
    w.key(SDLK_Z, SDL_SCANCODE_Z, SDL_KMOD_LCTRL);
    CHECK(script.graph().find(say)->x == x);
    CHECK(editor.document().history().position() == map_steps);

    // Delete joins the rest.
    w.click(panel.node_place(wait));
    w.key(SDLK_DELETE, SDL_SCANCODE_DELETE);
    script_settle(w);
    CHECK(script.graph().nodes.size() == 2);
    CHECK(script.graph().next(event) == say);
    CHECK(editor.document().content().entities.back().id == lift);

    // The test run shows what players read.
    panel.test_run({{1000, "lift", "activate", "axis"}});
    panel.show_tab(1);
    script_settle(w);
    REQUIRE(panel.result());
    bool read = false;
    for (const SimStep& s : panel.result()->steps) read |= s.text.starts_with("Everyone reads");
    CHECK(read);
    w.keep("out/script_test.png");

    // Saved with the map, and there again when it is opened.
    editor.save();
    script_settle(w);
    CHECK_FALSE(editor.modified());
    const auto file = read_file(w.dir / "a.script", 1 << 20);
    REQUIRE(file);
    CHECK(file->find("activate") != std::string::npos);
    CHECK(std::filesystem::exists(w.dir / "a.script.graph"));
    editor.open(w.dir / "a.map");
    script_settle(w);
    CHECK(script.graph().nodes.size() == 2);
    CHECK(script.graph().find(say)->x == x);
    CHECK_FALSE(editor.modified());

    // Another program changes the file. We hear about it and can merge.
    w.dir.write("a.script", *file + "\ndoor\n{\n\tspawn\n\t{\n\t\twait 50\n\t}\n}\n");
    for (int i = 0; i < 60 && !script.outside(); ++i) w.app->settle(0.1), SDL_Delay(50);
    REQUIRE(script.outside());
    script.take_merged();
    CHECK(script.graph().nodes.size() == 4);
    script_settle(w);
    CHECK(script.checked().compiled.text.find("door") != std::string::npos);
}

TEST_CASE("Pictures of nodes that need the map", "[.][tour11]") {
    Window w(std::getenv("SPLINE_GAME"));
    const std::string folder = std::getenv("SPLINE_KEEP_PICTURES") ? std::getenv("SPLINE_KEEP_PICTURES") : "out";
    Editor& editor = w.app->editor();
    editor.new_map();
    editor.ready_room();
    w.app->workbench().show_script();
    script_settle(w);
    ScriptPanel& panel = w.app->workbench().script();
    panel.open_search("when a player spawns, wait 1 second, show a message Welcome to Hillside");
    script_settle(w);
    w.keep((folder + "/tour11_search.png").c_str());
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    REQUIRE(editor.script.graph().nodes.size() == 3);
    CHECK(editor.script.graph().nodes[0]->name == "player_spawned");
    panel.show_node(editor.script.graph().nodes[0]->id);
    script_settle(w);
    for (const GraphProblem& p : editor.script.checked().problems) std::printf("PROBLEM %s\n", p.message.c_str());
    w.keep((folder + "/tour11_nodes.png").c_str());
    // Saved, closed and opened again.
    editor.save(w.dir / "spawn.map");
    REQUIRE(w.app->settle(20));
    editor.new_map();
    editor.open(w.dir / "spawn.map");
    script_settle(w);
    REQUIRE(editor.script.graph().nodes.size() == 3);
    CHECK(editor.script.graph().nodes[0]->name == "player_spawned");
    panel.test_run({{1000, holder_name(editor.script.graph().nodes[0]->id), "trigger", holder_trigger}});
    panel.show_tab(1);
    script_settle(w);
    w.keep((folder + "/tour11_test.png").c_str());
    panel.open_search("in turns");
    script_settle(w);
    w.keep((folder + "/tour11_turns.png").c_str());
}

// Does what the frames on the screen ask for, as somebody who follows a lesson does.
static bool follow(Window& w, const char* picture = nullptr) {
    LessonPanel& learn = w.app->workbench().learn();
    ScriptPanel& panel = w.app->workbench().script();
    script_settle(w);
    for (int turn = 0; turn < 60 && learn.state().what != LessonState::Do::tryout; ++turn) {
        const LessonState before = learn.state();
        INFO(learn.lesson()->id << ", step " << before.step << ": " << before.text);
        const ImVec2 at = panel.hint_place();
        const bool dot = before.what == LessonState::Do::node, event = before.what == LessonState::Do::event;
        if (at.x <= 0 || at.y <= 0) {
            UNSCOPED_INFO("nothing is marked in " << learn.lesson()->id << ": " << before.text);
            return false;
        }
        if (picture && (turn < 5 || before.what == LessonState::Do::connect)) w.keep((std::string(picture) + "_" + std::to_string(turn) + ".png").c_str());
        if (dot || event) {
            w.click(at);
            script_settle(w);
            if (picture && turn < 4) w.keep((std::string(picture) + "_" + std::to_string(turn) + "_list.png").c_str());
            w.click(panel.hint_place()); // its row in the list
        } else if (before.what == LessonState::Do::whose || before.what == LessonState::Do::setting) {
            // The first click selects the node, then its setting has the frame.
            w.click(at);
            script_settle(w);
            w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
            learn.do_it();
        } else learn.do_it();
        script_settle(w);
        if (learn.state() == before) {
            UNSCOPED_INFO("stuck in " << learn.lesson()->id << ": " << before.text);
            if (picture) w.keep((std::string(picture) + "_stuck.png").c_str());
            return false;
        }
    }
    learn.try_it();
    script_settle(w);
    return learn.worked();
}

TEST_CASE("A lesson is followed with the mouse, and the own map comes back", "[window][learn]") {
    Window w;
    Editor& editor = w.app->editor();
    LessonPanel& learn = w.app->workbench().learn();
    REQUIRE(editor.lessons);
    w.dir.write("own.map", "{\n\"classname\" \"worldspawn\"\n\"message\" \"mine\"\n}\n");
    editor.open(w.dir / "own.map");
    script_settle(w);
    w.app->workbench().actions().run("help.learn");
    const Lesson& first = editor.lessons->all().front();
    learn.start(first);
    CHECK(editor.practicing());
    CHECK_FALSE(editor.modified());
    REQUIRE(follow(w));
    CHECK(editor.settings.lessons_done.contains(first.id));
    CHECK_FALSE(editor.modified()); // it can be left without a question
    // A step can be taken back, and the lesson notices.
    editor.undo_script();
    script_settle(w);
    CHECK(learn.state().what != LessonState::Do::tryout);
    editor.redo_script();
    script_settle(w);
    CHECK(learn.state().what == LessonState::Do::tryout);
    // Into the own map.
    const std::size_t nodes = editor.script.graph().nodes.size();
    learn.use_in_map();
    script_settle(w);
    script_settle(w);
    CHECK(editor.path() == w.dir / "own.map");
    CHECK_FALSE(editor.practicing());
    CHECK(editor.script.graph().nodes.size() == nodes);
    CHECK(editor.script.modified());
    editor.undo_script();
    CHECK(editor.script.graph().nodes.empty());
    CHECK(learn.lesson() == nullptr);
    // A changed practice map is a map like others.
    learn.start(first);
    script_settle(w);
    editor.ready_room();
    CHECK(editor.modified());
    // It is not thrown away without a question.
    const std::size_t things = editor.document().content().entities.size();
    learn.start(first);
    script_settle(w);
    CHECK(editor.document().content().entities.size() == things);
    learn.leave();
    script_settle(w);
    CHECK(editor.document().content().entities.size() == things);
    CHECK(editor.path().empty());
}

TEST_CASE("Every lesson can be followed on the screen", "[.][learnall]") {
    Window w(std::getenv("SPLINE_GAME"));
    Editor& editor = w.app->editor();
    LessonPanel& learn = w.app->workbench().learn();
    const char* folder = std::getenv("SPLINE_KEEP_PICTURES");
    const char* only = std::getenv("SPLINE_LESSON");
    REQUIRE(editor.lessons);
    w.app->workbench().show_learn();
    int done = 0;
    for (const Lesson& lesson : editor.lessons->all()) {
        if (only && lesson.id != only) continue;
        learn.start(lesson);
        const bool good = follow(w, folder && (only || done == 0) ? (std::string(folder) + "/" + lesson.id).c_str() : nullptr);
        if (folder && (only || !good || done % 20 == 0)) w.keep((std::string(folder) + "/" + lesson.id + "_end.png").c_str());
        INFO(lesson.id);
        CHECK(good);
        ++done;
    }
    learn.list();
    script_settle(w);
    if (folder) w.keep((std::string(folder) + "/list.png").c_str());
    std::printf("%d lessons\n", done);
}

TEST_CASE("The real game runs the script of every lesson", "[.][reallessons]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER"), *only = std::getenv("SPLINE_LESSON");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "reallessons";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    REQUIRE(editor.open_practice());
    REQUIRE(editor.edit("Helpers of the test", [&](MapEdit& e) -> Status {
        const auto id = e.add_entity("info_notnull");
        if (!id) return id.error();
        if (auto s = e.set_key(*id, "origin", "0 0 64"); !s) return s;
        return e.set_key(*id, "scriptname", "driver0");
    }));
    REQUIRE(w.app->settle(60));
    const std::filesystem::path maps = home / "etmain/maps";

    struct Job {
        const Lesson* lesson = nullptr;
        std::string text, name, output, missing;
        std::vector<std::string> wanted; // actions, as the game writes them
        int seconds = 0;
        bool old = false;
    };
    const MapNames names = MapNames::from(editor.document().content());
    const ScriptCatalogue& catalogue = *editor.script.catalogue;
    std::vector<Job> jobs;
    const auto words_of = [](const std::string& text) {
        std::string out;
        for (const std::string& word : split_script_words(text)) out += (out.empty() ? "" : " ") + ascii_lower(word);
        return out;
    };
    for (const Lesson& lesson : editor.lessons->all()) {
        if (only && lesson.id != only) continue;
        auto graph = lesson_end(lesson, catalogue);
        REQUIRE(graph);
        Job job;
        job.lesson = &lesson;
        for (const Graph::NodePtr& n : graph->nodes) {
            if (const ActionInfo* a = n->kind == NodeKind::action ? catalogue.action(n->name) : nullptr; a && !a->legacy) job.old = true;
        }
        if (job.old) continue; // only for the original game
        // Nobody plays here. So the events come from a script instead of players.
        std::vector<SimEvent> events = lesson_events(lesson, look_at(lesson, *graph, catalogue));
        // These come by themselves.
        const bool clock = lesson.id == "m_every" || lesson.id == "m_after" || lesson.id == "m_number";
        if (clock) std::erase_if(events, [](const SimEvent& e) { return e.param == holder_trigger; });
        std::string driver;
        int before = 0, count = 0;
        for (SimEvent& e : events) {
            const std::string number = std::to_string(count++);
            if (!iequals(e.event, "trigger")) {
                for (const Graph::NodePtr& n : graph->nodes) {
                    if (n->kind != NodeKind::event || !iequals(n->block, e.block) || !iequals(n->name, e.event)) continue;
                    GraphNode* c = graph->change(n->id);
                    c->name = "trigger", c->args = {"try" + number};
                    e.event = "trigger", e.param = "try" + number;
                    break;
                }
                for (int k = 0; k < count - 1 && !iequals(e.event, "trigger"); ++k) {
                    if (iequals(events[static_cast<std::size_t>(k)].block, e.block)) e = {e.time, e.block, "trigger", events[static_cast<std::size_t>(k)].param};
                }
            }
            const int time = e.time + 1000;
            driver += "\t\twait " + std::to_string(std::max(time - before, 50)) + "\n\t\ttrigger " + e.block + " " + e.param + "\n";
            before = time, e.time = time;
        }
        // The same way that a map goes into the game.
        editor.script.document().replace(*graph);
        editor.script.changed();
        script_settle(w);
        w.app->workbench().actions().run("play.compile");
        for (int i = 0; i < 20 && play.busy(); ++i) w.app->settle(10);
        INFO(lesson.id);
        REQUIRE(play.good());
        const auto written = read_file(maps / "untitled.script", 1 << 22);
        const CompiledGraph compiled = compile_graph(*graph, catalogue, GameKind::etlegacy);
        job.text = (written ? *written : std::string()) + "\ndriver0\n{\n\tspawn\n\t{\n" + driver + "\t}\n}\n";
        SimOptions options;
        options.with.catalogue = &catalogue, options.with.map = &names;
        options.events = events;
        options.end = before + 60000, options.max_steps = 3000;
        options.cvars = {{"g_gametype", 2}};
        options.warmup = true; // the match does not begin without players
        std::set<std::string> known;
        for (const SimStep& s : simulate_script(compiled.script, options).steps) {
            if (s.kind != SimStep::Kind::action || s.time > before + (clock ? 62000 : 14000)) continue;
            job.seconds = s.time / 1000;
            if (known.insert(words_of(s.text)).second) job.wanted.push_back(words_of(s.text));
        }
        job.name = "l" + std::to_string(jobs.size());
        std::filesystem::copy_file(maps / "untitled.bsp", maps / (job.name + ".bsp"), std::filesystem::copy_options::overwrite_existing);
        REQUIRE(save_file(maps / (job.name + ".script"), job.text, {.backups = 0}));
        jobs.push_back(std::move(job));
    }
    std::printf("%zu lessons\n", jobs.size());
    profile.executable = path_from_utf8(server);
    const auto look = [&](Job& job) {
        std::set<std::string> ran;
        const std::string_view mark = "GScript Action: ";
        for (std::size_t at = job.output.find(mark); at != std::string::npos; at = job.output.find(mark, at + 1)) {
            std::string line = job.output.substr(at + mark.size(), job.output.find('\n', at) - at - mark.size());
            for (std::size_t c = line.find('^'); c != std::string::npos && c + 1 < line.size(); c = line.find('^', c)) line.erase(c, 2);
            ran.insert(words_of(line));
        }
        job.missing.clear();
        for (const std::string& s : job.wanted) {
            // Which way chance goes is not known. The game writes keys without brackets.
            if (job.lesson->id == "f_random" && (s.find("heads") != std::string::npos || s == "resetscript")) continue;
            std::string plain = s;
            std::erase_if(plain, [](char c) { return c == '{' || c == '}'; });
            if (!ran.contains(s) && !ran.contains(words_of(plain))) job.missing += "    " + s + "\n";
        }
        return job.missing.empty();
    };
    std::atomic<std::size_t> next = 0;
    const auto work = [&](int worker) {
        for (std::size_t i = next++; i < jobs.size(); i = next++) {
            Job& job = jobs[i];
            auto command = launch_command(profile, job.name, home, editor.settings.play);
            if (!command) continue;
            command->hidden = true;
            auto& a = command->arguments;
            a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "net_port", std::to_string(28100 + worker), "+set", "sv_advert", "0", "+set", "g_scriptDebug", "1", "+set", "developer", "1", "+set", "g_gametype", "2"});
            for (int run = 0; run < 25; ++run) {
                job.output.clear();
                const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(job.seconds + 25);
                auto due = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                static_cast<void>(run_process(*command, [&](std::string_view text) { job.output += text; }, [&] {
                    const auto now = std::chrono::steady_clock::now();
                    if (now < due) return false;
                    due = now + std::chrono::milliseconds(500);
                    return now > end || look(job);
                }));
                if (job.output.find("GScript Action") != std::string::npos && job.output.find("Received signal 11") == std::string::npos) break;
                if (job.output.find("G_Script") != std::string::npos && job.output.find("rror") != std::string::npos && run > 2) break;
            }
        }
    };
    std::vector<std::thread> workers;
    for (int i = 0; i < 6; ++i) workers.emplace_back(work, i);
    for (std::thread& t : workers) t.join();
    int good = 0;
    for (Job& job : jobs) {
        const bool ok = look(job) && job.output.find("Received signal 11") == std::string::npos;
        good += ok;
        if (!ok) {
            std::printf("BAD %s %s\n%s", job.name.c_str(), job.lesson->id.c_str(), job.missing.c_str());
            static_cast<void>(save_file(path_from_utf8(folder) / (job.lesson->id + ".txt"), job.output + "\n\n" + job.text, {.backups = 0}));
        }
        // What the game itself complains about.
        for (std::size_t at = 0; at < job.output.size();) {
            const std::size_t end = std::min(job.output.find('\n', at), job.output.size());
            const std::string line = ascii_lower(job.output.substr(at, end - at));
            if (line.find("g_script") != std::string::npos && line.find("error") != std::string::npos) std::printf("  %s: %s\n", job.lesson->id.c_str(), line.c_str());
            at = end + 1;
        }
        CHECK(ok);
    }
    std::printf("%d of %zu\n", good, jobs.size());
}

TEST_CASE("The practice map is compiled for a look in the game", "[.][practicelook]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    editor.settings.profiles[0].home_path = path_from_utf8(folder) / "home";
    if (const char* texture = std::getenv("SPLINE_TEXTURE")) editor.use_texture(texture);
    if (const char* map = std::getenv("SPLINE_MAP")) editor.open(path_from_utf8(map));
    else REQUIRE(editor.open_practice());
    REQUIRE(w.app->settle(60));
    for (int i = 0; i < 100 && !editor.assets; ++i) w.app->settle(1);
    w.app->settle(5);
    for (const Problem& p : editor.problems()) std::printf("PROBLEM %s%s\n", p.text.c_str(), p.fix != Fix::none ? " (fix)" : "");
    if (std::getenv("SPLINE_FIX")) editor.fix_all();
    REQUIRE(w.app->settle(60));
    w.app->workbench().views().frame_all();
    w.app->settle(2);
    w.keep((std::string(folder) + "/editor.png").c_str());
    if (const char* save = std::getenv("SPLINE_SAVE")) editor.save(path_from_utf8(save), true);
    w.app->settle(5);
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && play.busy(); ++i) w.app->settle(10);
    REQUIRE(play.good());
}

TEST_CASE("Pictures of coloured messages", "[.][tour13]") {
    Window w(std::getenv("SPLINE_GAME"));
    const std::string folder = std::getenv("SPLINE_KEEP_PICTURES") ? std::getenv("SPLINE_KEEP_PICTURES") : "out";
    Editor& editor = w.app->editor();
    ScriptPanel& panel = w.app->workbench().script();
    editor.new_map();
    editor.ready_room();
    NodeId message = 0;
    REQUIRE(editor.script.edit("Script", [&](Graph& g) {
        add_script_text(g, "game_manager\n{\n\tspawn\n\t{\n\t\twait 1000\n\t\twm_announce \"^1Allies ^7have the ^6secret ^4documents^7!\"\n\t\twait 1000\n\t\twm_announce \"No colour here\"\n\t}\n}\n");
        for (const auto& n : g.nodes) if (n->name == "wm_announce" && !message) message = n->id;
        return Status{};
    }));
    w.app->workbench().show_script();
    script_settle(w);
    panel.show_node(message);
    panel.test_run({});
    script_settle(w);
    w.keep((folder + "/colors.png").c_str());
    editor.select({editor.document().content().entities[1].id});
    w.app->workbench().actions().run("script.objective");
    script_settle(w);
    w.keep((folder + "/objective.png").c_str());
}

TEST_CASE("Pictures of the easier script window", "[.][tour12]") {
    Window w(std::getenv("SPLINE_GAME"));
    const std::string folder = std::getenv("SPLINE_KEEP_PICTURES") ? std::getenv("SPLINE_KEEP_PICTURES") : "out";
    Editor& editor = w.app->editor();
    ScriptPanel& panel = w.app->workbench().script();
    editor.new_map();
    w.app->workbench().show_script();
    script_settle(w);
    w.keep((folder + "/tour12_empty.png").c_str());
    w.app->workbench().actions().run("help.learn");
    script_settle(w);
    w.keep((folder + "/tour12_lessons.png").c_str());
    panel.open_search("");
    script_settle(w);
    w.keep((folder + "/tour12_list.png").c_str());
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    if (const char* map = std::getenv("SPLINE_MAP")) {
        editor.open(path_from_utf8(map));
        script_settle(w);
        w.app->workbench().show_script();
        script_settle(w);
        w.keep((folder + "/tour12_map.png").c_str());
        for (const GraphProblem& p : editor.script.checked().problems) std::printf("PROBLEM %s | %s\n", p.message.c_str(), fix_label(p).c_str());
        for (const GraphProblem& p : std::vector<GraphProblem>(editor.script.checked().problems)) {
            if (p.message.find("list of objectives") != std::string::npos) panel.repair(p);
        }
        script_settle(w);
        w.keep((folder + "/tour12_repaired.png").c_str());
        std::printf("%s\n", editor.script.checked().compiled.text.c_str());
    }
}

TEST_CASE("Pictures of the script window", "[.][script-tour]") {
    Window w("C:/Program Files (x86)/ETLegacy32");
    Editor& editor = w.app->editor();
    const char* refs = std::getenv("SPLINE_REFS");
    if (!refs) SKIP("SPLINE_REFS is not set");
    w.dir.write("a.script", *read_file(path_from_utf8(std::string(refs) + "/etlegacy/etmain/maps/goldrush.script"), 1 << 22));
    editor.open(w.dir / "a.map");
    w.app->workbench().show_script();
    script_settle(w);
    ScriptPanel& panel = w.app->workbench().script();
    for (int i = 0; i < 3; ++i) w.app->draw_frame(1, 0.016f);
    w.keep("out/tour_script1.png");
    for (const auto& n : editor.script.graph().nodes) {
        if (n->name == "trigger" && n->kind == NodeKind::action) {
            panel.show_node(n->id);
            break;
        }
    }
    script_settle(w);
    w.keep("out/tour_script2.png");
    panel.test_run({{3000, "game_manager", "trigger", "allies_steal_tank"}});
    panel.show_tab(1);
    script_settle(w);
    w.keep("out/tour_script4.png");
    panel.show_tab(2);
    script_settle(w);
    w.keep("out/tour_script5.png");
    panel.open_search("dynamite is planted");
    script_settle(w);
    w.keep("out/tour_script3.png");
}

TEST_CASE("An objective is added, undone and done again in the map and the script", "[window][script]") {
    Window w;
    Editor& editor = w.app->editor();
    w.app->workbench().actions().run("script.objective");
    script_settle(w);
    w.keep("out/objective.png");
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    const std::size_t before = editor.document().content().entities.size();
    TemplateOptions options;
    options.id = "vehicle", options.name = "Truck", options.place = {0, -200, -64};
    REQUIRE(editor.add_objective(options));
    script_settle(w);
    const std::size_t nodes = editor.script.graph().nodes.size(), entities = editor.document().content().entities.size();
    CHECK(nodes > 10);
    CHECK(entities > before + 5);
    editor.undo();
    CHECK(editor.script.graph().nodes.empty());
    CHECK(editor.document().content().entities.size() == before);
    editor.redo_script();
    CHECK(editor.script.graph().nodes.size() == nodes);
    CHECK(editor.document().content().entities.size() == entities);
    w.app->workbench().show_script();
    script_settle(w);
    w.app->workbench().script().frame_all();
    script_settle(w);
    w.keep("out/objective_script.png");
}

TEST_CASE("The real game runs the ready-made objectives", "[.][realscript]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "realscript";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    // A larger room, so that everything has its place.
    REQUIRE(editor.edit("Larger", [&](MapEdit& e) -> Status {
        std::vector<ObjectId> room;
        for (const PrimitivePtr& p : editor.document().content().entities[0].primitives) room.push_back(p->id);
        for (const Entity& entity : editor.document().content().entities) {
            if (iequals(entity.classname(), "func_group")) room.push_back(entity.id);
        }
        if (auto s = resize(editor.document(), e, room, 0, true, 1600, false); !s) return s;
        return resize(editor.document(), e, room, 1, true, 1400, false);
    }));
    int row = 0;
    const char* only = std::getenv("SPLINE_OBJECTIVE"); // one of them alone, to find out which one is wrong
    for (const TemplateInfo& t : script_templates()) {
        if (only && t.id != only) continue;
        TemplateOptions options;
        options.id = t.id, options.name = t.subject;
        options.place = {500.0 + (row % 2) * 700, -100.0 + (row / 2) * 420, 0};
        ++row;
        INFO(t.id);
        REQUIRE(editor.add_objective(options));
    }
    // What players would do, one after the other.
    if (!only) REQUIRE(editor.script.edit("Try it", [](Graph& g) {
        std::string beside; // somebody walks beside the truck
        for (int i = 0; i < 18; ++i) beside += (i ? "\t\t" : "") + std::string("trigger truck_1 near\n\t\twait 1000\n");
        add_script_text(g, std::string("game_manager\n{\n\ttrigger try\n\t{\n\t\twait 2000\n\t\tsetglobalfog 0 1000 ( 0.5 0.5 0.5 ) 4096\n\t\twait 1100\n\t\tsetglobalfog 1 1000\n\t\talertentity old_wall_1\n\t\ttrigger forward_flag_1 allied_capture\n\t\ttrigger forward_flag_1 allied_capture\n\t\ttrigger forward_flag_1 axis_capture\n"
                           "\t\ttrigger bridge_1 \"built final\"\n\t\t") + beside + "\t\ttrigger game_manager allies_objective_done\n\t\twait 1000\n\t}\n}\nhelper\n{\n\tspawn\n\t{\n\t\twait 1000\n\t\ttrigger game_manager try\n\t}\n}\n");
        return Status{};
    }));
    if (!only) REQUIRE(editor.edit("Helper", [&](MapEdit& e) -> Status {
        const auto id = e.add_entity("info_notnull");
        if (!id) return id.error();
        if (auto s = e.set_key(*id, "origin", "0 0 64"); !s) return s;
        return e.set_key(*id, "scriptname", "helper");
    }));
    script_settle(w);
    for (const GraphProblem& p : editor.script.checked().problems) std::printf("PROBLEM %s %s\n", p.message.c_str(), p.hint.c_str());
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && play.busy(); ++i) w.app->settle(10);
    for (const std::string& line : play.log()) std::printf("%s\n", line.c_str());
    INFO(play.verdict());
    REQUIRE(play.good());
    CHECK(std::filesystem::exists(home / "etmain/maps/untitled.script"));
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "g_scriptDebug", "1", "+set", "developer", "1"});
    // Another map in its place, to see what the game does on its own.
    if (const char* other = std::getenv("SPLINE_OTHER_MAP")) std::replace(a.begin(), a.end(), std::string("untitled"), std::string(other));
    std::string output;
    // CON_Show in con_win32.c of this server often crashes when the output is a pipe instead of a window,
    // also with maps of the game: with a message, or without a word before the map has started.
    const auto lived = [&] { return output.find("Received signal 11") == std::string::npos && output.find("Game Initialization completed") != std::string::npos; };
    for (int run = 0; run < 25; ++run) {
        output.clear();
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(only ? 8 : 35);
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
        std::printf("---- the game\n%s\n", output.c_str());
        if (lived()) break;
    }
    CHECK(lived());
    if (!only && !std::getenv("SPLINE_OTHER_MAP")) {
        CHECK(output.find("GScript Action: setglobalfog 1 1000") != std::string::npos);
        CHECK(output.find("GScript Event: trigger arrived") != std::string::npos); // the truck arrived
    }
}

TEST_CASE("A truck gets its way with a few clicks, and another one later", "[window][vehicle]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    REQUIRE(editor.edit("Floor", [&](MapEdit& e) -> Status {
        ShapeSpec spec;
        spec.box = {{-1500, -1500, -16}, {1500, 1500, 0}};
        const auto made = add_shape(editor.document(), e, spec, {"common/caulk", "common/caulk", "common/caulk"});
        return made ? Status() : Status(made.error());
    }));
    editor.select({});
    w.look({0, -200, 2200}, 90, -89);
    w.run("tool.vehicle");
    script_settle(w);
    const std::size_t before = editor.document().content().entities.size();
    w.click(w.at({-600, -400, 0}));
    CHECK_FALSE(w.tools().vehicle.ready());
    w.click(w.at({400, -400, 0}));
    w.click(w.at({400, 400, 0}));
    REQUIRE(w.tools().vehicle.corners().size() == 3);
    CHECK(w.tools().vehicle.ready());
    for (const Vec3& c : w.tools().vehicle.corners()) CHECK(std::abs(c.z) < 0.01);
    w.mouse(w.at({0, 300, 0}));
    w.keep("out/vehicle_tool.png");
    // Undo takes the last point back and not the floor.
    w.run("edit.undo");
    CHECK(w.tools().vehicle.corners().size() == 2);
    w.click(w.at({400, 500, 0}));
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    CHECK(w.tools().tool() == Tool::select);
    const auto find = [&]() -> std::optional<Vehicle> {
        for (const Entity& e : editor.document().content().entities) if (e.find("_vehicle")) return find_vehicle(editor.document().content(), e.id);
        return std::nullopt;
    };
    auto truck = find();
    REQUIRE(truck);
    CHECK(truck->corners.size() == 3);
    CHECK(editor.selection().size() == truck->objects.size() + 1); // and the rules of the match
    CHECK(find_vehicle_drive(editor.script.graph(), truck->base)->legs > 3);
    // It is one thing in the scene and not three blocks.
    CHECK(editor.scene().find(truck->body));
    for (const Entity& e : editor.document().content().entities) if (e.id == truck->body) for (const auto& p : e.primitives) CHECK_FALSE(editor.scene().find(p->id));
    w.keep("out/vehicle_made.png");
    // The way again: one point is dragged, and one comes between.
    editor.select({truck->body});
    script_settle(w);
    w.tools().change_vehicle(*truck);
    script_settle(w);
    w.drag(w.at({400, -400, 0}), w.at({704, -600, 0}));
    CHECK(length(w.tools().vehicle.corners()[1] - Vec3{704, -600, 0}) < 12);
    w.drag(w.at({40, -504, 0}), w.at({0, -100, 0}));
    CHECK(w.tools().vehicle.corners().size() == 4);
    w.keep("out/vehicle_change.png");
    const std::size_t legs = find_vehicle_drive(editor.script.graph(), truck->base)->legs;
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    truck = find();
    REQUIRE(truck);
    CHECK(truck->corners.size() == 4);
    CHECK(find_vehicle_drive(editor.script.graph(), truck->base)->legs > legs);
    editor.undo();
    CHECK(find()->corners.size() == 3);
    CHECK(find_vehicle_drive(editor.script.graph(), truck->base)->legs == legs);
    editor.undo();
    CHECK_FALSE(find());
    CHECK(editor.document().content().entities.size() == before);
    // Escape leaves the tool, and the points of a new way are still there afterwards.
    w.run("tool.vehicle");
    w.click(w.at({-600, -400, 0}));
    w.key(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
    CHECK(w.tools().tool() == Tool::select);
    w.run("tool.vehicle");
    CHECK(w.tools().vehicle.corners().size() == 1);
}

TEST_CASE("A roadblock and gold come with one click each, and the truck becomes a tank", "[window][vehicle]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    REQUIRE(editor.edit("Floor", [&](MapEdit& e) -> Status {
        ShapeSpec spec;
        spec.box = {{-1500, -1500, -16}, {1500, 1500, 0}};
        const auto made = add_shape(editor.document(), e, spec, {"common/caulk", "common/caulk", "common/caulk"});
        return made ? Status() : Status(made.error());
    }));
    editor.select({});
    w.look({0, -200, 2200}, 90, -89);
    const auto find = [&]() -> std::optional<Vehicle> {
        for (const Entity& e : editor.document().content().entities) if (e.find("_vehicle")) return find_vehicle(editor.document().content(), e.id);
        return std::nullopt;
    };
    // Without a vehicle the tools say what is missing, and change nothing.
    const std::size_t before = editor.document().content().entities.size();
    w.run("tool.roadblock");
    w.click(w.at({0, 0, 0}));
    CHECK(editor.document().content().entities.size() == before);
    CHECK(w.tools().vehicle_extra.hint().find("first") != std::string::npos);
    w.run("tool.vehicle");
    for (const Vec3 p : {Vec3{-900, -400, 0}, Vec3{700, -400, 0}, Vec3{700, 700, 0}}) w.click(w.at(p));
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    REQUIRE(find());
    CHECK(find()->health == 1050); // can be damaged, unless somebody says no
    w.run("tool.roadblock");
    w.mouse(w.at({200, -360, 0}));
    w.keep("out/roadblock_tool.png");
    w.click(w.at({200, -360, 0}));
    script_settle(w);
    REQUIRE(find()->blocks.size() == 1);
    CHECK(length(find()->blocks[0].at - Vec3{200, -400, 0}) < 16);
    CHECK(w.tools().tool() == Tool::roadblock);
    w.click(w.at({-880, -400, 0})); // too close to the start
    CHECK(find()->blocks.size() == 1);
    w.run("tool.cargo");
    w.mouse(w.at({-600, 500, 0}));
    w.keep("out/gold_tool.png");
    w.click(w.at({-600, 500, 0}));
    script_settle(w);
    CHECK(w.tools().tool() == Tool::select);
    REQUIRE(find()->crates == 2);
    CHECK(find_vehicle_drive(editor.script.graph(), find()->base)->crates == 2);
    editor.select({find()->body});
    script_settle(w);
    w.keep("out/vehicle_panel.png");
    // One step back for each.
    editor.undo();
    CHECK(find()->crates == 0);
    CHECK(find()->blocks.size() == 1);
    // As a tank, through the tool: the way, the roadblock and the script stay.
    w.tools().change_vehicle(*find());
    w.tools().vehicle.options.vehicle = "churchill";
    script_settle(w);
    w.keep("out/vehicle_as_tank.png");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    REQUIRE(find());
    CHECK(std::string(find()->kind->id) == "churchill");
    CHECK(find()->health == 1200);
    CHECK(find()->blocks.size() == 1);
    CHECK(w.tools().vehicle.options.vehicle == "truck"); // of the next one
    for (const auto& p : editor.script.checked().problems) {
        UNSCOPED_INFO(p.message);
        CHECK(p.severity != Severity::error);
    }
    editor.undo();
    CHECK(std::string(find()->kind->id) == "truck");
}

TEST_CASE("The real game drives the vehicles", "[.][realtruck]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "realtruck";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    REQUIRE(editor.edit("Larger", [&](MapEdit& e) -> Status {
        std::vector<ObjectId> room;
        for (const PrimitivePtr& p : editor.document().content().entities[0].primitives) room.push_back(p->id);
        for (const Entity& entity : editor.document().content().entities) if (iequals(entity.classname(), "func_group")) room.push_back(entity.id);
        for (int axis = 0; axis < 2; ++axis) if (auto s = resize(editor.document(), e, room, axis, true, 2400, false); !s) return s;
        return resize(editor.document(), e, room, 2, true, 300, false);
    }));
    const char* kind = std::getenv("SPLINE_VEHICLE");
    TemplateOptions o;
    o.id = "vehicle", o.name = "Truck", o.vehicle = kind ? kind : "truck", o.route = {{300, 300, 0}, {1500, 300, 0}, {1500, 1500, 0}};
    const bool full = std::getenv("SPLINE_FULL"); // damaged and repaired, a roadblock, and gold in the truck
    if (full) o.vehicle_health = find_vehicle_kind(o.vehicle)->health;
    REQUIRE(editor.add_objective(o));
    if (full) {
        const auto vehicle = [&] {
            for (const Entity& e : editor.document().content().entities) if (e.find("_vehicle")) return *find_vehicle(editor.document().content(), e.id);
            return Vehicle{};
        };
        RoadblockSpec wall;
        wall.base = "roadblock_1", wall.at = {1500, 1100, 0};
        REQUIRE(editor.edit_vehicle("Roadblock", [&](const VehicleWork& x) { const auto r = block_vehicle(x, vehicle(), wall); return r ? Status() : Status(r.error()); }));
        if (o.vehicle == "truck") REQUIRE(editor.edit_vehicle("Gold", [&](const VehicleWork& x) { return load_vehicle(x, vehicle(), 2, {600, 700, 0}, "Gold Crate"); }));
    }
    // Stands in for a player: near for a while, then away, then near again.
    if (full) REQUIRE(editor.script.edit("Try it", [&](Graph& g) {
        std::string t = "helper\n{\n\tspawn\n\t{\n\t\twait 2000\n";
        for (int i = 0; i < 28; ++i) {
            if (i == 1) t += "\t\tconstruct roadblock_1\n";
            if (i == 1 && o.vehicle == "truck") t += "\t\ttrigger truck_1 load\n";
            if (i == 2 && o.vehicle == "truck") t += "\t\ttrigger truck_1 load\n";
            if (i == 5) t += "\t\tkill truck_1\n";
            if (i == 9) t += "\t\tconstruct truck_1_repair\n";
            if (i == 20) t += "\t\talertentity bang\n";
            t += "\t\ttrigger truck_1 near\n\t\twait 1000\n";
        }
        add_script_text(g, t + "\t}\n}\n");
        return Status{};
    }));
    else REQUIRE(editor.script.edit("Try it", [](Graph& g) {
        std::string t = "helper\n{\n\tspawn\n\t{\n\t\twait 2000\n";
        for (int i = 0; i < 26; ++i) t += i == 6 ? "\t\twait 6000\n\t\tsetglobalfog 1 1000\n" : "\t\ttrigger truck_1_area near_now\n\t\twait 1000\n";
        add_script_text(g, t + "\t}\n}\ntruck_1_area\n{\n\ttrigger near_now\n\t{\n\t\ttrigger truck_1 near\n\t}\n}\n");
        return Status{};
    }));
    REQUIRE(editor.edit("Helper", [&](MapEdit& e) -> Status {
        const auto id = e.add_entity("info_notnull");
        if (!id) return id.error();
        if (auto s = e.set_key(*id, "origin", "0 0 64"); !s) return s;
        return e.set_key(*id, "scriptname", "helper");
    }));
    script_settle(w);
    for (const GraphProblem& p : editor.script.checked().problems) std::printf("PROBLEM %s %s\n", p.message.c_str(), p.hint.c_str());
    // Only dynamite of a player breaks a roadblock. Here an explosion of the map does, so any explosive may.
    // With "kill" the game would send no event, see G_Damage in g_combat.c.
    if (full) REQUIRE(editor.edit("Bang", [&](MapEdit& e) -> Status {
        const auto id = e.add_entity("target_effect");
        if (!id) return id.error();
        for (const auto& [key, value] : {std::pair{"origin", "1500 1100 80"}, {"targetname", "bang"}, {"spawnflags", "2"}, {"dmg", "400"}}) if (auto s = e.set_key(*id, key, value); !s) return s;
        for (const Entity& x : editor.document().content().entities) if (const std::string* t = x.find("targetname"); t && *t == "roadblock_1") return e.set_key(x.id, "constructible_weaponclass", "1");
        return {};
    }));
    script_settle(w);
    w.app->settle(20);
    w.look({60, -100, 330}, 45, -32);
    w.app->settle(10);
    w.keep((std::string(folder) + "/truck1.png").c_str());
    editor.select({});
    w.look({330, 20, 130}, 70, -12);
    w.app->settle(10);
    w.keep((std::string(folder) + "/truck2.png").c_str());
    if (full) {
        w.look({130, 180, 190}, 38, -30);
        w.app->settle(10);
        w.keep((std::string(folder) + "/truck3.png").c_str());
        w.look({1230, 780, 190}, 48, -20);
        w.app->settle(10);
        w.keep((std::string(folder) + "/truck4.png").c_str());
        w.look({330, 480, 170}, 40, -25);
        w.app->settle(10);
        w.keep((std::string(folder) + "/truck5.png").c_str());
    }
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && play.busy(); ++i) w.app->settle(10);
    INFO(play.verdict());
    REQUIRE(play.good());
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "g_scriptDebug", "1", "+set", "developer", "1"});
    std::string output;
    // CON_Show in con_win32.c of this server often crashes when the output is a pipe, see the test of the objectives.
    const auto lived = [&] { return output.find("Received signal 11") == std::string::npos && output.find("Game Initialization completed") != std::string::npos; };
    for (int run = 0; run < 25; ++run) {
        output.clear();
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(full ? 45 : 48);
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
        if (lived()) break;
    }
    std::printf("---- the game\n%s\n", output.c_str());
    CHECK(lived());
    CHECK(output.find("GScript Action: attachtotag truck_1") != std::string::npos);
    CHECK(output.find("truck_1_way3") != std::string::npos);
    if (full) for (const char* said : {"The Truck has been damaged!", "Axis built the Roadblock!", "A roadblock stops the Truck!", "Allies destroyed the Roadblock!"}) {
        INFO(said);
        CHECK(output.find(said) != std::string::npos);
    }
    CHECK(output.find("brought the Truck through") != std::string::npos);
}

TEST_CASE("Waypoints are generated, changed with the mouse, undone and saved", "[window][bots]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    BotSession& bots = editor.bots;
    BotTools& tool = w.tools().bots;
    editor.ready_room();
    w.app->settle(10);
    w.run("bots.generate");
    REQUIRE(w.app->settle(30));
    const std::size_t made = bots.data().nav.points.size();
    REQUIRE(made > 0);
    CHECK(bots.checked().problems.empty());
    w.run("tool.bots");
    w.app->workbench().bots().show_tab(0);
    w.look({0, 0, 120}, 40, -40);
    REQUIRE(w.app->settle(10));
    // Two new ones on the floor, linked with each other.
    tool.mode = BotMode::add;
    bots.select({});
    const auto floor_near = [&](Vec3 p) { // a place without a waypoint
        for (const Vec3 d : {Vec3{0, 0, 0}, Vec3{40, 0, 0}, Vec3{0, 40, 0}, Vec3{40, 40, 0}}) {
            const Vec3 at = p + d;
            if (std::none_of(bots.data().nav.points.begin(), bots.data().nav.points.end(), [&](const WaypointPtr& x) { return std::hypot(x->at().x - at.x, x->at().y - at.y) < 40; })) return at;
        }
        return p;
    };
    const Vec3 one = floor_near({90, 60, 0});
    w.click(w.at(one));
    REQUIRE(bots.data().nav.points.size() == made + 1);
    const Vec3 two = floor_near({150, 130, 0});
    w.click(w.at(two));
    REQUIRE(bots.data().nav.points.size() == made + 2);
    const WayId a = bots.data().nav.points[made]->id, b = bots.data().nav.points[made + 1]->id;
    CHECK(length(find_point(bots.data().nav, a)->at() - (one + Vec3{0, 0, 24})) < 6);
    CHECK(find_point(bots.data().nav, a)->linked(b));
    CHECK(find_point(bots.data().nav, b)->linked(a));
    // Moving one is one step.
    tool.mode = BotMode::select;
    const Vec3 from = find_point(bots.data().nav, b)->at();
    const auto steps = bots.document().history().size();
    w.drag(w.at(from), w.at(from + Vec3{32, -24, 0}));
    CHECK(length(find_point(bots.data().nav, b)->at() - (from + Vec3{32, -24, 0})) < 4);
    CHECK(bots.document().history().size() == steps + 1);
    // Escape takes a drag back.
    w.start_drag(w.at(find_point(bots.data().nav, b)->at()), w.at(from + Vec3{90, 0, 0}));
    w.run("edit.deselect");
    w.tools().cancel();
    w.mouse(w.at(from), SDL_BUTTON_LEFT, false);
    CHECK(length(find_point(bots.data().nav, b)->at() - (from + Vec3{32, -24, 0})) < 4);
    // A flag from the brush.
    tool.mode = BotMode::paint;
    tool.flag = nav::sneak;
    w.click(w.at(find_point(bots.data().nav, a)->at()));
    CHECK(find_point(bots.data().nav, a)->has(nav::sneak));
    // Undo and delete mean waypoints while this tool is chosen.
    w.run("edit.undo");
    CHECK_FALSE(find_point(bots.data().nav, a)->has(nav::sneak));
    tool.mode = BotMode::select;
    w.click(w.at(find_point(bots.data().nav, a)->at()));
    REQUIRE(bots.selection == std::vector<WayId>{a});
    const auto entities = editor.document().content().entities.size();
    w.run("edit.delete");
    CHECK_FALSE(find_point(bots.data().nav, a));
    CHECK(editor.document().content().entities.size() == entities);
    w.run("edit.undo");
    CHECK(find_point(bots.data().nav, a)->linked(b));
    // A route between two clicks.
    tool.mode = BotMode::route;
    w.click(w.at(find_point(bots.data().nav, a)->at()));
    w.click(w.at(find_point(bots.data().nav, b)->at()));
    REQUIRE(bots.route());
    CHECK(bots.route()->points.size() == 2);
    for (int tab = 0; tab < 5; ++tab) {
        w.app->workbench().bots().show_tab(tab);
        w.app->settle(0.1);
    }
    // Saving writes the files beside the map, and opening brings them back.
    const std::filesystem::path map = w.dir / "bots.map";
    editor.save(map);
    REQUIRE(w.app->settle(20));
    CHECK_FALSE(editor.modified());
    CHECK(std::filesystem::exists(w.dir / "bots.way"));
    const NavMap before = bots.data().nav;
    editor.new_map();
    CHECK(bots.data().nav.empty());
    editor.open(map);
    REQUIRE(w.app->settle(20));
    CHECK(same_ways(bots.data().nav, before));
    CHECK(find_point(bots.data().nav, a) != nullptr);
    CHECK_FALSE(editor.modified());
    // Another program was faster. Nothing of it is lost.
    w.dir.write("bots.way", "other");
    REQUIRE(bots.edit("x", [](BotData& d) { add_point(d.nav, {0, 0, 50}); return Status{}; }));
    editor.save();
    REQUIRE(w.app->settle(20));
    CHECK(bots.conflict);
    CHECK(w.dir.read("bots.way") == "other");
    CHECK(editor.modified());
}

TEST_CASE("Real bots play a map from the editor", "[.][realbots]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    const std::filesystem::path out = path_from_utf8(folder), home = out / "realbots";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    REQUIRE(editor.edit("Larger", [&](MapEdit& e) -> Status {
        std::vector<ObjectId> room;
        for (const PrimitivePtr& p : editor.document().content().entities[0].primitives) room.push_back(p->id);
        for (const Entity& entity : editor.document().content().entities) {
            if (iequals(entity.classname(), "func_group")) room.push_back(entity.id);
        }
        if (auto s = resize(editor.document(), e, room, 0, true, 1600, false); !s) return s;
        return resize(editor.document(), e, room, 1, true, 1000, false);
    }));
    const char* only = std::getenv("SPLINE_OBJECTIVE");
    int row = 0;
    for (const char* id : {"dynamite", "documents"}) {
        ++row;
        if (only && std::string(only) != id) continue;
        TemplateOptions options;
        options.id = id, options.name = std::string(id) == "dynamite" ? "Old Wall" : "Plans";
        options.place = {900, row == 1 ? -100.0 : 500.0, 0};
        REQUIRE(editor.add_objective(options));
    }
    REQUIRE(w.app->settle(60));
    w.run("bots.generate");
    REQUIRE(w.app->settle(60));
    BotSession& bots = editor.bots;
    REQUIRE(!bots.checked().suggestions.empty());
    REQUIRE(bots.edit("Add", [&](BotData& d) { for (const Suggestion& s : bots.checked().suggestions) d.goals.goals.push_back(std::make_shared<const BotGoal>(s.goal)); return Status{}; }));
    REQUIRE(w.app->settle(60));
    REQUIRE(bots.edit("Add", [&](BotData& d) { d.plan.reactions = bots.checked().reactions; return Status{}; }));
    REQUIRE(w.app->settle(60));
    for (const WayProblem& p : bots.checked().problems) std::printf("PROBLEM %s\n", p.message.c_str());
    for (const PlanProblem& p : bots.checked().plan) std::printf("PROBLEM %s\n", p.message.c_str());
    w.run("tool.bots");
    w.app->workbench().views().frame_all();
    for (int tab = 0; tab < 5; ++tab) {
        w.app->workbench().bots().show_tab(tab);
        if (tab == 1 && !bots.data().goals.goals.empty()) bots.goal = bots.data().goals.goals[0]->name;
        w.app->settle(0.5);
        w.keep(path_to_utf8(out / ("bots" + std::to_string(tab) + ".png")).c_str());
    }
    Play& play = w.app->workbench().play();
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && play.busy(); ++i) w.app->settle(10);
    INFO(play.verdict());
    REQUIRE(play.good());
    const auto installed = install_bots(bots.data(), bots.opened().script, "untitled", profile, 8, out / "omni-bot");
    if (!installed) FAIL(installed.error().text());
    profile.omnibot_path = *installed;
    profile.executable = path_from_utf8(server);
    editor.settings.play.bots = 8;
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "g_scriptDebug", "1", "+set", "developer", "1", "+set", "g_warmup", "5"});
    std::string output;
    const char* time = std::getenv("SPLINE_SECONDS");
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(time ? std::atoi(time) : 60);
    static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
    std::printf("---- the game\n%s\n", output.c_str());
}

TEST_CASE("The real game shows a message when somebody spawns", "[.][realspawn]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "realspawn";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    REQUIRE(editor.script.edit("Try it", [](Graph& g) {
        const auto add = [&](NodeId after, int pin, NodeKind kind, const char* name, std::vector<std::string> args) {
            GraphNode n;
            n.kind = kind, n.name = name, n.args = std::move(args), n.block = kind == NodeKind::event ? map_event_block : "";
            const NodeId id = g.add(std::move(n));
            if (after) static_cast<void>(g.connect({after, id, static_cast<std::uint8_t>(pin), 0}));
            return id;
        };
        const NodeId spawned = add(0, 0, NodeKind::event, "player_spawned", {"everybody", "Only for you"});
        const NodeId wait = add(spawned, 0, NodeKind::action, "wait", {"1000"});
        const NodeId middle = add(wait, 0, NodeKind::flow, "big_message", {"SEEN in the middle", "everybody"});
        add(middle, 0, NodeKind::action, "wm_announce", {"SEEN by everybody"});
        NodeId at = add(0, 0, NodeKind::event, "after", {"4"});
        for (const auto& [name, args] : std::vector<std::pair<const char*, std::vector<std::string>>>{
                 {"explosion", {"box", "20", "wood"}}, {"smoke", {"box", "96"}}, {"shake", {"2", "5"}}, {"hurt", {"box", "64", "1"}}, {"sound_at", {"sound/world/alarm_01.wav", "box", "900"}}, {"sound_all", {"sound/world/alarm_01.wav", "everybody"}}, {"countdown", {"3", "SEEN # left"}}}) at = add(at, 0, NodeKind::flow, name, args);
        add(add(0, 0, NodeKind::event, "every", {"5"}), 0, NodeKind::action, "wm_announce", {"SEEN again"});
        add(add(0, 0, NodeKind::event, "player_near", {"box", "2000", "everybody", "any", "3", ""}), 0, NodeKind::action, "wm_announce", {"SEEN near"});
        return Status{};
    }));
    REQUIRE(editor.edit("Place", [&](MapEdit& e) -> Status {
        const auto id = e.add_entity("info_notnull");
        if (!id) return id.error();
        if (auto s = e.set_key(*id, "origin", "0 0 64"); !s) return s;
        return e.set_key(*id, "targetname", "box");
    }));
    script_settle(w);
    w.run("bots.generate");
    REQUIRE(w.app->settle(60));
    for (const GraphProblem& p : editor.script.checked().problems) std::printf("PROBLEM %s %s\n", p.message.c_str(), p.hint.c_str());
    std::printf("%s\n", editor.script.checked().compiled.text.c_str());
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && play.busy(); ++i) w.app->settle(10);
    for (const std::string& line : play.log()) std::printf("%s\n", line.c_str());
    REQUIRE(play.good());
    // A bot is a player for spawn points.
    const auto installed = install_bots(editor.bots.data(), editor.bots.opened().script, "untitled", profile, 4, path_from_utf8(folder) / "omni-bot");
    if (!installed) FAIL(installed.error().text());
    profile.omnibot_path = *installed;
    editor.settings.play.bots = 4;
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "g_scriptDebug", "1", "+set", "developer", "1", "+set", "g_warmup", "5"});
    std::string output;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(45);
    static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
    std::printf("---- the game\n%s\n", output.c_str());
}

// Every node in every form, with each of its options and choices, on a thing of its own that fits it.
// The real game must run it, and must come out of the same outputs as our simulation.
TEST_CASE("The real game runs every node", "[.][everynode]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "everynode";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    editor.ready_room();
    REQUIRE(w.app->settle(60));
    REQUIRE(editor.edit("Larger", [&](MapEdit& e) -> Status {
        std::vector<ObjectId> room;
        for (const PrimitivePtr& p : editor.document().content().entities[0].primitives) room.push_back(p->id);
        for (const Entity& entity : editor.document().content().entities) {
            if (iequals(entity.classname(), "func_group")) room.push_back(entity.id);
        }
        if (auto s = resize(editor.document(), e, room, 0, true, 1600, false); !s) return s;
        return resize(editor.document(), e, room, 1, true, 1400, false);
    }));
    int row = 0;
    for (const TemplateInfo& t : script_templates()) {
        TemplateOptions options;
        options.id = t.id, options.name = t.subject;
        options.place = {500.0 + (row % 2) * 700, -100.0 + (row / 2) * 420, 0};
        ++row;
        REQUIRE(editor.add_objective(options));
    }

    const ScriptCatalogue& catalogue = *editor.script.catalogue;
    struct Try {
        NodeKind kind;
        std::string name, host, title;
        std::vector<std::string> args;
        bool random = false, last = false;
    };
    std::vector<Try> tries;
    const auto value_of = [&](const std::string& action, const ScriptArg& a) -> std::string {
        if (a.type == ArgType::variable) return a.name == "than" || a.name == "by" ? "$other" : "$amount";
        if (a.type == ArgType::goal) return "old_wall_1";
        if (a.type == ArgType::scriptname && a.preset.empty()) return "listener";
        if (!a.preset.empty()) return a.preset;
        switch (a.type) {
        case ArgType::entity: return action == "kill" ? "victim" : action == "setdamagable" ? "old_wall_1" : action == "construct" ? "bridge_1" : action == "settankammo" || action == "addtankammo" || action == "attachtotag" || action == "attatchtotrain" ? "tank" : action == "repairmg42" ? "gun" : action == "setmodelfrombrushmodel" ? "shape" : action == "spawnrubble" ? "rubble" : action == "accum" ? "old_wall_1" : action == "alertentity" ? "bell" : "box";
        case ArgType::marker: return "spot";
        case ArgType::trigger: return "hear";
        case ArgType::spline: return "truck_1_path1";
        case ArgType::spawnarea: return "Forward Flag";
        case ArgType::speaker: return "alarm";
        case ArgType::sound: return action.starts_with("mu_") ? "sound/music/allies_win.wav" : "sound/world/alarm_01.wav";
        case ArgType::model: return "models/mapobjects/tanks_sd/churchhill_broken.md3";
        case ArgType::shader: return a.name == "old" ? "textures/castle_wall/castle_c09_2" : "textures/castle_wall/castle_c17";
        default: return "hello";
        }
    };
    const auto variants = [&](Try base, const std::vector<ScriptArg>& settings) {
        base.args.clear();
        for (const ScriptArg& a : settings) base.args.push_back(value_of(base.name, a));
        tries.push_back(base);
        for (std::size_t i = 0; i < settings.size(); ++i) {
            std::vector<std::string> words = settings[i].type == ArgType::choice ? settings[i].words : settings[i].type == ArgType::team || settings[i].type == ArgType::boolean ? std::vector<std::string>{"0", "1"} : std::vector<std::string>();
            for (const std::string& word : words) {
                if (word == base.args[i] || (base.kind == NodeKind::action && !word_in(GameKind::etlegacy, base.name, word))) continue;
                Try t = base;
                t.args[i] = word;
                tries.push_back(std::move(t));
            }
        }
    };
    for (const FlowNode& f : flow_nodes()) {
        Try t{NodeKind::flow, f.name, "", f.title, {}, f.name == "random" || f.name == "chance", f.name == "win"};
        variants(t, f.settings);
        if (f.name == "until") t.args = {"$amount", "==", "0", "500"}, tries.push_back(t);
        if (f.name == "switch") t.args = {"$amount", "0 1"}, tries.push_back(t);
    }
    for (const auto& [name, a] : catalogue.actions()) {
        if (!a.legacy) continue;
        for (const ScriptForm& form : a.forms) {
            Try t{NodeKind::action, name, "", form.title, {}, false, name == "wm_endround"};
            if (a.group == "Movement" || a.group == "Appearance") t.host = "mover";
            if (a.group == "Building" && name != "construct") t.host = "bridge_1";
            if (a.group == "Tank") t.host = "tank";
            if (a.keys) {
                t.args = name == "create" ? std::vector<std::string>{"classname", "misc_mg42", "origin", "0 0 64"} : name == "delete" ? std::vector<std::string>{"targetname", "old_gun"} : std::vector<std::string>{"origin", "0 0 72"};
                tries.push_back(t);
                continue;
            }
            const std::size_t before = tries.size();
            variants(t, form.args);
            // Below 1 is always 0, so that both can be compared.
            if (form.args.size() > 1 && tries[before].args[tries[before].args.size() - 2] == "random" && a.group == "Variables") tries[before].args.back() = "1";
            const std::vector<std::string> plain = [&] {
                std::vector<std::string> out;
                for (const ScriptArg& s : form.args) out.push_back(value_of(name, s));
                return out;
            }();
            for (const ScriptOption& o : a.options) {
                t.args = plain;
                t.args.push_back(o.word);
                for (const ScriptArg& s : o.args) t.args.push_back(value_of(name, s));
                tries.push_back(t);
                if (o.word != "wait" && a.option("wait")) t.args.push_back("wait"), tries.push_back(t);
            }
            if (form.waits == "always" && !form.args.empty() && a.group == "Variables") t.args = plain, t.args.back() = "5", tries.push_back(t);
        }
    }
    tries.push_back({NodeKind::call, "speak", "", "A function", {"hello"}});
    std::stable_sort(tries.begin(), tries.end(), [](const Try& a, const Try& b) { return a.last < b.last; });

    // The things that the nodes work on.
    std::vector<std::string> movers;
    for (std::size_t i = 0; i < tries.size(); ++i) {
        if (tries[i].host == "mover") tries[i].host = "n" + std::to_string(i), movers.push_back(tries[i].host);
        else if (tries[i].host.empty()) tries[i].host = "n" + std::to_string(i);
    }
    REQUIRE(editor.edit("Things", [&](MapEdit& e) -> Status {
        using Keys = std::vector<std::pair<std::string, std::string>>;
        const auto point = [&](const char* classname, const char* origin, const Keys& keys) -> Status {
            const auto id = e.add_entity(classname);
            if (!id) return id.error();
            if (auto s = e.set_key(*id, "origin", origin); !s) return s;
            for (const auto& [k, v] : keys) if (auto s = e.set_key(*id, k, v); !s) return s;
            return {};
        };
        const auto solid = [&](const char* classname, Vec3 at, const Keys& keys, Vec3 size = {16, 16, 16}) -> Status {
            ShapeSpec spec;
            spec.box = {at, at + size};
            const auto shape = add_shape(editor.document(), e, spec, {"textures/castle_wall/castle_c09_2", "textures/castle_wall/castle_c09_2", "textures/castle_wall/castle_c09_2"});
            if (!shape) return shape.error();
            const auto id = make_entity(editor.document(), e, *shape, classname);
            if (!id) return id.error();
            for (const auto& [k, v] : keys) if (auto s = e.set_key(*id, k, v); !s) return s;
            return {};
        };
        Status s;
        int n = 0;
        for (const std::string& m : movers) {
            if (s = solid("script_mover", {500.0 + (n % 20) * 40, 900.0 + (n / 20) * 40, 160}, {{"scriptname", m}, {"targetname", m}}); !s) return s;
            ++n;
        }
        for (const Try& t : tries) {
            if (t.host[0] != 'n' || std::find(movers.begin(), movers.end(), t.host) != movers.end()) continue;
            if (s = point("info_notnull", "0 0 64", {{"scriptname", t.host}}); !s) return s;
        }
        if (s = solid("script_mover", {300, 900, 64}, {{"scriptname", "tank"}, {"targetname", "tank"}, {"spawnflags", "4"}, {"health", "100000"}, {"model2", "models/mapobjects/tanks_sd/churchhill.md3"}}); !s) return s;
        if (s = solid("trigger_multiple", {-200, -200, 8}, {{"targetname", "mat"}}, {400, 400, 80}); !s) return s;
        if (s = solid("func_explosive", {300, 1000, 64}, {{"targetname", "victim"}, {"health", "10"}}); !s) return s;
        // Dies, and comes back to life. This bonus makes the other one send its event to bots.
        if (s = solid("script_mover", {300, 1200, 64}, {{"scriptname", "wreck"}, {"targetname", "wreck"}, {"spawnflags", "8"}, {"health", "50"}}); !s) return s;
        if (s = solid("func_explosive", {300, 1300, 64}, {{"scriptname", "blast"}, {"targetname", "blast"}, {"health", "10"}}); !s) return s;
        if (s = solid("func_brushmodel", {300, 1100, 64}, {{"targetname", "shape"}}); !s) return s;
        if (s = solid("func_debris", {360, 1100, 64}, {{"targetname", "rubble"}, {"target", "spot"}}); !s) return s;
        for (const auto& [classname, name] : std::vector<std::pair<const char*, const char*>>{{"info_notnull", "box"}, {"info_notnull", "listener"}, {"path_corner", "spot"}, {"path_corner", "goal"}, {"misc_mg42", "gun"}, {"misc_mg42", "old_gun"}, {"target_speaker", "bell"}, {"info_notnull", "driver"}}) {
            Keys keys{{"targetname", name}, {"scriptname", name}};
            if (std::string_view(classname) == "target_speaker") keys.emplace_back("noise", "sound/world/alarm_01.wav"), keys.emplace_back("spawnflags", "4");
            if (s = point(classname, std::string_view(name) == "goal" ? "600 1000 200" : std::string_view(name) == "spot" ? "560 960 200" : "64 64 64", keys); !s) return s;
        }
        for (int i = 0; i < 12; ++i) if (s = point("info_notnull", "0 0 64", {{"scriptname", "driver" + std::to_string(i)}}); !s) return s;
        return {};
    }));

    const auto mark = [](std::size_t i, int pin) { return "OK_" + std::to_string(i) + "_" + std::to_string(pin) + "_"; };
    std::vector<std::string> events_seen;
    REQUIRE(editor.script.edit("Every node", [&](Graph& g) {
        g.variables.push_back({"amount", "", 0, ""}), g.variables.push_back({"other", "", 3, ""});
        g.functions.push_back({"speak", "", {"word"}});
        const auto add = [&](NodeId after, int pin, int to, NodeKind kind, const std::string& name, std::vector<std::string> args, const std::string& block = {}) {
            GraphNode n;
            n.kind = kind, n.name = name, n.args = std::move(args), n.block = block;
            const NodeId id = g.add(std::move(n));
            if (after) static_cast<void>(g.connect({after, id, static_cast<std::uint8_t>(pin), static_cast<std::uint8_t>(to)}));
            return id;
        };
        const NodeId entry = add(0, 0, 0, NodeKind::entry, "speak", {});
        const NodeId said = add(entry, 0, 0, NodeKind::action, "print", {"$word"});
        g.change(entry)->function = "speak", g.change(said)->function = "speak";
        add(add(0, 0, 0, NodeKind::event, "trigger", {"hear"}, "listener"), 0, 0, NodeKind::action, "print", {"heard"});
        std::string driver;
        std::size_t part = 0, lines = 0;
        bool ending = false;
        const auto flush = [&] {
            if (lines) add_script_text(g, "driver" + std::to_string(part) + "\n{\n\tspawn\n\t{\n\t\twait " + std::to_string(1500 + part * 8000) + "\n" + driver + "\t}\n}\n"), ++part;
            driver.clear(), lines = 0;
        };
        for (std::size_t i = 0; i < tries.size(); ++i) {
            const Try& t = tries[i];
            const std::string number = std::to_string(i);
            GraphNode n;
            n.kind = t.kind, n.name = t.name, n.args = t.args;
            const NodeId node = g.add(n);
            const int inputs = t.kind == NodeKind::flow ? std::max(1, input_count(n)) : 1, outputs = t.kind == NodeKind::flow ? output_count(n) : 1;
            for (int in = 0; in < inputs; ++in) {
                // The game can only create something while the map starts.
                const bool at_start = t.name == "create";
                const NodeId event = add(0, 0, 0, NodeKind::event, at_start ? "spawn" : "trigger", at_start ? std::vector<std::string>() : std::vector<std::string>{"t" + number + "_" + std::to_string(in)}, t.host);
                const NodeId before = add(event, 0, 0, NodeKind::action, "print", {"IN_" + number + "_" + std::to_string(in) + "_"});
                static_cast<void>(g.connect({before, node, 0, static_cast<std::uint8_t>(in)}));
            }
            for (int out = 0; out < outputs; ++out) add(node, out, 0, NodeKind::action, "print", {mark(i, out)});
            if (t.last) {
                if (lines) flush();
                add_script_text(g, "driver11\n{\n\ttrigger x" + number + "\n\t{\n\t}\n\tspawn\n\t{\n" + (ending ? "" : "\t\twait 80000\n") + "\t\ttrigger " + t.host + " t" + number + "_0\n\t}\n}\n");
                ending = true;
                continue;
            }
            const int times = t.kind == NodeKind::flow ? 4 : t.name == "create" ? 0 : 1;
            for (int k = 0; k < times; ++k) {
                for (int in = 0; in < inputs; ++in) driver += "\t\ttrigger " + t.host + " t" + number + "_" + std::to_string(in) + "\n\t\twait 100\n", ++lines;
            }
            if (lines > 70) flush();
        }
        flush();
        std::printf("%zu tries, %zu drivers\n", tries.size(), part);
        add_script_text(g, "wreck\n{\n\tspawn\n\t{\n\t\twait 3000\n\t\tkill wreck\n\t}\n\tdeath\n\t{\n\t\tprint EVENT_death_\n\t\twait 500\n\t\talertentity wreck\n\t}\n\trebirth\n\t{\n\t\tprint EVENT_rebirth_\n\t}\n}\n"
                           "blast\n{\n\tspawn\n\t{\n\t\tconstructible_constructxpbonus 5\n\t\twait 2000\n\t\talertentity blast\n\t}\n\texploded\n\t{\n\t\tprint EVENT_exploded_\n\t}\n}\n");
        for (const char* e : {"death", "rebirth", "exploded"}) events_seen.push_back(e);
        // The events that the game itself does not send to scripts.
        for (const FlowNode& f : map_events()) {
            std::vector<std::string> args;
            for (const ScriptArg& a : f.settings) args.push_back(a.type == ArgType::entity ? (f.name == "thing_used" ? "mat" : "box") : a.type == ArgType::variable ? "$amount" : a.name == "seconds" ? "5" : a.name == "distance" ? "3000" : a.name == "value" ? "1" : a.preset);
            add(add(0, 0, 0, NodeKind::event, f.name, args, map_event_block), 0, 0, NodeKind::action, "print", {"EVENT_" + f.name + "_"});
            events_seen.push_back(f.name);
        }
        return Status{};
    }));
    script_settle(w);
    const auto& checked = editor.script.checked();
    for (const GraphProblem& p : checked.problems) {
        if (p.severity != Severity::info) std::printf("PROBLEM %s: %s\n", to_string(p.severity), p.message.c_str());
    }
    w.run("bots.generate");
    REQUIRE(w.app->settle(60));
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && play.busy(); ++i) w.app->settle(10);
    INFO(play.verdict());
    if (!play.good()) for (const std::string& line : play.log()) std::printf("%s\n", line.c_str());
    REQUIRE(play.good());

    const auto count = [](std::string_view text, const std::string& word) {
        int n = 0;
        for (std::size_t at = text.find(word); at != std::string_view::npos; at = text.find(word, at + 1)) ++n;
        return n;
    };
    SimOptions options;
    const MapNames names = MapNames::from(editor.document().content());
    options.with.catalogue = &catalogue;
    options.with.map = &names;
    options.end = 79000;
    options.max_steps = 200000;
    options.cvars = {{"g_gametype", 2}};
    std::string simulated;
    for (const SimStep& s : simulate_script(checked.compiled.script, options).steps) {
        if (s.kind == SimStep::Kind::action && s.text.starts_with("print")) simulated += s.text + "\n";
        if (s.kind == SimStep::Kind::error) std::printf("SIMULATION %s\n", s.text.c_str());
    }

    const auto installed = install_bots(editor.bots.data(), editor.bots.opened().script, "untitled", profile, 4, path_from_utf8(folder) / "omni-bot");
    if (!installed) FAIL(installed.error().text());
    profile.omnibot_path = *installed;
    editor.settings.play.bots = 4;
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "g_scriptDebug", "1", "+set", "developer", "1", "+set", "g_warmup", "5"});
    std::filesystem::create_directories(home / "etmain/sound/maps");
    REQUIRE(save_file(home / "etmain/sound/maps/untitled.sps", "speakerScript\n{\n\tspeakerDef\n\t{\n\t\tnoise \"sound/world/alarm_01.wav\"\n\t\torigin 0 0 64\n\t\ttargetname \"alarm\"\n\t\tlooped \"off\"\n\t}\n}\n", {.backups = 0}));
    std::string output;
    // CON_Show in con_win32.c often crashes when the output is a pipe instead of a window.
    for (int run = 0; run < 25; ++run) {
        output.clear();
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(140);
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
        if (count(output, "-> IN_") > 0 && output.find("Received signal 11") == std::string::npos) break;
    }
    static_cast<void>(save_file(path_from_utf8(folder) / "everynode_game.txt", output, {.backups = 0}));
    static_cast<void>(save_file(path_from_utf8(folder) / "everynode.script", checked.compiled.text, {.backups = 0}));
    // The round after the warmup, up to its end.
    std::string round;
    for (std::size_t at = 0; at < output.size();) {
        const std::size_t next = std::min(output.find("Enable spawning!", at + 1), output.size());
        if (count(std::string_view(output).substr(at, next - at), "-> ") > count(round, "-> ")) round = output.substr(at, next - at);
        at = next;
    }
    int good = 0;
    for (std::size_t i = 0; i < tries.size(); ++i) {
        const Try& t = tries[i];
        std::string text = t.name;
        for (const std::string& v : t.args) text += " " + v;
        std::string game_says, we_say;
        int sum = 0;
        for (int pin = 0; pin < 8; ++pin) {
            const int g = count(round, "-> " + mark(i, pin)), s = count(simulated, mark(i, pin));
            game_says += std::to_string(g) + " ", we_say += std::to_string(s) + " ", sum += g;
        }
        const bool ran = count(round, "-> IN_" + std::to_string(i) + "_") > 0;
        const bool ok = ran && (t.last || (t.random ? sum > 0 : game_says == we_say));
        good += ok;
        std::printf("%s %zu %s | game %s| simulation %s\n", ok ? "good" : ran ? "DIFFERENT" : "NOT RUN", i, text.c_str(), game_says.c_str(), we_say.c_str());
        CHECK(ok);
    }
    for (const std::string& e : events_seen) {
        const int n = count(round, "EVENT_" + e + "_");
        std::printf("%s event %s %d times\n", n ? "good" : "NOT RUN", e.c_str(), n);
        CHECK(n > 0);
    }
    std::printf("%d of %zu\n", good, tries.size());
    CHECK(output.find("Received signal 11") == std::string::npos);
}

TEST_CASE("A tour of the plants, and of a tunnel in a mountain", "[.][plantland]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    w.empty_map();
    Editor& editor = w.app->editor();
    editor.settings.brightness = 1.4;
    editor.settings.profiles[0].home_path = path_from_utf8(folder) / "home";
    const auto keep = [&](const char* name) {
        w.app->settle(40);
        w.keep((std::string(folder) + "/" + name + ".png").c_str());
    };
    w.run("tool.terrain");
    TerrainTool& tool = w.app->workbench().views().tools().terrain;
    editor.settings.texture = "temperate_sd/grass_dense1";
    REQUIRE(editor.edit("Ground", [&](MapEdit& e) -> Status {
        TerrainSpec spec;
        spec.x1 = 4096, spec.y1 = 4096, spec.texture = editor.settings.texture, spec.sky = "skies/sd_goldrush", spec.sky_height = 1800;
        const auto made = add_terrain(editor.document(), e, spec);
        return made ? Status() : Status(made.error());
    }));
    // One of each in rows, in front.
    REQUIRE(editor.edit("Each", [&](MapEdit& e) -> Status {
        int i = 0;
        for (const Plant& p : plants()) {
            const std::string name = std::string(plant_folder) + p.file + ".md3";
            INFO(name);
            CHECK(editor.assets->vfs->contains(name));
            // One walks through leaves, and not through trunks and rocks.
            for (const Model::Surface& s : make_plant(p).surfaces) {
                INFO(s.shader);
                const bool hard = s.shader.find("trunk") != std::string::npos || s.shader.starts_with("textures/");
                CHECK(is_soft(&editor.assets->shaders, s.shader) != hard);
            }
            const auto id = e.add_entity("misc_model");
            const std::string origin = std::to_string(300 + (i % 8) * 420) + " " + std::to_string(300 + (i / 8) * 330) + " 0";
            for (const auto& [key, value] : {std::pair<const char*, std::string>{"origin", origin}, {model_solid_key, "shape"}, {"model", name}}) if (auto s = e.set_key(*id, key, value); !s) return s;
            ++i;
        }
        return {};
    }));
    w.look({1750, -750, 620}, 90, -22);
    keep("each");
    w.look({2048, 2300, 3400}, 90, -89);
    w.app->settle(5);
    tool.mode = GroundMode::shape, tool.shape = GroundShape::tunnel;
    tool.settings().wall = "egypt_walls_sd/bigblock02", tool.settings().floor = "temperate_sd/dirt3";
    tool.settings().paint = "temperate_sd/dirt3", tool.settings().rock_paint = "temperate_sd/rock_ugly_brown";
    CHECK(tool.settings().above);
    w.click(w.at({800, 2700, 0}));
    w.click(w.at({3300, 2800, 0}));
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    CHECK(tool.placed());
    keep("mountain_above");
    w.look({200, 1700, 700}, 45, -15);
    keep("mountain");
    tool.cancel();
    w.look({2048, 2300, 3400}, 90, -89);
    tool.mode = GroundMode::scatter, tool.radius = 420;
    const auto spread = [&](std::initializer_list<const char*> names, std::initializer_list<Vec3> places) {
        tool.models.clear();
        for (const char* name : names) tool.models.push_back("models/spline/" + std::string(name) + ".md3");
        for (const Vec3 p : places) {
            const ImVec2 there = w.at(p);
            w.mouse(there);
            w.mouse(there, SDL_BUTTON_LEFT, true);
            w.app->settle(3);
            w.mouse(there, SDL_BUTTON_LEFT, false);
        }
    };
    const auto models = [&] { return std::count_if(editor.document().content().entities.begin(), editor.document().content().entities.end(), [](const Entity& e) { return e.classname() == "misc_model"; }); };
    const auto had = models();
    spread({"oak_1", "beech_1", "ash_1", "bush_1", "bush_2"}, {{600, 3300, 0}, {1500, 3700, 0}, {2600, 3700, 0}, {3500, 3500, 0}, {1000, 2100, 0}});
    spread({"grass_1", "grass_2"}, {{600, 3300, 0}, {900, 2300, 0}});
    spread({"rock_1", "rock_2"}, {{3400, 2300, 0}});
    CHECK(models() > had + 40);
    w.look({150, 1750, 330}, 50, -8);
    keep("forest");
    REQUIRE(editor.edit("Spawns", [&](MapEdit& e) -> Status {
        for (const auto& [name, x] : {std::pair("team_CTF_bluespawn", 500.0), std::pair("team_CTF_redspawn", 700.0)}) {
            const auto id = add_point_entity(e, *editor.catalogue, name, {x, 1500, 40});
            if (!id) return id.error();
            if (x < 600) {
                if (auto s = apply_fix(e, *id, Fix::add_spawn_area); !s) return s;
                if (auto s = apply_fix(e, *id, Fix::add_view); !s) return s;
            }
        }
        return {};
    }));
    editor.save(path_from_utf8(folder) / "forest.map", true);
    w.app->settle(20);
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 20 && w.app->workbench().play().busy(); ++i) w.app->settle(20);
    for (const std::string& line : w.app->workbench().play().log()) std::printf("%s\n", line.c_str());
    INFO(w.app->workbench().play().verdict());
    CHECK(w.app->workbench().play().good());
}

TEST_CASE("Connected nodes are grouped, named, coloured and collapsed with the mouse", "[window][script][groups]") {
    Window w;
    ScriptPanel& panel = w.app->workbench().script();
    ScriptSession& script = w.app->editor().script;
    w.app->workbench().show_script();
    script_settle(w);
    REQUIRE(script.edit("Script", [](Graph& g) {
        add_script_text(g, "gate\n{\n\ttrigger open\n\t{\n\t\twait 100\n\t\twm_announce \"One\"\n\t\twait 200\n\t}\n}\nmat\n{\n\tactivate\n\t{\n\t\ttrigger gate open\n\t}\n}\n");
        return Status{};
    }));
    panel.hide_bottom();
    panel.frame_all();
    script_settle(w);
    const std::string text = script.checked().compiled.text;
    NodeId say = 0, open = 0, tell = 0;
    for (const auto& n : script.graph().nodes) {
        if (n->name == "wm_announce") say = n->id;
        if (n->kind == NodeKind::event && n->block == "gate") open = n->id;
        if (n->kind == NodeKind::action && n->name == "trigger") tell = n->id;
    }
    REQUIRE((say && open && tell));
    const auto keep = [&](const char* name) {
        script_settle(w);
        w.keep((std::string("out/") + name + ".png").c_str());
    };
    // One node takes along everything that is connected. The name can be written at once.
    w.click(panel.node_place(say));
    script_settle(w);
    w.key(SDLK_G, SDL_SCANCODE_G, SDL_KMOD_LCTRL);
    script_settle(w);
    REQUIRE(panel.selection().size() == 1);
    const NodeId group = panel.selection()[0];
    CHECK(group_content(script.graph(), group).size() == 4);
    CHECK(script.graph().find(group)->text == "gate");
    type(w, "The big gate");
    w.key(SDLK_RETURN, SDL_SCANCODE_RETURN);
    script_settle(w);
    CHECK(script.graph().find(group)->text == "The big gate");
    keep("group_open");

    // The wheel: a drag on it is one step of undo.
    const std::string blue = script.graph().find(group)->color;
    ImGuiWindow* settings = nullptr;
    for (ImGuiWindow* x : ImGui::GetCurrentContext()->Windows) if (std::string_view(x->Name).find("##settings") != std::string_view::npos && x->WasActive) settings = x;
    REQUIRE(settings);
    const float wide = settings->WorkRect.GetWidth();
    std::string now = blue;
    for (float y = 0.35f; y < 0.8f && now == blue; y += 0.05f) {
        const ImVec2 at{settings->WorkRect.Min.x + wide * 0.45f, settings->Pos.y + settings->Size.y * y};
        w.drag(at, {at.x + 12, at.y + 8});
        script_settle(w);
        now = script.graph().find(group)->color;
    }
    CHECK(now != blue);
    CHECK(is_color(now));
    CHECK_FALSE(script.document().previewing());
    script.undo();
    CHECK(script.graph().find(group)->color == blue);
    script.redo();
    CHECK(script.graph().find(group)->color == now);

    // Collapsed by a double click on the title. The nodes are out of sight, and the script stays the same.
    const auto twice = [&](ImVec2 at) {
        ImGuiIO& io = ImGui::GetIO(); // the hidden window is slow
        const std::pair quick{io.MouseSingleClickDelay, io.MouseDoubleClickTime};
        io.MouseSingleClickDelay = 6, io.MouseDoubleClickTime = 5;
        w.click(at), w.click(at);
        std::tie(io.MouseSingleClickDelay, io.MouseDoubleClickTime) = quick;
        script_settle(w);
    };
    twice(panel.node_place(group));
    CHECK(script.graph().find(group)->closed);
    CHECK(panel.hidden_node(say));
    CHECK(panel.node_place(say).x == -1);
    CHECK(script.checked().compiled.text == text);
    keep("group_closed");
    // It is moved with everything in it.
    const float x = script.graph().find(group)->x, say_x = script.graph().find(say)->x;
    const ImVec2 title = panel.node_place(group);
    w.drag(title, {title.x + 90, title.y + 40});
    script_settle(w);
    CHECK(script.graph().find(group)->x > x + 30);
    CHECK(script.graph().find(say)->x - say_x == script.graph().find(group)->x - x);
    // Whoever looks for a node in it gets it.
    panel.show_node(say);
    script_settle(w);
    CHECK_FALSE(script.graph().find(group)->closed);
    CHECK(panel.selection() == std::vector<NodeId>{say});
    // Undo collapses it again, and Ungroup leaves the nodes.
    script.undo();
    script_settle(w);
    CHECK(script.graph().find(group)->closed);
    panel.select(group);
    REQUIRE(panel.command("edit.ungroup", false));
    script_settle(w);
    CHECK_FALSE(script.graph().find(group));
    CHECK(script.graph().find(say));
    CHECK(script.checked().compiled.text == text);
    // Copying and deleting a group means everything in it.
    script.undo();
    script_settle(w);
    panel.select(group);
    const std::size_t count = script.graph().nodes.size();
    REQUIRE(panel.command("edit.delete", false));
    script_settle(w);
    CHECK(script.graph().nodes.size() == count - 5);
    CHECK(script.graph().find(tell));
    script.undo();
    script_settle(w);
    CHECK(script.graph().nodes.size() == count);
    CHECK(script.checked().compiled.text == text);
}

TEST_CASE("The next node and whole ideas are one key or one click away", "[window][script][ideas]") {
    Window w(std::getenv("SPLINE_GAME"));
    const char* folder = std::getenv("SPLINE_KEEP_PICTURES");
    Editor& editor = w.app->editor();
    ScriptPanel& panel = w.app->workbench().script();
    ScriptSession& script = editor.script;
    REQUIRE(editor.edit("Things", [](MapEdit& e) -> Status {
        using Keys = std::vector<std::pair<const char*, const char*>>;
        for (const Keys& keys : {Keys{{"classname", "func_door"}, {"targetname", "gate"}, {"origin", "0 0 0"}}, Keys{{"classname", "func_button"}, {"origin", "100 0 0"}}, Keys{{"classname", "script_mover"}, {"targetname", "lift"}, {"origin", "0 500 0"}},
                                 Keys{{"classname", "path_corner"}, {"targetname", "low"}, {"origin", "0 500 0"}}, Keys{{"classname", "path_corner"}, {"targetname", "high"}, {"origin", "0 500 300"}}}) {
            const auto id = e.add_entity(keys[0].second);
            if (!id) return id.error();
            for (std::size_t i = 1; i < keys.size(); ++i) if (auto s = e.set_key(*id, keys[i].first, keys[i].second); !s) return s;
        }
        return {};
    }));
    w.app->workbench().show_script();
    script_settle(w);
    const auto idea = [&](std::string_view title) {
        const auto& ideas = script.checked().ideas;
        const auto it = std::find_if(ideas.begin(), ideas.end(), [&](const ScriptIdea& i) { return i.title.find(title) != std::string::npos; });
        return it == ideas.end() ? nullptr : &*it;
    };
    REQUIRE(idea("Open gate with button"));
    const std::size_t map_steps = editor.document().history().position();
    panel.use_idea(*idea("Open gate with button"));
    script_settle(w);
    CHECK(editor.document().history().position() == map_steps + 1); // the button got a name
    CHECK(script.graph().nodes.size() == 2);
    CHECK_FALSE(idea("Open gate"));
    REQUIRE(idea("Move lift"));
    panel.use_idea(*idea("Move lift"));
    script_settle(w);
    CHECK(script.graph().nodes.size() == 11);

    // The last node shows what could come next. Tab takes it, again and again.
    NodeId door = 0;
    for (const auto& n : script.graph().nodes) if (n->name == "alertentity") door = n->id;
    panel.show_node(door);
    script_settle(w);
    REQUIRE(panel.ghost_place().x > 0);
    if (folder) w.keep((std::string(folder) + "/ghost.png").c_str());
    w.key(SDLK_TAB, SDL_SCANCODE_TAB);
    script_settle(w);
    REQUIRE(script.graph().nodes.size() == 12);
    const NodeId next = script.graph().next(door);
    REQUIRE(next);
    CHECK(script.graph().find(next)->name == "wait");
    // Another one, with the mouse.
    w.key(SDLK_RIGHT, SDL_SCANCODE_RIGHT);
    script_settle(w);
    REQUIRE(panel.ghost_place().x > 0);
    w.click(panel.ghost_place());
    script_settle(w);
    CHECK(script.graph().nodes.size() == 13);
    CHECK(script.graph().next(next) != 0);
    editor.undo_script();
    editor.undo_script();
    CHECK(script.graph().nodes.size() == 11);
    if (!folder) return;
    script_settle(w);
    ImGui::SetWindowFocus("Script");
    panel.open_ideas();
    script_settle(w);
    w.keep((std::string(folder) + "/ideas.png").c_str());
}

TEST_CASE("F1 opens the page of what is in hand, and the manual lists every command", "[ui][manual]") {
    Window w;
    Workbench& bench = w.app->workbench();
    w.app->editor().new_map();
    REQUIRE(w.app->settle(20));
    std::filesystem::path opened;
    bench.open_page = [&](const std::filesystem::path& page) { opened = page; };
    const auto page = [&](const char* expected) {
        opened.clear();
        w.run("help.manual");
        w.app->settle(5);
        INFO(expected);
        CHECK(path_to_utf8(opened.stem()) == expected);
        CHECK(std::filesystem::exists(opened));
    };
    for (const auto& [tool, expected] : {std::pair("tool.select", "select"), std::pair("tool.rotate", "rotate"), std::pair("tool.faces", "faces"), std::pair("tool.points", "corners"), std::pair("tool.cut", "cut"), std::pair("tool.paint", "texture"),
                                         std::pair("tool.opening", "door"), std::pair("tool.room", "room"), std::pair("tool.block", "block"), std::pair("tool.ramp", "stairs"), std::pair("tool.stairs", "stairs"), std::pair("tool.spiral", "spiral-stairs"), std::pair("tool.cone", "round-shapes"),
                                         std::pair("tool.curve", "round-shapes"), std::pair("tool.path", "path"), std::pair("tool.terrain", "ground"), std::pair("tool.site", "buildable"), std::pair("tool.base", "team-base"), std::pair("tool.supplies", "cabinets"), std::pair("tool.command_post", "objective-post"), std::pair("tool.mg_nest", "mg42-nest"), std::pair("tool.fence", "fence"), std::pair("place.light", "things")}) {
        ImGui::SetWindowFocus("Map");
        w.run(tool);
        w.app->settle(5);
        page(expected);
    }
    w.run("tool.select");
    for (const auto& [window, expected] : {std::pair("Inspector", "inspector"), std::pair("Outliner", "outliner"), std::pair("History", "undo"), std::pair("Assets", "assets"), std::pair("Problems", "problems"), std::pair("Compile", "compile"), std::pair("Script", "script-window"), std::pair("Bots", "bots")}) {
        ImGui::SetWindowFocus(window);
        w.app->settle(5);
        ImGui::SetWindowFocus(window);
        w.app->settle(5);
        page(expected);
    }
    w.run("help.pages");
    w.app->settle(5);
    CHECK(path_to_utf8(opened.stem()) == "index");

    // After a new command or key: make commands.json again, see test_manual_pictures.cpp.
    const auto text = read_file(path_from_utf8(SPLINE_MANUAL_TEXTS "/commands.json"), 1u << 20);
    REQUIRE(text);
    for (const Action& a : bench.actions().all()) {
        INFO(a.id);
        CHECK(text->find("\"id\": \"" + a.id + "\"") != std::string::npos);
        CHECK(text->find("\"name\": \"" + a.name + "\"") != std::string::npos);
    }
}

TEST_CASE("The real game runs a real place", "[.][realplace]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Maker& maker = w.app->workbench().maker();
    const std::filesystem::path home = path_from_utf8(folder) / "realplace";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    const auto keep = [&](const char* name) { w.app->settle(20); w.keep((std::string(folder) + "/" + name + ".png").c_str()); };
    maker.open(Maker::Page::place);
    const auto show = [&](PlaceData data, const char* name) {
        maker.place.set(std::move(data));
        w.app->draw_frame(1, 0.016f);
        for (int look = 0; look < PlacePanel::looks; ++look) {
            maker.place.use_look(look), maker.change();
            const auto begin = std::chrono::steady_clock::now();
            w.app->draw_frame(1, 0.016f);
            std::printf("%s look %d: %.0f ms\n", name, look, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
            keep((std::string(name) + "_" + std::to_string(look)).c_str());
        }
        maker.place.use_look(0), maker.change();
        w.app->draw_frame(1, 0.016f);
        w.look(maker.place.spec.middle + Vec3{300, -500, 260}, 70, -4), keep((std::string(name) + "_street").c_str());
        maker.keep();
        const auto inside = [&] { // beside the lamp of a house to walk into
            Vec3 at = maker.place.spec.middle + Vec3{900, 120, 170};
            for (const auto& e : w.app->editor().document().content().entities) if (const std::string* c = e.find("classname"); c && *c == "light") if (const std::string* o = e.find("origin")) { std::sscanf(o->c_str(), "%lf %lf %lf", &at.x, &at.y, &at.z); break; }
            return at;
        };
        w.look(maker.place.spec.middle + Vec3{0, -2600, 1500}, 90, -25), keep((std::string(name) + "_above").c_str());
        w.look(inside(), 100, 0), keep((std::string(name) + "_house").c_str());
        w.look(maker.place.spec.middle + Vec3{2800, -1500, 300}, 235, -8), keep((std::string(name) + "_river").c_str());
    };
    if (const char* answers = std::getenv("SPLINE_ANSWERS")) { // what the servers said once, so that they are not asked again
        const std::filesystem::path from = path_from_utf8(answers);
        maker.place.cache = home / "places";
        const auto wait = [&] { for (int i = 0; i < 4000 && maker.place.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5)), w.app->settle(1); };
        if (const char* name = std::getenv("SPLINE_SEARCH")) { // this one really asks
            maker.place.text = name, maker.place.search(), wait();
            keep("search");
        }
        if (!std::getenv("SPLINE_REAL_WEB")) // otherwise the window gets the place itself
        maker.place.web = [from](const std::vector<WebRequest>& requests, const std::string&, const std::function<bool()>&) -> Status {
            for (const WebRequest& r : requests) {
                const auto data = read_file(r.question.empty() ? from / r.file.filename() : from / "map.json", 64u << 20);
                if (!data) return data.error();
                if (auto s = save_file(r.file, *data); !s) return s.error();
            }
            return {};
        };
        GeoPoint at{-1.2437, 49.3056};
        const char* other = std::getenv("SPLINE_AT"); // degrees to the east and to the north, and the pictures are of its bridges
        if (other) REQUIRE(std::sscanf(other, "%lf %lf", &at.lon, &at.lat) == 2);
        maker.place.get(at, other ? "Elsewhere" : "Carentan"), wait();
        w.app->draw_frame(1, 0.016f);
        REQUIRE(maker.place.ready());
        PlaceData data = *maker.place.data;
        std::printf("%zu things, heights %d x %d\n", data.things.size(), data.heights.width, data.heights.height);
        if (other) {
            maker.place.spec.width = maker.place.spec.depth = 380, maker.change();
            w.app->draw_frame(1, 0.016f);
            const Vec3 m = maker.place.spec.middle;
            maker.keep();
            maker.close();
            w.app->settle(20);
            w.look(m + Vec3{-5200, -3600, 2600}, 35, -22), keep("bridge_side");
            w.look(m + Vec3{-3600, 700, 330}, 0, -1), keep("bridge_river");
            w.look(m + Vec3{0, 0, 11000}, 90, -89), keep("bridge_top");
            w.look(m + Vec3{2300, -5200, 1300}, 112, -14), keep("bridge_end");
            w.look(m + Vec3{-1900, 6200, 1300}, 292, -14), keep("bridge_other_end");
            w.look(m + Vec3{600, -1200, 420}, 116, -2), keep("bridge_on");
            editor.save(path_from_utf8(folder) / "bridges.map", true);
            w.app->settle(20);
            std::size_t groups = 0;
            for (const auto& e : editor.document().content().entities) if (const std::string* n = e.find("_bridge")) std::printf("BRIDGE %s\n", n->c_str()), ++groups;
            std::printf("%zu bridges\n", groups);
            if (std::getenv("SPLINE_ONLY_LOOK")) return;
        } else        show(std::move(data), "carentan");
    } else if (const char* files = std::getenv("SPLINE_PLACE")) { // a folder with data of a place
        std::vector<std::filesystem::path> list;
        for (const auto& f : std::filesystem::directory_iterator(path_from_utf8(files))) list.push_back(f.path());
        auto data = read_place_files(list);
        INFO((data ? "" : data.error().message));
        REQUIRE(data);
        show(std::move(*data), "place");
    } else if (std::getenv("SPLINE_CITY")) maker.place.spec.width = maker.place.spec.depth = 500, maker.place.spec.most = 1000, show(city(), "city");
    else show(town(0.3), "town");
    std::vector<ObjectId> none;
    editor.select(none);
    // Somebody has to be able to spawn.
    maker.open(Maker::Page::plan);
    w.app->draw_frame(1, 0.016f);
    keep("plan");
    REQUIRE(maker.keep());
    w.app->settle(20);
    editor.fix_all();
    for (const Problem& p : editor.problems()) std::printf("MAP %s %s\n", p.text.c_str(), p.hint.c_str());
    editor.save(path_from_utf8(folder) / "realplace.map", true);
    w.app->settle(20);
    Play& play = w.app->workbench().play();
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 60 && play.busy(); ++i) w.app->settle(10);
    for (const std::string& line : play.log()) std::printf("%s\n", line.c_str());
    INFO(play.verdict());
    REQUIRE(play.good());
    if (!server) return;
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "realplace", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "g_scriptDebug", "1", "+set", "developer", "1"});
    std::string output;
    const auto lived = [&] { return output.find("Received signal 11") == std::string::npos && output.find("Game Initialization completed") != std::string::npos; };
    for (int run = 0; run < 25 && !lived(); ++run) {
        output.clear();
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
    }
    std::printf("---- the game\n%s\n", output.c_str());
    CHECK(lived());
}

TEST_CASE("A real place comes from the search or from files, is shown, and one undo takes it back", "[window][place]") {
    Window w;
    Editor& editor = w.app->editor();
    Maker& maker = w.app->workbench().maker();
    const std::string before = write_map(editor.document().content());
    std::vector<WebRequest> asked;
    const TempDir kept;
    maker.place.cache = kept.path();
    const GeoPoint middle{5.5, 47.25};
    const auto arrived = [&] {
        for (int i = 0; i < 2000 && maker.place.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5)), w.app->settle(1);
        return !maker.place.busy();
    };
    // In place of the internet.
    maker.place.web = [&](const std::vector<WebRequest>& requests, const std::string& client, const std::function<bool()>&) -> Status {
        CHECK(client.find("spline") == std::string::npos);
        for (const WebRequest& r : requests) {
            asked.push_back(r);
            const std::string answer = !r.question.empty() ? town_json(middle) : r.url.find("search") != std::string::npos ? R"([{"display_name":"Little town, Nowhere","lat":"47.25","lon":"5.5"}])" : std::string();
            if (!answer.empty()) if (auto s = save_file(r.file, answer); !s) return s.error();
        }
        return {};
    };
    maker.open(Maker::Page::place);
    w.app->draw_frame(1, 0.016f);
    CHECK_FALSE(editor.live_active()); // nothing before a place is chosen
    maker.place.text = "Little t\xc3\xb6wn & co";
    maker.place.search();
    REQUIRE(arrived());
    REQUIRE(asked.size() == 1);
    CHECK(asked[0].url.ends_with("q=Little%20t%C3%B6wn%20%26%20co"));
    maker.place.get(middle, "Little town");
    REQUIRE(arrived());
    for (int i = 0; i < 4; ++i) w.app->draw_frame(1, 0.016f);
    REQUIRE(maker.place.ready());
    CHECK(asked.size() > 4);
    CHECK(editor.live_active());
    CHECK(maker.place.data->heights.values.empty()); // they did not arrive, and it works all the same
    const auto at = editor.document().history().position();
    REQUIRE(maker.keep());
    CHECK(editor.document().history().position() == at + 1);
    CHECK(editor.document().content().entities.size() > 10);
    editor.undo();
    w.app->settle(2);
    CHECK(write_map(editor.document().content()) == before);

    // Files, and then Cancel.
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("spline-place-" + std::to_string(process_id()) + ".geojson");
    REQUIRE(save_file(file, R"({"features":[{"properties":{"building":"yes"},"geometry":{"type":"Polygon","coordinates":[[[5.5,47.25],[5.5003,47.25],[5.5003,47.2502],[5.5,47.2502],[5.5,47.25]]]}}]})"));
    maker.open(Maker::Page::place);
    maker.place.open_files({file});
    REQUIRE(arrived());
    w.app->draw_frame(1, 0.016f);
    CHECK(maker.place.data->things.size() == 1);
    CHECK(editor.live_active());
    maker.close();
    CHECK(write_map(editor.document().content()) == before);
    std::error_code e;
    std::filesystem::remove(file, e);
    // Half a web page instead of an answer: a message, and the old place stays.
    maker.place.web = [](const std::vector<WebRequest>& requests, const std::string&, const std::function<bool()>&) -> Status { return save_file(requests[0].file, "<html>"); };
    maker.open(Maker::Page::place);
    maker.place.get({6, 48}, "Elsewhere");
    REQUIRE(arrived());
    w.app->draw_frame(1, 0.016f);
    CHECK(maker.place.data->things.size() == 1);
}
TEST_CASE("The windows that do a lot in one step show it, keep it, and one undo takes it back", "[window][maker]") {
    Window w;
    Editor& editor = w.app->editor();
    Maker& maker = w.app->workbench().maker();
    const std::string before = write_map(editor.document().content());
    const ObjectId red = editor.document().content().entities[0].primitives[0]->id;
    const auto steps = [&] { return editor.document().history().position(); };
    const auto frames = [&] { for (int i = 0; i < 4; ++i) w.app->draw_frame(1, 0.016f); };
    const auto back = [&] {
        editor.undo();
        w.app->settle(2);
        CHECK(write_map(editor.document().content()) == before);
        CHECK_FALSE(editor.script.graph().nodes.size() > 0);
    };
    using Page = Maker::Page;

    // Nothing selected: it says so instead of showing an empty window.
    w.run("edit.deselect"), w.run("edit.deselect");
    maker.open(Page::breaking);
    CHECK(maker.page() == Page::none);

    editor.select({red});
    maker.open(Page::breaking);
    maker.breaking.hole = true, maker.breaking.width = maker.breaking.height = 64, maker.breaking.rubble = true, maker.change();
    frames();
    CHECK(editor.live_active());
    const auto at = steps();
    REQUIRE(maker.keep());
    CHECK(steps() == at + 1);
    CHECK(maker.page() == Page::none);
    CHECK(std::any_of(editor.document().content().entities.begin(), editor.document().content().entities.end(), [](const Entity& e) { return e.classname() == "func_explosive"; }));
    back();

    // As an objective it has a script too, and the rubble still appears.
    editor.select({red});
    maker.open(Page::breaking);
    maker.breaking.by = BreakBy::dynamite, maker.breaking.hole = true, maker.breaking.width = maker.breaking.height = 64, maker.breaking.rubble = true, maker.objective = true, maker.change();
    frames();
    REQUIRE(maker.keep());
    for (const Entity& e : editor.document().content().entities) {
        if (e.classname() != "func_explosive") continue;
        for (const auto& k : e.keys) UNSCOPED_INFO(k.key << "=" << k.value);
        REQUIRE(e.find("target"));
        CHECK(e.find("scriptname"));
        CHECK(std::any_of(editor.document().content().entities.begin(), editor.document().content().entities.end(), [&](const Entity& o) { return o.find("targetname") && *o.find("targetname") == *e.find("target"); }));
    }
    CHECK(editor.script.graph().nodes.size() > 5);
    back();

    maker.open(Page::plan);
    frames();
    CHECK(editor.live_active());
    REQUIRE(maker.keep());
    CHECK(editor.script.graph().nodes.size() > 20);
    back();

    editor.select({red});
    maker.open(Page::behaviour);
    frames();
    REQUIRE(maker.keep());
    back();

    editor.select({red});
    maker.open(Page::scale);
    maker.factor = {2, 2, 2}, maker.change();
    frames();
    CHECK(editor.selection_bounds().size().x == 256);
    // Escape and Cancel take it back without an undo step.
    const auto still = steps();
    maker.close();
    CHECK(steps() == still);
    CHECK(write_map(editor.document().content()) == before);

    maker.open(Page::replace);
    maker.replace.find = "red", maker.replace.with = "green";
    frames();
    maker.open(Page::numbers);
    frames();
    maker.open(Page::kinds);
    frames();
    editor.set_kind_hidden(ThingKind::structural, true);
    CHECK(editor.object_hidden(red));
    editor.set_kind_hidden(ThingKind::structural, false);
    CHECK_FALSE(editor.object_hidden(red));

    // A name changes in the map and in the script, and one Undo brings both back.
    ScriptPanel& script = w.app->workbench().script();
    REQUIRE(editor.edit("Name", [&](MapEdit& e) -> Status {
        auto id = e.add_entity("func_button");
        if (!id) return id.error();
        if (auto s = e.set_key(*id, "targetname", "bell"); !s) return s;
        auto other = e.add_entity("target_relay");
        if (!other) return other.error();
        return e.set_key(*other, "targetname", "light");
    }));
    maker.open(Page::recipes);
    frames();
    maker.recipe = "countdown", maker.answers = {"bell", "light", "5", "# seconds"};
    frames();
    REQUIRE(maker.add_recipe_now());
    const auto uses = [&](const char* name) { return count_name(editor.document().content(), editor.script.graph(), *editor.script.catalogue, name); };
    CHECK(uses("bell").script == 1);
    maker.rename("bell");
    maker.new_name = "big_bell";
    frames();
    REQUIRE(maker.rename_now());
    CHECK_FALSE(uses("bell").any());
    CHECK(uses("big_bell").map == 1);
    CHECK(uses("big_bell").script == 1);
    editor.undo();
    CHECK(uses("bell").map == 1);
    CHECK(uses("bell").script == 1);
    script.find("light");
    frames();
    script.find("");
    editor.undo_script();
    maker.close();
    back();

    // The ground tool leads to it, and a small landscape is quick.
    maker.open(Page::landscape);
    frames();
    CHECK_FALSE(editor.live_active()); // not before the first click
    maker.land.width = maker.land.depth = 2048, maker.change();
    frames();
    REQUIRE(maker.keep());
    CHECK(editor.document().content().entities.size() > 1);
    back();
}

// Everything new in one map: looked at, compiled, and run by the server of the game.
TEST_CASE("The real game runs a planned match on a whole landscape", "[.][realmake]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    w.empty_map();
    Editor& editor = w.app->editor();
    Maker& maker = w.app->workbench().maker();
    editor.settings.brightness = 1.4;
    GameProfile& profile = editor.settings.profiles[0];
    const std::filesystem::path home = path_from_utf8(folder) / "realmake";
    profile.home_path = home;
    const auto keep = [&](const char* name) {
        w.app->settle(40);
        w.keep((std::string(folder) + "/" + name + ".png").c_str());
    };
    using Page = Maker::Page;
    const auto timed = [&](const char* what, const auto& run) {
        const auto t = std::chrono::steady_clock::now();
        run();
        std::printf("%s: %.0f ms\n", what, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    };
    if (!std::getenv("SPLINE_ONLY_PLAY")) {
        const LandKind kinds[] = {LandKind::hills, LandKind::valley, LandKind::mountains, LandKind::dunes, LandKind::coast, LandKind::islands};
        for (int i = 0; i < 6; ++i) {
            maker.open(Page::landscape);
            maker.theme = i == 3 ? 1 : i == 2 ? 2 : 0;
            maker.land.ground.clear();
            maker.land.water = i >= 4 || i == 1 ? "x" : "";
            maker.close();
            maker.open(Page::landscape); // reads the theme
            maker.land.kind = kinds[i];
            maker.change();
            w.app->draw_frame(1, 0.016f);
            maker.change();
            timed(to_string(kinds[i]), [&] { w.app->draw_frame(1, 0.016f); });
            w.look({-4300, -4300, 2600}, 45, -28);
            keep(("land_" + std::to_string(i)).c_str());
            maker.close();
        }
    }
    maker.theme = 0, maker.land.ground.clear(), maker.land.water = "x";
    maker.open(Page::landscape);
    maker.land.kind = LandKind::hills;
    maker.change();
    w.app->draw_frame(1, 0.016f);
    REQUIRE(maker.keep());
    maker.plan.stages = {{"bridge", "River Bridge", {}, {}, true}, {"dynamite", "Main Gate", {}, {}, true}, {"flag", "Old City", {}, {}, false}, {"documents", "Secret Plans", {}, {}, false}};
    timed("plan", [&] { maker.open(Page::plan); w.app->draw_frame(1, 0.016f); });
    w.look({-4300, -2600, 1900}, 28, -25);
    keep("plan");
    REQUIRE(maker.keep());
    script_settle(w);
    keep("plan_done");
    // A house with all behaviours, and walls that break, at the start.
    const Vec3 start = maker.plan.from;
    double shift = 0;
    for (const BehaviourInfo& b : behaviours()) {
        INFO(b.id);
        std::vector<ObjectId> box;
        REQUIRE(editor.edit("Box", [&](MapEdit& e) -> Status {
            ShapeSpec s;
            const Vec3 at = start + Vec3{200, -600 + shift, 8};
            s.box = {at, at + Vec3{16, 96, 128}};
            auto made = add_shape(editor.document(), e, s, {"egypt_walls_sd/bigblock02", "egypt_walls_sd/bigblock02", "egypt_walls_sd/bigblock02"});
            if (!made) return made.error();
            box = *made;
            return {};
        }));
        editor.select(box);
        maker.open(Page::behaviour);
        maker.behaviour = {b.id, b.usual, b.usual_speed}, maker.change();
        w.app->draw_frame(1, 0.016f);
        REQUIRE(maker.keep());
        shift += 160;
    }
    for (int i = 0; i < 3; ++i) {
        std::vector<ObjectId> box;
        REQUIRE(editor.edit("Box", [&](MapEdit& e) -> Status {
            ShapeSpec s;
            const Vec3 at = start + Vec3{-200, -500 + i * 360.0, 4};
            s.box = {at, at + Vec3{24, 320, 160}};
            auto made = add_shape(editor.document(), e, s, {"egypt_walls_sd/bigblock02", "egypt_walls_sd/bigblock02", "egypt_walls_sd/bigblock02"});
            if (!made) return made.error();
            box = *made;
            return {};
        }));
        editor.select(box);
        maker.open(Page::breaking);
        maker.breaking.hole = i > 0, maker.breaking.rubble = i > 0, maker.breaking.by = i == 2 ? BreakBy::dynamite : BreakBy::satchel, maker.objective = i == 2, maker.objective_name = "Bunker Wall";
        maker.change();
        w.app->draw_frame(1, 0.016f);
        if (i == 2) w.look(start + Vec3{-900, -300, 320}, 20, -12), keep("break");
        REQUIRE(maker.keep());
    }
    // The dynamite objective comes to the four of the plan. What players would do:
    REQUIRE(editor.script.edit("Try it", [](Graph& g) {
        add_script_text(g, "game_manager\n{\n\ttrigger try\n\t{\n\t\twait 3000\n\t\ttrigger game_manager stage1_done\n\t\twait 1000\n\t\talertentity main_gate_1\n\t\twait 1000\n\t\ttrigger old_city_1 allied_capture\n\t\twait 1000\n\t\talertentity bunker_wall_1\n\t\twait 1000\n\t}\n}\nhelper\n{\n\tspawn\n\t{\n\t\twait 1000\n\t\ttrigger game_manager try\n\t}\n}\n");
        return Status{};
    }));
    REQUIRE(editor.edit("Helper", [&](MapEdit& e) -> Status {
        const auto id = e.add_entity("info_notnull");
        if (!id) return id.error();
        if (auto s = e.set_key(*id, "origin", "0 0 1000"); !s) return s;
        if (auto s = e.set_key(*id, "scriptname", "helper"); !s) return s;
        int i = 0;
        for (const char* name : {"recipe_relay", "shell_1", "shell_2", "shell_3"}) {
            const auto more = e.add_entity(i ? "info_notnull" : "target_relay");
            if (!more) return more.error();
            if (auto s = e.set_key(*more, "origin", std::to_string(200 * i++) + " 300 1000"); !s) return s;
            if (auto s = e.set_key(*more, "targetname", name); !s) return s;
        }
        return {};
    }));
    REQUIRE(editor.script.edit("Recipes", [](Graph& g) -> Status {
        for (const ScriptRecipe& r : script_recipes()) {
            const std::vector<std::string> answers = r.id == "later" ? std::vector<std::string>{"4", "recipe_relay", "It is open"} : r.id == "shells" ? std::vector<std::string>{"shell_1", "shell_2", "shell_3", "3", "50"} : std::vector<std::string>{};
            if (answers.empty()) continue;
            if (auto made = add_recipe(g, r, answers); !made) return made.error();
        }
        return {};
    }));
    script_settle(w);
    editor.select({});
    editor.fix_all();
    script_settle(w);
    for (const Problem& p : editor.problems()) std::printf("MAP %s %s\n", p.text.c_str(), p.hint.c_str());
    for (const GraphProblem& p : editor.script.checked().problems) std::printf("SCRIPT %s %s\n", p.message.c_str(), p.hint.c_str());
    w.look(start + Vec3{-1200, -900, 700}, 40, -20);
    keep("start");
    editor.save(path_from_utf8(folder) / "realmake.map", true);
    w.app->settle(20);
    Play& play = w.app->workbench().play();
    w.app->workbench().actions().run("play.compile");
    for (int i = 0; i < 60 && play.busy(); ++i) w.app->settle(10);
    for (const std::string& line : play.log()) std::printf("%s\n", line.c_str());
    INFO(play.verdict());
    REQUIRE(play.good());
    if (!server) return;
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "realmake", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "g_scriptDebug", "1", "+set", "developer", "1"});
    std::string output;
    const auto lived = [&] { return output.find("Received signal 11") == std::string::npos && output.find("Game Initialization completed") != std::string::npos; };
    for (int run = 0; run < 25; ++run) {
        output.clear();
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(25);
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
        if (lived()) break;
    }
    std::printf("---- the game\n%s\n", output.c_str());
    CHECK(lived());
    for (const char* text : {"setstate main_gate_1_area invisible", "setstate main_gate_1_area default", "alertentity river_bridge_1_forward", "setstate old_city_1 default", "setstate secret_plans_1_goal default", "alertentity recipe_relay"}) {
        INFO(text);
        CHECK(output.find(std::string("GScript Action: ") + text) != std::string::npos);
    }
}

TEST_CASE("The World tab goes anywhere, and what is in its frame becomes the map", "[window][place][world]") {
    Window w;
    Editor& editor = w.app->editor();
    Workbench& bench = w.app->workbench();
    WorldPanel& world = bench.world();
    PlacePanel& place = bench.maker().place;
    const std::string before = write_map(editor.document().content());
    CHECK_FALSE(world.web); // tests never ask the real servers
    const TempDir kept;
    place.cache = kept.path();
    const PlaceData little = town();
    const auto painted = painted_web(little);
    int pictures = 0;
    world.web = [&](const std::vector<WebRequest>& requests, const std::string& client, const std::function<bool()>& stop) { pictures += static_cast<int>(requests.size()); return painted(requests, client, stop); };
    place.web = [&](const std::vector<WebRequest>& requests, const std::string&, const std::function<bool()>&) -> Status {
        for (const WebRequest& r : requests) {
            const std::string answer = !r.question.empty() ? town_json(little.middle) : r.url.find("search") != std::string::npos ? R"([{"display_name":"Nowhere","lat":"47.25","lon":"5.5","boundingbox":["47.245","47.255","5.49","5.51"]},{"display_name":"Nowhere, far away","lat":"-33.86","lon":"151.2"}])" : std::string();
            if (!answer.empty()) if (auto s = save_file(r.file, answer); !s) return s.error();
        }
        return {};
    };
    const auto wait = [&] {
        for (int i = 0; i < 2000 && (place.busy() || world.loading()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5)), w.app->settle(1);
        for (int i = 0; i < 4; ++i) w.app->draw_frame(1, 0.016f);
    };
    w.run("window.world");
    w.app->draw_frame(1, 0.016f), w.app->draw_frame(1, 0.016f);
    CHECK_FALSE(world.name().empty()); // somewhere in the world
    CHECK(editor.settings.world_last.name == world.name());
    const std::string first = world.name();
    world.random_place();
    CHECK(world.name() != first);

    // Search, choose one of two.
    place.text = "Nowhere", place.search(true);
    wait();
    REQUIRE(place.found().size() == 2);
    place.forget_found();
    world.go(little.middle, 17, "Nowhere");
    wait();
    CHECK(pictures > 4);
    const ImVec2 mid = world.screen(little.middle);
    CHECK(world.frame().lon == 5.5);

    // A click brings the frame, a drag beside it moves the map, both without any edge.
    const ImVec2 aside{mid.x - 260, mid.y + 10};
    place.spec.width = place.spec.depth = 100;
    w.app->draw_frame(1, 0.016f);
    const GeoPoint start = world.middle();
    w.drag(aside, {aside.x + 100, aside.y});
    CHECK(world.middle().lon < start.lon);
    CHECK(world.frame().lon == 5.5);
    CHECK(std::abs(world.screen(little.middle).x - mid.x - 100) < 1.5f);
    w.click(aside);
    CHECK(world.frame().lon < 5.5);
    CHECK(std::abs(world.screen(world.frame()).x - aside.x) < 1);
    CHECK(world.name().empty());
    // The frame itself, and its corner.
    w.drag(aside, {aside.x + 40, aside.y + 30});
    CHECK(std::abs(world.screen(world.frame()).x - aside.x - 40) < 1.5f);
    CHECK(std::abs(world.screen(world.frame()).y - aside.y - 30) < 1.5f);
    const LocalFrame metres(world.frame());
    w.drag(world.screen(metres.to_degrees({50, 50})), world.screen(metres.to_degrees({75, 60})));
    CHECK(place.spec.width == Catch::Approx(150).margin(6));
    CHECK(place.spec.depth == Catch::Approx(120).margin(6));

    const double before_it = world.zoom();
    world.go(little.middle, 17, "Nowhere");
    w.app->draw_frame(1, 0.016f);
    const float unit = ImGui::GetFontSize();
    w.click({world.canvas_end().x - unit * 1.5f, world.canvas_start().y + unit * 1.5f}); // the button +
    CHECK(world.zoom() == before_it + 1);
    CHECK(world.frame().lon == 5.5);

    // To the other side of the Earth and over the edge of the picture.
    world.go({179.99, -20}, 14, "Edge");
    w.app->draw_frame(1, 0.016f);
    const ImVec2 edge = world.screen({179.99, -20});
    CHECK(std::abs(world.screen({-179.99, -20}).x - edge.x) < 300);
    w.click({edge.x + 250, edge.y});
    CHECK(world.frame().lon < -179.9);
    for (const double lat : {-84.0, 84.0}) world.go({0, lat}, 2, "Pole"), w.app->draw_frame(1, 0.016f);

    // Build it.
    world.go(little.middle, 17, "Nowhere");
    place.spec.width = 200, place.spec.depth = 120;
    world.build();
    wait();
    REQUIRE(place.ready());
    CHECK(editor.live_active());
    CHECK(place.data->middle.lon == 5.5);
    CHECK(bench.maker().page() == Maker::Page::place);
    REQUIRE(bench.maker().keep());
    CHECK(editor.document().content().entities.size() > 5);
    editor.undo();
    w.app->settle(2);
    CHECK(write_map(editor.document().content()) == before);

    // Without a connection it says so, and stays usable.
    world.web = [](const std::vector<WebRequest>&, const std::string&, const std::function<bool()>&) -> Status { return Error{ErrorCode::io, "the server cannot be reached.", "", ""}; };
    w.run("window.world");
    world.go({10, 10}, 9, "Elsewhere");
    wait();
    world.go({10, 10}, 9.2, "Elsewhere");
    wait();
    // The settings keep the places.
    editor.settings.world_saved = {{"My town", 5.5, 47.25, 17}};
    const TempDir folder;
    REQUIRE(save_settings(folder.path(), write_settings(editor.settings)));
    const auto again = load_settings(folder.path());
    REQUIRE(again);
    REQUIRE(again->world_saved.size() == 1);
    CHECK(again->world_saved[0].name == "My town");
    CHECK(again->world_last.name == "Elsewhere");
}

// Asks the real servers for what is on a few screens. Only by hand, and not often.
TEST_CASE("The World tab with the real map", "[.][realworld]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    WorldPanel& world = w.app->workbench().world();
    PlacePanel& place = w.app->workbench().maker().place;
    place.cache = path_from_utf8(folder) / "places";
    int asked = 0;
    world.web = [&](const std::vector<WebRequest>& requests, const std::string& client, const std::function<bool()>& stop) { asked += static_cast<int>(requests.size()); return web_get(requests, client, stop); };
    w.run("window.world");
    const auto look = [&](const char* name, GeoPoint at, double zoom, WorldLayer layer, bool hills) {
        world.layer = layer, world.hills = hills;
        world.go(at, zoom, name);
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < 4000 && (i < 5 || world.loading()); ++i) w.app->settle(1), std::this_thread::sleep_for(std::chrono::milliseconds(5));
        std::printf("%s: %.1f s, %d pictures so far. %s\n", name, std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count(), asked, world.problem().c_str());
        w.keep((std::string(folder) + "/" + name + ".png").c_str());
    };
    look("carentan", {-1.2437, 49.3056}, 16, WorldLayer::streets, false);
    look("europe", {8, 48}, 5, WorldLayer::streets, false);
    look("salzburg_hills", {13.0470, 47.7985}, 13, WorldLayer::streets, true);
    look("salzburg_satellite", {13.0470, 47.7985}, 13, WorldLayer::satellite, true);
}

// Shells of the real game: with the area that the game takes when a map says nothing,
// with the one that the editor adds, and below a roof that is above the sky.
TEST_CASE("Shells fly over the sky of the real game", "[.][realmortar]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    for (const bool ours : {false, true}) {
        Window w(game);
        Editor& editor = w.app->editor();
        Play& play = w.app->workbench().play();
        const std::filesystem::path home = path_from_utf8(folder) / (ours ? "after" : "before");
        GameProfile& profile = editor.settings.profiles[0];
        REQUIRE(profile.kind == GameKind::etlegacy);
        profile.home_path = home;
        editor.new_map();
        REQUIRE(w.app->settle(60));
        REQUIRE(editor.edit("Field", [&](MapEdit& e) -> Status {
            const ShaderId wall = e.shader("egypt_floor_sd/stonefloor03"), sky = e.shader("skies/sd_siwa");
            const ObjectId world = editor.document().content().entities[0].id;
            const auto box = [&](Vec3 low, Vec3 high, ShaderId with) { return e.add_primitive(world, make_box(low, high, with)); };
            for (const auto& made : {box({-2048, -2048, -16}, {2048, 2048, 0}, wall), box({-2048, -2048, 512}, {2048, 2048, 528}, sky), box({-2064, -2048, 0}, {-2048, 2048, 512}, wall), box({2048, -2048, 0}, {2064, 2048, 512}, wall),
                                     box({-2048, -2064, 0}, {2048, -2048, 512}, wall), box({-2048, 2048, 0}, {2048, 2064, 512}, wall), box({0, 700, 1800}, {600, 1300, 1816}, wall)}) if (!made) return made.error();
            const auto point = [&](const char* what, const char* name, const char* target, const char* origin) -> Status {
                const auto id = e.add_entity(what);
                if (!id) return id.error();
                for (const auto& [k, v] : {std::pair("targetname", name), std::pair("target", target), std::pair("origin", origin)}) {
                    if (*v) if (auto s = e.set_key(*id, k, v); !s) return s;
                }
                return {};
            };
            for (const auto& [n, y] : {std::pair("free", "0"), std::pair("roof", "1000")}) {
                if (auto s = point("shooter_mortar", (std::string("shoot_") + n).c_str(), (std::string("top_") + n).c_str(), (std::string("-1500 ") + y + " 32").c_str()); !s) return s;
                if (auto s = point("info_notnull", (std::string("top_") + n).c_str(), "", (std::string("0 ") + y + " 400").c_str()); !s) return s;
            }
            const auto manager = e.add_entity("script_multiplayer");
            if (!manager) return manager.error();
            if (auto s = e.set_key(*manager, "scriptname", "game_manager"); !s) return s;
            if (auto s = e.set_key(*manager, "origin", "0 0 64"); !s) return s;
            if (ours) return {};
            if (auto s = e.set_key(world, "mapcoordsmins", "-128 128"); !s) return s; // SP_worldspawn in g_spawn.c
            return e.set_key(world, "mapcoordsmaxs", "128 -128");
        }));
        w.app->workbench().actions().run("play.compile");
        for (int i = 0; i < 30 && play.busy(); ++i) w.app->settle(10);
        REQUIRE(play.good());
        CHECK(std::filesystem::exists(home / "etmain" / "maps" / "untitled_tracemap.tga"));
        REQUIRE(save_file(home / "etmain" / "maps" / "untitled.script", "game_manager\n{\n\tspawn\n\t{\n\t\twait 3000\n\t\talertentity shoot_free\n\t\talertentity shoot_roof\n\t}\n}\n", {.backups = 0}));
        std::error_code ec;
        std::filesystem::create_directories(home / "legacy", ec);
        REQUIRE(save_file(home / "legacy" / "shells.lua", R"(local seen, ended, lifted = {}, 0, false
function et_RunFrame(time)
  -- The shells turn in a place above the sky, where no entity of a map can be.
  for i = 64, 1021 do
    local name = not lifted and et.gentity_get(i, "inuse") and et.gentity_get(i, "targetname")
    if name == "top_free" then et.gentity_set(i, "s.origin", {0, 0, 1500}) end
    if name == "top_roof" then et.gentity_set(i, "s.origin", {0, 1000, 1500}) end
  end
  lifted = true
  for i = 64, 1021 do
    local shell = et.gentity_get(i, "inuse") and et.gentity_get(i, "s.weapon") == 17 and et.gentity_get(i, "classname") ~= "shooter_mortar"
    local s = seen[i]
    if shell and et.gentity_get(i, "s.eType") ~= 0 then
      local p = et.gentity_get(i, "r.currentOrigin")
      if not s then s = { y = p[2] < 500 and "free" or "roof", top = 0 }; seen[i] = s end
      s.x, s.z = p[1], p[3]
      if p[3] > s.top then s.top = p[3] end
    elseif s then
      et.G_Print(string.format("SHELL %s %s x %.0f z %.0f top %.0f\n", s.y, shell and "exploded" or "vanished", s.x, s.z, s.top))
      seen[i] = nil
      ended = ended + 1
      if ended == 2 then et.G_Print("SHELLS DONE\n") end
    end
  end
end
)", {.backups = 0}));
        profile.executable = path_from_utf8(server);
        auto command = launch_command(profile, "untitled", home, editor.settings.play);
        REQUIRE(command);
        command->hidden = true;
        auto& a = command->arguments;
        a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "developer", "1", "+set", "lua_modules", "shells.lua", "+set", "logfile", "2"});
        std::string output;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(90);
        while (output.find("SHELLS DONE") == std::string::npos && std::chrono::steady_clock::now() < end) {
            output.clear();
            static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end || output.find("SHELLS DONE") != std::string::npos; }));
        }
        INFO(output);
        CHECK(output.find(ours ? "SHELL free exploded" : "SHELL free vanished") != std::string::npos);
        CHECK(output.find("SHELL roof vanished") != std::string::npos);
        for (std::size_t at = output.find("SHELL "); at != std::string::npos; at = output.find("SHELL ", at + 1)) std::printf("%s: %s\n", ours ? "after" : "before", output.substr(at, output.find('\n', at) - at).c_str());
        for (const std::string& warning : play.warnings()) std::printf("%s: %s\n", ours ? "after" : "before", warning.c_str());
    }
}

TEST_CASE("Stairs and spirals are drawn, and make new steps when they are dragged higher", "[window][build][stairs]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    const char* folder = std::getenv("SPLINE_KEEP_PICTURES");
    editor.settings.block_height = 64, editor.settings.step = 16, editor.settings.stairs_fit = true;
    const auto steps = [&] {
        const auto found = find_stairs(editor.document(), editor.selection());
        REQUIRE(found.size() == 1);
        CHECK(found[0].as_made);
        return found[0].count;
    };
    const auto press = [&](const char* name) {
        ImGui::SetWindowFocus("Inspector");
        w.app->settle(0.1);
        ImGuiWindow* inspector = ImGui::FindWindowByName("Inspector");
        REQUIRE(inspector);
        ImGui::ActivateItemByID(ImHashStr(name, 0, inspector->GetID("stairs")));
        for (int i = 0; i < 2; ++i) w.app->draw_frame(1, 0.016f);
        w.app->settle(0.05);
    };
    for (const bool round : {false, true}) {
        w.look({64, -200, 230}, 90, -40);
        w.run(round ? "tool.spiral" : "tool.stairs");
        if (folder && round) w.app->settle(0.2), w.keep((std::string(folder) + "/spiral-tool.png").c_str());
        w.drag(w.at({0, 0, 0}), w.at({128, round ? 128.0 : 64.0, 0}));
        const int first = steps();
        CHECK(first == (round ? 8 : 4)); // a turn needs at least 8
        // Another click on the same place does not take a single step.
        const ObjectId whole = editor.selection()[0];
        for (int i = 0; i < 3; ++i) {
            w.click(w.at(round ? Vec3{64, 64, 64} : Vec3{100, 30, 64}));
            CHECK(editor.selection() == std::vector<ObjectId>{whole});
        }
        // The upper dot.
        const auto lift = [&](double by) {
            const Aabb box = editor.selection_bounds();
            const Vec3 top{box.center().x, box.center().y, box.max.z};
            w.drag(w.at(top), w.at(top + Vec3{0, 0, by}));
            return editor.selection_bounds().max.z - box.max.z;
        };
        const double higher = lift(96);
        CHECK(higher > 60);
        CHECK(steps() == static_cast<int>(std::ceil((64 + higher) / 16)));
        if (round) CHECK(find_stairs(editor.document(), editor.selection())[0].stairs.degrees == steps() * 45);
        if (folder) w.app->settle(0.2), w.keep((std::string(folder) + (round ? "/spiral.png" : "/stairs-higher.png")).c_str());
        const int now = steps();
        press("Steps fit the size"); // off
        CHECK_FALSE(find_stairs(editor.document(), editor.selection())[0].stairs.fit);
        w.look({294, -366, 300}, 120, -22);
        CHECK(lift(96) > 60);
        CHECK(steps() == now);
        press("Steps fit the size");
        CHECK(steps() == static_cast<int>(std::ceil(editor.selection_bounds().max.z / 16 - 1e-6)));
        for (int i = 0; i < 4; ++i) editor.undo();
        CHECK(steps() == first);
        editor.undo();
        CHECK(editor.selection().empty());
    }
}

// Compiles stairs and spirals with the textures of the game and looks at them.
TEST_CASE("Spirals can be compiled", "[.][realstairs]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !folder) SKIP("SPLINE_GAME and SPLINE_KEEP_PICTURES are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    editor.settings.profiles[0].home_path = path_from_utf8(folder) / "home";
    editor.new_map();
    REQUIRE(w.app->settle(60));
    editor.settings.room_height = 400;
    editor.ready_room();
    REQUIRE(editor.edit("Stairs", [&](MapEdit& e) -> Status {
        Stairs s;
        s.spiral = true;
        for (const int i : {0, 1, 2}) {
            const double x = -160 + i * 130;
            s.box = {{x, 0, 0}, {x + 120, 120, 150}};
            s.degrees = i == 1 ? 540 : 300, s.pole = i != 2, s.solid = i == 0, s.right = i == 2;
            if (i == 1) s.box.max.z = 180;
            if (const auto id = add_stairs(editor.document(), e, s, "egypt_walls_sd/stucco03"); !id) return id.error();
        }
        return {};
    }));
    w.app->workbench().actions().run("play.compile");
    Play& play = w.app->workbench().play();
    for (int i = 0; i < 30 && play.busy(); ++i) w.app->settle(10);
    REQUIRE(play.good());
    w.look({30, -170, 160}, 90, -22);
    editor.select({});
    w.run("view.game");
    w.app->settle(5);
    w.keep((std::string(folder) + "/spirals.png").c_str());
}

TEST_CASE("Bases, cabinets and fences take few clicks", "[window][build][quick]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    const char* folder = std::getenv("SPLINE_KEEP_PICTURES");
    const auto keep = [&](const char* name) { if (folder) w.app->settle(0.2), w.keep((std::string(folder) + "/" + name + ".png").c_str()); };
    const auto count = [&](std::string_view kind) {
        const auto& all = editor.document().content().entities;
        return std::count_if(all.begin(), all.end(), [&](const Entity& e) { return e.classname() == kind; });
    };
    REQUIRE(editor.edit("Rooms", [&](MapEdit& e) -> Status {
        ShapeSpec s;
        s.kind = ShapeKind::room, s.wall = 16;
        s.box = {{-600, -400, 0}, {600, 400, 192}};
        const auto made = add_shape(editor.document(), e, s, {"test/wall", "", ""});
        return made ? Status() : Status(made.error());
    }));
    w.app->settle(0.2);
    Tools& tools = w.app->workbench().views().tools();
    w.look({-300, -390, 180}, 90, -35);
    w.run("tool.base");
    CHECK(tools.tool() == Tool::base);
    const bool first_axis = tools.quick.base.axis;
    w.click(w.at({-300, -60, 0}));
    for (int i = 0; i < 50 && tools.quick.busy(); ++i) w.app->settle(0.1);
    CHECK(count("team_CTF_redspawn") + count("team_CTF_bluespawn") == 16);
    CHECK(count("team_WOLF_objective") == 1);
    CHECK(tools.tool() == Tool::select);
    CHECK(editor.selection().size() == 17);
    keep("base");
    editor.undo(); // one step
    CHECK(count("team_WOLF_objective") == 0);
    editor.redo();
    CHECK(tools.quick.base.axis != first_axis);
    w.look({300, -390, 180}, 90, -35);
    w.run("tool.base");
    w.click(w.at({300, -60, 0}));
    for (int i = 0; i < 50 && tools.quick.busy(); ++i) w.app->settle(0.1);
    CHECK(count("team_CTF_redspawn") == 16);
    CHECK(count("team_CTF_bluespawn") == 16);

    // A click on the wall in front.
    w.look({0, 100, 100}, 90, -10);
    w.run("tool.supplies");
    keep("supplies-tool");
    w.click(w.at({0, 400, 60}));
    REQUIRE(count("misc_cabinet_health") == 1);
    CHECK(count("trigger_heal") == 1);
    CHECK(count("trigger_ammo") == 1);
    for (const Entity& e : editor.document().content().entities) {
        if (e.classname() != "misc_cabinet_health") continue;
        CHECK(*e.find("angle") == "270");
        CHECK(e.find("origin")->find(" 392 0") != std::string::npos);
    }
    keep("supplies");

    // Three corners, one taken back, and Enter.
    w.look({0, -390, 250}, 90, -40);
    w.run("tool.fence");
    w.click(w.at({-160, 0, 0})), w.click(w.at({160, 0, 0})), w.click(w.at({200, 120, 0}));
    CHECK(tools.quick.fence.corners.size() == 3);
    w.run("edit.undo");
    CHECK(tools.quick.fence.corners.size() == 2);
    w.click(w.at({160, 160, 0}));
    tools.quick.fence.random = true;
    keep("fence-tool");
    CHECK(tools.waiting());
    REQUIRE(tools.confirm());
    REQUIRE(editor.selection().size() == 1);
    auto found = find_fences(editor.document(), editor.selection());
    REQUIRE(found.size() == 1);
    CHECK(found[0].fence.corners.size() == 3);
    CHECK(found[0].as_made);
    CHECK(found[0].fence.random);
    CHECK(tools.quick.fence.seed != found[0].fence.seed); // the next one looks different
    keep("fence");
    const auto posts = found[0].line.posts.size();
    REQUIRE(editor.edit("Scale", [&](MapEdit& e) { return resize(editor.document(), e, editor.selection(), 0, true, 200, true); }));
    CHECK(find_fences(editor.document(), editor.selection())[0].line.posts.size() > posts);
    // Escape drops the line first, and then the tool.
    w.run("tool.fence");
    w.click(w.at({-160, 0, 0}));
    tools.cancel();
    CHECK(tools.tool() == Tool::fence);
    tools.cancel();
    CHECK(tools.tool() == Tool::select);

    // The balance of all that.
    w.run("view.balance");
    Maker& maker = w.app->workbench().maker();
    for (int i = 0; i < 100 && maker.checking(); ++i) w.app->settle(0.1);
    REQUIRE(maker.balance());
    REQUIRE(*maker.balance());
    CHECK((*maker.balance())->seen.size() == 2);
    keep("balance");
    maker.close();

    // Stairs with a railing, by the switch.
    editor.settings.stairs_railing = true;
    w.look({64, -300, 200}, 90, -30);
    w.run("tool.stairs");
    w.drag(w.at({0, -100, 0}), w.at({128, -40, 0}));
    auto stairs = find_stairs(editor.document(), editor.selection());
    REQUIRE(stairs.size() == 1);
    CHECK(stairs[0].stairs.railing);
    keep("railing");
    tools.set_stairs_railing(false);
    CHECK_FALSE(find_stairs(editor.document(), editor.selection())[0].stairs.railing);
    editor.undo();
    CHECK(find_stairs(editor.document(), editor.selection())[0].stairs.railing);
}

TEST_CASE("Command posts and nests are placed with a click and change later", "[window][quick]") {
    Window w;
    Editor& editor = w.app->editor();
    const char* folder = std::getenv("SPLINE_KEEP_PICTURES");
    const auto keep = [&](const char* name) { if (folder) w.app->settle(0.2), w.keep((std::string(folder) + "/" + name + ".png").c_str()); };
    const auto count = [&](std::string_view kind) {
        const auto& all = editor.document().content().entities;
        return std::count_if(all.begin(), all.end(), [&](const Entity& e) { return e.classname() == kind; });
    };
    REQUIRE(editor.edit("Room", [&](MapEdit& e) -> Status {
        ShapeSpec s;
        s.kind = ShapeKind::room, s.wall = 16;
        s.box = {{-600, -400, 0}, {600, 400, 192}};
        const auto made = add_shape(editor.document(), e, s, {"test/wall", "", ""});
        return made ? Status() : Status(made.error());
    }));
    w.app->settle(0.2);
    Tools& tools = w.app->workbench().views().tools();
    const auto post = [&] { return find_post(editor.document(), editor.script.graph(), editor.selection().empty() ? 0 : editor.selection()[0]); };
    const auto press = [&](const char* section, const char* name) {
        ImGui::SetWindowFocus("Inspector");
        w.app->settle(0.1);
        ImGuiWindow* inspector = ImGui::FindWindowByName("Inspector");
        REQUIRE(inspector);
        ImGui::ActivateItemByID(ImHashStr(name, 0, inspector->GetID(section)));
        for (int i = 0; i < 2; ++i) w.app->draw_frame(1, 0.016f);
        w.app->settle(0.1);
    };
    w.look({0, -200, 100}, 90, -10);
    w.run("tool.command_post");

    tools.quick.post.who = Builders::axis;
    w.mouse(w.at({0, 400, 60}));
    keep("post-tool");
    w.click(w.at({0, 400, 60}));
    REQUIRE(post());
    CHECK(post()->spec.who == Builders::axis);
    CHECK(post()->spec.yaw == 270);
    CHECK(post()->spec.place.y == 380);
    CHECK(count("func_constructible") == 1);
    CHECK(tools.tool() == Tool::select);
    keep("post");
    const std::size_t nodes = editor.script.graph().nodes.size();
    CHECK(nodes > 0);
    // The Inspector changes who can build it.
    press("post", "Both teams");
    REQUIRE(post());
    CHECK(post()->spec.who == Builders::both);
    CHECK(count("func_constructible") == 2);
    CHECK(editor.script.graph().nodes.size() > nodes);
    keep("post-both");
    editor.undo();
    CHECK(count("func_constructible") == 1);
    CHECK(editor.script.graph().nodes.size() == nodes);
    editor.undo();
    CHECK(count("func_constructible") == 0);
    // A gun that shoots to where the mouse was dragged
    w.look({0, -390, 180}, 90, -35);
    w.run("tool.mg_nest");
    w.drag(w.at({-100, -100, 0}), w.at({60, -100, 0}));
    REQUIRE(post());
    CHECK(post()->spec.ready);
    CHECK(post()->spec.yaw == 0);
    CHECK(count("misc_mg42") == 1);
    CHECK(count("func_constructible") == 0);
    keep("nest");
    press("post", "Engineers build it first");
    REQUIRE(post());
    CHECK_FALSE(post()->spec.ready);
    CHECK(count("func_constructible") == 2);
    CHECK(count("misc_constructiblemarker") == 1);
    keep("nest-build");
    // A base with everything, that changes its team later
    editor.undo(), editor.undo();
    CHECK(count("misc_mg42") == 0);
    w.look({-300, -390, 180}, 90, -35);
    w.run("tool.base");
    auto& base = tools.quick.base;
    base.axis = true, base.count = 6, base.cabinets = base.post = true, base.nests = 1;
    keep("base-tool");
    w.click(w.at({-300, -60, 0}));
    for (int i = 0; i < 50 && tools.quick.busy(); ++i) w.app->settle(0.1);
    CHECK(count("team_CTF_redspawn") == 6);
    CHECK(count("misc_cabinet_health") == 1);
    CHECK(count("func_constructible") == 1);
    CHECK(count("misc_mg42") == 1);
    w.look({-500, -390, 180}, 50, -28);
    keep("base-all");
    press("base", "Allies");
    CHECK(count("team_CTF_redspawn") == 0);
    CHECK(count("team_CTF_bluespawn") == 6);
    CHECK(editor.selection().size() == 7);
    keep("base-allies");
    editor.undo();
    CHECK(count("team_CTF_redspawn") == 6);
    editor.undo();
    CHECK(count("misc_mg42") + count("team_CTF_redspawn") + count("func_constructible") == 0);
    base.capture = true;
    w.look({-300, -390, 180}, 90, -35);
    w.run("tool.base");
    w.click(w.at({-300, -60, 0}));
    for (int i = 0; i < 50 && tools.quick.busy(); ++i) w.app->settle(0.1);
    CHECK(count("team_WOLF_checkpoint") == 1);
    CHECK(count("team_CTF_bluespawn") == 6);
    CHECK(count("func_constructible") == 2);
    keep("base-capture");
}

TEST_CASE("The real game loads bases, cabinets, fences and small detail", "[.][realquick]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "home";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    REQUIRE(w.app->settle(60));
    REQUIRE(editor.edit("Halls", [&](MapEdit& e) -> Status {
        const auto shape = [&](ShapeKind kind, Aabb box, const char* texture) -> Status {
            ShapeSpec s;
            s.kind = kind, s.box = box;
            const auto made = add_shape(editor.document(), e, s, {texture, "egypt_floor_sd/floor_c06", ""});
            return made ? Status() : Status(made.error());
        };
        if (auto s = shape(ShapeKind::room, {{-1400, -500, 0}, {1400, 500, 320}}, "egypt_walls_sd/stucco03"); !s) return s;
        const ObjectId world = editor.document().content().entities[0].id;
        const ShaderId wood = e.shader("egypt_walls_sd/stucco02");
        const auto box = [&](Vec3 low, Vec3 high) { return e.add_primitive(world, make_box(low, high, wood)); };
        for (int i = 0; i < 24; ++i) {
            const double x = -1100 + (i % 12) * 200, y = i < 12 ? -400 : 400;
            if (const auto id = box({x, y - 16, 0}, {x + 32, y + 16, 320}); !id) return id.error(); // pillars
        }
        for (const auto& id : {box({-500, -500, 0}, {-484, 300, 320}), box({484, -300, 0}, {500, 500, 320}), box({-200, 200, 0}, {-136, 264, 64})}) if (!id) return id.error();
        for (const double x : {-900.0, -200.0, 300.0, 900.0}) {
            const auto light = e.add_entity("light");
            if (!light) return light.error();
            char text[64];
            std::snprintf(text, sizeof text, "%g 0 280", x);
            if (auto s = e.set_key(*light, "origin", text); !s) return s;
            if (auto s = e.set_key(*light, "light", "600"); !s) return s;
        }
        for (const bool axis : {true, false}) {
            BaseSpec base;
            base.axis = axis, base.place = {axis ? -1000.0 : 1000.0, 0, 0};
            const auto plan = plan_base(NavWorld::build(editor.document().content(), surface_by_name), editor.document().content(), base);
            if (!plan) return plan.error();
            if (const auto made = add_base(editor.document(), e, *editor.catalogue, base, *plan); !made) return made.error();
            CabinetSpec c;
            c.floor = {axis ? -1392.0 : 1392.0, 0, 0}, c.yaw = axis ? 0 : 180;
            if (const auto made = add_cabinets(editor.document(), e, *editor.catalogue, c); !made) return made.error();
        }
        for (const FenceKind kind : fence_kinds) {
            Fence f = usual_fence(kind);
            f.random = true;
            const double y = -300 + static_cast<int>(kind) * 100;
            f.corners = {{-300, y, 0}, {-60, y, 0}, {-60, y + 60, 0}};
            if (const auto made = add_fence(editor.document(), e, f, "egypt_walls_sd/stucco02"); !made) return made.error();
        }
        for (const bool spiral : {false, true}) {
            Stairs s;
            s.spiral = spiral, s.railing = true;
            s.box = spiral ? Aabb{{200, -200, 0}, {392, -8, 160}} : Aabb{{40, 150, 0}, {296, 260, 160}};
            if (const auto made = add_stairs(editor.document(), e, s, "egypt_walls_sd/stucco03"); !made) return made.error();
        }
        const auto manager = e.add_entity("script_multiplayer");
        if (!manager) return manager.error();
        if (auto s = e.set_key(*manager, "scriptname", "game_manager"); !s) return s;
        return e.set_key(*manager, "origin", "0 0 64");
    }));
    for (const bool small : {false, true}) {
        editor.settings.small_detail = small;
        w.app->workbench().actions().run("play.compile");
        for (int i = 0; i < 60 && play.busy(); ++i) w.app->settle(10);
        INFO(play.verdict());
        REQUIRE(play.good());
        for (const std::string& line : play.log()) if (line.find("numportals") != std::string::npos || line.find("portalclusters") != std::string::npos || line.find("count as detail") != std::string::npos || line.find("seconds elapsed") != std::string::npos) std::printf("%d %s\n", small, line.c_str());
        for (const std::string& warning : play.warnings()) std::printf("%d %s\n", small, warning.c_str());
    }
    editor.select({});
    w.run("view.game");
    for (const auto& [name, at, yaw, pitch] : {std::tuple("middle", Vec3{330, -480, 220}, 130.0, -22.0), std::tuple("cabinets", Vec3{-1120, 10, 90}, 180.0, -12.0), std::tuple("fences", Vec3{-20, -440, 130}, 120.0, -25.0)}) {
        w.look(at, yaw, pitch);
        w.app->settle(5);
        w.keep((std::string(folder) + "/" + name + ".png").c_str());
    }
    std::error_code ec;
    std::filesystem::create_directories(home / "legacy", ec);
    REQUIRE(save_file(home / "legacy" / "count.lua", R"(local frames = 0
function et_RunFrame(time)
  frames = frames + 1
  if frames ~= 60 then return end
  local n = {}
  for i = 64, 1021 do
    if et.gentity_get(i, "inuse") then
      local c = et.gentity_get(i, "classname") or "?"
      n[c] = (n[c] or 0) + 1
      if c == "trigger_heal" or c == "trigger_ammo" then et.G_Print(string.format("AREA %s health %s\n", c, tostring(et.gentity_get(i, "health")))) end
    end
  end
  for c, k in pairs(n) do et.G_Print(string.format("THING %s %d\n", c, k)) end
  et.G_Print("COUNT DONE\n")
end
)", {.backups = 0}));
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "lua_modules", "count.lua", "+set", "logfile", "2"});
    std::string output;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    // The first start in a new folder only writes its settings and ends.
    while (output.find("COUNT DONE") == std::string::npos && std::chrono::steady_clock::now() < end) {
        output.clear();
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end || output.find("COUNT DONE") != std::string::npos; }));
    }
    INFO(output);
    CHECK(output.find("COUNT DONE") != std::string::npos);
    CHECK(output.find("THING team_CTF_redspawn 16") != std::string::npos);
    CHECK(output.find("THING team_CTF_bluespawn 16") != std::string::npos);
    CHECK(output.find("THING trigger_heal 2") != std::string::npos);
    CHECK(output.find("THING trigger_ammo 2") != std::string::npos);
    for (std::size_t at = output.find("AREA "); at != std::string::npos; at = output.find("AREA ", at + 1)) std::printf("%s\n", output.substr(at, output.find('\n', at) - at).c_str());
    for (std::size_t at = output.find("THING "); at != std::string::npos; at = output.find("THING ", at + 1)) std::printf("%s\n", output.substr(at, output.find('\n', at) - at).c_str());
}

TEST_CASE("The real game builds and destroys command posts and nests", "[.][realposts]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "home";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    REQUIRE(w.app->settle(60));
    REQUIRE(editor.edit_both("Hall", [&](MapEdit& e, Graph& g) -> Status {
        ShapeSpec s;
        s.kind = ShapeKind::room, s.box = {{-1400, -700, 0}, {1400, 700, 320}};
        if (const auto made = add_shape(editor.document(), e, s, {"egypt_walls_sd/stucco03", "egypt_floor_sd/floor_c06", ""}); !made) return made.error();
        for (const double x : {-1000.0, -300.0, 300.0, 1000.0}) {
            const auto light = add_point_entity(e, *editor.catalogue, "light", {x, 0, 280});
            if (!light) return light.error();
            if (auto k = e.set_key(*light, "light", "3000"); !k) return k;
        }
        for (const bool axis : {true, false}) {
            BaseSpec base;
            base.axis = axis, base.place = {axis ? -1100.0 : 1100.0, 0, 0};
            base.cabinets = base.post = true, base.nests = 1, base.capture = !axis;
            const auto plan = plan_base(NavWorld::build(editor.document().content(), surface_by_name), editor.document().content(), base);
            if (!plan) return plan.error();
            if (!plan->missing.empty()) return Error{ErrorCode::internal, plan->missing, "", ""};
            if (const auto made = add_whole_base(editor.document(), e, *editor.catalogue, g, base, *plan); !made) return made.error();
        }
        PostSpec p;
        p.kind = PostKind::nest, p.ready = false, p.name = "Church Nest", p.who = Builders::axis, p.place = {-100, -350, 0}, p.yaw = 30;
        if (const auto made = add_post(p, editor.document(), e, *editor.catalogue, g); !made) return made.error();
        p.who = Builders::both, p.name = "Market Nest", p.place = {-100, 350, 0}, p.yaw = 0;
        if (const auto made = add_post(p, editor.document(), e, *editor.catalogue, g); !made) return made.error();
        // Without players: the script builds it, as an engineer would.
        add_script_text(g, "game_manager\n{\n\ttrigger try\n\t{\n\t\twait 4000\n\t\tconstruct church_nest_1\n\t\tconstruct command_post_1\n\t\tconstruct market_nest_1\n\t}\n}\nhelper\n{\n\tspawn\n\t{\n\t\twait 1000\n\t\ttrigger game_manager try\n\t}\n}\n");
        const auto helper = e.add_entity("info_notnull");
        if (!helper) return helper.error();
        if (auto k = e.set_key(*helper, "origin", "0 0 64"); !k) return k;
        return e.set_key(*helper, "scriptname", "helper");
    }));
    script_settle(w);
    for (const GraphProblem& p : editor.script.checked().problems) std::printf("PROBLEM %s %s\n", p.message.c_str(), p.hint.c_str());
    w.run("play.compile");
    for (int i = 0; i < 60 && play.busy(); ++i) w.app->settle(10);
    INFO(play.verdict());
    REQUIRE(play.good());
    for (const std::string& warning : play.warnings()) std::printf("WARNING %s\n", warning.c_str());
    editor.select({});
    w.run("view.game");
    for (const auto& [name, at, yaw, pitch] : {std::tuple("nests", Vec3{250, -150, 130}, 205.0, -14.0), std::tuple("behind", Vec3{-330, -480, 120}, 35.0, -16.0), std::tuple("axis-base", Vec3{-500, -500, 220}, 145.0, -18.0), std::tuple("allied-base", Vec3{500, 500, 220}, -35.0, -18.0)}) {
        w.look(at, yaw, pitch);
        w.app->settle(5);
        w.keep((std::string(folder) + "/" + name + ".png").c_str());
    }
    std::error_code ec;
    std::filesystem::create_directories(home / "legacy", ec);
    REQUIRE(save_file(home / "legacy" / "posts.lua", R"(local frames = 0
local function show(when)
  for i = 64, 1021 do
    if et.gentity_get(i, "inuse") then
      local c = et.gentity_get(i, "classname") or "?"
      local n = et.gentity_get(i, "targetname") or ""
      if c:find("misc_mg42") or c == "func_constructible" or n:find("_closed") or n:find("_open") or n:find("_materials") then
        et.G_Print(string.format("%s %s %s %s state %d linked %s health %d frame %d damage %s\n", when, c, n, et.gentity_get(i, "scriptName") or "", et.gentity_get(i, "entstate"), tostring(et.gentity_get(i, "r.linked")), et.gentity_get(i, "health"), et.gentity_get(i, "s.frame"), tostring(et.gentity_get(i, "takedamage"))))
      end
    end
  end
end
local function hurt(class, name, mod)
  for i = 64, 1021 do
    if et.gentity_get(i, "inuse") and et.gentity_get(i, "classname") == class and et.gentity_get(i, "targetname") == name then
      et.G_Damage(i, 1022, 1022, 1000, 0, mod or 0)
      return
    end
  end
end
function et_RunFrame(time)
  frames = frames + 1
  if frames == 40 then show("START") end
  if frames == 200 then show("BUILT") hurt("misc_mg42base", "mg_nest_1_gun") hurt("misc_mg42base", "church_nest_1_gun") end
  if frames == 210 then show("SHOT") hurt("func_constructible", "church_nest_1", et.MOD_SATCHEL) hurt("func_constructible", "command_post_1", et.MOD_SATCHEL) end
  if frames == 260 then show("GONE") et.G_Print("POSTS DONE\n") end
end
)", {.backups = 0}));
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "lua_modules", "posts.lua", "+set", "logfile", "2", "+set", "g_scriptDebug", "1", "+set", "developer", "1"});
    std::string output;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    // The first start in a new folder only writes its settings and ends.
    while (output.find("POSTS DONE") == std::string::npos && std::chrono::steady_clock::now() < end) {
        output.clear();
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end || output.find("POSTS DONE") != std::string::npos; }));
    }
    static_cast<void>(save_file(path_from_utf8(folder) / "server.txt", output, {.backups = 0}));
    CHECK(output.find("POSTS DONE") != std::string::npos);
    const auto says = [&](const char* text) { return output.find(text) != std::string::npos; };
    CHECK(says("START misc_mg42 mg_nest_1_gun  state 0 linked"));
    CHECK(says("START misc_mg42 church_nest_1_gun  state 1 linked"));
    CHECK(says("BUILT misc_mg42 church_nest_1_gun  state 0 linked"));
    CHECK(says("BUILT misc_mg42 market_nest_1_gun  state 0 linked"));
    CHECK(says("BUILT misc_gamemodel command_post_1_axis_open  state 0 linked"));
    CHECK(says("SHOT misc_mg42 mg_nest_1_gun  state 0 linked 1 health 0 frame 2")); // broken, to repair with pliers
    CHECK(says("GONE misc_mg42 church_nest_1_gun  state 1 linked 0 health 0 frame 0 damage 1")); // whole again for the next time
    CHECK(says("GONE misc_gamemodel church_nest_1_materials  state 0 linked"));
    CHECK(says("GONE misc_gamemodel command_post_1_closed  state 0 linked"));

}

// Holds two bots behind guns on a sheet of ground, as clamp_playerbehindgun in g_misc.c
// holds a player: at a whole height, in every frame. One gun stands there by itself.
namespace {
void drop(Window& w, const std::vector<std::string>& files) {
    SDL_Event e{};
    e.type = SDL_EVENT_DROP_BEGIN;
    e.drop.windowID = w.app->window_id();
    SDL_PushEvent(&e);
    for (const std::string& file : files) {
        e.type = SDL_EVENT_DROP_FILE;
        e.drop.data = file.c_str();
        SDL_PushEvent(&e);
    }
    e.type = SDL_EVENT_DROP_COMPLETE;
    e.drop.data = nullptr;
    SDL_PushEvent(&e);
}
} // namespace

TEST_CASE("Files that are dropped into the window become imported assets", "[window][quick]") {
    Window w(nullptr, std::string(), true);
    Editor& editor = w.app->editor();
    write_own_assets(w.dir);
    AssetBrowser& browser = w.app->workbench().browser();
    browser.show_imported();
    w.app->settle(5);
    CHECK(browser.shown() == 0);
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.keep((std::string(folder) + "/import-empty.png").c_str());
    const std::vector<std::string> dropped{path_to_utf8(w.dir / "mine")}; // the events point to it
    drop(w, dropped);
    REQUIRE(w.app->settle(30));
    REQUIRE(browser.sections().size() == 3);
    CHECK(browser.sections()[0].title == "Textures");
    CHECK(browser.sections()[0].count == 2);
    CHECK(browser.sections()[1].title == "Models");
    CHECK(browser.sections()[2].title == "Sounds");
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.keep((std::string(folder) + "/import.png").c_str());
    // The games want one channel with 22050 Hz.
    const auto sound = editor.assets->vfs->read("sound/imported/mine/bell.wav");
    REQUIRE(sound);
    CHECK(sound->size() == Catch::Approx(44 + 22050).margin(200));
    CHECK(sound->substr(22, 2) == std::string("\1\0", 2));
    REQUIRE(decode_sound(*sound));
    // They work as all others do.
    editor.select_all();
    editor.apply_texture("imported/mine/blue_bricks");
    const MapContent& map = editor.document().content();
    CHECK(map.shaders.name(map.entities[0].primitives[0]->brush()->faces[0].shader) == "imported/mine/blue_bricks");
    // Everything else shows what it showed before.
    browser.set_kind(AssetKind::model);
    w.app->settle(5);
    CHECK(browser.shown() == 1);
    // Away again.
    editor.remove_imported_asset("models/imported/crate/crate.md3", "models/imported/crate/crate.md3");
    REQUIRE(w.app->settle(30));
    CHECK(!editor.assets->vfs->contains("models/imported/crate/crate.md3"));
    CHECK(std::filesystem::exists(w.dir / "data/removed/models/imported/crate/crate.md3"));
}

TEST_CASE("One check mark changes only its own flag on everything selected", "[window][quick]") {
    Window w;
    Editor& editor = w.app->editor();
    std::vector<ObjectId> lights;
    REQUIRE(editor.edit("Add", [&](MapEdit& e) -> Status {
        for (const char* flags : {"4", "8"}) {
            const auto id = e.add_entity("func_constructible");
            if (!id) return id.error();
            lights.push_back(*id);
            if (auto s = e.set_key(*id, "spawnflags", flags); !s) return s;
        }
        return {};
    }));
    editor.select(lights);
    const auto flags = [&](std::size_t i) { return *editor.document().content().entities[editor.document().locate(lights[i]).entity].find("spawnflags"); };
    editor.set_flag(0, true);
    CHECK(flags(0) == "5");
    CHECK(flags(1) == "9");
    editor.set_flag(0, false);
    CHECK(flags(0) == "4");
    CHECK(flags(1) == "8");
    editor.undo();
    CHECK(flags(1) == "9");
}

TEST_CASE("Imported assets reach the compiler and the real game", "[.][realimport]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game, std::string(), true);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "home";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    REQUIRE(w.app->settle(60));
    write_own_assets(w.dir);
    editor.import_assets({w.dir / "mine"});
    REQUIRE(w.app->settle(60));
    REQUIRE(editor.assets->vfs->contains("textures/imported/mine/blue_bricks.tga"));
    REQUIRE(editor.edit("Hall", [&](MapEdit& e) -> Status {
        ShapeSpec s;
        s.kind = ShapeKind::room, s.box = {{-400, -400, 0}, {400, 400, 256}};
        if (const auto made = add_shape(editor.document(), e, s, {"imported/mine/blue_bricks", "egypt_floor_sd/floor_c06", ""}); !made) return made.error();
        s.kind = ShapeKind::block, s.box = {{-100, 96, 0}, {100, 100, 128}};
        if (const auto made = add_shape(editor.document(), e, s, {"imported/mine/lattice", "", ""}); !made) return made.error();
        for (const auto& [name, at] : {std::pair("info_player_start", Vec3{0, -200, 32}), std::pair("light", Vec3{0, 0, 200})}) if (const auto id = add_point_entity(e, *editor.catalogue, name, at); !id) return id.error();
        const auto model = add_point_entity(e, *editor.catalogue, "misc_model", {-150, 0, 0});
        if (!model) return model.error();
        if (auto k = e.set_key(*model, "model", "models/imported/crate/crate.md3"); !k) return k;
        const auto speaker = add_point_entity(e, *editor.catalogue, "target_speaker", {0, 0, 100});
        if (!speaker) return speaker.error();
        if (auto k = e.set_key(*speaker, "noise", "sound/imported/mine/bell.wav"); !k) return k;
        return e.set_key(*speaker, "spawnflags", "1");
    }));
    REQUIRE(w.app->settle(60));
    w.look({250, -320, 150}, 125, -10);
    w.app->settle(3);
    w.keep((std::string(folder) + "/editor.png").c_str());
    w.run("play.compile");
    for (int i = 0; i < 60 && play.busy(); ++i) w.app->settle(10);
    std::string log;
    for (const std::string& line : play.log()) log += line + "\n";
    static_cast<void>(save_file(path_from_utf8(folder) / "compile.txt", log, {.backups = 0}));
    INFO(play.verdict());
    REQUIRE(play.good());
    CHECK(log.find("Couldn't find image") == std::string::npos);
    CHECK(std::filesystem::exists(home / "etmain" / "spline_imported.pk3"));
    // A release has what the map uses, and only that.
    PackageRequest wish;
    wish.name = "untitled", wish.source_map = w.dir / "untitled.map", wish.home = home, wish.profile = editor.with_imported(profile), wish.to = path_from_utf8(folder) / "release.pk3";
    REQUIRE(save_file(wish.source_map, write_map(editor.document().content()), {.backups = 0}));
    const auto packed = make_package(wish);
    INFO((packed ? std::string() : packed.error().text()));
    REQUIRE(packed);
    for (const auto& m : packed->missing) CHECK(m.starts_with("levelshots/"));
    std::set<std::string> inside;
    const auto archive = Pk3::open(wish.to);
    REQUIRE(archive);
    for (const Pk3Entry& entry : (*archive)->entries()) inside.insert(entry.name);
    for (const char* name : {"textures/imported/mine/blue_bricks.tga", "textures/imported/mine/lattice.tga", "scripts/itex_mine_lattice.shader", "models/imported/crate/planks.tga", "sound/imported/mine/bell.wav"}) {
        INFO(name);
        CHECK(inside.contains(name));
    }
    editor.select({});
    w.run("view.game");
    w.look({250, -320, 150}, 125, -10);
    w.app->settle(5);
    w.keep((std::string(folder) + "/compiled.png").c_str());
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "developer", "1"});
    a.insert(a.end(), {"+path"});
    std::string output;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(40);
    while (output.find("spline_imported.pk3") == std::string::npos && std::chrono::steady_clock::now() < end) {
        output.clear();
        const auto stop = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > stop; }));
    }
    static_cast<void>(save_file(path_from_utf8(folder) / "server.txt", output, {.backups = 0}));
    CHECK(output.find("spline_imported.pk3") != std::string::npos);
}

TEST_CASE("Nobody falls through the ground at the gun of a nest", "[.][realgun]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    const std::filesystem::path home = path_from_utf8(folder) / "home";
    GameProfile& profile = editor.settings.profiles[0];
    profile.home_path = home;
    editor.new_map();
    REQUIRE(w.app->settle(60));
    REQUIRE(editor.edit_both("Field", [&](MapEdit& e, Graph& g) -> Status {
        TerrainSpec land;
        land.x0 = -1024, land.y0 = -1024, land.x1 = 1024, land.y1 = 1024, land.texture = "temperate_sd/dirt3", land.sky = "skies/sd_goldrush";
        if (const auto made = add_terrain(editor.document(), e, land); !made) return made.error();
        for (const bool axis : {true, false}) {
            BaseSpec base;
            base.axis = axis, base.place = {axis ? -700.0 : 700.0, 500, 0};
            const auto plan = plan_base(NavWorld::build(editor.document().content(), surface_by_name), editor.document().content(), base);
            if (!plan) return plan.error();
            if (const auto made = add_whole_base(editor.document(), e, *editor.catalogue, g, base, *plan); !made) return made.error();
        }
        PostSpec p;
        p.kind = PostKind::nest, p.ready = false, p.name = "Field Nest", p.who = Builders::both, p.place = {0, -300, 0}, p.yaw = 90;
        if (const auto made = add_post(p, editor.document(), e, *editor.catalogue, g); !made) return made.error();
        const auto alone = add_point_entity(e, *editor.catalogue, "misc_mg42", {500, -300, 24}, 90);
        return alone ? Status() : Status(alone.error());
    }));
    script_settle(w);
    w.run("bots.generate");
    REQUIRE(w.app->settle(60));
    w.run("play.compile");
    for (int i = 0; i < 60 && play.busy(); ++i) w.app->settle(10);
    INFO(play.verdict());
    REQUIRE(play.good());
    const auto installed = install_bots(editor.bots.data(), editor.bots.opened().script, "untitled", profile, 4, path_from_utf8(folder) / "omni-bot");
    if (!installed) FAIL(installed.error().text());
    profile.omnibot_path = *installed;
    editor.settings.play.bots = 4;
    std::error_code ec;
    std::filesystem::create_directories(home / "legacy", ec);
    REQUIRE(save_file(home / "legacy" / "gun.lua", R"(local places = {{0, -300}, {500, -300}}
local held, lowest, done = {}, {999, 999}, false
function et_RunFrame(time)
  if #held < 2 then
    for i = 0, 15 do
      local team = et.gentity_get(i, "sess.sessionTeam")
      if #held < 2 and et.gentity_get(i, "inuse") and (team == 1 or team == 2) and et.gentity_get(i, "health") > 0 and not (held[1] and held[1].who == i) then
        local p = places[#held + 1]
        held[#held + 1] = {who = i, x = p[1], y = p[2], frames = 0}
        et.gentity_set(i, "ps.origin", {p[1], p[2] - 36, 24.125})
      end
    end
    return
  end
  for n, h in ipairs(held) do
    local o = et.gentity_get(h.who, "ps.origin")
    h.frames = h.frames + 1
    lowest[n] = math.min(lowest[n], o[3])
    local a = math.rad(90 + 55 * math.sin(h.frames / 20))
    et.gentity_set(h.who, "ps.origin", {math.floor(h.x - 36 * math.cos(a) + 0.5), math.floor(h.y - 36 * math.sin(a) + 0.5), math.floor(o[3] + 0.5)})
  end
  if held[1].frames == 200 and not done then
    done = true
    et.G_Print(string.format("HELD nest %.2f alone %.2f\n", lowest[1], lowest[2]))
  end
end
)", {.backups = 0}));
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, "untitled", home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "lua_modules", "gun.lua", "+set", "developer", "1", "+set", "g_warmup", "5"});
    std::string output;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    while (output.find("HELD nest") == std::string::npos && std::chrono::steady_clock::now() < end) {
        output.clear();
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end || output.find("HELD nest") != std::string::npos; }));
    }
    static_cast<void>(save_file(path_from_utf8(folder) / "server.txt", output, {.backups = 0}));
    const std::size_t at = output.find("HELD nest");
    REQUIRE(at != std::string::npos);
    std::printf("%s\n", output.substr(at, 60).c_str());
    double nest = -999, alone = 999;
    REQUIRE(std::sscanf(output.c_str() + at, "HELD nest %lf alone %lf", &nest, &alone) == 2);
    CHECK(nest > 22);
    CHECK(alone < 0); // or this test shows nothing
}

TEST_CASE("Small detail leaves whole maps closed", "[.][realclosed]") {
    const char *game = std::getenv("SPLINE_GAME"), *list = std::getenv("SPLINE_MAPS"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!game || !list || !folder) SKIP("SPLINE_GAME, SPLINE_MAPS and SPLINE_KEEP_PICTURES are not set.");
    std::stringstream in(list);
    for (std::string file; std::getline(in, file, ';');) {
        Window w(game);
        Editor& editor = w.app->editor();
        editor.settings.profiles[0].home_path = path_from_utf8(folder) / "home";
        editor.open(path_from_utf8(file));
        REQUIRE(w.app->settle(120));
        Play& play = w.app->workbench().play();
        for (const bool small : {false, true}) {
            editor.settings.small_detail = small;
            w.app->workbench().actions().run("play.compile");
            for (int i = 0; i < 60 && play.busy(); ++i) w.app->settle(10);
            std::printf("%s small %d: %s\n", file.c_str(), small, play.verdict().c_str());
            for (const std::string& line : play.log()) if (line.find("numportals") != std::string::npos || line.find("portalclusters") != std::string::npos || line.find("leaked") != std::string::npos || line.find("LEAK") != std::string::npos || line.find("count as detail") != std::string::npos) std::printf("  %s\n", line.c_str());
            for (const std::string& warning : play.warnings()) std::printf("  %s\n", warning.c_str());
        }
    }
}

TEST_CASE("The real game stops where the editor says that it does", "[.][reallimits]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER");
    if (!game || !folder || !server) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES and SPLINE_SERVER are not set.");
    struct Case { const char* name; int lights, shapes, relays; const char* stops; };
    std::string told;
    for (const Case& c : {Case{"most", 15, 496, 250, ""}, Case{"lights", 16, 0, 0, "G_FindConfigstringIndex: overflow"}, Case{"shapes", 0, 512, 0, "MAX_SUBMODELS exceeded"}, Case{"things", 0, 0, 960, "no free entities"}}) {
        INFO(c.name);
        Window w(game);
        Editor& editor = w.app->editor();
        Play& play = w.app->workbench().play();
        const std::filesystem::path home = path_from_utf8(folder) / c.name;
        GameProfile& profile = editor.settings.profiles[0];
        profile.home_path = home;
        editor.new_map();
        REQUIRE(w.app->settle(60));
        REQUIRE(editor.edit("Hall", [&](MapEdit& e) -> Status {
            ShapeSpec s;
            s.kind = ShapeKind::room, s.box = {{-512, -512, 0}, {512, 512, 256}};
            if (const auto made = add_shape(editor.document(), e, s, {"egypt_floor_sd/floor_c06", "", ""}); !made) return made.error();
            for (const auto& [name, at] : {std::pair("info_player_start", Vec3{0, -200, 32}), std::pair("light", Vec3{0, 0, 200})}) if (const auto id = add_point_entity(e, *editor.catalogue, name, at); !id) return id.error();
            for (int i = 0; i < c.lights; ++i) if (const auto id = add_point_entity(e, *editor.catalogue, "dlight", {-400.0 + i * 40, 0, 100}); !id) return id.error();
            for (int i = 0; i < c.relays; ++i) if (const auto id = add_point_entity(e, *editor.catalogue, "target_relay", {-400.0 + i % 50 * 16, 200, 100}); !id) return id.error();
            s.kind = ShapeKind::block;
            for (int i = 0; i < c.shapes; ++i) {
                const double x = -480 + i % 32 * 30, y = -480 + i / 32 * 30;
                s.box = {{x, y, 0}, {x + 8, y + 8, 8}};
                const auto made = add_shape(editor.document(), e, s, {"egypt_floor_sd/floor_c06", "", ""});
                if (!made) return made.error();
                if (const auto id = make_entity(editor.document(), e, *made, "func_static"); !id) return id.error();
            }
            return {};
        }));
        REQUIRE(w.app->settle(60));
        const bool warned = std::any_of(editor.problems().begin(), editor.problems().end(), [](const Problem& p) { return p.severity == Severity::error && p.text.find("the limit is") != std::string::npos; });
        CHECK(warned == (*c.stops != 0));
        w.run("play.compile");
        for (int i = 0; i < 60 && play.busy(); ++i) w.app->settle(10);
        INFO(play.verdict());
        CHECK(play.good() == (std::string(c.name) != "shapes")); // only this one shows in the compiled map
        profile.executable = path_from_utf8(server);
        auto command = launch_command(profile, "untitled", home, editor.settings.play);
        REQUIRE(command);
        command->hidden = true;
        auto& a = command->arguments;
        a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0"});
        a.insert(a.end(), {"+csinfo", "+entitylist"});
        std::string output;
        const std::string last = *c.stops ? c.stops : "entities not in use";
        for (int i = 0; i < 4 && output.find(last) == std::string::npos; ++i) { // sometimes it only starts and says nothing
            output.clear();
            const auto stop = std::chrono::steady_clock::now() + std::chrono::seconds(12);
            static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > stop; }));
        }
        CHECK(output.find(last) != std::string::npos);
        static_cast<void>(save_file(path_from_utf8(folder) / (std::string(c.name) + ".txt"), output, {.backups = 0}));
        if (*c.stops) CHECK(output.find(c.stops) != std::string::npos);
        else CHECK(output.find("ERROR:") == std::string::npos);
        for (const MapNumber& n : map_numbers(editor.document().content())) if (n.name.starts_with("Text for") || n.name.starts_with("Things in")) told += std::string(c.name) + " " + n.name + " " + std::to_string(n.count) + "\n";
    }
    static_cast<void>(save_file(path_from_utf8(folder) / "told.txt", told, {.backups = 0}));
}

TEST_CASE("The Release window writes what the limbo screen says", "[window][release]") {
    Window w;
    Editor& editor = w.app->editor();
    TemplateOptions options;
    options.id = "vehicle", options.name = "Truck", options.place = {0, -200, -64};
    REQUIRE(editor.add_objective(options));
    script_settle(w);
    editor.save(w.dir / "beach.map", true);
    w.app->settle(5);
    // Somebody wrote a file by hand before.
    w.dir.write("beach.objdata", "// Mine\nwm_objective_allied_desc 1 \"Old\"\nother words\n");
    ReleasePanel& release = w.app->workbench().release();
    w.run("file.release");
    w.app->settle(5);
    const auto fields = [] {
        std::vector<ImGuiWindow*> out;
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            const std::string_view name = window->Name;
            if (window->Active && name.starts_with("Release/") && name.find("##text") != std::string_view::npos) out.push_back(window);
        }
        std::sort(out.begin(), out.end(), [](const ImGuiWindow* a, const ImGuiWindow* b) { return a->Pos.y < b->Pos.y; });
        return out;
    };
    const auto middle = [](const ImGuiWindow* window) { return ImVec2{window->Pos.x + window->Size.x / 2, window->Pos.y + window->Size.y / 2}; };
    REQUIRE(fields().size() == 3); // the briefing, the overview for the Axis, and the one objective
    w.click(middle(fields()[1]));
    letters(w, "Hold it.\nNever leave.");
    w.click(middle(fields()[2])); // the text is saved when one leaves the field
    letters(w, "Stop the truck");
    w.click(middle(fields()[0]));
    for (int i = 0; i < 100 && release.busy(); ++i) w.app->settle(0.05);
    w.app->settle(0.2);
    CHECK(w.dir.read("beach.objdata") == "// Mine\nwm_objective_allied_desc 1 \"Old\"\nother words\nwm_mapdescription axis \"Hold it.*Never leave.\"\nwm_objective_axis_desc 1 \"Stop the truck\"\n");
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.keep((std::string(folder) + "/release_texts.png").c_str());
    // A file where the game stops reading is shown as such, and stays as it is.
    w.dir.write("beach.objdata", "wm_objective_axis_desc nine \"a\"\n");
    w.run("file.release");
    w.app->settle(2);
    for (int i = 0; i < 100 && fields().size() != 1; ++i) w.app->settle(0.05); // a job reads the file, later when the computer is busy
    CHECK(fields().size() == 1);
    CHECK(w.dir.read("beach.objdata") == "wm_objective_axis_desc nine \"a\"\n");
}

// A copy of somebody's map, with the files beside it. SPLINE_REAL_MAP=<map file>
TEST_CASE("The buttons for pictures and Play work on a real map", "[.][realbuttons]") {
    const char *game = std::getenv("SPLINE_GAME"), *folder = std::getenv("SPLINE_KEEP_PICTURES"), *server = std::getenv("SPLINE_SERVER"), *file = std::getenv("SPLINE_REAL_MAP");
    if (!game || !folder || !server || !file) SKIP("SPLINE_GAME, SPLINE_KEEP_PICTURES, SPLINE_SERVER and SPLINE_REAL_MAP are not set.");
    Window w(game);
    Editor& editor = w.app->editor();
    Play& play = w.app->workbench().play();
    ReleasePanel& release = w.app->workbench().release();
    const std::filesystem::path home = path_from_utf8(folder) / "home", source = path_from_utf8(file);
    editor.settings.profiles[0].home_path = home;
    for (const auto& e : std::filesystem::directory_iterator(source.parent_path())) {
        if (e.path() == source || e.path().extension() == ".pcx") std::filesystem::copy_file(e.path(), w.dir / e.path().filename().string());
    }
    editor.open(w.dir / source.filename().string());
    REQUIRE(w.app->settle(120));
    w.app->workbench().views().frame_all();
    const auto wait = [&](const char* what) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(4);
        do w.app->settle(0.1);
        while (std::chrono::steady_clock::now() < end && (release.busy() || play.busy()));
        std::printf("%s: %s\n", what, play.verdict().c_str());
        CHECK_FALSE(release.busy());
        w.app->settle(1);
    };
    const std::filesystem::path shots = play.output() / "etmain" / "levelshots";
    const std::string name = map_name(source);
    release.make_radar();
    wait("Styled command map");
    CHECK(std::filesystem::exists(shots / (name + "_cc.tga")));
    std::filesystem::copy_file(shots / (name + "_cc.tga"), path_from_utf8(folder) / "radar.tga", std::filesystem::copy_options::overwrite_existing);
    release.make_command_map();
    wait("Command map");
    w.run("file.release");
    w.app->settle(1);
    w.keep((std::string(folder) + "/release_map.png").c_str());
    const auto map = read_file(shots / (name + "_cc.tga"), 64u << 20);
    REQUIRE(map);
    CHECK(static_cast<int>((*map)[16]) == 24); // not the one from before
    release.make_loading_picture();
    wait("Loading picture");
    CHECK(std::filesystem::exists(shots / (name + ".tga")));
    for (const std::string& end : {std::string("_cc"), std::string()}) {
        const auto data = read_file(shots / (name + end + ".tga"), 64u << 20);
        REQUIRE(data);
        const auto image = decode_image(*data);
        REQUIRE(image);
        CHECK(save_file(path_from_utf8(folder) / (name + end + ".png"), encode_png(*image)));
    }
    GameProfile profile = editor.settings.profiles[0];
    profile.executable = path_from_utf8(server);
    auto command = launch_command(profile, name, home, editor.settings.play);
    REQUIRE(command);
    command->hidden = true;
    auto& a = command->arguments;
    a.insert(a.begin(), {"+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1", "+set", "net_enabled", "1", "+set", "sv_advert", "0", "+set", "g_gametype", "2"});
    std::string output;
    // This server often crashes when a program reads its output, also with maps of the game (docs/STATUS.md).
    for (int run = 0; run < 6 && (output.find("signal 11") != std::string::npos || output.find("Game Initialization completed") == std::string::npos); ++run) {
        output.clear();
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        static_cast<void>(run_process(*command, [&](std::string_view text) { output += text; }, [&] { return std::chrono::steady_clock::now() > end; }));
    }
    CHECK(save_file(path_from_utf8(folder) / "game.txt", output));
    CHECK(output.find("signal 11") == std::string::npos);
    CHECK(output.find("Game Initialization completed") != std::string::npos);
}

TEST_CASE("The styled command map needs one click", "[window][release]") {
    Window w;
    Editor& editor = w.app->editor();
    editor.save(w.dir / "style.map", true);
    w.app->settle(5);
    ReleasePanel& release = w.app->workbench().release();
    w.run("file.release");
    w.app->settle(2);
    const auto wait = [&] {
        for (int i = 0; i < 400 && release.busy(); ++i) w.app->settle(0.05);
        w.app->settle(0.2);
    };
    const Entity& world = editor.document().content().entities.front();
    const auto file = [&] {
        for (const auto& e : std::filesystem::recursive_directory_iterator(w.app->workbench().play().output())) {
            if (e.path().filename() == "style_cc.tga") return e.path();
        }
        return std::filesystem::path();
    };
    // Without a spawn point it says why, and changes nothing.
    std::error_code ec;
    if (const auto old = file(); !old.empty()) std::filesystem::remove(old, ec);
    release.make_radar();
    wait();
    CHECK(file().empty());
    CHECK_FALSE(world.find("mapcoordsmins"));
    REQUIRE(editor.edit("Add", [](MapEdit& e) -> Status {
        for (const char* name : {"team_CTF_redspawn", "team_CTF_bluespawn"}) {
            const auto id = e.add_entity(name);
            if (!id) return id.error();
            if (auto s = e.set_key(*id, "origin", name[9] == 'r' ? "-30 64 96" : "30 64 96"); !s) return s;
        }
        return {};
    }));
    release.make_radar();
    wait();
    const auto made = file();
    REQUIRE_FALSE(made.empty());
    const auto data = read_file(made, 16u << 20);
    REQUIRE(data);
    CHECK(static_cast<int>((*data)[16]) == 32); // bits for one pixel, so with transparency
    CHECK(std::filesystem::exists(made.parent_path().parent_path() / "scripts/levelshots_style.shader"));
    const Entity& now = editor.document().content().entities.front();
    CHECK(now.find("mapcoordsmins"));
    CHECK(now.find("mapcoordsmaxs"));
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.keep((std::string(folder) + "/release_radar.png").c_str());
    editor.undo();
    CHECK_FALSE(editor.document().content().entities.front().find("mapcoordsmins"));
}

TEST_CASE("The window opens where it was, if that is still on a screen", "[window][place]") {
    const std::vector<ScreenArea> two{{0, 0, 1920, 1040}, {-1280, 200, 1280, 984}};
    const auto place = [&](WindowPlace p) { return place_on_screens(p, two); };
    CHECK(place({100, 80, 1200, 800, false}) == WindowPlace{100, 80, 1200, 800, false});
    CHECK(place({-1200, 300, 1000, 700, true}) == WindowPlace{-1200, 300, 1000, 700, true}); // the second screen
    CHECK_FALSE(place({5000, 80, 1200, 800, false})); // a screen that is gone
    CHECK_FALSE(place({}));                            // the first start
    CHECK_FALSE(place({INT_MAX, INT_MAX, INT_MAX, INT_MAX, false}));
    const auto big = place({0, 0, 3840, 2100, false}); // from a larger screen
    REQUIRE(big);
    CHECK((big->width == 1920 && big->height == 1008 && big->y == 32));
    CHECK(place({100, -300, 1200, 800, false})->y == 32); // the title bar is in reach
    CHECK_FALSE(place_on_screens({100, 80, 1200, 800, false}, {}));

    // A real window that is never shown.
    Window w;
    const std::vector<ScreenArea> screens = screens_now();
    REQUIRE_FALSE(screens.empty());
    const WindowPlace wish = *place_on_screens({screens[0].x + 90, screens[0].y + 70, 700, 500, false}, screens);
    const SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER, wish.x);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER, wish.y);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, wish.width);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, wish.height);
    SDL_Window* window = SDL_CreateWindowWithProperties(p);
    SDL_DestroyProperties(p);
    REQUIRE(window);
    WindowPlace now;
    read_place(window, now);
    CHECK(now == wish); // so it does not creep with each start
    SDL_DestroyWindow(window);
}

TEST_CASE("A picture from a file becomes the loading picture", "[window][release]") {
    Window w;
    Editor& editor = w.app->editor();
    ReleasePanel& release = w.app->workbench().release();
    editor.save(w.dir / "beach.map", true);
    w.app->settle(5);
    w.run("file.release");
    w.app->settle(5);
    Image picture{800, 400, std::vector<std::uint8_t>(800 * 400 * 4, 255), false};
    w.dir.write("my picture.png", encode_png(picture));
    w.dir.write("broken.png", "no picture");
    const std::filesystem::path made = w.app->workbench().play().output() / "etmain/levelshots/beach.tga";
    std::filesystem::create_directories(made.parent_path());
    REQUIRE(save_file(made, "the one before", {.backups = 0}));
    release.import_loading_picture(w.dir / "broken.png");
    w.app->settle(5);
    CHECK(*read_file(made, 100) == "the one before");
    const auto corner = [&] {
        w.app->settle(5);
        const auto data = read_file(made, 1 << 22);
        REQUIRE(data);
        const auto image = decode_image(*data);
        REQUIRE(image);
        CHECK((image->width == 512 && image->height == 512));
        return static_cast<int>(image->rgba[0]);
    };
    release.import_loading_picture(w.dir / "my picture.png");
    CHECK(corner() == 255);
    editor.settings.picture_fit = "whole";
    release.import_loading_picture(w.dir / "my picture.png");
    CHECK(corner() == 0);
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) w.keep((std::string(folder) + "/release_picture.png").c_str());
}

TEST_CASE("New maps can be Valve 220, and a map can be converted and undone", "[window][format]") {
    Window w;
    Editor& editor = w.app->editor();
    const auto format = [&] { return editor.document().content().brush_format; };
    CHECK(format() == FaceFormat::quake);
    w.run("file.format");
    w.app->settle(1);
    REQUIRE(count_objects(editor.document().content()).brushes > 0);
    const std::string before = write_map(editor.document().content());
    REQUIRE(editor.edit("Convert to Valve 220", [](MapEdit& e) { return e.set_brush_format(FaceFormat::valve220); }));
    w.app->settle(1);
    CHECK(format() == FaceFormat::valve220);
    w.run("edit.undo");
    CHECK(format() == FaceFormat::quake);
    CHECK(write_map(editor.document().content()) == before);
    editor.settings.map_format = "valve220";
    editor.new_map();
    CHECK(format() == FaceFormat::valve220);
    // An empty file does not say its format, so it is one of the new maps too.
    const auto save_and_open = [&](const char* name) {
        editor.save(w.dir / name, true);
        w.app->settle(5);
        editor.new_map();
        editor.open(w.dir / name);
        w.app->settle(5);
        CHECK(editor.path() == w.dir / name);
    };
    save_and_open("empty.map");
    CHECK(format() == FaceFormat::valve220);
    w.run("build.ready_room");
    CHECK(count_objects(editor.document().content()).brushes > 5);
    editor.settings.map_format = "classic";
    save_and_open("room.map");
    CHECK(format() == FaceFormat::valve220); // that of the file
}

TEST_CASE("Mirror the map shows the other half, keeps it with its script, and one undo takes it back", "[window][symmetry]") {
    Window w;
    w.empty_map();
    Editor& editor = w.app->editor();
    Maker& maker = w.app->workbench().maker();
    REQUIRE(editor.edit("Half", [&](MapEdit& e) -> Status {
        for (const Aabb& b : {Aabb{{-600, -300, -16}, {0, 300, 0}}, Aabb{{-400, -100, 0}, {-300, 100, 128}}}) if (auto made = e.add_primitive(editor.document().content().entities[0].id, make_box(b.min, b.max, e.shader("test/red"))); !made) return made.error();
        return {};
    }));
    REQUIRE(editor.edit_both("Post", [&](MapEdit& e, Graph& g) -> Status {
        PostSpec p;
        p.who = Builders::axis, p.place = {-500, 200, 0};
        const auto made = add_post(p, editor.document(), e, *editor.catalogue, g);
        return made ? Status() : Status(made.error());
    }));
    w.app->settle(2);
    const std::string before = write_map(editor.document().content());
    const std::size_t nodes = editor.script.graph().nodes.size();
    w.run("build.symmetry");
    w.app->settle(2);
    REQUIRE(maker.page() == Maker::Page::symmetry);
    CHECK(maker.half.axis == 0);
    CHECK_FALSE(maker.half.keep_high);
    CHECK(maker.half.middle.x == 0);
    REQUIRE(maker.mirrored());
    CHECK(maker.mirrored()->posts == 1);
    CHECK(editor.live_active());
    CHECK(editor.script.graph().nodes.size() == nodes); // only shown so far
    maker.half.turned = true, maker.change();
    w.app->settle(1);
    maker.close();
    w.app->settle(1);
    CHECK(write_map(editor.document().content()) == before);
    w.run("build.symmetry");
    w.app->settle(2);
    CHECK(maker.half.turned); // as the last time
    maker.half.turned = false, maker.change();
    REQUIRE(maker.keep());
    w.app->settle(1);
    CHECK(editor.script.graph().nodes.size() > nodes);
    Aabb all;
    for (const PrimitivePtr& p : editor.document().content().entities[0].primitives) all.add(bounds_of(*p));
    CHECK(all.max.x == 600);
    w.run("edit.undo");
    w.app->settle(1);
    CHECK(write_map(editor.document().content()) == before);
    CHECK(editor.script.graph().nodes.size() == nodes);
}
