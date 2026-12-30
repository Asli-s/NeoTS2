#pragma once

#include "platform/platform.hpp"

struct SDL_Window;

namespace ts2::platform {

struct Borders {
    int top = 0, left = 0, bottom = 0, right = 0;
};

Borders bordersOf(SDL_Window* window);
WindowRoom windowRoom(SDL_Window* window);

} // namespace ts2::platform
