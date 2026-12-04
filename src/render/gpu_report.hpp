// Graphics card details for the log: from DXGI and Direct3D 12 on Windows, from the system's own
// list on Linux, and from SDL everywhere.
#pragma once

#include <SDL3/SDL_gpu.h>

#include <string>

namespace ts2::render {

// Logs the graphics cards with their drivers and memory, which one `device` draws with where that is
// known, and what it supports of what NeoTS2 uses.
void logGraphicsCards(SDL_GPUDevice* device);

// The video memory the card in use holds and may hold, such as "812 MB used of a 3.9 GB budget,
// and 20 MB of 7.9 GB in system memory". Empty where it isn't known.
std::string videoMemoryText();

} // namespace ts2::render
