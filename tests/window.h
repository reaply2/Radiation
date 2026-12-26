#pragma once
// The real window, but hidden, and what a person does with it.
#include "app/app.h"
#include "core/platform.h"
#include "temp_dir.h"
#include "vfs/thumbnail.h"

#include <SDL3/SDL.h>
#include <catch2/catch_test_macros.hpp>
#include <imgui.h>

#include <functional>

namespace hidden_window {

using namespace spline;

inline std::string box(int x0, int y0, int z0, int x1, int y1, int z1, const std::string& texture) {
    const auto point = [](int x, int y, int z) { return "( " + std::to_string(x) + " " + std::to_string(y) + " " + std::to_string(z) + " ) "; };
    const std::string t = texture + " 0 0 0 0.5 0.5 0 0 0\n";
    return "{\n" + point(x1, y0, z0) + point(x0, y1, z0) + point(x0, y0, z0) + t + point(x0, y1, z1) + point(x1, y0, z1) + point(x0, y0, z1) + t +
           point(x0, y0, z1) + point(x1, y0, z0) + point(x0, y0, z0) + t + point(x1, y0, z1) + point(x1, y1, z0) + point(x1, y0, z0) + t +
           point(x1, y1, z1) + point(x0, y1, z0) + point(x1, y1, z0) + t + point(x0, y1, z1) + point(x0, y0, z0) + point(x0, y1, z0) + t + "}\n";
}

inline std::string color(std::uint8_t red, std::uint8_t green, std::uint8_t blue, std::uint8_t alpha = 255) {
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
    // With files of its own: a.map, and the game below game/etmain.
    Window(const std::function<void(const TempDir&)>& prepare, int width, int height) {
        prepare(dir);
        AppOptions options;
        options.hidden = true;
        options.game = dir / "game";
        options.map = dir / "a.map";
        options.width = width, options.height = height;
        auto made = App::create(options);
        if (!made) SKIP(made.error().text());
        app = std::move(*made);
        REQUIRE(app->settle(30));
    }
    explicit Window(const char* game = nullptr, const std::string& tools = {}, bool with_data = false) {
        dir.write("game/etmain/pak0.pk3", "");
        dir.write("game/etmain/textures/test/red.tga", color(200, 0, 0));
        dir.write("game/etmain/textures/test/green.tga", color(0, 200, 0));
        dir.write("game/etmain/textures/test/hole.tga", color(200, 200, 200, 0));
        dir.write("game/etmain/textures/test/water.tga", color(0, 0, 200, 137)); // just above the limit of its shader, as siwa_water in the game
        dir.write("game/etmain/scripts/test.shader", "textures/test/water\n{\n qer_trans .5\n surfaceparm water\n surfaceparm trans\n { map textures/test/water.tga\n blendFunc blend\n alphaFunc GE128 }\n}\n"
                  "textures/test/hole\n{\n cull none\n { map textures/test/hole.tga\n alphaFunc GE128 }\n}\n"
                                                     "textures/test/tool\n{\n surfaceparm nodraw\n}\n");
        // A red cube, behind it a green one, both seen from the south.
        dir.write("a.map", "{\n\"classname\" \"worldspawn\"\n" + box(-64, 0, -64, 64, 128, 64, "test/red") + box(-64, 300, -64, 64, 428, 64, "test/green") + "}\n");
        AppOptions options;
        options.hidden = true;
        options.tools_name = tools;
        if (with_data) options.data_folder = dir / "data";
        options.game = game ? path_from_utf8(game) : dir / "game";
        options.map = dir / "a.map";
        options.width = game ? 1600 : 1400;
        options.height = 960;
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
    // Where this point of the map is on the screen, in the 3D view.
    ImVec2 at(Vec3 p) const {
        const Viewports& views = app->workbench().views();
        const View view = const_cast<Viewports&>(views).camera().view(static_cast<int>(views.size().x), static_cast<int>(views.size().y));
        double x = 0, y = 0;
        REQUIRE(view.project(p, x, y));
        return {views.middle().x - views.size().x / 2 + static_cast<float>(x), views.middle().y - views.size().y / 2 + static_cast<float>(y)};
    }
    void start_drag(ImVec2 from, ImVec2 to) {
        mouse(from);
        mouse(from, SDL_BUTTON_LEFT, true);
        mouse({(from.x + to.x) / 2, (from.y + to.y) / 2});
        mouse(to);
    }
    void drag(ImVec2 from, ImVec2 to) {
        start_drag(from, to);
        mouse(to, SDL_BUTTON_LEFT, false);
    }
    void look(Vec3 from, double yaw, double pitch) {
        Camera& camera = app->workbench().views().camera();
        camera.position = from;
        camera.yaw = yaw;
        camera.pitch = pitch;
        app->settle(0.05);
    }
    void empty_map() {
        app->editor().new_map();
        app->settle(5);
    }
    Tools& tools() { return app->workbench().views().tools(); }
    void run(const char* id) {
        app->workbench().actions().run(id);
        app->settle(0.05);
    }
    TempDir dir;
    std::unique_ptr<App> app;
};

inline void script_settle(Window& w) {
    for (int i = 0; i < 100; ++i) {
        w.app->settle(1);
        if (!w.app->editor().busy() && !w.app->workbench().script().testing()) break;
    }
    w.app->settle(0.05);
}

} // namespace hidden_window
using namespace hidden_window;
