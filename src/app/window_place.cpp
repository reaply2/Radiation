#include "app/window_place.h"

#include <SDL3/SDL.h>

#include <algorithm>

namespace spline {

std::optional<WindowPlace> place_on_screens(WindowPlace p, std::span<const ScreenArea> screens) {
    if (p.width < 1 || p.height < 1) return std::nullopt;
    // The screen that shows most of it. Numbers from a file can be anything, so
    // they are added as 64 bits.
    const ScreenArea* best = nullptr;
    long long most = 0;
    for (const ScreenArea& s : screens) {
        const long long w = std::min<long long>(static_cast<long long>(p.x) + p.width, static_cast<long long>(s.x) + s.width) - std::max(p.x, s.x);
        const long long h = std::min<long long>(static_cast<long long>(p.y) + p.height, static_cast<long long>(s.y) + s.height) - std::max(p.y, s.y);
        if (w >= 64 && h >= 64 && w * h > most) most = w * h, best = &s;
    }
    if (!best) return std::nullopt;
    // The place is the one of the contents, and the title bar is above them.
    constexpr int title = 32;
    p.width = std::min(std::max(p.width, 640), best->width);
    p.height = std::min(std::max(p.height, 400), std::max(best->height - title, 1));
    // To the side it may hang out a little, as people like it. The title bar must be in reach.
    p.x = std::clamp(p.x, best->x - p.width / 2, best->x + best->width - p.width / 2);
    p.y = std::clamp(p.y, best->y + title, best->y + best->height - 64);
    return p;
}

std::vector<ScreenArea> screens_now() {
    std::vector<ScreenArea> out;
    int count = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    for (int i = 0; ids && i < count; ++i) {
        if (SDL_Rect r; SDL_GetDisplayUsableBounds(ids[i], &r)) out.push_back({r.x, r.y, r.w, r.h});
    }
    SDL_free(ids);
    return out;
}

void read_place(SDL_Window* window, WindowPlace& place) {
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN)) return;
    place.maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
    int x = 0, y = 0, w = 0, h = 0;
    if (!SDL_GetWindowPosition(window, &x, &y) || !SDL_GetWindowSize(window, &w, &h)) return;
    // Maximized it only needs to be on the right screen.
    if (place.maximized && place.width > 0) {
        SDL_Rect screen;
        const SDL_Point middle{place.x + place.width / 2, place.y + place.height / 2};
        if (!SDL_GetDisplayBounds(SDL_GetDisplayForWindow(window), &screen) || SDL_PointInRect(&middle, &screen)) return;
        place.x += x - middle.x + w / 2, place.y += y - middle.y + h / 2;
        return;
    }
    place.x = x, place.y = y, place.width = w, place.height = h;
}

} // namespace spline
