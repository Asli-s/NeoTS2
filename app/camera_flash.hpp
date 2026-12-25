#pragma once

#include "ui/screen.hpp"

#include <chrono>

namespace app {

// The white flash over the whole view when a household is accepted or a snapshot is taken. Adds its
// window, which lets clicks through, and returns it.
int addFlash(ts2::ui::Screen& screen, int width, int height);
// Fades the flash for the time since `start`. False once it is over, with its window removed.
bool stepFlash(ts2::ui::Screen& screen, int flash, std::chrono::steady_clock::time_point start);

} // namespace app
