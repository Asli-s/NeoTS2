#pragma once

#include <SDL3/SDL_events.h>

namespace ts2::platform {

// Takes SDL's events about controllers.
void gamepadEvent(const SDL_Event& event);

} // namespace ts2::platform
