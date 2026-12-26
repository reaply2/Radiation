#pragma once
// Where the window was, so that it opens there again.
#include "ui/settings.h"

#include <span>

struct SDL_Window;

namespace spline {

struct ScreenArea { int x = 0, y = 0, width = 0, height = 0; }; // without the task bar

// The place on the screens of today: smaller when the screen is, and moved
// inside when it hangs out. Nothing when no screen shows its title bar any more.
std::optional<WindowPlace> place_on_screens(WindowPlace place, std::span<const ScreenArea> screens);
std::vector<ScreenArea> screens_now();
// The size it has without being maximized stays as it was while it is maximized.
void read_place(SDL_Window* window, WindowPlace& place);

} // namespace spline
