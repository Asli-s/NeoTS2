#pragma once

#include <SDL3/SDL_events.h>

namespace ts2::platform {

// Takes SDL's events about controllers. They come only after useGamepads(true).
void gamepadEvent(const SDL_Event& event);

} // namespace ts2::platform
