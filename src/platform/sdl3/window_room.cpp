#include "platform/sdl3/window_room.hpp"

#include "platform/sdl3/window_frame.hpp"

#include <SDL3/SDL.h>

#include <string_view>

namespace ts2::platform {

Borders bordersOf(SDL_Window* window) {
    Borders b;
    if (SDL_GetWindowBordersSize(window, &b.top, &b.left, &b.bottom, &b.right) && b.top > 0) {
        return b;
    }
#ifdef __APPLE__
    // SDL can't say on a Mac. The title bar is 28 points high, and 32 since macOS 26.
    return Borders{.top = 32};
#else
    // X11 knows them only once the window is shown, and Wayland never does. Wayland doesn't tell where the
    // desktop's panels are either, so they get room too.
    constexpr int kTitleBar = 40, kPanel = 48;
    const char* driver = SDL_GetCurrentVideoDriver();
    return Borders{.top = kTitleBar, .bottom = driver != nullptr && std::string_view(driver) == "wayland" ? kPanel : 0};
#endif
}

WindowRoom windowRoom(SDL_Window* window) {
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    SDL_Rect usable{}, whole{};
    if (!SDL_GetDisplayUsableBounds(display, &usable) || !SDL_GetDisplayBounds(display, &whole)) {
        return {};
    }
    const Borders borders = bordersOf(window);
    const HiddenFrame hidden = hiddenFrame(window);
    return {usable.w - borders.left - borders.right + hidden.left + hidden.right,
            usable.h - borders.top - borders.bottom + hidden.top + hidden.bottom, whole.w, whole.h};
}

} // namespace ts2::platform
