// The real window, but hidden. Skipped where OpenGL 4.5 is missing.
#include "app/app.h"
#include "core/crash.h"
#include "temp_dir.h"

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>
#include <imgui.h>

using namespace spline;

int main(int argc, char** argv) {
    report_crashes_to_stderr();
    SDL_SetMainReady();
    return Catch::Session().run(argc, argv);
}

namespace {

std::string box(int x0, int y0, int z0, int x1, int y1, int z1, const std::string& texture) {
    const auto point = [](int x, int y, int z) { return "( " + std::to_string(x) + " " + std::to_string(y) + " " + std::to_string(z) + " ) "; };
    const std::string t = texture + " 0 0 0 0.5 0.5 0 0 0\n";
    return "{\n" + point(x1, y0, z0) + point(x0, y1, z0) + point(x0, y0, z0) + t + point(x0, y1, z1) + point(x1, y0, z1) + point(x0, y0, z1) + t +
           point(x0, y0, z1) + point(x1, y0, z0) + point(x0, y0, z0) + t + point(x1, y0, z1) + point(x1, y1, z0) + point(x1, y0, z0) + t +
           point(x1, y1, z1) + point(x0, y1, z0) + point(x1, y1, z0) + t + point(x0, y1, z1) + point(x0, y0, z0) + point(x0, y1, z0) + t + "}\n";
}

std::string color(std::uint8_t red, std::uint8_t green, std::uint8_t blue, std::uint8_t alpha = 255) {
    // TGA, because the original game reads no PNG.
    std::string out("\0\0\2\0\0\0\0\0\0\0\0\0\x10\0\x10\0\x20\x08", 18);
    for (int i = 0; i < 256; ++i) out += {static_cast<char>(blue), static_cast<char>(green), static_cast<char>(red), static_cast<char>(alpha)};
    return out;
}

struct Pixel {
    int r, g, b;
    bool red() const { return r > 80 && g < r / 3 && b < r / 3; }
    bool green() const { return g > 80 && r < g / 3 && b < g / 3; }
};

struct Window {
    Window() {
        dir.write("game/etmain/pak0.pk3", "");
        dir.write("game/etmain/textures/test/red.tga", color(200, 0, 0));
        dir.write("game/etmain/textures/test/green.tga", color(0, 200, 0));
        dir.write("game/etmain/textures/test/hole.tga", color(200, 200, 200, 0));
        dir.write("game/etmain/scripts/test.shader", "textures/test/hole\n{\n cull none\n { map textures/test/hole.tga\n alphaFunc GE128 }\n}\n"
                                                     "textures/test/tool\n{\n surfaceparm nodraw\n}\n");
        // A red cube, behind it a green one, both seen from the south.
        dir.write("a.map", "{\n\"classname\" \"worldspawn\"\n" + box(-64, 0, -64, 64, 128, 64, "test/red") + box(-64, 300, -64, 64, 428, 64, "test/green") + "}\n");
        AppOptions options;
        options.hidden = true;
        options.game = dir / "game";
        options.map = dir / "a.map";
        options.width = 1000;
        options.height = 700;
        auto made = App::create(options);
        if (!made) SKIP(made.error().text());
        app = std::move(*made);
        app->editor().settings.grid = false;
        app->editor().settings.brightness = 1;
        REQUIRE(app->settle(30));
        Camera& camera = app->workbench().views().camera();
        camera.position = {0, -400, 0};
        camera.yaw = 90;
        camera.pitch = 0;
        app->draw_frame(1, 0.016f);
    }
    // In the middle of the 3D view.
    void keep(const char* name) const { static_cast<void>(save_file(path_from_utf8(name), encode_png(app->picture()), {.backups = 0})); }
    Pixel pixel(float dx = 0, float dy = 0) {
        app->draw_frame(1, 0.016f);
        app->draw_frame(1, 0.016f);
        const Image image = app->picture();
        const ImVec2 at = middle();
        const std::size_t i = (static_cast<std::size_t>(at.y + dy) * static_cast<std::size_t>(image.width) + static_cast<std::size_t>(at.x + dx)) * 4;
        return {image.rgba[i], image.rgba[i + 1], image.rgba[i + 2]};
    }
    ImVec2 middle() const { return app->workbench().views().middle(); }
    void mouse(ImVec2 at, int button = 0, bool down = false) {
        SDL_Event e{};
        if (button == 0) {
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.windowID = app->window_id();
            e.motion.x = at.x, e.motion.y = at.y;
        } else {
            e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.windowID = app->window_id();
            e.button.button = static_cast<Uint8>(button);
            e.button.down = down;
            e.button.clicks = 1;
            e.button.x = at.x, e.button.y = at.y;
        }
        SDL_PushEvent(&e);
        app->settle(0.05);
    }
    void click(ImVec2 at) {
        mouse(at);
        mouse(at, SDL_BUTTON_LEFT, true);
        mouse(at, SDL_BUTTON_LEFT, false);
    }
    void key(SDL_Keycode code, SDL_Scancode scan, SDL_Keymod mod = SDL_KMOD_NONE) {
        for (const bool down : {true, false}) {
            SDL_Event e{};
            e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            e.key.windowID = app->window_id();
            e.key.key = code;
            e.key.scancode = scan;
            e.key.mod = down ? mod : SDL_KMOD_NONE;
            e.key.down = down;
            SDL_PushEvent(&e);
            app->settle(0.05);
        }
    }
    TempDir dir;
    std::unique_ptr<App> app;
};

} // namespace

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
